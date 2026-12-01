// A small JSON reader and writer (tjson.h).
#include "tjson.h"

#include "../core/from_chars_double.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>

namespace ray::drawing::tjson {

Value Value::boolean(bool b)
{
    Value v;
    v.v_ = b;
    return v;
}
Value Value::number(double d)
{
    Value v;
    v.v_ = d == 0 ? 0.0 : d;
    return v;
}
Value Value::string(std::string s)
{
    Value v;
    v.v_ = std::move(s);
    return v;
}
Value Value::array(Array a)
{
    Value v;
    v.v_ = std::move(a);
    return v;
}
Value Value::object(Object o)
{
    Value v;
    v.v_ = std::move(o);
    return v;
}

const Value* Value::find(std::string_view key) const
{
    if (!isObject()) {
        return nullptr;
    }
    for (const auto& [k, v] : asObject()) {
        if (k == key) {
            return &v;
        }
    }
    return nullptr;
}

namespace {

constexpr int kMaxDepth = 64;

class Parser {
public:
    explicit Parser(std::string_view text) : s_(text)
    {
        if (s_.size() >= 3 && static_cast<unsigned char>(s_[0]) == 0xEF && static_cast<unsigned char>(s_[1]) == 0xBB &&
            static_cast<unsigned char>(s_[2]) == 0xBF) {
            i_ = 3;
        }
    }

    Result<Value> run()
    {
        Value v;
        if (!value(v, 0)) {
            return fail();
        }
        space();
        if (i_ != s_.size()) {
            error("there is more after the value");
            return fail();
        }
        return v;
    }

private:
    tl::unexpected<Error> fail() const
    {
        // Line and column of the error (1-based; columns count bytes).
        std::size_t line = 1, col = 1;
        for (std::size_t k = 0; k < std::min(at_, s_.size()); ++k) {
            if (s_[k] == '\n') {
                ++line;
                col = 1;
            } else {
                ++col;
            }
        }
        return tl::unexpected(Error{ErrorCode::FormatError,
                                    "line " + std::to_string(line) + ", column " + std::to_string(col) + ": " + what_,
                                    {}});
    }
    bool error(std::string what)
    {
        if (what_.empty()) {
            what_ = std::move(what);
            at_ = i_;
        }
        return false;
    }
    void space()
    {
        while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\n' || s_[i_] == '\r')) {
            ++i_;
        }
    }
    bool literal(std::string_view word)
    {
        if (s_.substr(i_, word.size()) != word) {
            return error("expected a value");
        }
        i_ += word.size();
        return true;
    }

    bool value(Value& out, int depth)
    {
        space();
        if (i_ >= s_.size()) {
            return error("the text ends where a value was expected");
        }
        const char c = s_[i_];
        if (c == '{' || c == '[') {
            if (depth >= kMaxDepth) {
                return error("nested too deeply");
            }
            return c == '{' ? object(out, depth + 1) : array(out, depth + 1);
        }
        if (c == '"') {
            std::string str;
            if (!string(str)) {
                return false;
            }
            out = Value::string(std::move(str));
            return true;
        }
        if (c == 't') {
            out = Value::boolean(true);
            return literal("true");
        }
        if (c == 'f') {
            out = Value::boolean(false);
            return literal("false");
        }
        if (c == 'n') {
            out = Value();
            return literal("null");
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            return number(out);
        }
        return error(std::string("unexpected character '") + c + "'");
    }

    bool number(Value& out)
    {
        const std::size_t start = i_;
        auto digit = [&] {
            return i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9';
        };
        if (s_[i_] == '-') {
            ++i_;
        }
        if (!digit()) {
            return error("a number needs a digit");
        }
        if (s_[i_] == '0') {
            ++i_;
        } else {
            while (digit()) {
                ++i_;
            }
        }
        if (i_ < s_.size() && s_[i_] == '.') {
            ++i_;
            if (!digit()) {
                return error("a number needs a digit after '.'");
            }
            while (digit()) {
                ++i_;
            }
        }
        if (i_ < s_.size() && (s_[i_] == 'e' || s_[i_] == 'E')) {
            ++i_;
            if (i_ < s_.size() && (s_[i_] == '+' || s_[i_] == '-')) {
                ++i_;
            }
            if (!digit()) {
                return error("a number needs a digit in its exponent");
            }
            while (digit()) {
                ++i_;
            }
        }
        double d = 0;
        const auto r = ray::compat::fromChars(s_.data() + start, s_.data() + i_, d);
        if (r.ec != std::errc{} || !std::isfinite(d)) {
            i_ = start;
            return error("the number is too large");
        }
        out = Value::number(d);
        return true;
    }

