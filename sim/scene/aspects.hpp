#pragma once

#include "scene/json.hpp"
#include "scene/reader.hpp"
#include "scene/scene.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

// Aspects: the named blocks under "aspects" in a prop.json. Each is owned by exactly one system,
// which registers how to read and check it. The loader never learns what is inside a block: it
// hands the block to its owner, keeps the bytes the owner returns and refuses a block nobody owns.
namespace sim::scene
{
// What an owner is handed to read one block.
struct AspectRead
{
    const json::Value& block;
    const std::string& where; // "prop <id>.aspects.<name>": prefix for every error
    Prop& prop;               // the prop being built; `body` is read first, so its fields are set
    std::vector<std::uint8_t>& bytes; // the owner's data for this block; empty for a block that stores none
    std::string& error;       // the first error only, "<where>.<field>: <what>"
};

// What an owner is handed when a prop that carries its aspect is placed.
struct AspectPlace
{
    Scene& scene;
    const Prop& prop;
    const std::uint8_t* data;  // this prop's block
    std::size_t size;
    std::uint32_t slot;        // how many placements carried this aspect before this one
    std::uint32_t placement;   // index this placement will have in Scene::placements
    const double (&at)[3];     // placement centre, m
    const std::string& where;  // "scene <id>.place[<n>]"
    std::string& error;
};

struct AspectInfo
{
    const char* name = nullptr;  // lower_snake_case; the key under "aspects"
    bool required = false;       // every prop must carry it (after `extends`)
    bool hostOnly = false;       // validated, then dropped: the simulation never reads or hashes it
    bool (*read)(AspectRead&) = nullptr;
    // Optional: called for each placement of a prop that carries the aspect. Returns false with
    // `error` set to refuse the scene.
    bool (*place)(AspectPlace&) = nullptr;
};

class AspectRegistry
{
public:
    struct Entry
    {
        AspectInfo info;
        std::string owner;
        AspectId id = 0;
    };

    // An owner declares the aspects it may register, then registers them, then ends. Registering
    // an aspect it did not declare, one twice, or declaring one it never registered is an error.
    void beginOwner(const char* owner, std::initializer_list<const char*> declared);
    void add(const AspectInfo& info);
    void endOwner();

    // Empty when every owner registered what it declared.
    const std::string& error() const { return m_error; }
    // In registration order: the order blocks are read in.
    const std::vector<Entry>& entries() const { return m_entries; }
    const Entry* find(std::string_view name) const;

private:
    void fail(const std::string& what)
    {
        if (m_error.empty())
            m_error = what;
    }
    std::vector<Entry> m_entries;
    std::vector<std::string> m_declared;
    std::vector<bool> m_done;
    std::string m_owner;
    bool m_open = false;
    std::string m_error;
};

// Every aspect the built systems declare (their system.cmake ASPECTS lines), in step order, then
// the host-only ones. Built once.
const AspectRegistry& defaultAspects();

// Defined in the generated system table: calls each system's registerAspects_<name>.
void registerSystemAspects(AspectRegistry& registry);
void registerHostAspects(AspectRegistry& registry);

// An aspect's data is a plain struct of 4-byte fields with no padding, appended to the block.
// Two worlds that read the same file get the same bytes, so the bytes are hashed as they are.
template <typename T>
void putAspect(std::vector<std::uint8_t>& bytes, const T& value)
{
    static_assert(std::is_trivially_copyable_v<T>, "an aspect's data is plain bytes");
    static_assert(sizeof(T) % 4 == 0, "an aspect's data has no padding");
    const std::size_t at = bytes.size();
    bytes.resize(at + sizeof(T));
    std::memcpy(bytes.data() + at, &value, sizeof(T));
}

// Copies the block's data into `out`. False if the block is absent or is not exactly one T. The
// bytes may not be aligned for T, so they are copied rather than cast.
template <typename T>
bool aspectCopy(const std::uint8_t* data, std::size_t size, T& out)
{
    static_assert(std::is_trivially_copyable_v<T>, "an aspect's data is plain bytes");
    if (!data || size != sizeof(T))
        return false;
    std::memcpy(&out, data, sizeof(T));
    return true;
}
} // namespace sim::scene
