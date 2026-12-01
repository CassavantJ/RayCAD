// The "linear_pattern" and "circular_pattern" feature types (pattern_feature.h).
#include "pattern_feature.h"

#include "feature_props.h"
#include "reference_geometry.h"
#include "replicate.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <new>
#include <optional>
#include <tuple>
#include <utility>

namespace ray::doc::features {
namespace {

using json::Value;

constexpr std::size_t kMaxCopies = 1000;
constexpr double kTwoPi = 6.283185307179586476925286766559;

std::string directionSchema(std::string_view description, bool axis)
{
    std::string props =
        R"("principal":{"enum":["x","y","z"]},"datum":)" + uuidSchema() + R"(,"edge":)" + topoRefSchema();
    if (axis) {
        props += R"(,"face":)" + topoRefSchema();
    }
    return R"({"type":"object","minProperties":1,"maxProperties":1,"additionalProperties":false,"properties":{)" +
           props + R"(},"description":")" + std::string(description) + R"("})";
}

std::string countSchema(std::string_view description)
{
    return R"({"type":["number","string"],"minLength":1,"x-unit":"count","description":")" + std::string(description) +
           R"json( (a whole number, or an expression such as \"n + 1\")"})json";
}

std::string copiesSchema()
{
    return R"("features":)" +
           idListSchema("Earlier features of one body to copy (extrudes and revolves that join or cut, holes)") +
           R"(,"body":)" + uuidSchema() + R"(,"bodies":)" + idListSchema("Whole bodies to copy");
}

const std::string& linearSchema()
{
    static const std::string text =
        objectSchema(R"("direction","count","spacing")",
                     copiesSchema() + R"(,"direction":)" +
                         directionSchema("A model axis or a straight edge (from its start to its end)", false) +
                         R"(,"count":)" + countSchema("How many places along the direction, the original included") +
                         R"(,"spacing":)" + lengthSchema("Distance between neighbouring places") +
                         R"(,"reverse":{"type":"boolean","description":"Run against the direction"},"direction2":)" +
                         directionSchema("An optional second direction", false) + R"(,"count2":)" +
                         countSchema("How many places along the second direction") + R"(,"spacing2":)" +
                         lengthSchema("Distance between places along the second direction") +
                         R"(,"reverse2":{"type":"boolean","description":"Run against the second direction"})");
    return text;
}

const std::string& circularSchema()
{
    static const std::string text = objectSchema(
        R"("axis","count")",
        copiesSchema() + R"(,"axis":)" +
            directionSchema("A model axis through the origin, a straight or round edge, or a cylindrical face", true) +
            R"(,"count":)" + countSchema("How many places about the axis, the original included") + R"(,"angle":)" +
            angleSchema("The angle the places spread over; a full turn (the default) spaces them evenly") +
            R"(,"reverse":{"type":"boolean","description":"Turn against the axis"})");
    return text;
}

// A direction or an axis as stored.
struct DirRef {
    std::string principal;
    std::optional<naming::TopoRef> ref;
    std::optional<FeatureId> datum; // a datum axis (feature gap B9)
};

struct Props {
    std::vector<FeatureId> features;
    BodyId body;
    std::vector<BodyId> bodies;
    // linear
    DirRef dir, dir2;
    bool hasDir2 = false;
    Value count, spacing, count2, spacing2;
    bool reverse = false, reverse2 = false;
    // circular
    Value angle;
};

