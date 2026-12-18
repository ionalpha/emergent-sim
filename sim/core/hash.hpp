#pragma once

#include <cstddef>
#include <cstdint>

namespace sim
{
// FNV-1a, 64 bit. Used for state hashes that CPU and GPU runs, replays and tests compare.
class Hasher
{
public:
    void bytes(const void* data, std::size_t size)
    {
        const auto* p = static_cast<const std::uint8_t*>(data);
        for (std::size_t i = 0; i < size; ++i)
        {
            m_state ^= p[i];
            m_state *= 1099511628211ull;
        }
    }

    template <typename T>
    void value(const T& v)
    {
        bytes(&v, sizeof(T));
    }

    std::uint64_t result() const { return m_state; }

private:
    std::uint64_t m_state = 14695981039346656037ull;
};
} // namespace sim
