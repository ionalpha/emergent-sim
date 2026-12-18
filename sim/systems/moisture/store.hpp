#pragma once

#include <algorithm>

namespace sim
{
// Bounded storage shared by every place the moisture system keeps liquid: the pan's water, the
// spill board's cloth and paper. A store is an amount held (mg) and a capacity (mg). Nothing here
// creates or destroys liquid: each move takes exactly what it adds.

// What `held` can still take before it reaches `capacity`. Never negative.
template <class T>
constexpr T storeRoom(T held, T capacity)
{
    return std::max<T>(0, capacity - held);
}

// What can be drawn from `held`, at most `limit`. Never negative, never more than is held.
template <class T>
constexpr T storeDraw(T held, T limit)
{
    return std::clamp<T>(limit, 0, held);
}

// Moves up to `limit` from `from` into `to`: no more than `from` holds and no more than `to` has room
// for under `toCapacity`. Returns what moved.
template <class T>
constexpr T storeMove(T& from, T& to, T toCapacity, T limit)
{
    const T moved = std::min(storeDraw(from, limit), storeRoom(to, toCapacity));
    from -= moved;
    to += moved;
    return moved;
}
} // namespace sim
