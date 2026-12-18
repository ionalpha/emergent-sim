#pragma once

#include <string>
#include <string_view>
#include <vector>

// A small JSON reader for content files. It is here instead of a library so that the numbers a
// content file means are the numbers the simulation gets on every machine: numbers go through
// std::from_chars, which ignores the C locale, and nothing is parsed to a type that depends on the
// platform. It accepts standard JSON only (no comments, no trailing commas) and rejects duplicate
// keys, nesting deeper than kMaxDepth and numbers that do not fit a double.
namespace sim::scene::json
{
constexpr int kMaxDepth = 32;

struct Value
{
    enum class Type
    {
        Null,
        Bool,
        Number,
        String,
        Array,
        Object
    };

    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
    std::vector<Value> items;        // array elements
    std::vector<std::string> keys;   // object keys, in file order; values[i] belongs to keys[i]
    std::vector<Value> values;

    // The member called `key`, or nullptr if this is not an object or has no such member.
    const Value* find(std::string_view key) const
    {
        for (std::size_t i = 0; i < keys.size(); ++i)
            if (keys[i] == key)
                return &values[i];
        return nullptr;
    }
};

// Parses all of `text` as one JSON value. On failure returns false and says what and where in
// `error`; `out` is then unspecified.
bool parse(std::string_view text, Value& out, std::string& error);
} // namespace sim::scene::json