Result<DirRef> readDir(const PropsReader& r, std::string_view key, bool axis)
{
    const Value* v = r.find(key);
    const std::string field(key);
    if (v == nullptr) {
        return r.error(field, "is required");
    }
    const std::string shape = axis ? R"({"principal": "x" | "y" | "z"}, {"edge": <edge>} or {"face": <face>})"
                                   : R"({"principal": "x" | "y" | "z"} or {"edge": <straight edge>})";
    if (!v->isObject() || v->asObject().size() != 1) {
        return r.error(field, "must be " + shape);
    }
    DirRef out;
    if (const Value* p = v->find("principal")) {
        if (!p->isString() || (p->asString() != "x" && p->asString() != "y" && p->asString() != "z")) {
            return r.error(field + ".principal", "must be x, y or z");
        }
        out.principal = p->asString();
        return out;
    }
    if (const Value* d = v->find("datum")) {
        const Uuid id = d->isString() ? Uuid::fromString(d->asString()) : Uuid{};
        if (!d->isString() || id.toString() != d->asString() || id == Uuid{}) {
            return r.error(field + ".datum", "must be the id of a datum axis");
        }
        out.datum = FeatureId{id};
        return out;
    }
    for (const char* member : {"edge", "face"}) {
        const Value* e = v->find(member);
        if (e == nullptr || (!axis && std::string_view(member) == "face")) {
            continue;
        }
        auto ref = topoRefFromJson(r, *e, field + "." + member);
        if (!ref) {
            return tl::unexpected(ref.error());
        }
        const kernel::SubKind want = std::string_view(member) == "edge" ? kernel::SubKind::Edge : kernel::SubKind::Face;
        if (ref->kind != want) {
            return r.error(field + "." + member, std::string("must be a reference to ") +
                                                     (want == kernel::SubKind::Edge ? "an edge" : "a face"));
        }
        out.ref = std::move(*ref);
        return out;
    }
    return r.error(field, "must be " + shape);
}

Result<Props> parse(const Feature& f, bool strict, bool circular)
{
    const std::string where = featureLabel(f);
    auto root = PropsReader::parse(where, f.propsJson);
    if (!root) {
        return tl::unexpected(root.error());
    }
    const PropsReader r(where, *root);
    if (strict) {
        auto ok = circular ? r.onlyKeys({"angle", "axis", "bodies", "body", "count", "features", "reverse"})
                           : r.onlyKeys({"bodies", "body", "count", "count2", "direction", "direction2", "features",
                                         "reverse", "reverse2", "spacing", "spacing2"});
        if (!ok) {
            return tl::unexpected(ok.error());
        }
    }
    Props out;
    const bool hasFeatures = r.find("features") != nullptr;
    if (hasFeatures == (r.find("bodies") != nullptr)) {
        return r.error("features", "or 'bodies' must be given, not both: copy features of a body, or whole bodies");
    }
    if (hasFeatures) {
        auto ids = readIdList(r, "features");
        if (!ids) {
            return tl::unexpected(ids.error());
        }
        for (const Uuid& id : *ids) {
            out.features.push_back(FeatureId{id});
        }
        auto body = r.uuid("body", "body");
        if (!body) {
            return tl::unexpected(body.error());
        }
        out.body = BodyId{*body};
    } else {
        auto ids = readIdList(r, "bodies");
        if (!ids) {
            return tl::unexpected(ids.error());
        }
        for (const Uuid& id : *ids) {
            out.bodies.push_back(BodyId{id});
        }
    }
    auto count = r.numeric("count", "count");
    if (!count) {
        return tl::unexpected(count.error());
    }
    out.count = std::move(*count);
    auto reverse = r.optBool("reverse", "reverse", false);
    if (!reverse) {
        return tl::unexpected(reverse.error());
    }
    out.reverse = *reverse;
    if (circular) {
        auto axis = readDir(r, "axis", true);
        if (!axis) {
            return tl::unexpected(axis.error());
        }
        out.dir = std::move(*axis);
        auto angle = r.numeric("angle", "angle", Value::string("360 deg"));
        if (!angle) {
            return tl::unexpected(angle.error());
        }
        out.angle = std::move(*angle);
        return out;
    }
    auto dir = readDir(r, "direction", false);
    if (!dir) {
        return tl::unexpected(dir.error());
    }
    out.dir = std::move(*dir);
    auto spacing = r.numeric("spacing", "spacing");
    if (!spacing) {
        return tl::unexpected(spacing.error());
    }
    out.spacing = std::move(*spacing);
    out.hasDir2 = r.find("direction2") != nullptr;
    if (out.hasDir2) {
        auto dir2 = readDir(r, "direction2", false);
        if (!dir2) {
            return tl::unexpected(dir2.error());
        }
        out.dir2 = std::move(*dir2);
        auto count2 = r.numeric("count2", "count2");
        if (!count2) {
            return tl::unexpected(count2.error());
        }
        out.count2 = std::move(*count2);
        auto spacing2 = r.numeric("spacing2", "spacing2");
        if (!spacing2) {
            return tl::unexpected(spacing2.error());
        }
        out.spacing2 = std::move(*spacing2);
        auto reverse2 = r.optBool("reverse2", "reverse2", false);
        if (!reverse2) {
            return tl::unexpected(reverse2.error());
        }
        out.reverse2 = *reverse2;
    } else {
        for (const char* key : {"count2", "spacing2", "reverse2"}) {
            if (r.find(key) != nullptr) {
                return r.error(key, "needs 'direction2'");
            }
        }
    }
    return out;
}

