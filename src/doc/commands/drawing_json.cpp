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
                                                       {"detail", ViewKind::Detail}};
constexpr std::pair<const char*, Orient> kOrients[] = {
    {"front", Orient::Front}, {"back", Orient::Back},   {"top", Orient::Top}, {"bottom", Orient::Bottom},
    {"left", Orient::Left},   {"right", Orient::Right}, {"iso", Orient::Iso}, {"custom", Orient::Custom}};
constexpr std::pair<const char*, Side> kSides[] = {
    {"right", Side::Right}, {"left", Side::Left}, {"top", Side::Top}, {"bottom", Side::Bottom}};
constexpr std::pair<const char*, UnitSystem> kUnits[] = {{"metric", UnitSystem::Metric}, {"inch", UnitSystem::Inch}};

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
    s.extraJson = extras(v, {"height", "id", "name", "orientation", "projection", "scale", "size", "views", "width"});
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
    out.extraJson =
        extras(v, {"bodies", "centreLines", "cut", "detailCentre", "detailRadius", "dir", "flip", "hidden", "id",
                   "kind", "label", "name", "orient", "parent", "position", "scale", "side", "tangent", "up"});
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
    return withExtras(std::move(m), v.extraJson);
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
    return withExtras({{"fields", Value::object(std::move(fields))},
                       {"id", str(d.id.value.toString())},
                       {"name", str(d.name)},
                       {"schema", Value::number(kSchema)},
                       {"sheets", Value::array(std::move(sheets))},
                       {"units", str(nameOf(d.units, kUnits))}},
                      d.extraJson);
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
    d.extraJson = extras(v, {"fields", "id", "name", "schema", "sheets", "units"});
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
