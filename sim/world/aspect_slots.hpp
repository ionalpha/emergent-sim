#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace sim
{
// How a system finds the dense row of an aspect for an object: one array of 32-bit slots indexed
// by object-table index, so a lookup is a single read and no per-object allocation or hash map is
// involved. Slot k is the k-th object that carries the aspect, which is also its row in the
// system's own arrays; iterating those arrays touches only objects that have the aspect.
class AspectSlots
{
public:
    static constexpr std::uint32_t kNone = 0xFFFFFFFFu;

    // `objectIndices[k]` is the object-table index of the object in slot k. `objectCount` is how
    // many objects the table holds now; objects added later have no slot.
    void build(const std::vector<std::size_t>& objectIndices, std::size_t objectCount)
    {
        m_slotOf.assign(objectCount, kNone);
        for (std::size_t k = 0; k < objectIndices.size(); ++k)
            if (objectIndices[k] < objectCount)
                m_slotOf[objectIndices[k]] = static_cast<std::uint32_t>(k);
    }

    // Slot of the object at table index `index`, or kNone.
    std::uint32_t slotOf(std::size_t index) const { return index < m_slotOf.size() ? m_slotOf[index] : kNone; }
    std::size_t objectCount() const { return m_slotOf.size(); }

private:
    std::vector<std::uint32_t> m_slotOf;
};
} // namespace sim
