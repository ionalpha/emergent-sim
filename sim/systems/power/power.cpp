#include "scene/aspects.hpp"
#include "sim/power.h"
#include "world/world.hpp"

#include <cstring>
#include <string>
#include <vector>

namespace sim
{
namespace
{
constexpr std::int64_t kMaxPorts = 8;
constexpr std::int64_t kMaxWatts = 1000000;

constexpr std::uint32_t kPriorities = 4; // low, normal, high, critical
const char* const kPriorityNames[kPriorities] = {"low", "normal", "high", "critical"};

// One port of a prop's `power` block as stored: plain 4-byte fields with no padding, so the scene
// hashes the bytes as they are. A block is a count followed by that many ports.
struct PortBytes
{
    std::uint32_t id;       // aspectId of the port's id string
    std::uint32_t role;     // SIM_POWER_SOURCE or SIM_POWER_LOAD
    std::uint32_t watts;    // W, 1..kMaxWatts
    std::uint32_t priority; // loads only: 0 low .. 3 critical; served highest first
};
static_assert(sizeof(PortBytes) == 16, "no padding");

// `power`: { "ports": [ { "id", "role": "source"|"load", "watts", "priority" (loads only) } ] }
bool readPower(scene::AspectRead& in)
{
    scene::Reader r(in.block, in.where, in.error);
    const scene::json::Value* list = r.get("ports", true);
    if (!r.finish() || !list)
        return false;
    if (list->type != scene::json::Value::Type::Array || list->items.empty() ||
        static_cast<std::int64_t>(list->items.size()) > kMaxPorts)
        return r.fail("ports", "must be an array of 1 to 8 ports");
    std::vector<PortBytes> ports;
    std::vector<std::string> ids;
    for (std::size_t i = 0; i < list->items.size(); ++i)
    {
        scene::Reader p(list->items[i], in.where + ".ports[" + std::to_string(i) + "]", in.error);
        PortBytes port{};
        std::string id, role, priority;
        std::int64_t watts = 0;
        p.text("id", id);
        p.text("role", role);
        p.integer("watts", 1, kMaxWatts, watts);
        if (p.ok() && role != "source" && role != "load")
            p.fail("role", "must be source or load");
        port.role = role == "load" ? SIM_POWER_LOAD : SIM_POWER_SOURCE;
        if (port.role == SIM_POWER_LOAD)
        {
            if (p.text("priority", priority))
            {
                port.priority = kPriorities;
                for (std::uint32_t k = 0; k < kPriorities; ++k)
                    if (priority == kPriorityNames[k])
                        port.priority = k;
                if (port.priority == kPriorities)
                    p.fail("priority", "must be low, normal, high or critical");
            }
        }
        else if (p.ok() && p.get("priority", false))
        {
            p.fail("priority", "applies to loads only");
        }
        if (!p.finish())
            return false;
        for (const std::string& seen : ids)
            if (seen == id)
                return p.fail("id", "is used by another port of this prop");
        ids.push_back(id);
        port.id = scene::aspectId(id);
        port.watts = static_cast<std::uint32_t>(watts);
        ports.push_back(port);
    }
    scene::putAspect(in.bytes, static_cast<std::uint32_t>(ports.size()));
    for (const PortBytes& port : ports)
        scene::putAspect(in.bytes, port);
    return true;
}

bool portsOf(const std::uint8_t* data, std::size_t size, std::vector<PortBytes>& out)
{
    std::uint32_t count = 0;
    if (!data || size < sizeof count)
        return false;
    std::memcpy(&count, data, sizeof count);
    if (size != sizeof count + count * sizeof(PortBytes))
        return false;
    out.resize(count);
    if (count > 0)
        std::memcpy(out.data(), data + sizeof count, count * sizeof(PortBytes));
    return true;
}
} // namespace

void registerAspects_power(scene::AspectRegistry& registry)
{
    scene::AspectInfo info;
    info.name = "power";
    info.read = &readPower;
    registry.add(info);
}

// Every port in the scene is a node. A seated plug joins two ports; the ports joined to each other
// form a network, named by its lowest port index. In each network the sources' watts are pooled
// and handed to the loads highest priority first and, within a priority, in port order: a load
// gets all it asks while the pool lasts, the one that empties it gets what is left, and the rest
// get nothing. Everything is whole watts, so every machine agrees to the watt.
//
// Nothing here is state of its own: the networks and what each port gets follow from the scene and
// WorldState::plugSeated, and are worked out again every step.
class PowerSystem final : public System
{
public:
    struct Port
    {
        std::uint32_t placement = 0;
        std::size_t objectIndex = 0;
        PortBytes bytes{};
    };
    struct Link
    {
        std::uint32_t cable = 0;
        std::uint32_t a = 0, b = 0; // port indices
    };

