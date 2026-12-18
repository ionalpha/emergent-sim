#include "scene/aspects.hpp"

namespace sim::scene
{
void AspectRegistry::beginOwner(const char* owner, std::initializer_list<const char*> declared)
{
    if (m_open)
        fail(std::string("aspect owner '") + owner + "' began before '" + m_owner + "' ended");
    m_open = true;
    m_owner = owner ? owner : "";
    m_declared.clear();
    for (const char* d : declared)
        m_declared.emplace_back(d);
    m_done.assign(m_declared.size(), false);
}

void AspectRegistry::add(const AspectInfo& info)
{
    if (!m_open)
    {
        fail("an aspect was added outside an owner");
        return;
    }
    const std::string name = info.name ? info.name : "";
    if (name.empty() || !info.read)
    {
        fail("owner '" + m_owner + "' registered an aspect with no name or no read function");
        return;
    }
    std::size_t at = m_declared.size();
    for (std::size_t i = 0; i < m_declared.size(); ++i)
        if (m_declared[i] == name)
            at = i;
    if (at == m_declared.size())
    {
        fail("owner '" + m_owner + "' registered aspect '" + name + "' without declaring it");
        return;
    }
    if (m_done[at])
    {
        fail("owner '" + m_owner + "' registered aspect '" + name + "' twice");
        return;
    }
    const AspectId id = aspectId(name);
    for (const Entry& e : m_entries)
    {
        if (e.id == id)
        {
            fail("aspect '" + name + "' is already owned by '" + e.owner + "' (or its name collides with '" +
                 e.info.name + "')");
            return;
        }
    }
    m_done[at] = true;
    Entry e;
    e.info = info;
    e.owner = m_owner;
    e.id = id;
    m_entries.push_back(std::move(e));
}

void AspectRegistry::endOwner()
{
    if (!m_open)
        return;
    for (std::size_t i = 0; i < m_declared.size(); ++i)
        if (!m_done[i])
            fail("owner '" + m_owner + "' declared aspect '" + m_declared[i] + "' and never registered it");
    m_open = false;
}

const AspectRegistry::Entry* AspectRegistry::find(std::string_view name) const
{
    for (const Entry& e : m_entries)
        if (name == e.info.name)
            return &e;
    return nullptr;
}

const AspectRegistry& defaultAspects()
{
    static const AspectRegistry registry = [] {
        AspectRegistry r;
        registerSystemAspects(r);
        registerHostAspects(r);
        return r;
    }();
    return registry;
}
} // namespace sim::scene
