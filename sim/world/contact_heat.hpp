#pragma once

#include "sim/sim.h"

#include <cstdint>
#include <vector>

namespace sim
{
// Heat that one object hands to another through contact, made and applied within one step: a heater
// that warms what rests on it. The system that holds the receiving object's temperature applies the
// entries addressed to it when it steps, so the heat is felt in the same step only if the emitter
// has an earlier phase. The world clears the queue after every step, so it is empty between steps
// and is not part of the state hash.
struct ContactHeat
{
    SimObjectId object = SIM_NO_OBJECT; // the object that receives the heat
    SimObjectId from = SIM_NO_OBJECT;   // the object that gives it (the heater)
    std::int64_t energyMj = 0;          // millijoules offered this step, above 0
    std::int32_t limitMc = 0;           // millidegrees Celsius: the giver never warms the object past this
};

class ContactHeatQueue
{
public:
    void push(const ContactHeat& h) { m_entries.push_back(h); }
    const std::vector<ContactHeat>& pending() const { return m_entries; }
    void clear() { m_entries.clear(); }

private:
    std::vector<ContactHeat> m_entries;
};
} // namespace sim