    std::vector<Port> ports;
    std::vector<Link> links;
    std::vector<std::int32_t> delivered; // W per port, after the last balance
    std::vector<std::uint32_t> network;  // per port: lowest port index of its network

    bool restoreFrom(const System& source) override
    {
        const auto& other = static_cast<const PowerSystem&>(source);
        if (other.ports.size() != ports.size())
            return false;
        delivered = other.delivered;
        network = other.network;
        return true;
    }

    void hashState(Hasher& h) const override
    {
        // A world with no ports hashes what it did before this system existed.
        if (ports.empty())
            return;
        for (std::size_t i = 0; i < ports.size(); ++i)
        {
            h.value(delivered[i]);
            h.value(network[i]);
        }
    }

    // Scratch for balance(), kept so a step allocates nothing once the first has sized it. Not
    // state: each step fills it from scratch.
    std::vector<std::int64_t> pool, supply, asked, got;

    void step(WorldState& world) override
    {
        // With no ports every placement stays at -1 (no load), as creation left it.
        if (!ports.empty())
            balance(world);
    }

    std::uint32_t root(std::uint32_t i) const
    {
        while (network[i] != i)
            i = network[i];
        return i;
    }

    void balance(WorldState& world)
    {
        const std::size_t n = ports.size();
        for (std::uint32_t i = 0; i < n; ++i)
            network[i] = i;
        for (const Link& link : links)
        {
            // 1 is seated; 0 is out and 2 is being carried to the socket, neither connected.
            if (link.cable >= world.plugSeated.size() || world.plugSeated[link.cable] != 1)
                continue;
            const std::uint32_t ra = root(link.a);
            const std::uint32_t rb = root(link.b);
            if (ra != rb)
                network[std::max(ra, rb)] = std::min(ra, rb);
        }
        for (std::uint32_t i = 0; i < n; ++i)
            network[i] = root(i);

        // Pool each network's supply under its root.
        supply.assign(n, 0);
        for (std::uint32_t i = 0; i < n; ++i)
            if (ports[i].bytes.role == SIM_POWER_SOURCE)
                supply[network[i]] += ports[i].bytes.watts;
        pool = supply;
        for (std::uint32_t p = kPriorities; p-- > 0;)
        {
            for (std::uint32_t i = 0; i < n; ++i)
            {
                const PortBytes& b = ports[i].bytes;
                if (b.role != SIM_POWER_LOAD || b.priority != p)
                    continue;
                std::int64_t& left = pool[network[i]];
                const std::int64_t give = std::min<std::int64_t>(b.watts, left);
                delivered[i] = static_cast<std::int32_t>(give);
                left -= give;
            }
        }
        // A source gives its share of what its network drew, by its watts.
        for (std::uint32_t i = 0; i < n; ++i)
        {
            if (ports[i].bytes.role != SIM_POWER_SOURCE)
                continue;
            const std::int64_t total = supply[network[i]];
            const std::int64_t drawn = total - pool[network[i]];
            delivered[i] = static_cast<std::int32_t>(drawn * ports[i].bytes.watts / total);
        }

        // Each placement's share of what its loads asked.
        std::fill(world.powerSupply.begin(), world.powerSupply.end(), -1);
        asked.assign(world.powerSupply.size(), 0);
        got.assign(world.powerSupply.size(), 0);
        for (std::uint32_t i = 0; i < n; ++i)
        {
            if (ports[i].bytes.role != SIM_POWER_LOAD || ports[i].placement >= asked.size())
                continue;
            asked[ports[i].placement] += ports[i].bytes.watts;
            got[ports[i].placement] += delivered[i];
        }
        for (std::size_t k = 0; k < asked.size(); ++k)
            if (asked[k] > 0)
                world.powerSupply[k] = static_cast<std::int32_t>(got[k] * SIM_POWER_FULL / asked[k]);
    }

