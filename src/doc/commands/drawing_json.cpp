// The JSON form of the drawings (drawing_json.h).
#include "drawing_json.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <set>
#include <type_traits>

namespace ray::doc::drawingjson {
namespace {

using json::Member;
using json::Value;
using namespace ray::drawing;

constexpr int kSchema = 1;

tl::unexpected<Error> fail(const std::string& where, bool args, const std::string& what)
{
    if (args) {
        return tl::unexpected(Error{ErrorCode::InvalidArgument, where + ": " + what, {}});
    }
    return tl::unexpected(Error{ErrorCode::FormatError, "Invalid document: " + where + ": " + what, {}});
}

Hash256 hashOf(std::string_view bytes)
{
    Hasher hasher;
    hasher.bytes(std::as_bytes(std::span<const char>(bytes.data(), bytes.size())));
    return hasher.finish();
}

Value str(std::string s)
{
    return Value::string(std::move(s));
}
Value num(double d)
{
    return Value::number(d == 0 ? 0.0 : d);
}
Value vec2(Vec2 v)
{
    return Value::array({num(v.x), num(v.y)});
}
Value vec3(Vec3 v)
{
    return Value::array({num(v.x), num(v.y), num(v.z)});
}
Value scaleValue(Scale s)
{
    return Value::array({num(s.num), num(s.den)});
}

// The members of `object` not in `known`, as canonical JSON (empty for none); and the known members plus them.
std::string extras(const Value& object, std::initializer_list<std::string_view> known)
{
    Value::Object extra;
    for (const Member& m : object.asObject()) {
        if (std::find(known.begin(), known.end(), m.key) == known.end()) {
            extra.push_back(m);
        }
    }
    return extra.empty() ? std::string() : json::write(Value::object(std::move(extra)));
}
Value withExtras(std::vector<Member> members, const std::string& extraJson)
{
    if (!extraJson.empty()) {
        if (auto e = json::parse(extraJson); e && e->isObject()) {
            for (const Member& m : e->asObject()) {
                if (std::none_of(members.begin(), members.end(), [&](const Member& k) { return k.key == m.key; })) {
                    members.push_back(m);
                }
            }
        }
    }
    return Value::object(std::move(members));
}

template <class E, std::size_t N>
const char* nameOf(E value, const std::pair<const char*, E> (&names)[N])
{
    for (const auto& [n, v] : names) {
        if (v == value) {
            return n;
        }
    }
    return names[0].first;
}

constexpr std::pair<const char*, SheetSize> kSizes[] = {
    {"A4", SheetSize::A4},        {"A3", SheetSize::A3},        {"A2", SheetSize::A2},
    {"A1", SheetSize::A1},        {"A0", SheetSize::A0},        {"ANSI A", SheetSize::AnsiA},
    {"ANSI B", SheetSize::AnsiB}, {"ANSI C", SheetSize::AnsiC}, {"ANSI D", SheetSize::AnsiD},
    {"ANSI E", SheetSize::AnsiE}, {"custom", SheetSize::Custom}};
constexpr std::pair<const char*, Orientation> kOrientations[] = {{"landscape", Orientation::Landscape},
                                                                 {"portrait", Orientation::Portrait}};
constexpr std::pair<const char*, ProjectionAngle> kAngles[] = {{"third", ProjectionAngle::Third},
                                                               {"first", ProjectionAngle::First}};
constexpr std::pair<const char*, ViewKind> kKinds[] = {{"base", ViewKind::Base},
                                                       {"projected", ViewKind::Projected},
                                                       {"section", ViewKind::Section},
                                                       {"detail", ViewKind::Detail},
                                                       {"auxiliary", ViewKind::Auxiliary}};
constexpr std::pair<const char*, BreakAxis> kBreakAxes[] = {{"x", BreakAxis::X}, {"y", BreakAxis::Y}};
constexpr std::pair<const char*, BreakStyle> kBreakStyles[] = {{"zigzag", BreakStyle::Zigzag},
                                                               {"straight", BreakStyle::Straight}};
constexpr std::pair<const char*, Orient> kOrients[] = {
    {"front", Orient::Front}, {"back", Orient::Back},   {"top", Orient::Top}, {"bottom", Orient::Bottom},
    {"left", Orient::Left},   {"right", Orient::Right}, {"iso", Orient::Iso}, {"custom", Orient::Custom}};
constexpr std::pair<const char*, Side> kSides[] = {
    {"right", Side::Right}, {"left", Side::Left}, {"top", Side::Top}, {"bottom", Side::Bottom}};
constexpr std::pair<const char*, UnitSystem> kUnits[] = {{"metric", UnitSystem::Metric}, {"inch", UnitSystem::Inch}};
constexpr std::pair<const char*, AnnotationKind> kAnnotationKinds[] = {
    {"linear", AnnotationKind::Linear},
    {"diameter", AnnotationKind::Diameter},
    {"radius", AnnotationKind::Radius},
    {"angular", AnnotationKind::Angular},
    {"ordinate", AnnotationKind::Ordinate},
    {"holeCallout", AnnotationKind::HoleCallout},
    {"note", AnnotationKind::Note},
    {"surfaceFinish", AnnotationKind::SurfaceFinish},
    {"datum", AnnotationKind::Datum},
    {"featureControl", AnnotationKind::FeatureControl},
    {"centreMark", AnnotationKind::CentreMark},
    {"centreLine", AnnotationKind::CentreLine}};
constexpr std::pair<const char*, LinearDir> kDirs[] = {
    {"horizontal", LinearDir::Horizontal}, {"vertical", LinearDir::Vertical}, {"aligned", LinearDir::Aligned}};
constexpr std::pair<const char*, Arrangement> kArrangements[] = {
    {"single", Arrangement::Single}, {"baseline", Arrangement::Baseline}, {"chain", Arrangement::Chain}};
constexpr std::pair<const char*, RefPoint> kRefPoints[] = {{"edge", RefPoint::Edge},
                                                           {"start", RefPoint::Start},
                                                           {"end", RefPoint::End},
                                                           {"mid", RefPoint::Mid},
                                                           {"centre", RefPoint::Centre}};
constexpr std::pair<const char*, Tolerance::Kind> kTolKinds[] = {{"none", Tolerance::Kind::None},
                                                                 {"symmetric", Tolerance::Kind::Symmetric},
                                                                 {"deviation", Tolerance::Kind::Deviation},
                                                                 {"limits", Tolerance::Kind::Limits},
                                                                 {"fit", Tolerance::Kind::Fit}};
constexpr std::pair<const char*, FinishProcess> kProcesses[] = {
    {"any", FinishProcess::Any},
    {"removalRequired", FinishProcess::RemovalRequired},
    {"removalProhibited", FinishProcess::RemovalProhibited}};
constexpr std::pair<const char*, Gdt> kGdts[] = {{"straightness", Gdt::Straightness},
                                                 {"flatness", Gdt::Flatness},
                                                 {"circularity", Gdt::Circularity},
                                                 {"cylindricity", Gdt::Cylindricity},
                                                 {"lineProfile", Gdt::LineProfile},
                                                 {"surfaceProfile", Gdt::SurfaceProfile},
                                                 {"perpendicularity", Gdt::Perpendicularity},
                                                 {"parallelism", Gdt::Parallelism},
                                                 {"angularity", Gdt::Angularity},
                                                 {"position", Gdt::Position},
                                                 {"concentricity", Gdt::Concentricity},
                                                 {"symmetry", Gdt::Symmetry},
                                                 {"circularRunout", Gdt::CircularRunout},
                                                 {"totalRunout", Gdt::TotalRunout}};
constexpr std::pair<const char*, MaterialModifier> kModifiers[] = {
    {"none", MaterialModifier::None}, {"mmc", MaterialModifier::Mmc}, {"lmc", MaterialModifier::Lmc}};
constexpr std::pair<const char*, DimStandard> kStandards[] = {{"iso", DimStandard::Iso}, {"asme", DimStandard::Asme}};
constexpr std::pair<const char*, ArrowStyle> kArrows[] = {{"filled", ArrowStyle::Filled},
                                                          {"open", ArrowStyle::Open},
                                                          {"oblique", ArrowStyle::Oblique},
                                                          {"dot", ArrowStyle::Dot}};
constexpr std::pair<const char*, TextPlacement> kPlacements[] = {{"above", TextPlacement::Above},
                                                                 {"inline", TextPlacement::InLine}};

// ---------- Reading ----------
class Reader {
public:
    Reader(const Value& v, std::string where, bool args) : v_(v), where_(std::move(where)), args_(args) {}