// ---------- Geometry ----------

double snap(double v)
{
    constexpr double kExact = 1e-15;
    for (const double target : {0.0, 1.0, -1.0}) {
        if (std::fabs(v - target) < kExact) {
            return target;
        }
    }
    return v;
}

Xform translation(Vec3 t)
{
    Xform x = Xform::identity();
    x.m[3] = t.x;
    x.m[7] = t.y;
    x.m[11] = t.z;
    return x;
}

// Rotation by `angle` about the line through `o` along the unit `a`.
Xform rotation(Vec3 o, Vec3 a, double angle)
{
    const double c = snap(dmath::cos(angle));
    const double s = snap(dmath::sin(angle));
    const double t = 1.0 - c;
    const double m[3][3] = {{t * a.x * a.x + c, t * a.x * a.y - s * a.z, t * a.x * a.z + s * a.y},
                            {t * a.x * a.y + s * a.z, t * a.y * a.y + c, t * a.y * a.z - s * a.x},
                            {t * a.x * a.z - s * a.y, t * a.y * a.z + s * a.x, t * a.z * a.z + c}};
    Xform x{};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            x.m[i * 4 + j] = snap(m[i][j]);
        }
        const double ro = m[i][0] * o.x + m[i][1] * o.y + m[i][2] * o.z;
        x.m[i * 4 + 3] = (i == 0 ? o.x : i == 1 ? o.y : o.z) - ro;
    }
    return x;
}

Vec3 principalAxis(const std::string& name)
{
    return name == "x" ? Vec3{1, 0, 0} : name == "y" ? Vec3{0, 1, 0} : Vec3{0, 0, 1};
}

struct Line {
    Vec3 origin;
    Vec3 dir;
};

