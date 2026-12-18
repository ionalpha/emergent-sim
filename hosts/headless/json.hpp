// A small bounded JSON reader and writer for experiment files, scenes' headers and checkpoints.
//
// Bounds: input size, nesting depth and node count are capped so a hostile file costs a known
// amount. Duplicate object keys are an error, because two readers could pick different ones.
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace headless::json
{
constexpr size_t kMaxBytes = 1u << 20; // 1 MiB
constexpr int kMaxDepth = 16;
constexpr size_t kMaxNodes = 100'000;

struct Value
{
    enum class Type
    {
        Null,
        Bool,
        Int,    // integer lexeme that fits int64
        Number, // anything else numeric
        String,
        Array,
        Object
    };

    Type type = Type::Null;
    bool b = false;
    int64_t i = 0;
    double d = 0.0;
    std::string s;
    std::vector<Value> items;                           // Array
    std::vector<std::pair<std::string, Value>> members; // Object, in file order

    bool isNumber() const { return type == Type::Int || type == Type::Number; }
    double asDouble() const { return type == Type::Int ? static_cast<double>(i) : d; }
    // Null if this is not an object or has no such key.
    const Value* find(const std::string& key) const;

    static Value makeString(std::string text);
    static Value makeInt(int64_t v);
    static Value makeNumber(double v);
    static Value makeBool(bool v);
    static Value makeArray();
    static Value makeObject();
    Value& set(const std::string& key, Value v); // appends; the writer never makes duplicates
    Value& push(Value v);
};

// On failure returns false and fills `error` with a message including the byte offset.
bool parse(const std::string& text, Value& out, std::string& error);

// Compact, deterministic output. Numbers that are not finite are written as null.
std::string write(const Value& v);
} // namespace headless::json
