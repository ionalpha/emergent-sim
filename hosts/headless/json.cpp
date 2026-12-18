#include "json.hpp"

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace headless::json
{
const Value* Value::find(const std::string& key) const
{
    if (type != Type::Object)
        return nullptr;
    for (const auto& m : members)
        if (m.first == key)
            return &m.second;
    return nullptr;
}

Value Value::makeString(std::string text)
{
    Value v;
    v.type = Type::String;
    v.s = std::move(text);
    return v;
}
Value Value::makeInt(int64_t x)
{
    Value v;
    v.type = Type::Int;
    v.i = x;
    return v;
}
Value Value::makeNumber(double x)
{
    Value v;
    v.type = Type::Number;
    v.d = x;
    return v;
}
Value Value::makeBool(bool x)
{
    Value v;
    v.type = Type::Bool;
    v.b = x;
    return v;
}
Value Value::makeArray()
{
    Value v;
    v.type = Type::Array;
    return v;
}
Value Value::makeObject()
{
    Value v;
    v.type = Type::Object;
    return v;
}
Value& Value::set(const std::string& key, Value v)
{
    members.emplace_back(key, std::move(v));
    return members.back().second;
}
Value& Value::push(Value v)
{
    items.push_back(std::move(v));
    return items.back();
}

namespace
{
class Parser
{
public:
    Parser(const std::string& t, std::string& e) : m_t(t), m_err(e) {}

    bool run(Value& out)
    {
        skip();
        if (!value(out, 0))
            return false;
        skip();
        if (m_p != m_t.size())
            return fail("trailing characters");
        return true;
    }

private:
    bool fail(const std::string& why)
    {
        if (m_err.empty())
            m_err = why + " at byte " + std::to_string(m_p);
        return false;
    }

    void skip()
    {
        while (m_p < m_t.size() && (m_t[m_p] == ' ' || m_t[m_p] == '\t' || m_t[m_p] == '\n' || m_t[m_p] == '\r'))
            ++m_p;
    }

    bool literal(const char* word)
    {
        size_t n = 0;
        while (word[n])
            ++n;
        if (m_t.compare(m_p, n, word) != 0)
            return false;
        m_p += n;
        return true;
    }

    bool value(Value& out, int depth)
    {
        if (++m_nodes > kMaxNodes)
            return fail("too many values");
        if (m_p >= m_t.size())
            return fail("unexpected end");
        const char c = m_t[m_p];
        if (c == '{')
            return object(out, depth);
        if (c == '[')
            return array(out, depth);
        if (c == '"')
        {
            out.type = Value::Type::String;
            return string(out.s);
        }
        if (c == 't' || c == 'f')
        {
            const bool t = c == 't';
            if (!literal(t ? "true" : "false"))
                return fail("bad literal");
            out.type = Value::Type::Bool;
            out.b = t;
            return true;
        }
        if (c == 'n')
        {
            if (!literal("null"))
                return fail("bad literal");
            out.type = Value::Type::Null;
            return true;
        }
        if (c == '-' || (c >= '0' && c <= '9'))
            return number(out);
        return fail("unexpected character");
    }

    bool object(Value& out, int depth)
    {
        if (depth + 1 > kMaxDepth)
            return fail("nesting depth exceeds the limit");
        out.type = Value::Type::Object;
        ++m_p;
        skip();
        if (m_p < m_t.size() && m_t[m_p] == '}')
        {
            ++m_p;
            return true;
        }
        for (;;)
        {
            skip();
            if (m_p >= m_t.size() || m_t[m_p] != '"')
                return fail("expected a key");
            std::string key;
            if (!string(key))
                return false;
            for (const auto& m : out.members)
                if (m.first == key)
                    return fail("duplicate key \"" + key + "\"");
            skip();
            if (m_p >= m_t.size() || m_t[m_p] != ':')
                return fail("expected ':'");
            ++m_p;
            skip();
            Value v;
            if (!value(v, depth + 1))
                return false;
            out.members.emplace_back(std::move(key), std::move(v));
            skip();
            if (m_p >= m_t.size())
                return fail("unexpected end");
            if (m_t[m_p] == ',')
            {
                ++m_p;
                continue;
            }
            if (m_t[m_p] == '}')
            {
                ++m_p;
                return true;
            }
            return fail("expected ',' or '}'");
        }
    }

    bool array(Value& out, int depth)
    {
        if (depth + 1 > kMaxDepth)
            return fail("nesting depth exceeds the limit");
        out.type = Value::Type::Array;
        ++m_p;
        skip();
        if (m_p < m_t.size() && m_t[m_p] == ']')
        {
            ++m_p;
            return true;
        }
        for (;;)
        {
            skip();
            Value v;
            if (!value(v, depth + 1))
                return false;
            out.items.push_back(std::move(v));
            skip();
            if (m_p >= m_t.size())
                return fail("unexpected end");
            if (m_t[m_p] == ',')
            {
                ++m_p;
                continue;
            }
            if (m_t[m_p] == ']')
            {
                ++m_p;
                return true;
            }
            return fail("expected ',' or ']'");
        }
    }

    bool string(std::string& out)
    {
        ++m_p; // opening quote
        out.clear();
        while (m_p < m_t.size())
        {
            const unsigned char c = static_cast<unsigned char>(m_t[m_p++]);
            if (c == '"')
                return true;
            if (c < 0x20)
                return fail("control character in string");
            if (c != '\\')
            {
                out.push_back(static_cast<char>(c));
                continue;
            }
            if (m_p >= m_t.size())
                break;
            const char e = m_t[m_p++];
            switch (e)
            {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'u':
            {
                if (m_p + 4 > m_t.size())
                    return fail("bad \\u escape");
                unsigned code = 0;
                for (int k = 0; k < 4; ++k)
                {
                    const char h = m_t[m_p++];
                    code <<= 4;
                    if (h >= '0' && h <= '9')
                        code |= static_cast<unsigned>(h - '0');
                    else if (h >= 'a' && h <= 'f')
                        code |= static_cast<unsigned>(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F')
                        code |= static_cast<unsigned>(h - 'A' + 10);
                    else
                        return fail("bad \\u escape");
                }
                if (code >= 0xD800 && code <= 0xDFFF)
                    return fail("surrogate escapes are not supported");
                if (code < 0x80)
                    out.push_back(static_cast<char>(code));
                else if (code < 0x800)
                {
                    out.push_back(static_cast<char>(0xC0 | (code >> 6)));
                    out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                }
                else
                {
                    out.push_back(static_cast<char>(0xE0 | (code >> 12)));
                    out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                    out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                }
                break;
            }
            default: return fail("bad escape");
            }
        }
        return fail("unterminated string");
    }

    bool number(Value& out)
    {
        const size_t start = m_p;
        bool integral = true;
        if (m_t[m_p] == '-')
            ++m_p;
        if (m_p >= m_t.size() || m_t[m_p] < '0' || m_t[m_p] > '9')
            return fail("bad number");
        if (m_t[m_p] == '0' && m_p + 1 < m_t.size() && m_t[m_p + 1] >= '0' && m_t[m_p + 1] <= '9')
            return fail("leading zero");
        while (m_p < m_t.size() && m_t[m_p] >= '0' && m_t[m_p] <= '9')
            ++m_p;
        if (m_p < m_t.size() && m_t[m_p] == '.')
        {
            integral = false;
            ++m_p;
            if (m_p >= m_t.size() || m_t[m_p] < '0' || m_t[m_p] > '9')
                return fail("bad number");
            while (m_p < m_t.size() && m_t[m_p] >= '0' && m_t[m_p] <= '9')
                ++m_p;
        }
        if (m_p < m_t.size() && (m_t[m_p] == 'e' || m_t[m_p] == 'E'))
        {
            integral = false;
            ++m_p;
            if (m_p < m_t.size() && (m_t[m_p] == '+' || m_t[m_p] == '-'))
                ++m_p;
            if (m_p >= m_t.size() || m_t[m_p] < '0' || m_t[m_p] > '9')
                return fail("bad number");
            while (m_p < m_t.size() && m_t[m_p] >= '0' && m_t[m_p] <= '9')
                ++m_p;
        }
        const std::string lexeme = m_t.substr(start, m_p - start);
        errno = 0;
        if (integral)
        {
            char* end = nullptr;
            const long long v = std::strtoll(lexeme.c_str(), &end, 10);
            if (errno == 0 && end && *end == '\0')
            {
                out.type = Value::Type::Int;
                out.i = v;
                return true;
            }
            errno = 0;
        }
        char* end = nullptr;
        const double d = std::strtod(lexeme.c_str(), &end);
        if (errno == ERANGE || !std::isfinite(d))
            return fail("number is not finite");
        out.type = Value::Type::Number;
        out.d = d;
        return true;
    }

    const std::string& m_t;
    std::string& m_err;
    size_t m_p = 0;
    size_t m_nodes = 0;
};

void writeString(std::string& out, const std::string& s)
{
    out.push_back('"');
    for (const unsigned char c : s)
    {
        switch (c)
        {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20)
            {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", c);
                out += buf;
            }
            else
                out.push_back(static_cast<char>(c));
        }
    }
    out.push_back('"');
}

void writeValue(std::string& out, const Value& v)
{
    switch (v.type)
    {
    case Value::Type::Null: out += "null"; break;
    case Value::Type::Bool: out += v.b ? "true" : "false"; break;
    case Value::Type::Int: out += std::to_string(v.i); break;
    case Value::Type::Number:
    {
        if (!std::isfinite(v.d))
        {
            out += "null";
            break;
        }
        char buf[40];
        std::snprintf(buf, sizeof buf, "%.9g", v.d);
        out += buf;
        break;
    }
    case Value::Type::String: writeString(out, v.s); break;
    case Value::Type::Array:
        out.push_back('[');
        for (size_t i = 0; i < v.items.size(); ++i)
        {
            if (i)
                out.push_back(',');
            writeValue(out, v.items[i]);
        }
        out.push_back(']');
        break;
    case Value::Type::Object:
        out.push_back('{');
        for (size_t i = 0; i < v.members.size(); ++i)
        {
            if (i)
                out.push_back(',');
            writeString(out, v.members[i].first);
            out.push_back(':');
            writeValue(out, v.members[i].second);
        }
        out.push_back('}');
        break;
    }
}
} // namespace

bool parse(const std::string& text, Value& out, std::string& error)
{
    error.clear();
    out = Value();
    if (text.size() > kMaxBytes)
    {
        error = "input is larger than " + std::to_string(kMaxBytes) + " bytes";
        return false;
    }
    Parser p(text, error);
    return p.run(out);
}

std::string write(const Value& v)
{
    std::string out;
    writeValue(out, v);
    return out;
}
} // namespace headless::json
