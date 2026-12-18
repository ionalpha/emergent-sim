#pragma once

#include "core/hash.hpp"
#include "sim/sim.h"

#include <cstdint>
#include <vector>

namespace sim
{
// One motor on a hinge: what it is told to do and what the body it turns is doing. One row per
// scene joint that has a motor, in scene order.
//
// The rigid body system owns the table: it creates the rows with the world, applies switch inputs,
// moves a sweep's target, and writes the measured angle and speed after every physics step. Other
// systems read it: the air system sizes a fan's jet from its rotor's speed. A system that wants to
// limit a motor (a power network short of supply) will write its own column here, never call into
// rigid bodies.
struct Drive
{
    SimObjectId body = SIM_NO_OBJECT; // the body the motor turns (the joint's b)
    float target = 0.0f;              // rad/s: a speed motor's target speed, or a sweep's rate
    std::uint8_t on = 0;              // 1 on, 0 off
    std::int8_t sweepDirection = 1;   // sweep only: +1 toward the top of its range, -1 toward the bottom
    float sweepTarget = 0.0f;         // rad, sweep only: the angle the motor is moving the body to now
    float angle = 0.0f;               // rad, measured: b's turn about the hinge axis relative to a, since creation
    float speed = 0.0f;               // rad/s, measured: b's angular speed about the hinge axis relative to a
};

struct DriveTable
{
    std::vector<Drive> rows;

    // The row whose motor turns `body`, or -1.
    int find(SimObjectId body) const
    {
        for (std::size_t i = 0; i < rows.size(); ++i)
            if (rows[i].body == body)
                return static_cast<int>(i);
        return -1;
    }

    void hashState(Hasher& h) const
    {
        h.value(static_cast<std::uint64_t>(rows.size()));
        for (const Drive& d : rows)
        {
            h.value(d.body);
            h.value(d.target);
            h.value(d.on);
            h.value(d.sweepDirection);
            h.value(d.sweepTarget);
            h.value(d.angle);
            h.value(d.speed);
        }
    }
};
} // namespace sim
