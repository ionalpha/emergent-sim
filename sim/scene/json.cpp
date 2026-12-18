#include "scene/json.hpp"

#include <charconv>
#include <cmath>
#include <system_error>

namespace sim::scene::json
{
namespace
{
class Parser
{
public:
    explicit Parser(std::string_view text) : m_text(text) {}

    bool run(Value& out, std::string& error)
    {
        skipSpace();
        if (!value(out, 0) || (skipSpace(), m_pos != m_text.size()))
        {
            if (m_error.empty())
                fail("unexpected text after the value");
            error = m_error;
            return false;
        }
        return true;
    }

private:
    std::string_view m_text;
    std::size_t m_pos = 0;
    std::string m_error;

    bool fail(const char* what)
    {
        if (m_error.empty())
        {
            std::size_t line = 1;
            std::size_t column = 1;
            for (std::size_t i = 0; i < m_pos && i < m_text.size(); ++i)
            {
                if (m_text[i] == '\n')
                {
                    ++line;
                    column = 1;
                }
                else
                {
                    ++column;
                }
            }
            m_error = std::string("JSON line ") + std::to_string(line) + " column " + std::to_string(column) + ": " + what;
        }
        return false;
    }

    bool atEnd() const { return m_pos >= m_text.size(); }
    char peek() const { return m_text[m_pos]; }

    void skipSpace()
    {
        while (!atEnd() && (peek() == ' ' || peek() == '\t' || peek() == '\n' || peek() == '\r'))
            ++m_pos;
    }

    bool literal(std::string_view word)
    {
        if (m_text.substr(m_pos, word.size()) != word)
            return fail("unknown word");
        m_pos += word.size();
        return true;
    }

    bool value(Value& out, int depth)
    {
        if (depth > kMaxDepth)
            return fail("nested too deeply");
        if (atEnd())
            return fail("the file ends inside a value");
        switch (peek())
        {
        case '{':
            return object(out, depth);
        case '[':
            return array(out, depth);
        case '"':
            out.type = Value::Type::String;
            return string(out.string);
        case 't':
            out.type = Value::Type::Bool;
            out.boolean = true;
            return literal("true");
        case 'f':
            out.type = Value::Type::Bool;
            out.boolean = false;
            return literal("false");
        case 'n':
            out.type = Value::Type::Null;
            return literal("null");
        default:
            return number(out);
        }
    }

    bool object(Value& out, int depth)
    {
        out.type = Value::Type::Object;
        ++m_pos; // {
        skipSpace();
        if (!atEnd() && peek() == '}')
        {
            ++m_pos;
            return true;
        }
        for (;;)
        {
            skipSpace();
            if (atEnd() || peek() != '"')
                return fail("expected a quoted key");
            std::string key;
            if (!string(key))
                return false;
            for (const std::string& existing : out.keys)
                if (existing == key)
                    return fail("the same key appears twice in one object");
            skipSpace();
            if (atEnd() || peek() != ':')
                return fail("expected ':' after a key");
            ++m_pos;
            skipSpace();
            Value member;
            if (!value(member, depth + 1))
                return false;
            out.keys.push_back(std::move(key));
            out.values.push_back(std::move(member));
            skipSpace();
            if (atEnd())
                return fail("the file ends inside an object");
            if (peek() == ',')
            {
                ++m_pos;
                continue;
            }
            if (peek() == '}')
            {
                ++m_pos;
                return true;
            }
            return fail("expected ',' or '}'");
        }
    }

    bool array(Value& out, int depth)
    {
        out.type = Value::Type::Array;
        ++m_pos; // [
        skipSpace();
        if (!atEnd() && peek() == ']')
        {
            ++m_pos;
            return true;
        }
        for (;;)
        {
            skipSpace();
            Value item;
            if (!value(item, depth + 1))
                return false;
            out.items.push_back(std::move(item));
            skipSpace();
            if (atEnd())
                return fail("the file ends inside an array");
            if (peek() == ',')
            {
                ++m_pos;
                continue;
            }
            if (peek() == ']')
            {
                ++m_pos;
                return true;
            }
            return fail("expected ',' or ']'");
        }
    }

    static int hexDigit(char c)
    {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        if (c >= 'A' && c <= 'F')
            return c - 'A' + 10;
        return -1;
    }