// A direction (`axis` false) or an axis resolved where the pattern stands.
Result<Line> resolveDir(const DirRef& d, RebuildContext& ctx, const Feature& self, const std::string& what, bool axis,
                        std::vector<std::string>& warnings)
{
    if (!d.principal.empty()) {
        return Line{Vec3{0, 0, 0}, principalAxis(d.principal)};
    }
    if (d.datum) {
        auto a = rebuildDatums(ctx, self).axis(*d.datum);
        if (!a) {
            return tl::unexpected(a.error());
        }
        return Line{a->origin, a->dir};
    }
    const naming::TopoRef& ref = *d.ref;
    Result<naming::Resolved> answer = ctx.resolver.resolve(ref, ctx.job.cancel);
    if (!answer) {
        return tl::unexpected(std::move(answer.error()));
    }
    const naming::Resolved& r = *answer;
    const char* element = ref.kind == kernel::SubKind::Edge ? "edge" : "face";
    if (!r.usable() || r.elements.empty()) {
        if (r.state == naming::ResolveState::Repaired) {
            return failed(ErrorCode::ReferenceBroken, what + ": the " + element +
                                                          " could not be found exactly; a likely "
                                                          "match was found (" +
                                                          r.reason +
                                                          "). Confirm it in the reference review, or pick it again.");
        }
        return failed(ErrorCode::ReferenceBroken, what + ": the " + element + " no longer exists" +
                                                      (r.reason.empty() ? std::string(".") : " (" + r.reason + ").") +
                                                      " Pick it again.");
    }
    if (r.state == naming::ResolveState::Split || r.state == naming::ResolveState::Merged) {
        warnings.push_back(what + ": the " + element + " changed shape since it was picked; the first piece is used.");
    }
    auto shape = ctx.shapeOf(ref.body);
    if (!shape) {
        return failed(shape.error().code, what + ": " + shape.error().message);
    }
    const kernel::SubId sub = r.elements.front();
    if (sub.kind == kernel::SubKind::Edge) {
        auto info = kernel::curveInfo(*shape, sub);
        if (!info) {
            return failed(info.error().code, what + ": " + info.error().message);
        }
        if (info->type == kernel::CurveType::Line) {
            const auto u = vunit(vsub(info->end, info->start));
            if (!u) {
                return invalid(what + ": the edge has no length.");
            }
            return Line{info->start, *u};
        }
        if (axis && info->type == kernel::CurveType::Circle) {
            const auto u = vunit(info->axis);
            if (!u) {
                return invalid(what + ": the round edge has no usable axis.");
            }
            return Line{info->center, *u};
        }
        return invalid(what + (axis ? ": the edge must be straight or round (a circle or an arc)."
                                    : ": the edge must be straight."));
    }
    auto info = kernel::surfaceInfo(*shape, sub);
    if (!info) {
        return failed(info.error().code, what + ": " + info.error().message);
    }
    if (info->type != kernel::SurfaceType::Cylinder && info->type != kernel::SurfaceType::Cone) {
        return invalid(what + ": the face must be cylindrical or conical: its axis is the pattern's axis.");
    }
    const auto u = vunit(info->axis);
    if (!u) {
        return invalid(what + ": the face has no usable axis.");
    }
    return Line{info->origin, *u};
}

Result<std::size_t> countOf(const Value& v, RebuildContext& ctx, const std::string& where, std::string_view field)
{
    auto n = evaluateNumeric(v, ctx.paramValues, Parameter::Kind::Count, where, field);
    if (!n) {
        return tl::unexpected(n.error());
    }
    const double rounded = std::nearbyint(*n);
    if (!(std::fabs(*n - rounded) < 1e-9) || rounded < 1 || rounded > static_cast<double>(kMaxCopies)) {
        return invalid(where + ": '" + std::string(field) + "' must be a whole number from 1 to " +
                       std::to_string(kMaxCopies) + ".");
    }
    return static_cast<std::size_t>(rounded);
}

class PatternType final : public IFeatureType, public ParametricType, public detail::BodyDeclaration {
public:
    explicit PatternType(bool circular) : circular_(circular) {}

    std::string_view typeName() const override { return circular_ ? kCircularPatternType : kLinearPatternType; }
    std::string_view propsSchemaJson() const override { return circular_ ? circularSchema() : linearSchema(); }
    std::string_view title() const override { return circular_ ? "Circular Pattern" : "Linear Pattern"; }

    std::vector<naming::TopoRef> references(const Feature& f) const override
    {
        auto props = parse(f, false, circular_);
        std::vector<naming::TopoRef> out;
        if (props && props->dir.ref) {
            out.push_back(*props->dir.ref);
        }
        if (props && props->hasDir2 && props->dir2.ref) {
            out.push_back(*props->dir2.ref);
        }
        return out;
    }

    std::vector<BodyId> bodiesWritten(const Feature& f) const override
    {
        auto props = parse(f, false, circular_);
        if (!props) {
            return {};
        }
        return props->features.empty() ? props->bodies : std::vector<BodyId>{props->body};
    }
    bool writesOnlyDeclared() const override { return true; }

