// Writing and measuring dimensions and annotations (annotations.h).
#include <ray_drawing/annotations.h>

#include "dimgeom.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>

namespace ray::drawing {
namespace {

constexpr double kPi = std::numbers::pi;

tl::unexpected<Error> invalid(std::string what)
{
    return tl::unexpected(Error{ErrorCode::InvalidArgument, std::move(what), {}});
}

bool inchZeros(const DimStyle& s, UnitSystem u)
{
    return s.standard == DimStandard::Asme && u == UnitSystem::Inch;
}

// A signed deviation: "+0.1", "-0.2", and "0" for none.
std::string signedLength(double mm, const DimStyle& s, UnitSystem u)
{
    const std::string t = formatLength(std::abs(mm), s, u);
    if (formatLength(mm, s, u) == formatLength(0, s, u) && !inchZeros(s, u)) {
        return "0";
    }
    return (mm < 0 ? "-" : "+") + t;
}
std::string signedAngle(double rad, const DimStyle& s)
{
    const std::string t = formatAngle(std::abs(rad), s);
    if (formatAngle(rad, s) == formatAngle(0, s)) {
        return "0°";
    }
    return (rad < 0 ? "-" : "+") + t;
}

bool asciiSpace(char c)
{
    return c == ' ' || c == '\t' || c == '\n';
}
bool asciiAlnum(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

// A prefix that is a word ("2X", "4x", "TYP"; not a symbol such as "R", "M", "SR" or "Ø") gets a space before what
// follows it, unless either side has one already.
std::string withPrefix(const std::string& prefix, const std::string& rest)
{
    if (prefix.empty() || rest.empty() || asciiSpace(prefix.back()) || asciiSpace(rest.front())) {
        return prefix + rest;
    }
    std::size_t run = 0;
    while (run < prefix.size() && asciiAlnum(prefix[prefix.size() - 1 - run])) {
        ++run;
    }
    const std::string word = prefix.substr(prefix.size() - run);
    const bool symbol = word == "SR";
    return run >= 2 && !symbol ? prefix + " " + rest : prefix + rest;
}
// A suffix that starts with a letter or digit ("TYP", "REF", "MAX") gets a space after what it follows, unless either
// side has one already.
std::string withSuffix(const std::string& rest, const std::string& suffix)
{
    if (suffix.empty() || rest.empty() || asciiSpace(rest.back()) || asciiSpace(suffix.front()) ||
        !asciiAlnum(suffix.front())) {
        return rest + suffix;
    }
    return rest + " " + suffix;
}

std::string replaceValue(const std::string& text, const std::string& value)
{
    std::string out = text;
    for (std::size_t at = out.find("<>"); at != std::string::npos; at = out.find("<>", at + value.size())) {
        out.replace(at, 2, value);
    }
    return out;
}

} // namespace

// The code point at byte `i` of UTF-8 `s`; moves `i` past it.
std::uint32_t dimgeom::codePoint(const std::string& s, std::size_t& i)
{
    const auto c = static_cast<unsigned char>(s[i]);
    std::uint32_t cp = c;
    std::size_t len = 1;
    if (c >= 0xF0 && i + 3 < s.size()) {
        cp = ((c & 0x07u) << 18) | ((static_cast<unsigned char>(s[i + 1]) & 0x3Fu) << 12) |
             ((static_cast<unsigned char>(s[i + 2]) & 0x3Fu) << 6) | (static_cast<unsigned char>(s[i + 3]) & 0x3Fu);
        len = 4;
    } else if (c >= 0xE0 && i + 2 < s.size()) {
        cp = ((c & 0x0Fu) << 12) | ((static_cast<unsigned char>(s[i + 1]) & 0x3Fu) << 6) |
             (static_cast<unsigned char>(s[i + 2]) & 0x3Fu);
        len = 3;
    } else if (c >= 0xC0 && i + 1 < s.size()) {
        cp = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(s[i + 1]) & 0x3Fu);
        len = 2;
    }
    i += len;
    return cp;
}

namespace {

// Advance widths of a plain sans-serif face, in cap heights.
double advance(std::uint32_t cp)
{
    if (cp >= '0' && cp <= '9') {
        return 0.79;
    }
    switch (cp) {
    case ' ':
    case '.':
    case ',':
    case ':':
    case ';':
    case '!':
    case '|':
    case '\'':
    case 'i':
    case 'j':
    case 'l':
        return 0.39;
    case 'I':
        return 0.42;
    case '/':
    case 'f':
    case 't':
    case 'r':
        return 0.47;
    case '-':
    case '(':
    case ')':
    case '[':
    case ']':
        return 0.47;
    case '+':
    case '=':
    case '<':
    case '>':
    case 0xB1: // ±
        return 0.82;
    case 'M':
    case 'm':
        return 1.17;
    case 'W':
        return 1.32;
    case 'w':
        return 1.0;
    case 0xD8: // Ø
    case 0xF8:
    case 0x2300:
        return 1.1;
    case 0xB0: // °
        return 0.56;
    case 0x2334: // counterbore, countersink, depth: drawn as symbols (sheet.cpp) this wide
    case 0x2335:
        return 1.1;
    case 0x21A7:
        return 0.9;
    default:
        break;
    }
    if (cp >= 'A' && cp <= 'Z') {
        return 0.93;
    }
    if (cp >= 'a' && cp <= 'z') {
        return 0.78;
    }
    return 0.85;
}

} // namespace

// ---------- Writing values ----------
std::string formatNumber(double value, int decimals, bool leadingZero, bool trailingZeros)
{
    decimals = std::clamp(decimals, 0, 8);
    if (!std::isfinite(value)) {
        return "?";
    }
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*f", decimals, value);
    std::string s = buf;
    if (s.find('.') != std::string::npos && !trailingZeros) {
        while (!s.empty() && s.back() == '0') {
            s.pop_back();
        }
        if (!s.empty() && s.back() == '.') {
            s.pop_back();
        }
    }
    // "-0", "-0.00": no sign on zero.
    if (!s.empty() && s[0] == '-' && s.find_first_not_of("-0.") == std::string::npos) {
        s.erase(0, 1);
    }
    if (!leadingZero) {
        if (s.rfind("0.", 0) == 0) {
            s.erase(0, 1);
        } else if (s.rfind("-0.", 0) == 0) {
            s.erase(1, 1);
        }
    }
    return s;
}

std::string formatLength(double mm, const DimStyle& s, UnitSystem u)
{
    const double v = u == UnitSystem::Inch ? mm / 25.4 : mm;
    return formatNumber(v, s.decimals, !inchZeros(s, u), inchZeros(s, u));
}

std::string formatAngle(double radians, const DimStyle& s)
{
    return formatNumber(radians * 180 / kPi, s.angleDecimals, true, false) + "°";
}

std::string ValueText::plain() const
{
    if (limits) {
        return upper + "/" + lower;
    }
    if (!upper.empty() || !lower.empty()) {
        return text + " " + upper + "/" + lower;
    }
    return text;
}

DimStyle valueStyle(const Annotation& a, const DimStyle& style, bool tolerance)
{
    DimStyle s = style;
    std::optional<int> d = a.decimals;
    if (tolerance && a.tolerance.decimals) {
        d = a.tolerance.decimals;
    }
    if (d) {
        s.decimals = std::clamp(*d, 0, 8);
        s.angleDecimals = std::clamp(*d, 0, 8);
    }
    return s;
}

ValueText valueText(const Annotation& a, std::optional<double> value, bool angle, const DimStyle& style, UnitSystem u)
{
    const DimStyle s = valueStyle(a, style);
    const DimStyle ts = valueStyle(a, style, true);
    auto fmt = [&](double v) {
        return angle ? formatAngle(v, s) : formatLength(v, s, u);
    };
    std::string symbol;
    if (a.kind == AnnotationKind::Diameter) {
        symbol = "Ø";
    } else if (a.kind == AnnotationKind::Radius) {
        symbol = "R";
    }
    ValueText out;
    std::string number = value ? fmt(*value) : "?";
    // An ordinate's zero (its origin, and any point level with it) is written "0" in every standard and unit, never
    // ".000" or "0.00".
    if (value && a.kind == AnnotationKind::Ordinate && number.find_first_not_of("-0.") == std::string::npos) {
        number = "0";
    }
    std::string body = a.text.empty() ? symbol + number : replaceValue(a.text, symbol + number);
    const Tolerance& t = a.tolerance;
    if (value && t.kind == Tolerance::Kind::Limits && a.text.empty()) {
        out.limits = true;
        out.upper = withSuffix(withPrefix(a.prefix, symbol + fmt(*value + t.upper)), a.suffix);
        out.lower = withSuffix(withPrefix(a.prefix, symbol + fmt(*value + t.lower)), a.suffix);
        return out;
    }
    if (value) {
        switch (t.kind) {
        case Tolerance::Kind::Symmetric:
            body += " ±" + (angle ? formatAngle(std::abs(t.upper), ts) : formatLength(std::abs(t.upper), ts, u));
            break;
        case Tolerance::Kind::Fit:
            if (!t.fit.empty()) {
                body += " " + t.fit;
            }
            break;
        case Tolerance::Kind::Deviation:
            out.upper = angle ? signedAngle(t.upper, ts) : signedLength(t.upper, ts, u);
            out.lower = angle ? signedAngle(t.lower, ts) : signedLength(t.lower, ts, u);
            break;
        default:
            break;
        }
    }
    out.text = withSuffix(withPrefix(a.prefix, body), a.suffix);
    return out;
}

std::string dimensionTextOverride(const Annotation& a, double value, bool angle, bool symbolIsAutomatic,
                                  bool toleranceByStyle, const DimStyle& style, UnitSystem u)
{
    const DimStyle s = valueStyle(a, style);
    const DimStyle ts = valueStyle(a, style, true);
    auto fmt = [&](double v) {
        return angle ? formatAngle(v, s) : formatLength(v, s, u);
    };
    std::string symbol;
    if (a.kind == AnnotationKind::Diameter) {
        symbol = "Ø";
    } else if (a.kind == AnnotationKind::Radius) {
        symbol = "R";
    }
    // The value as a reader writes it ("<>", with the symbol a diameter or radius dimension adds itself), or as written
    // here where a reader would write it otherwise (an ordinate's zero).
    std::string valuePart = (symbolIsAutomatic ? "" : symbol) + "<>";
    if (a.kind == AnnotationKind::Ordinate && fmt(value).find_first_not_of("-0.") == std::string::npos &&
        fmt(value) != "0") {
        valuePart = symbol + "0";
    }
    const Tolerance& t = a.tolerance;
    std::string body = a.text.empty() ? valuePart : replaceValue(a.text, valuePart);
    if (t.kind == Tolerance::Kind::Limits && a.text.empty() && !toleranceByStyle) {
        const std::string up = withSuffix(withPrefix(a.prefix, symbol + fmt(value + t.upper)), a.suffix);
        const std::string down = withSuffix(withPrefix(a.prefix, symbol + fmt(value + t.lower)), a.suffix);
        return up + "/" + down;
    }
    switch (t.kind) {
    case Tolerance::Kind::Symmetric:
        if (!toleranceByStyle) {
            body += " ±" + (angle ? formatAngle(std::abs(t.upper), ts) : formatLength(std::abs(t.upper), ts, u));
        }
        break;
    case Tolerance::Kind::Fit:
        if (!t.fit.empty()) {
            body += " " + t.fit;
        }
        break;
    case Tolerance::Kind::Deviation:
        if (!toleranceByStyle) {
            body += " " + (angle ? signedAngle(t.upper, ts) : signedLength(t.upper, ts, u)) + "/" +
                    (angle ? signedAngle(t.lower, ts) : signedLength(t.lower, ts, u));
        }
        break;
    default:
        break;
    }
    const std::string out = withSuffix(withPrefix(a.prefix, body), a.suffix);
    return out == "<>" ? std::string() : out;
}

std::vector<std::string> holeCalloutLines(const HoleSpec& h, const DimStyle& s, UnitSystem u)
{
    auto L = [&](double mm) {
        return formatLength(mm, s, u);
    };
    const std::string count =
        h.count > 1 ? std::to_string(h.count) + (s.standard == DimStandard::Asme ? "X " : "x ") : std::string();
    const std::string depth = h.through ? " THRU" : " ↧" + L(h.depth);
    const std::string drill = "Ø" + L(h.diameter) + depth;
    std::vector<std::string> out;
    const bool tapped = h.kind == HoleSpec::Kind::Tapped || h.kind == HoleSpec::Kind::CounterboreTapped ||
                        h.kind == HoleSpec::Kind::CountersinkTapped;
    if (tapped) {
        std::string thread = h.thread;
        if (!h.threadClass.empty()) {
            thread += (h.inchThread ? "-" : " - ") + h.threadClass;
        }
        thread += h.threadDepth ? " ↧" + L(*h.threadDepth) : depth;
        out.push_back(count + thread);
        out.push_back(drill);
    } else {
        out.push_back(count + drill);
    }
    if (h.kind == HoleSpec::Kind::Counterbore || h.kind == HoleSpec::Kind::CounterboreTapped) {
        out.push_back("⌴ Ø" + L(h.counterboreDiameter) + " ↧" + L(h.counterboreDepth));
    }
    if (h.kind == HoleSpec::Kind::Countersink || h.kind == HoleSpec::Kind::CountersinkTapped) {
        DimStyle whole = s;
        whole.angleDecimals = std::max(s.angleDecimals, 1);
        out.push_back("⌵ Ø" + L(h.countersinkDiameter) + " X " + formatAngle(h.countersinkAngle, whole));
    }
    return out;
}

const char* gdtName(Gdt g)
{
    switch (g) {
    case Gdt::Straightness:
        return "straightness";
    case Gdt::Flatness:
        return "flatness";
    case Gdt::Circularity:
        return "circularity";
    case Gdt::Cylindricity:
        return "cylindricity";
    case Gdt::LineProfile:
        return "lineProfile";
    case Gdt::SurfaceProfile:
        return "surfaceProfile";
    case Gdt::Perpendicularity:
        return "perpendicularity";
    case Gdt::Parallelism:
        return "parallelism";
    case Gdt::Angularity:
        return "angularity";
    case Gdt::Position:
        return "position";
    case Gdt::Concentricity:
        return "concentricity";
    case Gdt::Symmetry:
        return "symmetry";
    case Gdt::CircularRunout:
        return "circularRunout";
    case Gdt::TotalRunout:
        return "totalRunout";
    }
    return "position";
}

std::vector<std::string> annotationText(const Annotation& a, const ResolvedAnnotation& r, const DimStyle& s,
                                        UnitSystem u)
{
    const bool ok = r.status == AnnotationStatus::Ok;
    auto value = [&](std::size_t i) -> std::optional<double> {
        if (ok && i < r.values.size()) {
            return r.values[i];
        }
        return std::nullopt;
    };
    std::vector<std::string> out;
    switch (a.kind) {
    case AnnotationKind::Linear: {
        const std::size_t n = a.arrangement == Arrangement::Single ? 1 : std::max<std::size_t>(a.refs.size(), 2) - 1;
        for (std::size_t i = 0; i < n; ++i) {
            out.push_back(valueText(a, value(i), false, s, u).plain());
        }
        break;
    }
    case AnnotationKind::Diameter:
    case AnnotationKind::Radius:
        out.push_back(valueText(a, value(0), false, s, u).plain());
        break;
    case AnnotationKind::Angular:
        out.push_back(valueText(a, value(0), true, s, u).plain());
        break;
    case AnnotationKind::Ordinate:
        for (std::size_t i = 0; i < std::max<std::size_t>(a.refs.size(), 1); ++i) {
            Annotation plain = a;
            plain.tolerance = {};
            out.push_back(valueText(plain, value(i), false, s, u).plain());
        }
        break;
    case AnnotationKind::HoleCallout:
        if (ok && r.hole) {
            out = holeCalloutLines(*r.hole, valueStyle(a, s), u);
            if (!a.prefix.empty() && !out.empty()) {
                out.front() = withPrefix(a.prefix, out.front());
            }
            if (!a.suffix.empty() && !out.empty()) {
                out.back() = withSuffix(out.back(), a.suffix);
            }
            if (!a.text.empty()) {
                out = {replaceValue(a.text, out.empty() ? std::string() : out.front())};
            }
        } else {
            out.push_back(withSuffix(withPrefix(a.prefix, "Ø?"), a.suffix));
        }
        break;
    case AnnotationKind::Note: {
        std::size_t start = 0;
        for (;;) {
            const std::size_t nl = a.text.find('\n', start);
            out.push_back(a.text.substr(start, nl == std::string::npos ? std::string::npos : nl - start));
            if (nl == std::string::npos) {
                break;
            }
            start = nl + 1;
        }
        break;
    }
    case AnnotationKind::SurfaceFinish:
        if (a.roughness > 0) {
            out.push_back(u == UnitSystem::Inch ? formatNumber(a.roughness / 0.0254, 0, true, false)
                                                : "Ra " + formatNumber(a.roughness, 3, true, false));
        }
        break;
    case AnnotationKind::Datum:
        out.push_back(a.label);
        break;
    case AnnotationKind::FeatureControl: {
        std::string t = gdtName(a.characteristic);
        t += "|";
        t += a.diameterZone ? "Ø" : "";
        t += formatLength(a.tolValue, valueStyle(a, s), u);
        t += a.modifier == MaterialModifier::Mmc ? " (M)" : a.modifier == MaterialModifier::Lmc ? " (L)" : "";
        for (const std::string& d : a.datums) {
            t += "|" + d;
        }
        out.push_back(t);
        break;
    }
    case AnnotationKind::CentreMark:
    case AnnotationKind::CentreLine:
        break;
    }
    return out;
}

// ---------- Measuring ----------
Result<std::vector<double>> measureAnnotation(const Annotation& a, const std::vector<RefGeom>& g, Vec2 textAt)
{
    if (g.size() != a.refs.size()) {
        return invalid("The references are not all resolved");
    }
    std::vector<double> out;
    switch (a.kind) {
    case AnnotationKind::Linear: {
        if (a.arrangement == Arrangement::Single && g.size() == 1) {
            auto d = dimgeom::edgeLength(g[0], a.dir, textAt);
            if (!d) {
                return tl::unexpected(d.error());
            }
            out.push_back(d->value);
            break;
        }
        if (g.size() < 2) {
            return invalid("A distance needs two references");
        }
        const std::size_t n = a.arrangement == Arrangement::Single ? 1 : g.size() - 1;
        for (std::size_t i = 0; i < n; ++i) {
            const RefGeom& from = a.arrangement == Arrangement::Chain ? g[i] : g[0];
            auto d = dimgeom::linearPair(from, g[i + 1], a.dir, textAt);
            if (!d) {
                return tl::unexpected(d.error());
            }
            out.push_back(d->value);
        }
        break;
    }
    case AnnotationKind::Diameter:
    case AnnotationKind::Radius:
        if (g.size() != 1 || g[0].kind != RefGeom::Kind::Circle) {
            return invalid(a.kind == AnnotationKind::Diameter ? "A diameter needs a circle or an arc"
                                                              : "A radius needs a circle or an arc");
        }
        out.push_back(a.kind == AnnotationKind::Diameter ? 2 * g[0].radius : g[0].radius);
        break;
    case AnnotationKind::Angular: {
        if (g.size() != 2) {
            return invalid("An angle needs two lines");
        }
        auto s = dimgeom::angleSector(g[0], g[1], textAt);
        if (!s) {
            return tl::unexpected(s.error());
        }
        out.push_back(s->sweep);
        break;
    }
    case AnnotationKind::Ordinate: {
        if (g.size() < 2) {
            return invalid("An ordinate dimension needs an origin and a point");
        }
        const bool x = a.dir != LinearDir::Vertical;
        auto origin = dimgeom::coordinate(g[0], x);
        if (!origin) {
            return tl::unexpected(origin.error());
        }
        out.push_back(0);
        for (std::size_t i = 1; i < g.size(); ++i) {
            auto c = dimgeom::coordinate(g[i], x);
            if (!c) {
                return tl::unexpected(c.error());
            }
            out.push_back(*c - *origin);
        }
        break;
    }
    case AnnotationKind::HoleCallout:
    case AnnotationKind::CentreMark:
        if (g.size() != 1 || g[0].kind != RefGeom::Kind::Circle) {
            return invalid(a.kind == AnnotationKind::HoleCallout ? "A hole callout needs an edge of a hole"
                                                                 : "A centre mark needs a circle or an arc");
        }
        break;
    case AnnotationKind::CentreLine:
        if (g.size() != 2 || !((g[0].kind == RefGeom::Kind::Circle && g[1].kind == RefGeom::Kind::Circle) ||
                               (g[0].kind == RefGeom::Kind::Line && g[1].kind == RefGeom::Kind::Line))) {
            return invalid("A centre line needs two circles or two lines");
        }
        if (g[0].kind == RefGeom::Kind::Line) {
            const Vec2 d0{g[0].b.x - g[0].a.x, g[0].b.y - g[0].a.y};
            const Vec2 d1{g[1].b.x - g[1].a.x, g[1].b.y - g[1].a.y};
            const double n0 = std::hypot(d0.x, d0.y), n1 = std::hypot(d1.x, d1.y);
            if (!(n0 > 0 && n1 > 0) || std::abs(d0.x * d1.y - d0.y * d1.x) > 1e-6 * n0 * n1) {
                return invalid("A centre line between lines needs parallel lines");
            }
        }
        break;
    case AnnotationKind::Note:
    case AnnotationKind::SurfaceFinish:
    case AnnotationKind::Datum:
    case AnnotationKind::FeatureControl:
        break;
    }
    return out;
}

double textWidth(const std::string& utf8, double height)
{
    double w = 0;
    for (std::size_t i = 0; i < utf8.size();) {
        w += advance(dimgeom::codePoint(utf8, i));
    }
    return w * height;
}

} // namespace ray::drawing
