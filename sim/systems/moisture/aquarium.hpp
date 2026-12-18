#pragma once
#include "core/hash.hpp"
#include "floor_film.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace sim
{
struct TankProfile
{
    std::int32_t height, outlet, area, exchange, initial, interval, tapX, tapZ, pitch, spread;
};

struct Aquarium
{
    using Mass = std::int64_t;
    TankProfile profile{};
    std::size_t index{};
    bool open{};
    Mass pool{}, poolEnergy{}, oxygen{}, lastLeak{}, gasRemainder{};

    FloorFilm floor;
    Mass hitMm{}, caught{};

    Mass level(Mass water, Mass capacity) const
    {
        return water * profile.height * 1000 / capacity; // micrometres
    }

    void hash(Hasher& h) const
    {
        h.value(profile);
        h.value(index);
        h.value(open);
        h.value(pool);
        h.value(poolEnergy);
        h.value(oxygen);
        h.value(gasRemainder);
        h.value(lastLeak);
        if (profile.spread)
        {
            h.value(hitMm);
            h.value(caught);
            floor.hash(h);
        }
    }

    template<class Vessel>
    void step(Vessel& b)
    {
        lastLeak = 0;
        if (!b.water)
        {
            oxygen = gasRemainder = 0;
            return;
        }
        const auto head = level(b.water, b.vesselCapacity) - profile.outlet * 1000;
        if (open && head > 0)
        {
            // Effective aperture in mm2 times efflux speed in mm/s gives mg/s.
            const double speed = std::sqrt(2.0 * 9.81 * static_cast<double>(head));
            const Mass sill = b.vesselCapacity * profile.outlet / profile.height;
            lastLeak = std::min(b.water - sill, static_cast<Mass>(speed * profile.area / 60.0));
            const auto capacity = b.waterCapacity();
            const auto temperature = b.waterTemperature();
            oxygen -= oxygen * lastLeak / b.water;
            b.water -= lastLeak;
            const auto carried = (capacity - b.waterCapacity()) * temperature / 1000;
            b.waterEnergy -= carried;
            pool += lastLeak;
            poolEnergy += carried;
        }
        // Fresh water at sea level. Interpolate the NC State table in ten degree bands.
        constexpr Mass sat[]{14600, 11300, 9100, 7600}; // micrograms per litre
        const auto t = std::clamp<Mass>(b.waterTemperature(), 0, 30000);
        const auto i = std::min<Mass>(2, t / 10000);
        const auto target = sat[i] + (sat[i+1] - sat[i]) * (t - i * 10000) / 10000;
        gasRemainder += target * b.water / 1000000 - oxygen;
        oxygen += gasRemainder / profile.exchange;
        gasRemainder %= profile.exchange;
    }
};
} // namespace sim