    Status validate(const DocState& state, std::size_t, const Feature& f) const override
    {
        auto props = parse(f, true, circular_);
        if (!props) {
            return tl::unexpected(props.error());
        }
        const std::string where = featureLabel(f);
        const DocumentParams params = documentParams(state);
        std::vector<std::tuple<const Value*, Parameter::Kind, const char*>> numbers{
            {&props->count, Parameter::Kind::Count, "count"}};
        if (circular_) {
            numbers.emplace_back(&props->angle, Parameter::Kind::Angle, "angle");
        } else {
            numbers.emplace_back(&props->spacing, Parameter::Kind::Length, "spacing");
            if (props->hasDir2) {
                numbers.emplace_back(&props->count2, Parameter::Kind::Count, "count2");
                numbers.emplace_back(&props->spacing2, Parameter::Kind::Length, "spacing2");
            }
        }
        for (const auto& [value, kind, field] : numbers) {
            if (auto ok = checkNumeric(*value, params, kind, where, field); !ok) {
                return ok;
            }
        }
        for (const DirRef* d : {&props->dir, &props->dir2}) {
            if (auto ok = checkDatum(state, f, d->datum, kDatumAxisType, "datum axis"); !ok) {
                return ok;
            }
        }
        if (!props->features.empty()) {
            return checkSeeds(state, f, props->features, props->body);
        }
        for (const BodyId& b : props->bodies) {
            if (std::none_of(state.bodies.begin(), state.bodies.end(), [&](const Body& x) { return x.id == b; })) {
                return invalid(where + ": 'bodies' names body " + b.value.toString() +
                               ", which is not in the document");
            }
        }
        return {};
    }

    Result<FeatureOutput> rebuild(const Feature& f, RebuildContext& ctx) const override
    {
        try {
            return build(f, ctx);
        } catch (const std::bad_alloc&) {
            return failed(ErrorCode::Internal, featureLabel(f) + ": out of memory");
        } catch (...) {
            return failed(ErrorCode::Internal, featureLabel(f) + ": unexpected failure");
        }
    }

private:
    Result<FeatureOutput> build(const Feature& f, RebuildContext& ctx) const
    {
        const std::string where = featureLabel(f);
        auto props = parse(f, false, circular_);
        if (!props) {
            return tl::unexpected(props.error());
        }
        std::vector<std::string> notes;
        auto moves =
            circular_ ? circularMoves(*props, ctx, f, where, notes) : linearMoves(*props, ctx, f, where, notes);
        if (!moves) {
            return tl::unexpected(moves.error());
        }
        if (moves->empty()) {
            return invalid(where + ": the count is 1, so there is nothing to copy; give a count of 2 or more.");
        }
        const std::string role = circular_ ? "cpattern" : "lpattern";
        auto out = props->features.empty() ? replicateBodies(f, role, props->bodies, *moves, true, {}, ctx)
                                           : replicateFeatures(f, role, props->features, props->body, *moves, ctx);
        if (out) {
            out->warnings.insert(out->warnings.begin(), notes.begin(), notes.end());
        }
        return out;
    }

