// A small JSON value, reader and writer, private to src/drawing: the title block template's file and stored form
// (titleblock.cpp). src/drawing depends on no module with a JSON library (PLAN.md 1.1), so it has its own, as naming
// has for TopoRef.
//
// The reader takes RFC 8259 JSON (a leading UTF-8 byte order mark is skipped): it rejects invalid UTF-8, raw control
// characters in strings, unpaired \u surrogates, duplicate keys in one object, numbers too large for a double, nesting
// deeper than 64 and anything after the value; errors say the line and column. It never throws.
// The writers put object members in key order (byte order); numbers as the shortest text that reads back to the same
// double (-0 as 0). writeCompact has no whitespace; writePretty indents by two spaces and ends with a newline (the
// library's file layout).
#pragma once

#include <ray/core.h>

#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace ray::drawing::tjson {

class Value {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };
    using Array = std::vector<Value>;
    using Object = std::vector<std::pair<std::string, Value>>;

    Value() = default;
    static Value boolean(bool b);
    static Value number(double d);
    static Value string(std::string s);
    static Value array(Array a);
    static Value object(Object o);

    Type type() const noexcept { return static_cast<Type>(v_.index()); }
    bool isNull() const noexcept { return type() == Type::Null; }
    bool isBool() const noexcept { return type() == Type::Bool; }
    bool isNumber() const noexcept { return type() == Type::Number; }
    bool isString() const noexcept { return type() == Type::String; }
    bool isArray() const noexcept { return type() == Type::Array; }
    bool isObject() const noexcept { return type() == Type::Object; }
    bool asBool() const { return std::get<bool>(v_); }
    double asNumber() const { return std::get<double>(v_); }
    const std::string& asString() const { return std::get<std::string>(v_); }
    const Array& asArray() const { return std::get<Array>(v_); }
    const Object& asObject() const { return std::get<Object>(v_); }
    // Object member lookup; null when absent or not an object.
    const Value* find(std::string_view key) const;

private:
    std::variant<std::monostate, bool, double, std::string, Array, Object> v_;
};

// FormatError "line L, column C: what".
Result<Value> parse(std::string_view text);
std::string writeCompact(const Value&);
std::string writePretty(const Value&);

} // namespace ray::drawing::tjson
