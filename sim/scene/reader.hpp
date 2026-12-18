#pragma once

#include "scene/json.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace sim::scene
{
constexpr double kMaxLength = 1000.0; // metres: any position or size
constexpr double kMaxText = 512.0;    // characters in a source, licence or name line

// Reads the members of one JSON object, remembering which were asked for so finish() can refuse
// the rest. Every error reads "<where>.<key>: <what>", naming the field, and only the first error
// is kept. The loader uses it for files; a system uses it for the aspect blocks it owns.
class Reader
{
public:
    using Value = json::Value;

    Reader(const Value& value, std::string where, std::string& error)
        : m_value(value), m_where(std::move(where)), m_error(error)
    {
        if (value.type != Value::Type::Object)
            fail("", "must be an object");
        else
            m_used.assign(value.keys.size(), false);
    }

    bool ok() const { return m_error.empty(); }

    bool fail(const std::string& key, const std::string& what)
    {
        if (m_error.empty())
            m_error = m_where + (key.empty() ? "" : "." + key) + ": " + what;
        return false;
    }

    const Value* get(const std::string& key, bool required)
    {
        if (!ok())
            return nullptr;
        for (std::size_t i = 0; i < m_value.keys.size(); ++i)
        {
            if (m_value.keys[i] == key)
            {
                m_used[i] = true;
                return &m_value.values[i];
            }
        }
        if (required)
            fail(key, "is missing");
        return nullptr;
    }

    // A finite number in [lo, hi]; `loOpen` makes the lower bound exclusive.
    bool number(const std::string& key, double lo, double hi, bool loOpen, double& out, bool required = true)
    {
        const Value* v = get(key, required);
        if (!v)
            return !required && ok();
        return numberFrom(key, *v, lo, hi, loOpen, out);
    }

    bool numberFrom(const std::string& key, const Value& v, double lo, double hi, bool loOpen, double& out)
    {
        if (v.type != Value::Type::Number)
            return fail(key, "must be a number");
        if (v.number > hi || v.number < lo || (loOpen && v.number == lo))
            return fail(key, "is " + std::to_string(v.number) + ", outside " + (loOpen ? "(" : "[") +
                                 std::to_string(lo) + ", " + std::to_string(hi) + "]");
        out = v.number;
        return true;
    }

    bool integer(const std::string& key, std::int64_t lo, std::int64_t hi, std::int64_t& out)
    {
        double d = 0.0;
        if (!number(key, static_cast<double>(lo), static_cast<double>(hi), false, d))
            return false;
        const auto i = static_cast<std::int64_t>(d);
        if (static_cast<double>(i) != d)
            return fail(key, "must be a whole number");
        out = i;
        return true;
    }

    bool text(const std::string& key, std::string& out, bool required = true)
    {
        const Value* v = get(key, required);
        if (!v)
            return !required && ok();
        if (v->type != Value::Type::String)
            return fail(key, "must be a string");
        if (v->string.empty() || static_cast<double>(v->string.size()) > kMaxText)
            return fail(key, "must be 1 to 512 characters");
        out = v->string;
        return true;
    }

    bool boolean(const std::string& key, bool& out)
    {
        const Value* v = get(key, true);
        if (!v)
            return false;
        if (v->type != Value::Type::Bool)
            return fail(key, "must be true or false");
        out = v->boolean;
        return true;
    }

    // Three numbers in [lo, hi].
    bool vec3(const std::string& key, double lo, double hi, bool loOpen, double out[3])
    {
        const Value* v = get(key, true);
        if (!v)
            return false;
        if (v->type != Value::Type::Array || v->items.size() != 3)
            return fail(key, "must be an array of three numbers");
        for (std::size_t i = 0; i < 3; ++i)
            if (!numberFrom(key + "[" + std::to_string(i) + "]", v->items[i], lo, hi, loOpen, out[i]))
                return false;
        return true;
    }

    // Keys that are not simulation data but are legal in the file: a display name, tags for
    // searching and the host's visual half. Only their type is checked.
    bool passThrough()
    {
        if (!ok())
            return false;
        const Value* name = get("name", false);
        if (name && name->type != Value::Type::String)
            return fail("name", "must be a string");
        const Value* tags = get("tags", false);
        if (tags)
        {
            if (tags->type != Value::Type::Array)
                return fail("tags", "must be an array of strings");
            for (const Value& t : tags->items)
                if (t.type != Value::Type::String)
                    return fail("tags", "must be an array of strings");
        }
        const Value* visual = get("visual", false);
        if (visual && visual->type != Value::Type::Object)
            return fail("visual", "must be an object");
        return true;
    }

    // Refuses any key nobody asked for. Call last.
    bool finish()
    {
        if (!ok())
            return false;
        for (std::size_t i = 0; i < m_used.size(); ++i)
            if (!m_used[i])
                return fail(m_value.keys[i], "is not a key this format has");
        return true;
    }

private:
    const Value& m_value;
    std::string m_where;
    std::string& m_error;
    std::vector<bool> m_used;
};
} // namespace sim::scene