    int portOf(std::uint32_t placement, std::uint32_t id, std::uint32_t role) const
    {
        for (std::size_t i = 0; i < ports.size(); ++i)
            if (ports[i].placement == placement && ports[i].bytes.id == id && ports[i].bytes.role == role)
                return static_cast<int>(i);
        return -1;
    }
};

std::unique_ptr<System> createSystem_power(SystemContext& context)
{
    auto system = std::make_unique<PowerSystem>();
    WorldState& world = context.world;
    const scene::Scene* scene = context.scene;
    world.powerSupply.assign(scene ? scene->placements.size() : 0, -1);
    if (scene)
    {
        constexpr auto id = scene::aspectId("power");
        if (const auto* list = scene->placementsWith(id))
        {
            for (std::uint32_t placement : *list)
            {
                std::size_t size = 0;
                const std::uint8_t* data = scene->props[scene->placements[placement].prop].aspect(id, &size);
                std::vector<PortBytes> bytes;
                if (!portsOf(data, size, bytes) || placement >= world.placedIndices.size())
                {
                    return nullptr; // the world is refused: a prop's ports are not what the loader wrote
                }
                for (const PortBytes& b : bytes)
                    system->ports.push_back({placement, world.placedIndices[placement], b});
            }
        }
        // Each cable joins its appliance's load port to its socket's source port. A cable that names a
        // port the prop does not have, or one of the wrong role, refuses the world: it could never
        // carry power, and a scene that says otherwise is wrong.
        for (std::size_t c = 0; c < scene->cables.size(); ++c)
        {
            const scene::Cable& cable = scene->cables[c];
            const int a = system->portOf(cable.appliance.place, scene::aspectId(cable.appliance.port), SIM_POWER_LOAD);
            const int b = system->portOf(cable.socket.place, scene::aspectId(cable.socket.port), SIM_POWER_SOURCE);
            if (a < 0 || b < 0)
                return nullptr;
            system->links.push_back({static_cast<std::uint32_t>(c), static_cast<std::uint32_t>(a), static_cast<std::uint32_t>(b)});
        }
    }
    system->delivered.assign(system->ports.size(), 0);
    system->network.assign(system->ports.size(), 0);
    // Balanced once now, so a fan that starts plugged in starts running.
    system->balance(world);
    return system;
}
} // namespace sim

int32_t sim_world_power_port_count(const SimWorld* world)
{
    const auto* system = sim::findSystem<sim::PowerSystem>(world);
    return system ? static_cast<int32_t>(system->ports.size()) : 0;
}

int32_t sim_world_power_port(const SimWorld* world, int32_t index, SimPowerPort* out)
{
    const auto* system = sim::findSystem<sim::PowerSystem>(world);
    if (!system || !out || index < 0 || static_cast<std::size_t>(index) >= system->ports.size())
        return 0;
    const auto& port = system->ports[static_cast<std::size_t>(index)];
    out->object = world->state.objects[port.objectIndex].id;
    out->role = static_cast<int32_t>(port.bytes.role);
    out->watts = static_cast<int32_t>(port.bytes.watts);
    out->delivered = system->delivered[static_cast<std::size_t>(index)];
    out->network = static_cast<int32_t>(system->network[static_cast<std::size_t>(index)]);
    return 1;
}

int32_t sim_world_power_supply(const SimWorld* world, SimObjectId object)
{
    if (!world)
        return -1;
    const auto& placed = world->state.placedIds;
    for (std::size_t i = 0; i < placed.size() && i < world->state.powerSupply.size(); ++i)
        if (placed[i] == object)
            return world->state.powerSupply[i];
    return -1;
}