    Status object() const
    {
        if (!v_.isObject()) {
            return fail(where_, args_, "must be an object");
        }
        return {};
    }
    tl::unexpected<Error> error(std::string_view key, const std::string& what) const
    {
        return fail(where_, args_, "'" + std::string(key) + "' " + what);
    }
    const Value* find(std::string_view key) const { return v_.find(key); }

    Result<std::string> text(std::string_view key, std::optional<std::string> fallback = std::nullopt) const
    {
        const Value* x = v_.find(key);
        if (x == nullptr) {
            if (fallback) {
                return *fallback;
            }
            return error(key, "is missing");
        }
        if (!x->isString()) {
            return error(key, "must be a string");
        }
        return x->asString();
    }
    Result<Uuid> id(std::string_view key) const
    {
        auto s = text(key);
        if (!s) {
            return tl::unexpected(s.error());
        }
        const Uuid u = Uuid::fromString(*s);
        if (u.toString() != *s || u == Uuid{}) {
            return error(key, "must be a lower-case UUID");
        }
        return u;
    }
    Result<bool> flag(std::string_view key, bool fallback) const
    {
        const Value* x = v_.find(key);
        if (x == nullptr) {
            return fallback;
        }
        if (!x->isBool()) {
            return error(key, "must be true or false");
        }
        return x->asBool();
    }
    Result<double> number(std::string_view key, std::optional<double> fallback = std::nullopt) const
    {
        const Value* x = v_.find(key);
        if (x == nullptr) {
            if (fallback) {
                return *fallback;
            }
            return error(key, "is missing");
        }
        if (!x->isNumber() || !std::isfinite(x->asNumber()) || std::abs(x->asNumber()) > 1e9) {
            return error(key, "must be a number");
        }
        return x->asNumber();
    }
    Result<std::vector<double>> numbers(std::string_view key, std::size_t n) const
    {
        const Value* x = v_.find(key);
        if (x == nullptr) {
            return error(key, "is missing");
        }
        return numbersOf(*x, key, n);
    }
    Result<std::vector<double>> numbersOf(const Value& x, std::string_view key, std::size_t n) const
    {
        if (!x.isArray() || x.asArray().size() != n) {
            return error(key, "must be an array of " + std::to_string(n) + " numbers");
        }
        std::vector<double> out;
        for (const Value& e : x.asArray()) {
            if (!e.isNumber() || !std::isfinite(e.asNumber()) || std::abs(e.asNumber()) > 1e9) {
                return error(key, "must be an array of " + std::to_string(n) + " numbers");
            }
            out.push_back(e.asNumber());
        }
        return out;
    }
    template <class E, std::size_t N>
    Result<E> choice(std::string_view key, const std::pair<const char*, E> (&names)[N],
                     std::type_identity_t<std::optional<E>> fallback = std::nullopt) const
    {
        const Value* x = v_.find(key);
        if (x == nullptr && fallback) {
            return *fallback;
        }
        auto s = text(key);
        if (!s) {
            return tl::unexpected(s.error());
        }
        std::string allowed;
        for (const auto& [n, value] : names) {
            if (*s == n) {
                return value;
            }
            allowed += (allowed.empty() ? "" : ", ") + std::string(n);
        }
        return error(key, "must be one of " + allowed);
    }
    Result<Scale> scale(std::string_view key) const
    {
        auto v = numbers(key, 2);
        if (!v) {
            return tl::unexpected(v.error());
        }
        const double a = (*v)[0], b = (*v)[1];
        if (a != std::floor(a) || b != std::floor(b) || a < 1 || b < 1 || a > 1000 || b > 1000) {
            return error(key, "must be [num, den], whole numbers from 1 to 1000");
        }
        return Scale{static_cast<int>(a), static_cast<int>(b)};
    }
    Status schema() const
    {
        const Value* x = v_.find("schema");
        if (x == nullptr) {
            return {};
        }
        if (!x->isNumber() || x->asNumber() != std::floor(x->asNumber())) {
            return error("schema", "must be a whole number");
        }
        if (x->asNumber() > kSchema) {
            return tl::unexpected(Error{ErrorCode::FormatTooNew,
                                        "This document needs a newer RayCAD: " + where_ + " has format " +
                                            std::to_string(static_cast<long long>(x->asNumber())),
                                        {}});
        }
        if (x->asNumber() < kSchema) {
            return error("schema", "is unknown");
        }
        return {};
    }

private:
    const Value& v_;
    std::string where_;
    bool args_;
};

#define RAY_DJ_TRY(var, expr)                                                                                          \
    auto var = (expr);                                                                                                 \
    if (!var) {                                                                                                        \
        return tl::unexpected(var.error());                                                                            \
    }

Result<double> ranged(const Reader& r, std::string_view key, double fallback, double lo, double hi, bool whole = false)
{
    auto x = r.number(key, fallback);
    if (!x) {
        return tl::unexpected(x.error());
    }
    if (*x < lo || *x > hi || (whole && *x != std::floor(*x))) {
        return r.error(key, std::string("must be ") + (whole ? "a whole number" : "a number") + " from " +
                                json::write(Value::number(lo)) + " to " + json::write(Value::number(hi)));
    }
    return *x;
}

// Lines of text as written (an annotation's last good value): at most 64 strings of at most 2000 bytes each.
Result<std::vector<std::string>> readTextLines(const Reader& r, std::string_view key, const Value& x)
{
    if (!x.isArray() || x.asArray().size() > 64) {
        return r.error(key, "must be an array of at most 64 strings");
    }
    std::vector<std::string> out;
    for (const Value& e : x.asArray()) {
        if (!e.isString() || e.asString().size() > 2000) {
            return r.error(key, "must be an array of strings of at most 2000 bytes");
        }
        out.push_back(e.asString());
    }
    return out;
}

Result<DimStyle> readDimStyle(const Value& v, const std::string& where, bool args)
{
    Reader r(v, where, args);
    if (auto ok = r.object(); !ok) {
        return tl::unexpected(ok.error());
    }
    const DimStyle d;
    DimStyle s;
    RAY_DJ_TRY(standard, r.choice("standard", kStandards, d.standard));
    RAY_DJ_TRY(decimals, ranged(r, "decimals", d.decimals, 0, 8, true));
    RAY_DJ_TRY(angleDecimals, ranged(r, "angleDecimals", d.angleDecimals, 0, 8, true));
    RAY_DJ_TRY(textHeight, ranged(r, "textHeight", d.textHeight, 0.5, 50));
    RAY_DJ_TRY(arrowLength, ranged(r, "arrowLength", d.arrowLength, 0.5, 50));
    RAY_DJ_TRY(arrow, r.choice("arrow", kArrows, d.arrow));
    RAY_DJ_TRY(gap, ranged(r, "extensionGap", d.extensionGap, 0, 50));
    RAY_DJ_TRY(overshoot, ranged(r, "extensionOvershoot", d.extensionOvershoot, 0, 50));
    RAY_DJ_TRY(placement, r.choice("placement", kPlacements, d.placement));
    RAY_DJ_TRY(unidirectional, r.flag("unidirectional", d.unidirectional));
    RAY_DJ_TRY(spacing, ranged(r, "baselineSpacing", d.baselineSpacing, 1, 100));
    s.standard = *standard;
    s.decimals = static_cast<int>(*decimals);
    s.angleDecimals = static_cast<int>(*angleDecimals);
    s.textHeight = *textHeight;
    s.arrowLength = *arrowLength;
    s.arrow = *arrow;
    s.extensionGap = *gap;
    s.extensionOvershoot = *overshoot;
    s.placement = *placement;
    s.unidirectional = *unidirectional;
    s.baselineSpacing = *spacing;
    s.extraJson = extras(v, {"angleDecimals", "arrow", "arrowLength", "baselineSpacing", "decimals", "extensionGap",
                             "extensionOvershoot", "placement", "standard", "textHeight", "unidirectional"});
    return s;
}

Value dimStyleJson(const DimStyle& s)
{
    return withExtras({{"angleDecimals", num(s.angleDecimals)},
                       {"arrow", str(nameOf(s.arrow, kArrows))},
                       {"arrowLength", num(s.arrowLength)},
                       {"baselineSpacing", num(s.baselineSpacing)},
                       {"decimals", num(s.decimals)},
                       {"extensionGap", num(s.extensionGap)},
                       {"extensionOvershoot", num(s.extensionOvershoot)},
                       {"placement", str(nameOf(s.placement, kPlacements))},
                       {"standard", str(nameOf(s.standard, kStandards))},
                       {"textHeight", num(s.textHeight)},
                       {"unidirectional", Value::boolean(s.unidirectional)}},
                      s.extraJson);
}

constexpr std::pair<const char*, kernel::SubKind> kCutKinds[] = {{"edge", kernel::SubKind::Edge},
                                                                 {"vertex", kernel::SubKind::Vertex}};

// A section cut element (model.h SectionRef): {"faces": [TopoRef of a face, ...], "kind": "edge" | "vertex",
// "name": "<64 hex>", "ordinal": n, "siblings": n}.
Result<SectionRef> readSection(const Value& v, const std::string& where, bool args)
{
    Reader r(v, where, args);
    if (auto ok = r.object(); !ok) {
        return tl::unexpected(ok.error());
    }
    SectionRef out;
    RAY_DJ_TRY(kind, r.choice("kind", kCutKinds));
    RAY_DJ_TRY(siblings, ranged(r, "siblings", 1, 1, 1e6, true));
    RAY_DJ_TRY(ordinal, ranged(r, "ordinal", 0, 0, *siblings, true));
    if ((*siblings == 1) != (*ordinal == 0)) {
        return r.error("ordinal", "must be 0 for an element alone, else from 1 to 'siblings'");
    }
    RAY_DJ_TRY(name, r.text("name"));
    if (name->size() != 64) {
        return r.error("name", "must be 64 lower-case hex digits");
    }
    for (std::size_t i = 0; i < 32; ++i) {
        const auto digit = [](char c) {
            return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        };
        const int hi = digit((*name)[2 * i]), lo = digit((*name)[2 * i + 1]);
        if (hi < 0 || lo < 0) {
            return r.error("name", "must be 64 lower-case hex digits");
        }
        out.name.bytes[i] = static_cast<std::uint8_t>(hi * 16 + lo);
    }
    const Value* faces = r.find("faces");
    if (faces == nullptr || !faces->isArray() || faces->asArray().empty() || faces->asArray().size() > 16) {
        return r.error("faces", "must be an array of one to 16 face references");
    }
    for (const Value& f : faces->asArray()) {
        auto topo = naming::topoRefFromJson(json::write(f));
        if (!topo) {
            const std::string at = topo.error().context.empty() ? std::string() : " (" + topo.error().context[0] + ")";
            return r.error("faces", "holds a reference that is not valid: " + topo.error().message + at);
        }
        if (topo->kind != kernel::SubKind::Face) {
            return r.error("faces", "must name faces");
        }
        if (!out.faces.empty() && topo->body != out.faces.front().body) {
            return r.error("faces", "must name faces of one body");
        }
        out.faces.push_back(std::move(*topo));
    }
    if ((*kind == kernel::SubKind::Edge) != (out.faces.size() == 1)) {
        return r.error("faces", "must name one face for an edge, two or more for a vertex");
    }
    out.kind = *kind;
    out.ordinal = static_cast<std::uint32_t>(*ordinal);
    out.siblings = static_cast<std::uint32_t>(*siblings);
    return out;
}

Value sectionJson(const SectionRef& s)
{
    Value::Array faces;
    for (const naming::TopoRef& f : s.faces) {
        auto t = json::parse(naming::toJson(f));
        faces.push_back(t ? *t : Value::object({}));
    }
    return Value::object({{"faces", Value::array(std::move(faces))},
                          {"kind", str(nameOf(s.kind, kCutKinds))},
                          {"name", str(s.name.hex())},
                          {"ordinal", num(s.ordinal)},
                          {"siblings", num(s.siblings)}});
}

Result<GeomRef> readRef(const Value& v, const std::string& where, bool args)
{
    Reader r(v, where, args);
    if (auto ok = r.object(); !ok) {
        return tl::unexpected(ok.error());
    }
    GeomRef out;
    if (r.find("free") != nullptr) {
        RAY_DJ_TRY(p, r.numbers("free", 2));
        out.free = {(*p)[0], (*p)[1]};
        if (r.find("ref") != nullptr) {
            return r.error("free", "and 'ref' cannot both be given");
        }
        return out;
    }
    if (const Value* sec = r.find("section")) {
        if (r.find("ref") != nullptr) {
            return r.error("section", "and 'ref' cannot both be given");
        }
        RAY_DJ_TRY(section, readSection(*sec, where + " section", args));
        RAY_DJ_TRY(point, r.choice("point", kRefPoints, RefPoint::Edge));
        if (section->kind == kernel::SubKind::Vertex && *point != RefPoint::Edge) {
            return r.error("point", "must be \"edge\" for a vertex");
        }
        out.section = std::move(*section);
        out.point = *point;
        return out;
    }
    const Value* t = r.find("ref");
    if (t == nullptr) {
        return r.error("ref", "is missing (a reference is {\"point\", \"ref\": TopoRef}, {\"point\", \"section\": "
                              "SectionRef} or {\"free\": [x, y]})");
    }
    auto topo = naming::topoRefFromJson(json::write(*t));
    if (!topo) {
        const std::string at = topo.error().context.empty() ? std::string() : " (" + topo.error().context[0] + ")";
        return r.error("ref", "is not a valid reference: " + topo.error().message + at);
    }
    if (topo->kind != kernel::SubKind::Edge && topo->kind != kernel::SubKind::Vertex) {
        return r.error("ref", "must name an edge or a vertex");
    }
    RAY_DJ_TRY(point, r.choice("point", kRefPoints, RefPoint::Edge));
    if (topo->kind == kernel::SubKind::Vertex && *point != RefPoint::Edge) {
        return r.error("point", "must be \"edge\" for a vertex");
    }
    out.topo = std::move(*topo);
    out.point = *point;
    return out;
}

Value refJson(const GeomRef& g)
{
    if (g.section) {
        return Value::object({{"point", str(nameOf(g.point, kRefPoints))}, {"section", sectionJson(*g.section)}});
    }
    if (!g.topo) {
        return Value::object({{"free", vec2(g.free)}});
    }
    auto t = json::parse(naming::toJson(*g.topo));
    return Value::object({{"point", str(nameOf(g.point, kRefPoints))}, {"ref", t ? *t : Value::object({})}});
}

Result<Tolerance> readTolerance(const Value& v, const std::string& where, bool args)
{
    Reader r(v, where, args);
    if (auto ok = r.object(); !ok) {
        return tl::unexpected(ok.error());
    }
    Tolerance t;
    RAY_DJ_TRY(kind, r.choice("kind", kTolKinds));
    RAY_DJ_TRY(upper, r.number("upper", 0.0));
    RAY_DJ_TRY(lower, r.number("lower", 0.0));
    RAY_DJ_TRY(fit, r.text("fit", std::string()));
    t.kind = *kind;
    t.upper = *upper;
    t.lower = *lower;
    t.fit = std::move(*fit);
    if (r.find("decimals") != nullptr) {
        RAY_DJ_TRY(decimals, ranged(r, "decimals", 0, 0, 8, true));
        t.decimals = static_cast<int>(*decimals);
    }
    if (t.kind == Tolerance::Kind::Fit && t.fit.empty()) {
        return r.error("fit", "must be given for a fit tolerance (\"H7\")");
    }
    if (t.kind == Tolerance::Kind::Limits && t.upper < t.lower) {
        return r.error("upper", "must not be below 'lower'");
    }
    return t;
}

} // namespace

// A title block template: its own JSON form (ray_drawing/titleblock.h), checked as strictly as a template file.
Result<TitleTemplate> readTitleBlock(const Value& v, const std::string& where, bool args)
{
    auto t = ray::drawing::titleTemplateFromJson(json::write(v));
    if (!t) {
        if (t.error().code == ErrorCode::FormatTooNew) {
            return tl::unexpected(Error{ErrorCode::FormatTooNew,
                                        "This document needs a newer RayCAD: " + where + ": " + t.error().message,
                                        {}});
        }
        return fail(where, args, t.error().message);
    }
    return std::move(*t);
}

Value toJson(const TitleTemplate& t)
{
    auto v = json::parse(ray::drawing::titleTemplateToJson(t));
    return v ? std::move(*v) : Value::object({});
}

Result<Revision> readRevision(const Value& v, const std::string& where, bool args)
{
    Reader r(v, where, args);
    if (auto ok = r.object(); !ok) {
        return tl::unexpected(ok.error());
    }
    Revision out;
    RAY_DJ_TRY(rev, r.text("rev", std::string()));
    RAY_DJ_TRY(description, r.text("description", std::string()));
    RAY_DJ_TRY(date, r.text("date", std::string()));
    RAY_DJ_TRY(approved, r.text("approved", std::string()));
    out.rev = std::move(*rev);
    out.description = std::move(*description);
    out.date = std::move(*date);
    out.approved = std::move(*approved);
    out.extraJson = extras(v, {"approved", "date", "description", "rev"});
    return out;
}

Value toJson(const Revision& r)
{
    return withExtras({{"approved", str(r.approved)},
                       {"date", str(r.date)},
                       {"description", str(r.description)},
                       {"rev", str(r.rev)}},
                      r.extraJson);
}

namespace {

Result<Sheet> readSheet(const Value& v, const std::string& where, bool args)
{
    Reader r(v, where, args);
    if (auto ok = r.object(); !ok) {
        return tl::unexpected(ok.error());
    }
    Sheet s;
    RAY_DJ_TRY(id, r.id("id"));
    RAY_DJ_TRY(name, r.text("name"));
    RAY_DJ_TRY(size, r.choice("size", kSizes));
    RAY_DJ_TRY(orientation, r.choice("orientation", kOrientations, Orientation::Landscape));
    RAY_DJ_TRY(projection, r.choice("projection", kAngles, ProjectionAngle::Third));
    RAY_DJ_TRY(scale, r.scale("scale"));
    s.id = SheetId{*id};
    s.name = std::move(*name);
    s.size = *size;
    s.orientation = *orientation;
    s.projection = *projection;
    s.scale = *scale;
    if (s.size == SheetSize::Custom) {
        RAY_DJ_TRY(w, r.number("width"));
        RAY_DJ_TRY(h, r.number("height"));
        if (*w < 10 || *h < 10 || *w > 10000 || *h > 10000) {
            return r.error("width", "and 'height' must be from 10 to 10000 mm");
        }
        s.width = *w;
        s.height = *h;
    }
    const Value* views = r.find("views");
    if (views == nullptr || !views->isArray()) {
        return r.error("views", "must be an array");
    }
    for (std::size_t i = 0; i < views->asArray().size(); ++i) {
        RAY_DJ_TRY(view, readView(views->asArray()[i], where + " view " + std::to_string(i + 1), args));
        s.views.push_back(std::move(*view));
    }
    if (const Value* list = r.find("annotations")) {
        if (!list->isArray()) {
            return r.error("annotations", "must be an array");
        }
        for (std::size_t i = 0; i < list->asArray().size(); ++i) {
            RAY_DJ_TRY(a, readAnnotation(list->asArray()[i], where + " annotation " + std::to_string(i + 1), args));
            s.annotations.push_back(std::move(*a));
        }
    }
    if (const Value* tb = r.find("titleBlock")) {
        RAY_DJ_TRY(t, readTitleBlock(*tb, where + " title block", args));
        s.titleBlock = std::move(*t);
    }
    s.extraJson = extras(v, {"annotations", "height", "id", "name", "orientation", "projection", "scale", "size",
                             "titleBlock", "views", "width"});
    return s;
}

// ---------- Writing ----------
Value sheetJson(const Sheet& s)
{
    Value::Array views;
    for (const View& v : s.views) {
        views.push_back(toJson(v));
    }
    std::vector<Member> m{{"id", str(s.id.value.toString())},
                          {"name", str(s.name)},
                          {"orientation", str(nameOf(s.orientation, kOrientations))},
                          {"projection", str(nameOf(s.projection, kAngles))},
                          {"scale", scaleValue(s.scale)},
                          {"size", str(nameOf(s.size, kSizes))},
                          {"views", Value::array(std::move(views))}};
    if (s.size == SheetSize::Custom) {
        m.push_back({"width", num(s.width)});
        m.push_back({"height", num(s.height)});
    }
    if (!s.annotations.empty()) {
        Value::Array list;
        for (const Annotation& a : s.annotations) {
            list.push_back(toJson(a));
        }
        m.push_back({"annotations", Value::array(std::move(list))});
    }
    if (s.titleBlock) {
        m.push_back({"titleBlock", toJson(*s.titleBlock)});
    }
    return withExtras(std::move(m), s.extraJson);
}

} // namespace

Result<View> readView(const Value& v, const std::string& where, bool args)
{
    Reader r(v, where, args);
    if (auto ok = r.object(); !ok) {
        return tl::unexpected(ok.error());
    }
    View out;
    RAY_DJ_TRY(id, r.id("id"));
    RAY_DJ_TRY(name, r.text("name"));
    RAY_DJ_TRY(label, r.text("label", std::string()));
    RAY_DJ_TRY(kind, r.choice("kind", kKinds));
    RAY_DJ_TRY(position, r.numbers("position", 2));
    RAY_DJ_TRY(hidden, r.flag("hidden", false));
    RAY_DJ_TRY(tangent, r.flag("tangent", true));
    RAY_DJ_TRY(centres, r.flag("centreLines", true));
    out.id = ViewId{*id};
    out.name = std::move(*name);
    out.label = std::move(*label);
    out.kind = *kind;
    out.position = {(*position)[0], (*position)[1]};
    out.showHidden = *hidden;
    out.showTangent = *tangent;
    out.showCentreLines = *centres;
    if (const Value* b = r.find("bodies")) {
        if (!b->isArray()) {
            return r.error("bodies", "must be an array of body ids");
        }
        for (const Value& e : b->asArray()) {
            const Uuid u = e.isString() ? Uuid::fromString(e.asString()) : Uuid{};
            if (!e.isString() || u.toString() != e.asString() || u == Uuid{}) {
                return r.error("bodies", "must be an array of body ids");
            }
            out.bodies.push_back(BodyId{u});
        }
    }
    if (r.find("scale") != nullptr) {
        RAY_DJ_TRY(scale, r.scale("scale"));
        out.scale = *scale;
    }
    if (out.kind == ViewKind::Base) {
        RAY_DJ_TRY(orient, r.choice("orient", kOrients, Orient::Front));
        out.orient = *orient;
        if (out.orient == Orient::Custom) {
            RAY_DJ_TRY(dir, r.numbers("dir", 3));
            RAY_DJ_TRY(up, r.numbers("up", 3));
            out.dir = {(*dir)[0], (*dir)[1], (*dir)[2]};
            out.up = {(*up)[0], (*up)[1], (*up)[2]};
            if (!baseFrame(out)) {
                return r.error("dir", "and 'up' must be non-zero and not parallel");
            }
        }
    } else {
        RAY_DJ_TRY(parent, r.id("parent"));
        out.parent = ViewId{*parent};
    }
    if (out.kind == ViewKind::Projected) {
        RAY_DJ_TRY(side, r.choice("side", kSides));
        out.side = *side;
    }
    if (out.kind == ViewKind::Section) {
        const Value* cut = r.find("cut");
        if (cut == nullptr || !cut->isArray() || cut->asArray().size() != 2) {
            return r.error("cut", "must be two points [[x, y], [x, y]]");
        }
        RAY_DJ_TRY(a, r.numbersOf(cut->asArray()[0], "cut", 2));
        RAY_DJ_TRY(b, r.numbersOf(cut->asArray()[1], "cut", 2));
        out.cutA = {(*a)[0], (*a)[1]};
        out.cutB = {(*b)[0], (*b)[1]};
        if (std::hypot(out.cutB.x - out.cutA.x, out.cutB.y - out.cutA.y) < 1e-6) {
            return r.error("cut", "must be two different points");
        }
        RAY_DJ_TRY(flip, r.flag("flip", false));
        out.flip = *flip;
    }
    if (out.kind == ViewKind::Detail) {
        RAY_DJ_TRY(centre, r.numbers("detailCentre", 2));
        RAY_DJ_TRY(radius, r.number("detailRadius"));
        if (!(*radius > 0)) {
            return r.error("detailRadius", "must be more than 0");
        }
        out.detailCentre = {(*centre)[0], (*centre)[1]};
        out.detailRadius = *radius;
    }
    if (out.kind == ViewKind::Auxiliary) {
        const Value* edge = r.find("edge");
        if (edge == nullptr || !edge->isArray() || edge->asArray().size() != 2) {
            return r.error("edge", "must be two points [[x, y], [x, y]]");
        }
        RAY_DJ_TRY(a, r.numbersOf(edge->asArray()[0], "edge", 2));
        RAY_DJ_TRY(b, r.numbersOf(edge->asArray()[1], "edge", 2));
        out.edgeA = {(*a)[0], (*a)[1]};
        out.edgeB = {(*b)[0], (*b)[1]};
        if (std::hypot(out.edgeB.x - out.edgeA.x, out.edgeB.y - out.edgeA.y) < 1e-6) {
            return r.error("edge", "must be two different points");
        }
        if (const Value* t = r.find("edgeRef")) {
            auto topo = naming::topoRefFromJson(json::write(*t));
            if (!topo) {
                const std::string at =
                    topo.error().context.empty() ? std::string() : " (" + topo.error().context[0] + ")";
                return r.error("edgeRef", "is not a valid reference: " + topo.error().message + at);
            }
            if (topo->kind != kernel::SubKind::Edge) {
                return r.error("edgeRef", "must name an edge");
            }
            out.edgeRef = std::move(*topo);
        }
        RAY_DJ_TRY(flip, r.flag("flip", false));
        out.flip = *flip;
    }
    if (const Value* breaks = r.find("breaks")) {
        if (!canBreak(out.kind)) {
            return r.error("breaks", "are for base, projected, section and auxiliary views");
        }
        if (!breaks->isArray() || breaks->asArray().size() > 64) {
            return r.error("breaks", "must be an array of at most 64 breaks");
        }
        for (std::size_t i = 0; i < breaks->asArray().size(); ++i) {
            Reader b(breaks->asArray()[i], where + " break " + std::to_string(i + 1), args);
            if (auto ok = b.object(); !ok) {
                return tl::unexpected(ok.error());
            }
            ViewBreak vb;
            RAY_DJ_TRY(axis, b.choice("axis", kBreakAxes));
            RAY_DJ_TRY(from, b.number("from"));
            RAY_DJ_TRY(to, b.number("to"));
            if (!(*to - *from > 1e-6) || std::abs(*from) > 1e9 || std::abs(*to) > 1e9) {
                return b.error("to", "must be more than 'from'");
            }
            if (breaks->asArray()[i].asObject().size() != 3) {
                return b.error("axis", "'from' and 'to' are all a break has");
            }
            vb.axis = *axis;
            vb.from = *from;
            vb.to = *to;
            out.breaks.push_back(vb);
        }
    }
    RAY_DJ_TRY(breakStyle, r.choice("breakStyle", kBreakStyles, BreakStyle::Zigzag));
    RAY_DJ_TRY(breakGap, ranged(r, "breakGap", 5, 0, 100));
    out.breakStyle = *breakStyle;
    out.breakGap = *breakGap;
    if (r.find("showLabel") != nullptr) {
        RAY_DJ_TRY(showLabel, r.flag("showLabel", false));
        out.showLabel = *showLabel;
    }
    RAY_DJ_TRY(caption, r.text("caption", std::string()));
    RAY_DJ_TRY(showScale, r.flag("showScale", true));
    out.caption = std::move(*caption);
    out.showScale = *showScale;
    out.extraJson =
        extras(v, {"breakGap",     "breakStyle",   "breaks",    "bodies", "caption", "centreLines", "cut",
                   "detailCentre", "detailRadius", "dir",       "edge",   "edgeRef", "flip",        "hidden",
                   "id",           "kind",         "label",     "name",   "orient",  "parent",      "position",
                   "scale",        "showLabel",    "showScale", "side",   "tangent", "up"});
    return out;
}

Value toJson(const View& v)
{
    Value::Array bodies;
    for (const BodyId& b : v.bodies) {
        bodies.push_back(str(b.value.toString()));
    }
    std::vector<Member> m{{"bodies", Value::array(std::move(bodies))},
                          {"centreLines", Value::boolean(v.showCentreLines)},
                          {"hidden", Value::boolean(v.showHidden)},
                          {"id", str(v.id.value.toString())},
                          {"kind", str(nameOf(v.kind, kKinds))},
                          {"label", str(v.label)},
                          {"name", str(v.name)},
                          {"position", vec2(v.position)},
                          {"tangent", Value::boolean(v.showTangent)}};
    if (v.scale) {
        m.push_back({"scale", scaleValue(*v.scale)});
    }
    if (v.kind == ViewKind::Base) {
        m.push_back({"orient", str(nameOf(v.orient, kOrients))});
        if (v.orient == Orient::Custom) {
            m.push_back({"dir", vec3(v.dir)});
            m.push_back({"up", vec3(v.up)});
        }
    } else if (v.parent) {
        m.push_back({"parent", str(v.parent->value.toString())});
    }
    if (v.kind == ViewKind::Projected) {
        m.push_back({"side", str(nameOf(v.side, kSides))});
    }
    if (v.kind == ViewKind::Section) {
        m.push_back({"cut", Value::array({vec2(v.cutA), vec2(v.cutB)})});
        m.push_back({"flip", Value::boolean(v.flip)});
    }
    if (v.kind == ViewKind::Detail) {
        m.push_back({"detailCentre", vec2(v.detailCentre)});
        m.push_back({"detailRadius", num(v.detailRadius)});
    }
    if (v.kind == ViewKind::Auxiliary) {
        m.push_back({"edge", Value::array({vec2(v.edgeA), vec2(v.edgeB)})});
        if (v.edgeRef) {
            auto t = json::parse(naming::toJson(*v.edgeRef));
            m.push_back({"edgeRef", t ? *t : Value::object({})});
        }
        m.push_back({"flip", Value::boolean(v.flip)});
    }
    // A broken view's breaks, its style and gap only when they are not the defaults.
    if (!v.breaks.empty()) {
        Value::Array breaks;
        for (const ViewBreak& b : v.breaks) {
            breaks.push_back(
                Value::object({{"axis", str(nameOf(b.axis, kBreakAxes))}, {"from", num(b.from)}, {"to", num(b.to)}}));
        }
        m.push_back({"breaks", Value::array(std::move(breaks))});
    }
    if (v.breakStyle != BreakStyle::Zigzag) {
        m.push_back({"breakStyle", str(nameOf(v.breakStyle, kBreakStyles))});
    }
    if (v.breakGap != 5) {
        m.push_back({"breakGap", num(v.breakGap)});
    }
    // The label's settings only when they are not the defaults (a document that never set them keeps its bytes).
    if (v.showLabel) {
        m.push_back({"showLabel", Value::boolean(*v.showLabel)});
    }
    if (!v.caption.empty()) {
        m.push_back({"caption", str(v.caption)});
    }
    if (!v.showScale) {
        m.push_back({"showScale", Value::boolean(false)});
    }
    return withExtras(std::move(m), v.extraJson);
}

namespace {

Status checkAnnotation(const Annotation& a, const std::string& where, bool args)
{
    std::size_t topo = 0, free = 0;
    bool wholeEdges = true;
    for (const GeomRef& g : a.refs) {
        topo += g.isFree() ? 0 : 1;
        free += g.isFree() ? 1 : 0;
        wholeEdges = wholeEdges && g.kind() == kernel::SubKind::Edge && g.point == RefPoint::Edge;
    }
    const std::size_t n = a.refs.size();
    const char* kind = nameOf(a.kind, kAnnotationKinds);
    auto bad = [&](const std::string& what) {
        return fail(where, args, std::string("a ") + kind + " annotation " + what);
    };
    const bool leaders = a.kind == AnnotationKind::Note || a.kind == AnnotationKind::SurfaceFinish ||
                         a.kind == AnnotationKind::Datum || a.kind == AnnotationKind::FeatureControl;
    if (free != 0 && !leaders) {
        return bad("needs model references, not free points");
    }
    switch (a.kind) {
    case AnnotationKind::Linear:
        if (a.arrangement == Arrangement::Single ? (n != 1 && n != 2) : n < 2) {
            return bad(a.arrangement == Arrangement::Single ? "needs one line edge or two references"
                                                            : "set needs at least two references");
        }
        if (n == 1 && !wholeEdges) {
            return bad("with one reference needs a whole line edge");
        }
        break;
    case AnnotationKind::Diameter:
    case AnnotationKind::Radius:
    case AnnotationKind::HoleCallout:
    case AnnotationKind::CentreMark:
        if (n != 1 || !wholeEdges) {
            return bad("needs one whole edge (a circle or an arc)");
        }
        break;
    case AnnotationKind::Angular:
    case AnnotationKind::CentreLine:
        if (n != 2 || !wholeEdges) {
            return bad("needs two whole edges");
        }
        break;
    case AnnotationKind::Ordinate:
        if (n < 2) {
            return bad("needs an origin and at least one point");
        }
        break;
    case AnnotationKind::Datum:
        if (n != 1) {
            return bad("needs one reference");
        }
        if (a.label.empty()) {
            return bad("needs a letter ('label')");
        }
        break;
    case AnnotationKind::SurfaceFinish:
    case AnnotationKind::FeatureControl:
        if (n > 1) {
            return bad("takes at most one reference");
        }
        break;
    case AnnotationKind::Note:
        break;
    }
    if (a.datums.size() > 3) {
        return bad("has at most three datum references");
    }
    return {};
}

} // namespace

Result<std::vector<std::string>> readLastGood(const Value& v, const std::string& where, bool args)
{
    return readTextLines(Reader(v, where, args), "lastGood", v);
}

Result<Annotation> readAnnotation(const Value& v, const std::string& where, bool args)
{
    Reader r(v, where, args);
    if (auto ok = r.object(); !ok) {
        return tl::unexpected(ok.error());
    }
    Annotation a;
    RAY_DJ_TRY(id, r.id("id"));
    RAY_DJ_TRY(view, r.id("view"));
    RAY_DJ_TRY(kind, r.choice("kind", kAnnotationKinds));
    RAY_DJ_TRY(textPos, r.numbers("textPos", 2));
    RAY_DJ_TRY(text, r.text("text", std::string()));
    RAY_DJ_TRY(prefix, r.text("prefix", std::string()));
    RAY_DJ_TRY(suffix, r.text("suffix", std::string()));
    RAY_DJ_TRY(dir, r.choice("dir", kDirs, LinearDir::Horizontal));
    RAY_DJ_TRY(arrangement, r.choice("arrangement", kArrangements, Arrangement::Single));
    RAY_DJ_TRY(roughness, ranged(r, "roughness", 0, 0, 1e6));
    RAY_DJ_TRY(process, r.choice("process", kProcesses, FinishProcess::Any));
    RAY_DJ_TRY(label, r.text("label", std::string()));
    RAY_DJ_TRY(characteristic, r.choice("characteristic", kGdts, Gdt::Position));
    RAY_DJ_TRY(tolValue, ranged(r, "tolValue", 0, 0, 1e6));
    RAY_DJ_TRY(diameterZone, r.flag("diameterZone", false));
    RAY_DJ_TRY(modifier, r.choice("modifier", kModifiers, MaterialModifier::None));
    a.id = AnnotationId{*id};
    a.view = ViewId{*view};
    a.kind = *kind;
    a.textPos = {(*textPos)[0], (*textPos)[1]};
    a.text = std::move(*text);
    a.prefix = std::move(*prefix);
    a.suffix = std::move(*suffix);
    a.dir = *dir;
    a.arrangement = *arrangement;
    a.roughness = *roughness;
    a.process = *process;
    a.label = std::move(*label);
    a.characteristic = *characteristic;
    a.tolValue = *tolValue;
    a.diameterZone = *diameterZone;
    a.modifier = *modifier;
    if (const Value* t = r.find("tolerance")) {
        RAY_DJ_TRY(tol, readTolerance(*t, where + " tolerance", args));
        a.tolerance = std::move(*tol);
    }
    if (const Value* d = r.find("datums")) {
        if (!d->isArray()) {
            return r.error("datums", "must be an array of strings");
        }
        for (const Value& e : d->asArray()) {
            if (!e.isString()) {
                return r.error("datums", "must be an array of strings");
            }
            a.datums.push_back(e.asString());
        }
    }
    if (const Value* refs = r.find("refs")) {
        if (!refs->isArray()) {
            return r.error("refs", "must be an array of references");
        }
        for (std::size_t i = 0; i < refs->asArray().size(); ++i) {
            RAY_DJ_TRY(g, readRef(refs->asArray()[i], where + " reference " + std::to_string(i + 1), args));
            a.refs.push_back(std::move(*g));
        }
    }
    if (const Value* last = r.find("lastGood")) {
        RAY_DJ_TRY(lines, readTextLines(r, "lastGood", *last));
        a.lastGood = std::move(*lines);
    }
    if (r.find("decimals") != nullptr) {
        RAY_DJ_TRY(decimals, ranged(r, "decimals", 0, 0, 8, true));
        a.decimals = static_cast<int>(*decimals);
    }
    if (r.find("lineOffset") != nullptr) {
        RAY_DJ_TRY(offset, ranged(r, "lineOffset", 0, -1e6, 1e6));
        a.lineOffset = *offset;
    }
    a.extraJson = extras(v, {"arrangement", "characteristic", "datums",    "decimals",  "diameterZone", "dir",
                             "id",          "kind",           "label",     "lastGood",  "lineOffset",   "modifier",
                             "prefix",      "process",        "refs",      "roughness", "suffix",       "text",
                             "textPos",     "tolValue",       "tolerance", "view"});
    if (auto ok = checkAnnotation(a, where, args); !ok) {
        return tl::unexpected(ok.error());
    }
    return a;
}

Value toJson(const Annotation& a)
{
    Value::Array refs;
    for (const GeomRef& g : a.refs) {
        refs.push_back(refJson(g));
    }
    std::vector<Member> m{{"id", str(a.id.value.toString())},
                          {"kind", str(nameOf(a.kind, kAnnotationKinds))},
                          {"refs", Value::array(std::move(refs))},
                          {"textPos", vec2(a.textPos)},
                          {"view", str(a.view.value.toString())}};
    const Annotation d;
    if (!a.text.empty()) {
        m.push_back({"text", str(a.text)});
    }
    if (!a.prefix.empty()) {
        m.push_back({"prefix", str(a.prefix)});
    }
    if (!a.suffix.empty()) {
        m.push_back({"suffix", str(a.suffix)});
    }
    if (a.tolerance.kind != Tolerance::Kind::None) {
        std::vector<Member> t{{"kind", str(nameOf(a.tolerance.kind, kTolKinds))},
                              {"lower", num(a.tolerance.lower)},
                              {"upper", num(a.tolerance.upper)}};
        if (!a.tolerance.fit.empty()) {
            t.push_back({"fit", str(a.tolerance.fit)});
        }
        if (a.tolerance.decimals) {
            t.push_back({"decimals", num(*a.tolerance.decimals)});
        }
        m.push_back({"tolerance", Value::object(std::move(t))});
    }
    if (a.dir != d.dir) {
        m.push_back({"dir", str(nameOf(a.dir, kDirs))});
    }
    if (a.arrangement != d.arrangement) {
        m.push_back({"arrangement", str(nameOf(a.arrangement, kArrangements))});
    }
    if (a.roughness != 0) {
        m.push_back({"roughness", num(a.roughness)});
    }
    if (a.process != d.process) {
        m.push_back({"process", str(nameOf(a.process, kProcesses))});
    }
    if (!a.label.empty()) {
        m.push_back({"label", str(a.label)});
    }
    if (a.kind == AnnotationKind::FeatureControl) {
        m.push_back({"characteristic", str(nameOf(a.characteristic, kGdts))});
    }
    if (a.tolValue != 0) {
        m.push_back({"tolValue", num(a.tolValue)});
    }
    if (a.diameterZone) {
        m.push_back({"diameterZone", Value::boolean(true)});
    }
    if (a.modifier != d.modifier) {
        m.push_back({"modifier", str(nameOf(a.modifier, kModifiers))});
    }
    if (!a.datums.empty()) {
        Value::Array list;
        for (const std::string& x : a.datums) {
            list.push_back(str(x));
        }
        m.push_back({"datums", Value::array(std::move(list))});
    }
    if (a.decimals) {
        m.push_back({"decimals", num(*a.decimals)});
    }
    if (a.lineOffset) {
        m.push_back({"lineOffset", num(*a.lineOffset)});
    }
    if (!a.lastGood.empty()) {
        Value::Array list;
        for (const std::string& x : a.lastGood) {
            list.push_back(str(x));
        }
        m.push_back({"lastGood", Value::array(std::move(list))});
    }
    return withExtras(std::move(m), a.extraJson);
}

Value toJson(const Drawing& d)
{
    Value::Object fields;
    for (const auto& [k, t] : d.fields) {
        fields.push_back({k, str(t)});
    }
    Value::Array sheets;
    for (const Sheet& s : d.sheets) {
        sheets.push_back(sheetJson(s));
    }
    std::vector<Member> m{{"fields", Value::object(std::move(fields))},
                          {"id", str(d.id.value.toString())},
                          {"name", str(d.name)},
                          {"schema", Value::number(kSchema)},
                          {"sheets", Value::array(std::move(sheets))},
                          {"units", str(nameOf(d.units, kUnits))}};
    if (d.style != DimStyle{}) {
        m.push_back({"dimStyle", dimStyleJson(d.style)});
    }
    // The title block's template and the revision rows only when there are some, so a drawing without them keeps its
    // bytes (and its document its hash).
    if (d.titleBlock) {
        m.push_back({"titleBlock", toJson(*d.titleBlock)});
    }
    if (!d.revisions.empty()) {
        Value::Array rows;
        for (const Revision& r : d.revisions) {
            rows.push_back(toJson(r));
        }
        m.push_back({"revisions", Value::array(std::move(rows))});
    }
    return withExtras(std::move(m), d.extraJson);
}

Result<Drawing> readDrawing(const Value& v, const std::string& where, bool args)
{
    Reader r(v, where, args);
    if (auto ok = r.object(); !ok) {
        return tl::unexpected(ok.error());
    }
    if (auto ok = r.schema(); !ok) {
        return tl::unexpected(ok.error());
    }
    Drawing d;
    RAY_DJ_TRY(id, r.id("id"));
    RAY_DJ_TRY(name, r.text("name"));
    RAY_DJ_TRY(units, r.choice("units", kUnits, UnitSystem::Metric));
    d.id = DrawingId{*id};
    d.name = std::move(*name);
    d.units = *units;
    if (const Value* style = r.find("dimStyle")) {
        RAY_DJ_TRY(ds, readDimStyle(*style, where + " dimension style", args));
        d.style = std::move(*ds);
    }
    if (const Value* f = r.find("fields")) {
        if (!f->isObject()) {
            return r.error("fields", "must be an object of strings");
        }
        for (const Member& m : f->asObject()) {
            if (!m.value.isString()) {
                return r.error("fields", "must be an object of strings");
            }
            d.fields[m.key] = m.value.asString();
        }
    }
    const Value* sheets = r.find("sheets");
    if (sheets == nullptr || !sheets->isArray() || sheets->asArray().empty()) {
        return r.error("sheets", "must be an array of at least one sheet");
    }
    for (std::size_t i = 0; i < sheets->asArray().size(); ++i) {
        RAY_DJ_TRY(sheet, readSheet(sheets->asArray()[i], where + " sheet " + std::to_string(i + 1), args));
        d.sheets.push_back(std::move(*sheet));
    }
    if (const Value* tb = r.find("titleBlock")) {
        RAY_DJ_TRY(t, readTitleBlock(*tb, where + " title block", args));
        d.titleBlock = std::move(*t);
    }
    if (const Value* rows = r.find("revisions")) {
        if (!rows->isArray() || rows->asArray().size() > 1000) {
            return r.error("revisions", "must be an array of revision rows");
        }
        for (std::size_t i = 0; i < rows->asArray().size(); ++i) {
            RAY_DJ_TRY(row, readRevision(rows->asArray()[i], where + " revision " + std::to_string(i + 1), args));
            d.revisions.push_back(std::move(*row));
        }
    }
    d.extraJson =
        extras(v, {"dimStyle", "fields", "id", "name", "revisions", "schema", "sheets", "titleBlock", "units"});
    if (auto ok = checkDrawing(d, where, args); !ok) {
        return tl::unexpected(ok.error());
    }
    return d;
}

Status checkDrawing(const Drawing& d, const std::string& where, bool args)
{
    std::set<Uuid> ids;
    for (const Sheet& s : d.sheets) {
        if (!ids.insert(s.id.value).second) {
            return fail(where, args, "the id " + s.id.value.toString() + " is used twice");
        }
        for (const View& v : s.views) {
            if (!ids.insert(v.id.value).second) {
                return fail(where, args, "the id " + v.id.value.toString() + " is used twice");
            }
        }
        for (const View& v : s.views) {
            if (v.kind != ViewKind::Base && (!v.parent || findView(s, *v.parent) == nullptr)) {
                return fail(where, args, "the view '" + v.name + "' needs a parent view on its sheet");
            }
        }
        for (const Annotation& a : s.annotations) {
            if (!ids.insert(a.id.value).second) {
                return fail(where, args, "the id " + a.id.value.toString() + " is used twice");
            }
            if (findView(s, a.view) == nullptr) {
                return fail(where, args,
                            "the annotation " + a.id.value.toString() + " is on a view its sheet does not have (" +
                                a.view.value.toString() + ")");
            }
        }
        if (auto frames = viewFrames(s); !frames) {
            return fail(where, args, frames.error().message);
        }
    }
    return {};
}

std::vector<Member> writeDrawings(const std::shared_ptr<const DrawingSet>& set,
                                  std::vector<std::pair<Hash256, std::string>>& objects)
{
    if (!set || set->drawings.empty()) {
        return {};
    }
    Value::Array hashes;
    for (const Drawing& d : set->drawings) {
        std::string bytes = json::write(toJson(d));
        const Hash256 h = hashOf(bytes);
        hashes.push_back(str(h.hex()));
        objects.emplace_back(h, std::move(bytes));
    }
    return {{"drawings", Value::array(std::move(hashes))}};
}

Result<std::shared_ptr<const DrawingSet>> readDrawings(const Value& manifest,
                                                       const std::function<Result<std::string>(const Hash256&)>& object)
{
    const Value* list = manifest.find("drawings");
    if (list == nullptr) {
        return std::shared_ptr<const DrawingSet>();
    }
    if (!list->isArray()) {
        return fail("manifest", false, "'drawings' must be an array of hashes");
    }
    auto set = std::make_shared<DrawingSet>();
    std::set<Uuid> seen;
    for (const Value& h : list->asArray()) {
        if (!h.isString() || h.asString().size() != 64) {
            return fail("manifest", false, "'drawings' must be an array of hashes");
        }
        Hash256 hash;
        for (std::size_t i = 0; i < 64; ++i) {
            const char c = h.asString()[i];
            const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (digit < 0) {
                return fail("manifest", false, "'drawings' must be an array of hashes");
            }
            hash.bytes[i / 2] = static_cast<std::uint8_t>(hash.bytes[i / 2] * 16 + digit);
        }
        auto bytes = object(hash);
        if (!bytes) {
            Error e = bytes.error();
            e.context.push_back("while reading drawing object " + hash.hex());
            return tl::unexpected(e);
        }
        if (hashOf(*bytes) != hash) {
            return fail("drawing " + hash.hex(), false, "the object does not match its hash");
        }
        auto parsed = json::parse(*bytes);
        if (!parsed) {
            return fail("drawing " + hash.hex(), false, parsed.error().message);
        }
        RAY_DJ_TRY(d, readDrawing(*parsed, "drawing " + hash.hex(), false));
        if (!seen.insert(d->id.value).second) {
            return fail("manifest", false, "the drawing " + d->id.value.toString() + " is listed twice");
        }
        set->drawings.push_back(std::move(*d));
    }
    return std::shared_ptr<const DrawingSet>(std::move(set));
}

} // namespace ray::doc::drawingjson
