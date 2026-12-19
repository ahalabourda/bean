#include "util/Json.h"

#include "util/Strings.h"

#include <optional>
#include <charconv>
#include <cstdint>
#include <string_view>

namespace bean::util
{
namespace
{

std::optional<std::size_t> FindValue(const std::string &content, const std::string &key)
{
    for (std::size_t at = 0; at < content.size();)
    {
        if (content[at++] != '"')
            continue;
        const auto start = at;
        while (at < content.size() && content[at] != '"')
        {
            if (content[at] == '\\')
                ++at;
            ++at;
        }
        if (at >= content.size())
            return std::nullopt;
        const auto token = std::string_view(content).substr(start, at - start);
        ++at;
        const auto colon = content.find_first_not_of(" \t\r\n", at);
        if (colon == std::string::npos || content[colon] != ':')
            continue;
        if (UnescapeJson(token) == key)
            return content.find_first_not_of(" \t\r\n", colon + 1);
    }
    return std::nullopt;
}

bool Hex4(std::string_view text, std::size_t &at, std::uint32_t &value)
{
    value = 0;
    for (int i = 0; i < 4; ++i)
    {
        if (at >= text.size())
            return false;
        const char ch = text[at++];
        const int digit = ch >= '0' && ch <= '9'   ? ch - '0'
                          : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10
                          : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10
                                                   : -1;
        if (digit < 0)
            return false;
        value = value * 16 + digit;
    }
    return true;
}

void AppendCodePoint(std::string &out, std::uint32_t code)
{
    if (code < 0x80)
        out.push_back(static_cast<char>(code));
    else if (code < 0x800)
    {
        out.push_back(static_cast<char>(0xc0 | (code >> 6)));
        out.push_back(static_cast<char>(0x80 | (code & 63)));
    }
    else if (code < 0x10000)
    {
        out.push_back(static_cast<char>(0xe0 | (code >> 12)));
        out.push_back(static_cast<char>(0x80 | ((code >> 6) & 63)));
        out.push_back(static_cast<char>(0x80 | (code & 63)));
    }
    else
    {
        out.push_back(static_cast<char>(0xf0 | (code >> 18)));
        out.push_back(static_cast<char>(0x80 | ((code >> 12) & 63)));
        out.push_back(static_cast<char>(0x80 | ((code >> 6) & 63)));
        out.push_back(static_cast<char>(0x80 | (code & 63)));
    }
}

// Locates the raw, unquoted token following "key": - used for numbers and
// booleans, which are not quoted.
std::optional<std::string> FindScalarToken(const std::string &content, const std::string &key)
{
    const auto found = FindValue(content, key);
    if (!found || *found == std::string::npos)
        return std::nullopt;
    const auto valueStart = *found;
    auto valueEnd = content.find_first_of(",}\r\n", valueStart);
    if (valueEnd == std::string::npos)
    {
        valueEnd = content.size();
    }
    return Trim(std::string_view(content).substr(valueStart, valueEnd - valueStart));
}

} // namespace

std::string EscapeJson(std::string_view value)
{
    std::string escaped;
    escaped.reserve(value.size() + 8);
    for (const char ch : value)
    {
        switch (ch)
        {
        case '\\':
            escaped += "\\\\";
            break;
        case '"':
            escaped += "\\\"";
            break;
        case '\r':
            escaped += "\\r";
            break;
        case '\n':
            escaped += "\\n";
            break;
        case '\t':
            escaped += "\\t";
            break;
        case '\b':
            escaped += "\\b";
            break;
        case '\f':
            escaped += "\\f";
            break;
        default:
            if (static_cast<unsigned char>(ch) < 32)
            {
                constexpr char digits[] = "0123456789abcdef";
                escaped += "\\u00";
                escaped += digits[static_cast<unsigned char>(ch) >> 4];
                escaped += digits[static_cast<unsigned char>(ch) & 15];
            }
            else
                escaped.push_back(ch);
            break;
        }
    }
    return escaped;
}

std::string UnescapeJson(std::string_view value)
{
    std::string out;
    out.reserve(value.size());
    bool escape = false;
    for (std::size_t index = 0; index < value.size(); ++index)
    {
        const char ch = value[index];
        if (escape)
        {
            switch (ch)
            {
            case 'n':
                out.push_back('\n');
                break;
            case 'r':
                out.push_back('\r');
                break;
            case 't':
                out.push_back('\t');
                break;
            case 'b':
                out.push_back('\b');
                break;
            case 'f':
                out.push_back('\f');
                break;
            case 'u': {
                auto at = index + 1;
                std::uint32_t code = 0;
                if (!Hex4(value, at, code))
                    return {};
                if (code >= 0xd800 && code <= 0xdbff)
                {
                    if (at + 2 > value.size() || value.substr(at, 2) != "\\u")
                        return {};
                    at += 2;
                    std::uint32_t low = 0;
                    if (!Hex4(value, at, low) || low < 0xdc00 || low > 0xdfff)
                        return {};
                    code = 0x10000 + ((code - 0xd800) << 10) + low - 0xdc00;
                }
                else if (code >= 0xdc00 && code <= 0xdfff)
                    return {};
                AppendCodePoint(out, code);
                index = at - 1;
                break;
            }
            case '\\':
            case '"':
            case '/':
                out.push_back(ch);
                break;
            default:
                return {};
            }
            escape = false;
            continue;
        }
        if (static_cast<unsigned char>(ch) < 32)
            return {};
        if (ch == '\\')
        {
            escape = true;
            continue;
        }
        out.push_back(ch);
    }
    if (escape)
    {
        return {};
    }
    return out;
}

std::string ReadJsonString(const std::string &content, const std::string &key)
{
    const auto found = FindValue(content, key);
    if (!found || *found >= content.size() || content[*found] != '"')
        return {};
    const auto openQuote = *found;

    bool escape = false;
    for (std::size_t index = openQuote + 1; index < content.size(); ++index)
    {
        const char ch = content[index];
        if (escape)
        {
            escape = false;
            continue;
        }
        if (static_cast<unsigned char>(ch) < 32)
            return {};
        if (ch == '\\')
        {
            escape = true;
            continue;
        }
        if (ch == '"')
        {
            return UnescapeJson(std::string_view(content).substr(openQuote + 1, index - openQuote - 1));
        }
    }
    return {};
}

int ReadJsonInt(const std::string &content, const std::string &key, int fallback)
{
    const auto token = FindScalarToken(content, key);
    if (!token.has_value())
    {
        return fallback;
    }
    int value = 0;
    const auto parsed = std::from_chars(token->data(), token->data() + token->size(), value);
    return parsed.ec == std::errc{} && parsed.ptr == token->data() + token->size() ? value : fallback;
}

bool ReadJsonBool(const std::string &content, const std::string &key, bool fallback)
{
    const auto token = FindScalarToken(content, key);
    if (!token.has_value())
    {
        return fallback;
    }
    if (*token == "true")
    {
        return true;
    }
    if (*token == "false")
    {
        return false;
    }
    return fallback;
}

} // namespace bean::util