    static Result<std::vector<InstanceMove>> linearMoves(const Props& p, RebuildContext& ctx, const Feature& self,
                                                         const std::string& where, std::vector<std::string>& notes)
    {
        auto n1 = countOf(p.count, ctx, where, "count");
        if (!n1) {
            return tl::unexpected(n1.error());
        }
        auto s1 = evaluateNumeric(p.spacing, ctx.paramValues, Parameter::Kind::Length, where, "spacing");
        if (!s1) {
            return tl::unexpected(s1.error());
        }
        auto d1 = resolveDir(p.dir, ctx, self, where + ": the direction", false, notes);
        if (!d1) {
            return tl::unexpected(d1.error());
        }
        Vec3 step1 = vmul(d1->dir, *s1 * (p.reverse ? -1.0 : 1.0));
        std::size_t n2 = 1;
        Vec3 step2{};
        if (p.hasDir2) {
            auto c2 = countOf(p.count2, ctx, where, "count2");
            if (!c2) {
                return tl::unexpected(c2.error());
            }
            n2 = *c2;
            auto s2 = evaluateNumeric(p.spacing2, ctx.paramValues, Parameter::Kind::Length, where, "spacing2");
            if (!s2) {
                return tl::unexpected(s2.error());
            }
            auto d2 = resolveDir(p.dir2, ctx, self, where + ": the second direction", false, notes);
            if (!d2) {
                return tl::unexpected(d2.error());
            }
            if (std::fabs(vdot(d1->dir, d2->dir)) > 1 - 1e-9) {
                return invalid(where + ": the two directions are parallel; pick a second direction across the first.");
            }
            step2 = vmul(d2->dir, *s2 * (p.reverse2 ? -1.0 : 1.0));
        }
        if (!(std::fabs(*s1) > 1e-9) || (p.hasDir2 && n2 > 1 && !(vnorm(step2) > 1e-9))) {
            return invalid(where + ": the spacing must not be 0.");
        }
        if (*n1 * n2 - 1 > kMaxCopies) {
            return invalid(where + ": " + std::to_string(*n1 * n2 - 1) + " copies is too many (at most " +
                           std::to_string(kMaxCopies) + ").");
        }
        std::vector<InstanceMove> moves;
        for (std::size_t j = 0; j < n2; ++j) {
            for (std::size_t i = 0; i < *n1; ++i) {
                if (i == 0 && j == 0) {
                    continue;
                }
                InstanceMove m;
                m.xform = translation(vadd(vmul(step1, static_cast<double>(i)), vmul(step2, static_cast<double>(j))));
                moves.push_back(m);
            }
        }
        return moves;
    }

    static Result<std::vector<InstanceMove>> circularMoves(const Props& p, RebuildContext& ctx, const Feature& self,
                                                           const std::string& where, std::vector<std::string>& notes)
    {
        auto n = countOf(p.count, ctx, where, "count");
        if (!n) {
            return tl::unexpected(n.error());
        }
        auto angle = evaluateNumeric(p.angle, ctx.paramValues, Parameter::Kind::Angle, where, "angle");
        if (!angle) {
            return tl::unexpected(angle.error());
        }
        if (!(std::fabs(*angle) > 1e-9) || std::fabs(*angle) > kTwoPi + 1e-9) {
            return invalid(where + ": the 'angle' must be more than 0 and at most 360 degrees.");
        }
        auto axis = resolveDir(p.dir, ctx, self, where + ": the axis", true, notes);
        if (!axis) {
            return tl::unexpected(axis.error());
        }
        const bool full = std::fabs(std::fabs(*angle) - kTwoPi) < 1e-9;
        if (*n < 2) {
            return std::vector<InstanceMove>{};
        }
        double step =
            full ? kTwoPi / static_cast<double>(*n) * (*angle < 0 ? -1.0 : 1.0) : *angle / static_cast<double>(*n - 1);
        if (p.reverse) {
            step = -step;
        }
        std::vector<InstanceMove> moves;
        for (std::size_t k = 1; k < *n; ++k) {
            InstanceMove m;
            m.xform = rotation(axis->origin, axis->dir, step * static_cast<double>(k));
            moves.push_back(m);
        }
        return moves;
    }

    bool circular_;
};

} // namespace

std::unique_ptr<IFeatureType> makeLinearPatternFeatureType()
{
    return std::make_unique<PatternType>(false);
}

std::unique_ptr<IFeatureType> makeCircularPatternFeatureType()
{
    return std::make_unique<PatternType>(true);
}

std::string_view linearPatternPropsSchema()
{
    return linearSchema();
}

std::string_view circularPatternPropsSchema()
{
    return circularSchema();
}

} // namespace ray::doc::features