    static void putUtf8(std::string& out, std::uint32_t cp)
    {
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }

    bool hex4(std::uint32_t& v)
    {
        if (i_ + 4 > s_.size()) {
            return error("a \\u escape needs four hex digits");
        }
        v = 0;
        for (int k = 0; k < 4; ++k) {
            const char h = s_[i_++];
            const int d = h >= '0' && h <= '9'   ? h - '0'
                          : h >= 'a' && h <= 'f' ? h - 'a' + 10
                          : h >= 'A' && h <= 'F' ? h - 'A' + 10
                                                 : -1;
            if (d < 0) {
                return error("a \\u escape needs four hex digits");
            }
            v = v * 16 + static_cast<std::uint32_t>(d);
        }
        return true;
    }

    // One UTF-8 sequence starting at i_ (its first byte at least 0x80), checked and copied.
    bool utf8(std::string& out)
    {
        const auto b0 = static_cast<unsigned char>(s_[i_]);
        int n = 0;
        std::uint32_t cp = 0, min = 0;
        if (b0 >= 0xC2 && b0 <= 0xDF) {
            n = 1;
            cp = b0 & 0x1F;
            min = 0x80;
        } else if (b0 >= 0xE0 && b0 <= 0xEF) {
            n = 2;
            cp = b0 & 0x0F;
            min = 0x800;
        } else if (b0 >= 0xF0 && b0 <= 0xF4) {
            n = 3;
            cp = b0 & 0x07;
            min = 0x10000;
        } else {
            return error("the text is not valid UTF-8");
        }
        if (i_ + static_cast<std::size_t>(n) >= s_.size()) {
            return error("the text is not valid UTF-8");
        }
        for (int k = 1; k <= n; ++k) {
            const auto b = static_cast<unsigned char>(s_[i_ + k]);
            if ((b & 0xC0) != 0x80) {
                return error("the text is not valid UTF-8");
            }
            cp = (cp << 6) | (b & 0x3F);
        }
        if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
            return error("the text is not valid UTF-8");
        }
        out.append(s_.substr(i_, static_cast<std::size_t>(n) + 1));
        i_ += static_cast<std::size_t>(n) + 1;
        return true;
    }

    bool string(std::string& out)
    {
        ++i_; // the opening quote
        for (;;) {
            if (i_ >= s_.size()) {
                return error("a string is not closed");
            }
            const auto c = static_cast<unsigned char>(s_[i_]);
            if (c == '"') {
                ++i_;
                return true;
            }
            if (c < 0x20) {
                return error("a string holds a control character (write it as an escape)");
            }
            if (c >= 0x80) {
                if (!utf8(out)) {
                    return false;
                }
                continue;
            }
            if (c != '\\') {
                out += static_cast<char>(c);
                ++i_;
                continue;
            }
            ++i_;
            if (i_ >= s_.size()) {
                return error("a string is not closed");
            }
            const char e = s_[i_++];
            switch (e) {
            case '"':
                out += '"';
                break;
            case '\\':
                out += '\\';
                break;
            case '/':
                out += '/';
                break;
            case 'b':
                out += '\b';
                break;
            case 'f':
                out += '\f';
                break;
            case 'n':
                out += '\n';
                break;
            case 'r':
                out += '\r';
                break;
            case 't':
                out += '\t';
                break;
            case 'u': {
                std::uint32_t cp = 0;
                if (!hex4(cp)) {
                    return false;
                }
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    std::uint32_t lo = 0;
                    if (s_.substr(i_, 2) != "\\u") {
                        return error("an unpaired surrogate escape");
                    }
                    i_ += 2;
                    if (!hex4(lo)) {
                        return false;
                    }
                    if (lo < 0xDC00 || lo > 0xDFFF) {
                        return error("an unpaired surrogate escape");
                    }
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                    return error("an unpaired surrogate escape");
                }
                putUtf8(out, cp);
                break;
            }
            default:
                --i_;
                return error(std::string("an unknown escape \\") + e);
            }
        }
    }

    bool array(Value& out, int depth)
    {
        ++i_;
        Value::Array items;
        space();
        if (i_ < s_.size() && s_[i_] == ']') {
            ++i_;
            out = Value::array(std::move(items));
            return true;
        }
        for (;;) {
            Value v;
            if (!value(v, depth)) {
                return false;
            }
            items.push_back(std::move(v));
            space();
            if (i_ < s_.size() && s_[i_] == ',') {
                ++i_;
                continue;
            }
            if (i_ < s_.size() && s_[i_] == ']') {
                ++i_;
                out = Value::array(std::move(items));
                return true;
            }
            return error("expected ',' or ']'");
        }
    }

    bool object(Value& out, int depth)
    {
        ++i_;
        Value::Object members;
        space();
        if (i_ < s_.size() && s_[i_] == '}') {
            ++i_;
            out = Value::object(std::move(members));
            return true;
        }
        for (;;) {
            space();
            if (i_ >= s_.size() || s_[i_] != '"') {
                return error("expected a key in double quotes");
            }
            const std::size_t keyAt = i_;
            std::string key;
            if (!string(key)) {
                return false;
            }
            for (const auto& [k, v] : members) {
                if (k == key) {
                    i_ = keyAt;
                    return error("the key \"" + key + "\" is given twice");
                }
            }
            space();
            if (i_ >= s_.size() || s_[i_] != ':') {
                return error("expected ':' after a key");
            }
            ++i_;
            Value v;
            if (!value(v, depth)) {
                return false;
            }
            members.emplace_back(std::move(key), std::move(v));
            space();
            if (i_ < s_.size() && s_[i_] == ',') {
                ++i_;
                continue;
            }
            if (i_ < s_.size() && s_[i_] == '}') {
                ++i_;
                out = Value::object(std::move(members));
                return true;
            }
            return error("expected ',' or '}'");
        }
    }

    std::string_view s_;
    std::size_t i_ = 0;
    std::string what_;
    std::size_t at_ = 0;
};