    bool hex4(unsigned& out)
    {
        if (m_pos + 4 > m_text.size())
            return fail("a \\u escape needs four hex digits");
        unsigned v = 0;
        for (int i = 0; i < 4; ++i)
        {
            const int d = hexDigit(m_text[m_pos + static_cast<std::size_t>(i)]);
            if (d < 0)
                return fail("a \\u escape needs four hex digits");
            v = v * 16 + static_cast<unsigned>(d);
        }
        m_pos += 4;
        out = v;
        return true;
    }

    static void appendUtf8(std::string& s, unsigned cp)
    {
        if (cp < 0x80)
        {
            s += static_cast<char>(cp);
        }
        else if (cp < 0x800)
        {
            s += static_cast<char>(0xC0 | (cp >> 6));
            s += static_cast<char>(0x80 | (cp & 0x3F));
        }
        else if (cp < 0x10000)
        {
            s += static_cast<char>(0xE0 | (cp >> 12));
            s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            s += static_cast<char>(0x80 | (cp & 0x3F));
        }
        else
        {
            s += static_cast<char>(0xF0 | (cp >> 18));
            s += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            s += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }

    bool string(std::string& out)
    {
        ++m_pos; // opening quote
        for (;;)
        {
            if (atEnd())
                return fail("the file ends inside a string");
            const char c = peek();
            ++m_pos;
            if (c == '"')
                return true;
            if (static_cast<unsigned char>(c) < 0x20)
            {
                --m_pos;
                return fail("a control character inside a string");
            }
            if (c != '\\')
            {
                out += c;
                continue;
            }
            if (atEnd())
                return fail("the file ends inside a string");
            const char e = peek();
            ++m_pos;
            switch (e)
            {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u':
            {
                unsigned cp = 0;
                if (!hex4(cp))
                    return false;
                if (cp >= 0xD800 && cp < 0xDC00)
                {
                    unsigned low = 0;
                    if (m_text.substr(m_pos, 2) != "\\u")
                        return fail("a high surrogate needs a low surrogate after it");
                    m_pos += 2;
                    if (!hex4(low))
                        return false;
                    if (low < 0xDC00 || low > 0xDFFF)
                        return fail("a high surrogate needs a low surrogate after it");
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                }
                else if (cp >= 0xDC00 && cp <= 0xDFFF)
                {
                    return fail("a low surrogate without a high one");
                }
                appendUtf8(out, cp);
                break;
            }
            default:
                --m_pos;
                return fail("unknown escape");
            }
        }
    }

    static bool isDigit(char c) { return c >= '0' && c <= '9'; }

    // JSON's number grammar, checked by hand: from_chars alone would also accept "+1", "inf" and
    // "0x10".
    bool number(Value& out)
    {
        const std::size_t start = m_pos;
        if (!atEnd() && peek() == '-')
            ++m_pos;
        if (atEnd() || !isDigit(peek()))
            return fail("expected a value");
        if (peek() == '0')
        {
            ++m_pos;
            if (!atEnd() && isDigit(peek()))
                return fail("a number cannot start with 0 followed by digits");
        }
        else
        {
            while (!atEnd() && isDigit(peek()))
                ++m_pos;
        }
        if (!atEnd() && peek() == '.')
        {
            ++m_pos;
            if (atEnd() || !isDigit(peek()))
                return fail("digits expected after the decimal point");
            while (!atEnd() && isDigit(peek()))
                ++m_pos;
        }
        if (!atEnd() && (peek() == 'e' || peek() == 'E'))
        {
            ++m_pos;
            if (!atEnd() && (peek() == '+' || peek() == '-'))
                ++m_pos;
            if (atEnd() || !isDigit(peek()))
                return fail("digits expected in the exponent");
            while (!atEnd() && isDigit(peek()))
                ++m_pos;
        }
        double v = 0.0;
        const char* first = m_text.data() + start;
        const char* last = m_text.data() + m_pos;
        const auto result = std::from_chars(first, last, v);
        if (result.ec != std::errc() || result.ptr != last || !std::isfinite(v))
        {
            m_pos = start;
            return fail("number out of range");
        }
        out.type = Value::Type::Number;
        out.number = v;
        return true;
    }
};
} // namespace

bool parse(std::string_view text, Value& out, std::string& error)
{
    out = Value{};
    Parser parser(text);
    return parser.run(out, error);
}
} // namespace sim::scene::json
