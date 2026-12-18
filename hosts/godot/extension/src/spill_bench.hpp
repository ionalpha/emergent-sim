#pragma once

#include "sim/moisture.h"

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>

class SpillBench : public godot::RefCounted
{
    GDCLASS(SpillBench, godot::RefCounted)

    SimWorld* m_world = nullptr;

protected:
    static void _bind_methods()
    {
        godot::ClassDB::bind_method(godot::D_METHOD("open_room", "scene"), &SpillBench::openRoom);
        godot::ClassDB::bind_method(godot::D_METHOD("advance", "controls"), &SpillBench::advance);
        godot::ClassDB::bind_method(godot::D_METHOD("digest"), &SpillBench::digest);
    }

public:
    ~SpillBench() override { sim_world_destroy(m_world); }

    bool openRoom(const godot::PackedByteArray& scene)
    {
        SimWorld* next = sim_world_create_scene(reinterpret_cast<const char*>(scene.ptr()),
                                                static_cast<size_t>(scene.size()));
        if (!next)
            return false;
        sim_world_destroy(m_world);
        m_world = next;
        return true;
    }

    godot::String digest() const
    {
        return godot::String::num_uint64(sim_world_state_hash(m_world), 16);
    }

    godot::PackedInt32Array advance(const godot::PackedInt32Array& controls)
    {
        godot::PackedInt32Array data;
        if (!m_world)
            return data;
        if (!controls.is_empty())
        {
            if (controls.size() != 10)
                return data;
            const auto* p = controls.ptr();
            const SimSpillInput in{p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7], p[8], p[9]};
            if (!sim_world_spill(m_world, SIM_NO_OBJECT, &in))
                return data;
        }
        sim_world_step(m_world);
        SimSpillState s{};
        if (!sim_world_spill_read(m_world, &s))
            return data;
        data.resize(6 + SIM_WICK + SIM_SPILL_X * SIM_SPILL_Z);
        int i = 0;
        auto* dest = data.ptrw();
        for (int v : {s.cup, s.stream, s.caught, s.floor_mg, s.cloth, s.paper})
            dest[i++] = v;
        for (int v : s.wet)
            dest[i++] = v;
        for (int v : s.grid)
            dest[i++] = v;
        return data;
    }
};