void writeString(std::string& out, const std::string& s)
{
    out += '"';
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (c < 0x20) {
                static const char* hex = "0123456789abcdef";
                out += "\\u00";
                out += hex[c >> 4];
                out += hex[c & 15];
            } else {
                out += ch;
            }
        }
    }
    out += '"';
}

void writeNumber(std::string& out, double d)
{
    if (!std::isfinite(d)) {
        out += "null";
        return;
    }
    if (d == 0) {
        out += '0';
        return;
    }
    char buf[64];
    const auto r = std::to_chars(buf, buf + sizeof buf, d);
    out.append(buf, r.ptr);
}

std::vector<const std::pair<std::string, Value>*> sorted(const Value::Object& o)
{
    std::vector<const std::pair<std::string, Value>*> out;
    for (const auto& m : o) {
        out.push_back(&m);
    }
    std::sort(out.begin(), out.end(), [](const auto* a, const auto* b) { return a->first < b->first; });
    return out;
}

void write(std::string& out, const Value& v, int indent)
{
    const bool pretty = indent >= 0;
    auto newline = [&](int level) {
        if (pretty) {
            out += '\n';
            out.append(static_cast<std::size_t>(level) * 2, ' ');
        }
    };
    switch (v.type()) {
    case Value::Type::Null:
        out += "null";
        return;
    case Value::Type::Bool:
        out += v.asBool() ? "true" : "false";
        return;
    case Value::Type::Number:
        writeNumber(out, v.asNumber());
        return;
    case Value::Type::String:
        writeString(out, v.asString());
        return;
    case Value::Type::Array: {
        const auto& a = v.asArray();
        if (a.empty()) {
            out += "[]";
            return;
        }
        // Short arrays of numbers stay on one line ([x, y]).
        const bool flat =
            pretty && a.size() <= 4 && std::all_of(a.begin(), a.end(), [](const Value& e) { return e.isNumber(); });
        out += '[';
        for (std::size_t k = 0; k < a.size(); ++k) {
            if (k > 0) {
                out += flat ? ", " : ",";
            }
            if (!flat) {
                newline(indent + 1);
            }
            write(out, a[k], pretty ? indent + 1 : -1);
        }
        if (!flat) {
            newline(indent);
        }
        out += ']';
        return;
    }
    case Value::Type::Object: {
        const auto members = sorted(v.asObject());
        if (members.empty()) {
            out += "{}";
            return;
        }
        out += '{';
        for (std::size_t k = 0; k < members.size(); ++k) {
            if (k > 0) {
                out += ',';
            }
            newline(indent + 1);
            writeString(out, members[k]->first);
            out += pretty ? ": " : ":";
            write(out, members[k]->second, pretty ? indent + 1 : -1);
        }
        newline(indent);
        out += '}';
        return;
    }
    }
}

} // namespace

Result<Value> parse(std::string_view text)
{
    return Parser(text).run();
}

std::string writeCompact(const Value& v)
{
    std::string out;
    write(out, v, -1);
    return out;
}

std::string writePretty(const Value& v)
{
    std::string out;
    write(out, v, 0);
    out += '\n';
    return out;
}

} // namespace ray::drawing::tjson
