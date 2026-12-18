#pragma once

#include "core/hash.hpp"
#include "core/vec3.hpp"
#include "sim/sim.h"

#include <cstdint>
#include <vector>

namespace sim
{
// Index of a system in step order. Assigned by the world when it creates the systems.
using SystemId = std::uint16_t;

// One thing in the room that has a place and a shape: a wall, a crate, a player's body.
// The system that added an object is its owner, and only the owner writes its pose. Every other
// system may read it: heat can ask where the towel is without knowing what moves it.
struct Object
{
    SimObjectId id = SIM_NO_OBJECT;
    SystemId owner = 0;
    SimObjectKind kind = SIM_OBJECT_ROOM;
    SimShape shape = SIM_SHAPE_BOX;
    Vec3 extents;     // box: half extents. capsule: radius, half height of the cylinder part, 0
    bool isStatic = false;
    std::uint32_t prop = 0; // 1 + index into WorldState::propIds of the prop it was placed from; 0 for none
    Vec3 position;    // centre, metres
    Quat rotation;
    // Pose at the start of the last step, for hosts that draw between steps. Derived from the
    // pose every step, so it is not hashed.
    Vec3 previousPosition;
    Quat previousRotation;
};

// Every object in the world, in the order they were added. Ids start at 1, are never reused,
// and follow from the order of adds, so two worlds fed the same inputs give the same ids.
class ObjectTable
{
public:
    SimObjectId add(SystemId owner, SimObjectKind kind, SimShape shape, Vec3 extents, bool isStatic, Vec3 position,
                    Quat rotation, std::uint32_t prop = 0)
    {
        Object o;
        o.id = m_nextId++;
        o.owner = owner;
        o.kind = kind;
        o.shape = shape;
        o.extents = extents;
        o.isStatic = isStatic;
        o.prop = prop;
        o.position = position;
        o.rotation = rotation;
        o.previousPosition = position;
        o.previousRotation = rotation;
        m_objects.push_back(o);
        return o.id;
    }

    std::size_t size() const { return m_objects.size(); }
    const Object& operator[](std::size_t index) const { return m_objects[index]; }

    // Index of `id`, or -1. Ids are handed out in order and objects are never removed yet, so the
    // object with id n sits at index n - 1: one read. The search below only runs for an id that is
    // not in the table.
    std::int32_t indexOf(SimObjectId id) const
    {
        if (id >= 1 && id <= m_objects.size() && m_objects[id - 1].id == id)
            return static_cast<std::int32_t>(id - 1);
        for (std::size_t i = 0; i < m_objects.size(); ++i)
            if (m_objects[i].id == id)
                return static_cast<std::int32_t>(i);
        return -1;
    }

    const Object* find(SimObjectId id) const
    {
        const std::int32_t i = indexOf(id);
        return i < 0 ? nullptr : &m_objects[static_cast<std::size_t>(i)];
    }

    // Called by the world before any system steps.
    void rememberPoses()
    {
        for (Object& o : m_objects)
        {
            o.previousPosition = o.position;
            o.previousRotation = o.rotation;
        }
    }

    // Writes a pose. Returns false, and writes nothing, unless `owner` owns the object.
    bool setPose(SystemId owner, std::size_t index, Vec3 position, Quat rotation)
    {
        if (index >= m_objects.size() || m_objects[index].owner != owner)
            return false;
        m_objects[index].position = position;
        m_objects[index].rotation = rotation;
        return true;
    }

    void hashState(Hasher& h) const
    {
        h.value(m_nextId);
        for (const Object& o : m_objects)
        {
            h.value(o.id);
            h.value(o.owner);
            h.value(o.kind);
            h.value(o.shape);
            h.value(o.extents);
            h.value(o.isStatic);
            h.value(o.prop);
            h.value(o.position);
            h.value(o.rotation);
        }
    }

private:
    std::vector<Object> m_objects;
    SimObjectId m_nextId = 1;
};
} // namespace sim
