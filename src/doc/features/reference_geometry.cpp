// Reference geometry: point and axis references, the datum axis and datum point types, and the datum plane's modes
// (reference_geometry.h).
#include "reference_geometry.h"

#include "datum_plane_feature.h"

#include <ray/naming.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <new>
#include <utility>

namespace ray::doc::features {

using json::Value;

namespace {

constexpr double kParallel = 1e-9;

std::string brokenText(const naming::Resolved& r, const std::string& what, const char* element)
{
    if (r.state == naming::ResolveState::Repaired) {
        return what + ": the " + element + " could not be found exactly; a likely match was found (" + r.reason +
               "). Confirm it in the reference review, or pick it again.";
    }
    return what + ": the " + element + " no longer exists" +
           (r.reason.empty() ? std::string(".") : " (" + r.reason + ").") + " Pick it again.";
}

struct Element {
    kernel::Shape shape;
    kernel::SubId sub;
};

// The element a reference names where the feature stands (the first piece of a split one).
Result<Element> resolveElement(RebuildContext& ctx, const naming::TopoRef& ref, const std::string& what)
{
    const char* element = ref.kind == kernel::SubKind::Vertex ? "vertex"
                          : ref.kind == kernel::SubKind::Edge ? "edge"
                                                              : "face";
    Result<naming::Resolved> answer = ctx.resolver.resolve(ref, ctx.job.cancel);
    if (!answer) {
        return tl::unexpected(std::move(answer.error()));
    }
    if (!answer->usable() || answer->elements.empty()) {
        return failed(ErrorCode::ReferenceBroken, brokenText(*answer, what, element));
    }
    auto shape = ctx.shapeOf(ref.body);
    if (!shape) {
        return failed(shape.error().code, what + ": " + shape.error().message);
    }
    const kernel::SubId sub = answer->elements.front();
    if (sub.kind != ref.kind) {
        return failed(ErrorCode::ReferenceBroken, what + ": the " + element + " now resolves to another kind.");
    }
    return Element{*shape, sub};
}

Result<naming::TopoRef> refOfKind(const PropsReader& r, const Value& v, const std::string& field, kernel::SubKind kind,
                                  const char* noun)
{
    auto ref = topoRefFromJson(r, v, field);
    if (!ref) {
        return tl::unexpected(ref.error());
    }
    if (ref->kind != kind) {
        return r.error(field, std::string("must be a reference to ") + noun + ", not a " + subKindName(ref->kind));
    }
    return std::move(*ref);
}

Result<FeatureId> idOf(const PropsReader& r, const Value& v, const std::string& field)
{
    const Uuid id = v.isString() ? Uuid::fromString(v.asString()) : Uuid{};
    if (!v.isString() || id.toString() != v.asString() || id == Uuid{}) {
        return r.error(field, "must be a lower-case UUID other than the nil one");
    }
    return FeatureId{id};
}

Vec3 rotateAbout(Vec3 v, Vec3 axis, double angle)
{
    const double c = dmath::cos(angle), s = dmath::sin(angle);
    return vadd(vadd(vmul(v, c), vmul(vcross(axis, v), s)), vmul(axis, vdot(axis, v) * (1 - c)));
}

// A plane through `origin` with `normal`, x along `x` made square to the normal (else world X or Y projected).
kernel::Plane framed(Vec3 origin, Vec3 normal, std::optional<Vec3> x)
{
    Vec3 xd = x ? vsub(*x, vmul(normal, vdot(*x, normal))) : Vec3{};
    if (!vunit(xd)) {
        xd = vsub(Vec3{1, 0, 0}, vmul(normal, normal.x));
        if (vnorm(xd) < 0.1) {
            xd = vsub(Vec3{0, 1, 0}, vmul(normal, normal.y));
        }
    }
    return kernel::Plane{origin, normal, *vunit(xd)};
}

std::string ownSchema(std::string_view properties, std::string_view description)
{
    return R"({"type":"object","minProperties":1,"maxProperties":1,"additionalProperties":false,"properties":{)" +
           std::string(properties) + R"(},"description":")" + std::string(description) + R"("})";
}

} // namespace

// ---------- References ----------

std::string pointRefSchema()
{
    return ownSchema(R"("vertex":)" + topoRefSchema() + R"(,"datum":)" + uuidSchema() +
                         R"(,"xyz":{"type":"array","minItems":3,"maxItems":3,"items":)" + lengthSchema("Coordinate") +
                         R"(},"center":)" + topoRefSchema() + R"(,"midpoint":)" + topoRefSchema(),
                     "A vertex, a datum point, coordinates, the centre of a round edge or the middle of an edge");
}

std::string axisRefSchema()
{
    return ownSchema(R"("principal":{"enum":["x","y","z"]},"edge":)" + topoRefSchema() + R"(,"face":)" +
                         topoRefSchema() + R"(,"datum":)" + uuidSchema(),
                     "A model axis, a straight or round edge, a cylindrical or conical face, or a datum axis");
}

Result<PointRef> readPointRef(const PropsReader& r, const Value& v, const std::string& field)
{
    if (!v.isObject() || v.asObject().size() != 1) {
        return r.error(field, "must be {\"vertex\": ...}, {\"datum\": ...}, {\"xyz\": [x, y, z]}, {\"center\": "
                              "<edge>} or {\"midpoint\": <edge>}");
    }
    PointRef out;
    if (const Value* e = v.find("vertex")) {
        auto ref = refOfKind(r, *e, field + ".vertex", kernel::SubKind::Vertex, "a vertex");
        if (!ref) {
            return tl::unexpected(ref.error());
        }
        out.vertex = std::move(*ref);
    } else if (const Value* c = v.find("center")) {
        auto ref = refOfKind(r, *c, field + ".center", kernel::SubKind::Edge, "a round edge");
        if (!ref) {
            return tl::unexpected(ref.error());
        }
        out.center = std::move(*ref);
    } else if (const Value* m = v.find("midpoint")) {
        auto ref = refOfKind(r, *m, field + ".midpoint", kernel::SubKind::Edge, "an edge");
        if (!ref) {
            return tl::unexpected(ref.error());
        }
        out.midpoint = std::move(*ref);
    } else if (const Value* d = v.find("datum")) {
        auto id = idOf(r, *d, field + ".datum");
        if (!id) {
            return tl::unexpected(id.error());
        }
        out.datum = *id;
    } else if (const Value* xyz = v.find("xyz")) {
        if (!xyz->isArray() || xyz->asArray().size() != 3) {
            return r.error(field + ".xyz", "must be three coordinates");
        }
        std::array<Value, 3> coords;
        for (std::size_t i = 0; i < 3; ++i) {
            const Value& coord = xyz->asArray()[i];
            if (!coord.isNumber() && !(coord.isString() && !coord.asString().empty())) {
                return r.error(field + ".xyz", "must be numbers (mm) or expressions");
            }
            coords[i] = coord;
        }
        out.xyz = std::move(coords);
    } else {
        return r.error(field, "must be {\"vertex\": ...}, {\"datum\": ...}, {\"xyz\": [x, y, z]}, {\"center\": "
                              "<edge>} or {\"midpoint\": <edge>}");
    }
    return out;
}

Result<AxisRef> readAxisRef(const PropsReader& r, const Value& v, const std::string& field)
{
    if (!v.isObject() || v.asObject().size() != 1) {
        return r.error(field, "must be {\"principal\": \"x\" | \"y\" | \"z\"}, {\"edge\": ...}, {\"face\": ...} or "
                              "{\"datum\": ...}");
    }
    AxisRef out;
    if (const Value* p = v.find("principal")) {
        if (!p->isString() || (p->asString() != "x" && p->asString() != "y" && p->asString() != "z")) {
            return r.error(field + ".principal", "must be x, y or z");
        }
        out.principal = p->asString();
    } else if (const Value* e = v.find("edge")) {
        auto ref = refOfKind(r, *e, field + ".edge", kernel::SubKind::Edge, "an edge");
        if (!ref) {
            return tl::unexpected(ref.error());
        }
        out.edge = std::move(*ref);
    } else if (const Value* f = v.find("face")) {
        auto ref = refOfKind(r, *f, field + ".face", kernel::SubKind::Face, "a face");
        if (!ref) {
            return tl::unexpected(ref.error());
        }
        out.face = std::move(*ref);
    } else if (const Value* d = v.find("datum")) {
        auto id = idOf(r, *d, field + ".datum");
        if (!id) {
            return tl::unexpected(id.error());
        }
        out.datum = *id;
    } else {
        return r.error(field, "must be {\"principal\": \"x\" | \"y\" | \"z\"}, {\"edge\": ...}, {\"face\": ...} or "
                              "{\"datum\": ...}");
    }
    return out;
}

void appendRefs(const PointRef& p, std::vector<naming::TopoRef>& out)
{
    for (const auto* ref : {&p.vertex, &p.center, &p.midpoint}) {
        if (*ref) {
            out.push_back(**ref);
        }
    }
}

void appendRefs(const AxisRef& a, std::vector<naming::TopoRef>& out)
{
    for (const auto* ref : {&a.edge, &a.face}) {
        if (*ref) {
            out.push_back(**ref);
        }
    }
}

Status checkDatum(const DocState& state, const Feature& self, const std::optional<FeatureId>& id, std::string_view type,
                  std::string_view role)
{
    if (!id) {
        return {};
    }
    if (*id == self.id) {
        return invalid(featureLabel(self) + ": a datum cannot be based on itself.");
    }
    auto f = earlierFeature(state, self, *id, type, role);
    if (!f) {
        return tl::unexpected(f.error());
    }
    return {};
}

DatumSource rebuildDatums(RebuildContext& ctx, const Feature& self)
{
    const auto artifact = [&ctx, &self](const FeatureId& id, std::string_view type,
                                        std::string_view role) -> Result<detail::ArtifactPtr> {
        auto f = earlierFeature(ctx.state, self, id, type, role);
        if (!f) {
            return tl::unexpected(f.error());
        }
        detail::ArtifactPtr a = detail::artifactOf(ctx, id);
        if (!a) {
            return failed(ErrorCode::ReferenceBroken, featureLabel(self) + ": the " + std::string(role) + " '" +
                                                          featureLabel(**f) + "' did not build.");
        }
        return a;
    };
    DatumSource out;
    out.plane = [artifact](const FeatureId& id) -> Result<kernel::Plane> {
        auto a = artifact(id, kDatumPlaneType, "datum plane");
        if (!a) {
            return tl::unexpected(a.error());
        }
        const auto p = std::dynamic_pointer_cast<const PlaneArtifact>(*a);
        if (!p) {
            return failed(ErrorCode::Internal, "The datum plane published no plane.");
        }
        return p->plane;
    };
    out.axis = [artifact](const FeatureId& id) -> Result<AxisLine> {
        auto a = artifact(id, kDatumAxisType, "datum axis");
        if (!a) {
            return tl::unexpected(a.error());
        }
        const auto p = std::dynamic_pointer_cast<const AxisArtifact>(*a);
        if (!p) {
            return failed(ErrorCode::Internal, "The datum axis published no axis.");
        }
        return p->axis;
    };
    out.point = [artifact](const FeatureId& id) -> Result<Vec3> {
        auto a = artifact(id, kDatumPointType, "datum point");
        if (!a) {
            return tl::unexpected(a.error());
        }
        const auto p = std::dynamic_pointer_cast<const PointArtifact>(*a);
        if (!p) {
            return failed(ErrorCode::Internal, "The datum point published no point.");
        }
        return p->point;
    };
    return out;
}

Result<kernel::Plane> planeOf(const PlaneRef& ref, RebuildContext& ctx, const DatumSource& datums,
                              const std::string& what)
{
    if (!ref.principal.empty()) {
        return *principalPlane(ref.principal);
    }
    if (ref.face) {
        return facePlane(ctx, *ref.face, what);
    }
    return datums.plane(*ref.datum);
}

Result<AxisLine> axisOf(const AxisRef& ref, RebuildContext& ctx, const DatumSource& datums, const std::string& what)
{
    if (!ref.principal.empty()) {
        const Vec3 d = ref.principal == "x" ? Vec3{1, 0, 0} : ref.principal == "y" ? Vec3{0, 1, 0} : Vec3{0, 0, 1};
        return AxisLine{Vec3{0, 0, 0}, d};
    }
    if (ref.datum) {
        return datums.axis(*ref.datum);
    }
    if (ref.edge) {
        auto e = resolveElement(ctx, *ref.edge, what);
        if (!e) {
            return tl::unexpected(e.error());
        }
        auto info = kernel::curveInfo(e->shape, e->sub);
        if (!info) {
            return failed(info.error().code, what + ": " + info.error().message);
        }
        if (info->type == kernel::CurveType::Line) {
            const auto u = vunit(vsub(info->end, info->start));
            if (!u) {
                return invalid(what + ": the edge has no length.");
            }
            return AxisLine{info->start, *u};
        }
        if (info->type == kernel::CurveType::Circle) {
            const auto u = vunit(info->axis);
            if (!u) {
                return invalid(what + ": the round edge has no usable axis.");
            }
            return AxisLine{info->center, *u};
        }
        return invalid(what + ": the edge must be straight or round (a circle or an arc).");
    }
    auto e = resolveElement(ctx, *ref.face, what);
    if (!e) {
        return tl::unexpected(e.error());
    }
    auto info = kernel::surfaceInfo(e->shape, e->sub);
    if (!info) {
        return failed(info.error().code, what + ": " + info.error().message);
    }
    if (info->type != kernel::SurfaceType::Cylinder && info->type != kernel::SurfaceType::Cone) {
        return invalid(what + ": the face must be cylindrical or conical: its axis is used.");
    }
    const auto u = vunit(info->axis);
    if (!u) {
        return invalid(what + ": the face has no usable axis.");
    }
    return AxisLine{info->origin, *u};
}

Result<Vec3> pointOf(const PointRef& ref, RebuildContext& ctx, const DatumSource& datums, const std::string& what)
{
    if (ref.datum) {
        return datums.point(*ref.datum);
    }
    if (ref.xyz) {
        Vec3 p{};
        double* slots[3] = {&p.x, &p.y, &p.z};
        const char* names[3] = {"x", "y", "z"};
        for (std::size_t i = 0; i < 3; ++i) {
            auto v = evaluateNumeric((*ref.xyz)[i], ctx.paramValues, Parameter::Kind::Length, what, names[i]);
            if (!v) {
                return tl::unexpected(v.error());
            }
            *slots[i] = *v;
        }
        return p;
    }
    if (ref.vertex) {
        auto e = resolveElement(ctx, *ref.vertex, what);
        if (!e) {
            return tl::unexpected(e.error());
        }
        auto p = kernel::vertexPoint(e->shape, e->sub);
        if (!p) {
            return failed(p.error().code, what + ": " + p.error().message);
        }
        return *p;
    }
    const naming::TopoRef& edgeRef = ref.center ? *ref.center : *ref.midpoint;
    auto e = resolveElement(ctx, edgeRef, what);
    if (!e) {
        return tl::unexpected(e.error());
    }
    auto info = kernel::curveInfo(e->shape, e->sub);
    if (!info) {
        return failed(info.error().code, what + ": " + info.error().message);
    }
    if (ref.center) {
        if (info->type != kernel::CurveType::Circle) {
            return invalid(what + ": the edge must be a circle or an arc: its centre is used.");
        }
        return info->center;
    }
    if (info->type == kernel::CurveType::Line) {
        return vmul(vadd(info->start, info->end), 0.5);
    }
    if (info->type == kernel::CurveType::Circle) {
        // The middle of an arc: its start turned half way about the axis.
        const auto axis = vunit(info->axis);
        if (!axis) {
            return invalid(what + ": the round edge has no usable axis.");
        }
        if (info->closed) {
            return info->start;
        }
        const Vec3 a = vsub(info->start, info->center);
        const Vec3 b = vsub(info->end, info->center);
        double angle = std::atan2(vdot(vcross(a, b), *axis), vdot(a, b));
        if (angle <= 0) {
            angle += 6.283185307179586;
        }
        return vadd(info->center, rotateAbout(a, *axis, angle / 2));
    }
    return invalid(what + ": the middle of this kind of edge cannot be found; pick a straight or round edge.");
}

// ---------- The datum plane ----------

std::string datumPlaneSchema()
{
    return objectSchema(
        "",
        R"("mode":{"enum":["offset","angle","three_points","mid_plane","tangent"],"default":"offset",)"
        R"("description":"offset: the base moved along its normal; angle: the base turned about an axis; three_points: )"
        R"(through three points; mid_plane: half way between two planes (or bisecting them); tangent: touching a )"
        R"(cylindrical face, parallel to the base"},"base":)" +
            planeSchema() + R"(,"base2":)" + planeSchema() + R"(,"axis":)" + axisRefSchema() +
            R"(,"points":{"type":"array","minItems":3,"maxItems":3,"items":)" + pointRefSchema() + R"(},"face":)" +
            topoRefSchema() + R"(,"offset":)" + lengthSchema("Distance along the plane's normal; default 0") +
            R"(,"angle":)" + angleSchema("The angle mode's turn about the axis") +
            R"j(,"flip":{"type":"boolean","default":false,"description":"Reverse the normal (and the x direction); tangent: the other side of the cylinder"})j");
}

Result<DatumPlaneProps> parseDatumPlane(const Feature& f, bool strict)
{
    const std::string where = featureLabel(f);
    auto root = PropsReader::parse(where, f.propsJson);
    if (!root) {
        return tl::unexpected(root.error());
    }
    const PropsReader r(where, *root);
    if (strict) {
        if (auto ok = r.onlyKeys({"angle", "axis", "base", "base2", "face", "flip", "mode", "offset", "points"}); !ok) {
            return tl::unexpected(ok.error());
        }
    }
    DatumPlaneProps out;
    auto mode = r.choice("mode", "mode", {"offset", "angle", "three_points", "mid_plane", "tangent"}, "offset");
    if (!mode) {
        return tl::unexpected(mode.error());
    }
    out.mode = *mode;
    const auto needs = [&](std::string_view key) {
        return r.find(key) != nullptr;
    };
    if (out.mode != "three_points" || needs("base")) {
        auto base = readPlaneRef(r, "base", "base");
        if (!base) {
            return tl::unexpected(base.error());
        }
        out.base = std::move(*base);
    }
    if (out.mode == "mid_plane") {
        auto base2 = readPlaneRef(r, "base2", "base2");
        if (!base2) {
            return tl::unexpected(base2.error());
        }
        out.base2 = std::move(*base2);
    }
    if (out.mode == "angle") {
        const Value* axis = r.find("axis");
        if (axis == nullptr) {
            return r.error("axis", "is required for the angle mode: the line the plane turns about");
        }
        auto a = readAxisRef(r, *axis, "axis");
        if (!a) {
            return tl::unexpected(a.error());
        }
        out.axis = std::move(*a);
        auto angle = r.numeric("angle", "angle");
        if (!angle) {
            return tl::unexpected(angle.error());
        }
        out.angle = std::move(*angle);
    }
    if (out.mode == "three_points") {
        const Value* points = r.find("points");
        if (points == nullptr || !points->isArray() || points->asArray().size() != 3) {
            return r.error("points", "must list three points");
        }
        for (std::size_t i = 0; i < 3; ++i) {
            auto p = readPointRef(r, points->asArray()[i], "points[" + std::to_string(i) + "]");
            if (!p) {
                return tl::unexpected(p.error());
            }
            out.points.push_back(std::move(*p));
        }
    }
    if (out.mode == "tangent") {
        const Value* face = r.find("face");
        if (face == nullptr) {
            return r.error("face", "is required for the tangent mode: the cylindrical face to touch");
        }
        auto ref = refOfKind(r, *face, "face", kernel::SubKind::Face, "a cylindrical face");
        if (!ref) {
            return tl::unexpected(ref.error());
        }
        out.face = std::move(*ref);
    }
    auto offset = r.numeric("offset", "offset", Value::number(0.0));
    if (!offset) {
        return tl::unexpected(offset.error());
    }
    out.offset = std::move(*offset);
    auto flip = r.optBool("flip", "flip", false);
    if (!flip) {
        return tl::unexpected(flip.error());
    }
    out.flip = *flip;
    return out;
}

Result<kernel::Plane> evaluateDatumPlane(const Feature& f, RebuildContext& ctx, const DatumSource& datums)
{
    auto props = parseDatumPlane(f, false);
    if (!props) {
        return tl::unexpected(props.error());
    }
    const std::string where = featureLabel(f);
    auto offset = evaluateNumeric(props->offset, ctx.paramValues, Parameter::Kind::Length, where, "offset");
    if (!offset) {
        return tl::unexpected(offset.error());
    }
    std::optional<kernel::Plane> base;
    if (props->base) {
        auto b = planeOf(*props->base, ctx, datums, where + " (its base plane)");
        if (!b) {
            return tl::unexpected(b.error());
        }
        base = *b;
    }
    kernel::Plane plane;
    bool flipped = false; // the mode used "flip" itself
    if (props->mode == "offset") {
        plane = *base;
    } else if (props->mode == "angle") {
        auto angle = evaluateNumeric(props->angle, ctx.paramValues, Parameter::Kind::Angle, where, "angle");
        if (!angle) {
            return tl::unexpected(angle.error());
        }
        auto axis = axisOf(*props->axis, ctx, datums, where + " (its axis)");
        if (!axis) {
            return tl::unexpected(axis.error());
        }
        const Vec3 d = axis->dir;
        const auto n0 = vunit(vsub(base->normal, vmul(d, vdot(base->normal, d))));
        if (!n0) {
            return invalid(where + ": the axis is square to the base plane; pick an axis that lies in it or along it.");
        }
        plane = framed(axis->origin, *vunit(rotateAbout(*n0, d, *angle)), d);
    } else if (props->mode == "three_points") {
        std::array<Vec3, 3> p{};
        for (std::size_t i = 0; i < 3; ++i) {
            auto q = pointOf(props->points[i], ctx, datums, where + " (point " + std::to_string(i + 1) + ")");
            if (!q) {
                return tl::unexpected(q.error());
            }
            p[i] = *q;
        }
        const auto n = vunit(vcross(vsub(p[1], p[0]), vsub(p[2], p[0])));
        if (!n || vnorm(vcross(vsub(p[1], p[0]), vsub(p[2], p[0]))) < 1e-9) {
            return invalid(where + ": the three points lie on one line (or two are the same); pick points that span "
                                   "a plane.");
        }
        plane = framed(p[0], *n, vsub(p[1], p[0]));
    } else if (props->mode == "mid_plane") {
        auto other = planeOf(*props->base2, ctx, datums, where + " (its second plane)");
        if (!other) {
            return tl::unexpected(other.error());
        }
        const Vec3 n1 = base->normal, n2 = other->normal;
        const double d1 = vdot(n1, base->origin), d2 = vdot(n2, other->origin);
        const Vec3 diff = vsub(n1, n2);
        if (vnorm(diff) < kParallel) {
            // Parallel, facing the same way: half way between.
            const double d = (d1 + d2) / 2;
            plane = framed(vmul(n1, d), n1, base->xDir);
        } else {
            // The plane of points as far from one as from the other: (n1 - n2) . x = d1 - d2.
            const double len = vnorm(diff);
            const Vec3 n = vmul(diff, 1.0 / len);
            plane = framed(vmul(n, (d1 - d2) / len), n, base->xDir);
        }
    } else { // tangent
        auto e = resolveElement(ctx, *props->face, where + " (the face it touches)");
        if (!e) {
            return tl::unexpected(e.error());
        }
        auto info = kernel::surfaceInfo(e->shape, e->sub);
        if (!info) {
            return failed(info.error().code, where + ": " + info.error().message);
        }
        if (info->type != kernel::SurfaceType::Cylinder) {
            return invalid(where + ": the face must be cylindrical.");
        }
        const auto a = vunit(info->axis);
        const auto n = a ? vunit(vsub(base->normal, vmul(*a, vdot(base->normal, *a)))) : std::nullopt;
        if (!n) {
            return invalid(where + ": the base plane is square to the cylinder's axis; no plane parallel to it "
                                   "touches the cylinder.");
        }
        const Vec3 side = props->flip ? vmul(*n, -1.0) : *n;
        // The axis point nearest the base plane's origin, out to the surface on that side.
        const Vec3 c = vadd(info->origin, vmul(*a, vdot(vsub(base->origin, info->origin), *a)));
        plane = framed(vadd(c, vmul(side, info->radius)), side, base->xDir);
        flipped = true;
    }
    plane.origin = vadd(plane.origin, vmul(plane.normal, *offset));
    if (props->flip && !flipped) {
        plane.normal = vmul(plane.normal, -1.0);
        plane.xDir = vmul(plane.xDir, -1.0);
    }
    return plane;
}

// ---------- The datum axis and datum point ----------

namespace {

std::string axisSchema()
{
    return objectSchema("", R"("edge":)" + topoRefSchema() + R"(,"face":)" + topoRefSchema() +
                                R"(,"points":{"type":"array","minItems":2,"maxItems":2,"items":)" + pointRefSchema() +
                                R"(},"planes":{"type":"array","minItems":2,"maxItems":2,"items":)" + planeSchema() +
                                R"(},"flip":{"type":"boolean","default":false,"description":"Reverse the axis"})");
}

std::string pointSchema()
{
    return objectSchema("", R"("vertex":)" + topoRefSchema() + R"(,"center":)" + topoRefSchema() + R"(,"midpoint":)" +
                                topoRefSchema() + R"(,"xyz":{"type":"array","minItems":3,"maxItems":3,"items":)" +
                                lengthSchema("Coordinate") + "}");
}

struct AxisProps {
    std::optional<AxisRef> axis; // edge or face
    std::vector<PointRef> points;
    std::vector<PlaneRef> planes;
    bool flip = false;
};

Result<AxisProps> parseAxis(const Feature& f, bool strict)
{
    const std::string where = featureLabel(f);
    auto root = PropsReader::parse(where, f.propsJson);
    if (!root) {
        return tl::unexpected(root.error());
    }
    const PropsReader r(where, *root);
    if (strict) {
        if (auto ok = r.onlyKeys({"edge", "face", "flip", "planes", "points"}); !ok) {
            return tl::unexpected(ok.error());
        }
    }
    AxisProps out;
    int given = 0;
    for (const char* key : {"edge", "face", "points", "planes"}) {
        given += r.find(key) != nullptr ? 1 : 0;
    }
    if (given != 1) {
        return r.error("edge", "or 'face', 'points' or 'planes': give exactly one of them");
    }
    if (const Value* e = r.find("edge")) {
        auto a = readAxisRef(r, Value::object({json::Member{"edge", *e}}), "edge");
        if (!a) {
            return tl::unexpected(a.error());
        }
        out.axis = std::move(*a);
    } else if (const Value* fc = r.find("face")) {
        auto a = readAxisRef(r, Value::object({json::Member{"face", *fc}}), "face");
        if (!a) {
            return tl::unexpected(a.error());
        }
        out.axis = std::move(*a);
    } else if (const Value* pts = r.find("points")) {
        if (!pts->isArray() || pts->asArray().size() != 2) {
            return r.error("points", "must list two points");
        }
        for (std::size_t i = 0; i < 2; ++i) {
            auto p = readPointRef(r, pts->asArray()[i], "points[" + std::to_string(i) + "]");
            if (!p) {
                return tl::unexpected(p.error());
            }
            out.points.push_back(std::move(*p));
        }
    } else {
        const Value* pl = r.find("planes");
        if (!pl->isArray() || pl->asArray().size() != 2) {
            return r.error("planes", "must list two planes");
        }
        for (std::size_t i = 0; i < 2; ++i) {
            const Value holder = Value::object({json::Member{"p", pl->asArray()[i]}});
            auto p = readPlaneRef(r.child(holder), "p", "planes[" + std::to_string(i) + "]");
            if (!p) {
                return tl::unexpected(p.error());
            }
            out.planes.push_back(std::move(*p));
        }
    }
    auto flip = r.optBool("flip", "flip", false);
    if (!flip) {
        return tl::unexpected(flip.error());
    }
    out.flip = *flip;
    return out;
}

struct PointProps {
    PointRef point;
};

Result<PointProps> parsePoint(const Feature& f, bool strict)
{
    const std::string where = featureLabel(f);
    auto root = PropsReader::parse(where, f.propsJson);
    if (!root) {
        return tl::unexpected(root.error());
    }
    const PropsReader r(where, *root);
    if (strict) {
        if (auto ok = r.onlyKeys({"center", "midpoint", "vertex", "xyz"}); !ok) {
            return tl::unexpected(ok.error());
        }
    }
    auto p = readPointRef(r, *root, "point");
    if (!p) {
        return tl::unexpected(p.error());
    }
    return PointProps{std::move(*p)};
}

Status checkPlaneRef(const DocState& state, const Feature& self, const PlaneRef& p)
{
    return checkDatum(state, self, p.datum, kDatumPlaneType, "datum plane");
}

Status checkPointRef(const DocState& state, const Feature& self, const PointRef& p)
{
    return checkDatum(state, self, p.datum, kDatumPointType, "datum point");
}

class DatumAxisType final : public IFeatureType,
                            public ParametricType,
                            public detail::BodyDeclaration,
                            public detail::ParametersFromProps {
public:
    std::string_view typeName() const override { return kDatumAxisType; }
    std::string_view propsSchemaJson() const override { return datumAxisPropsSchema(); }
    std::string_view title() const override { return "Datum Axis"; }

    std::vector<naming::TopoRef> references(const Feature& f) const override
    {
        std::vector<naming::TopoRef> out;
        auto props = parseAxis(f, false);
        if (!props) {
            return out;
        }
        if (props->axis) {
            appendRefs(*props->axis, out);
        }
        for (const PointRef& p : props->points) {
            appendRefs(p, out);
        }
        for (const PlaneRef& p : props->planes) {
            if (p.face) {
                out.push_back(*p.face);
            }
        }
        return out;
    }
    std::vector<BodyId> bodiesWritten(const Feature&) const override { return {}; }
    bool writesOnlyDeclared() const override { return true; }

    Status validate(const DocState& state, std::size_t, const Feature& f) const override
    {
        auto props = parseAxis(f, true);
        if (!props) {
            return tl::unexpected(props.error());
        }
        for (const PointRef& p : props->points) {
            if (auto ok = checkPointRef(state, f, p); !ok) {
                return ok;
            }
        }
        for (const PlaneRef& p : props->planes) {
            if (auto ok = checkPlaneRef(state, f, p); !ok) {
                return ok;
            }
        }
        return {};
    }

    Result<FeatureOutput> rebuild(const Feature& f, RebuildContext& ctx) const override
    {
        try {
            auto axis = evaluateDatumAxis(f, ctx, rebuildDatums(ctx, f));
            if (!axis) {
                return tl::unexpected(axis.error());
            }
            auto artifact = std::make_shared<AxisArtifact>();
            artifact->axis = *axis;
            detail::publishArtifact(ctx, std::move(artifact));
            return FeatureOutput{};
        } catch (const std::bad_alloc&) {
            return failed(ErrorCode::Internal, featureLabel(f) + ": out of memory");
        } catch (...) {
            return failed(ErrorCode::Internal, featureLabel(f) + ": unexpected failure");
        }
    }
};

class DatumPointType final : public IFeatureType,
                             public ParametricType,
                             public detail::BodyDeclaration,
                             public detail::ParametersFromProps {
public:
    std::string_view typeName() const override { return kDatumPointType; }
    std::string_view propsSchemaJson() const override { return datumPointPropsSchema(); }
    std::string_view title() const override { return "Datum Point"; }

    std::vector<naming::TopoRef> references(const Feature& f) const override
    {
        std::vector<naming::TopoRef> out;
        if (auto props = parsePoint(f, false)) {
            appendRefs(props->point, out);
        }
        return out;
    }
    std::vector<BodyId> bodiesWritten(const Feature&) const override { return {}; }
    bool writesOnlyDeclared() const override { return true; }

    Status validate(const DocState& state, std::size_t, const Feature& f) const override
    {
        auto props = parsePoint(f, true);
        if (!props) {
            return tl::unexpected(props.error());
        }
        if (props->point.xyz) {
            const DocumentParams params = documentParams(state);
            for (const Value& v : *props->point.xyz) {
                if (auto ok = checkNumeric(v, params, Parameter::Kind::Length, featureLabel(f), "xyz"); !ok) {
                    return ok;
                }
            }
        }
        return {};
    }

    Result<FeatureOutput> rebuild(const Feature& f, RebuildContext& ctx) const override
    {
        try {
            auto point = evaluateDatumPoint(f, ctx, rebuildDatums(ctx, f));
            if (!point) {
                return tl::unexpected(point.error());
            }
            auto artifact = std::make_shared<PointArtifact>();
            artifact->point = *point;
            detail::publishArtifact(ctx, std::move(artifact));
            return FeatureOutput{};
        } catch (const std::bad_alloc&) {
            return failed(ErrorCode::Internal, featureLabel(f) + ": out of memory");
        } catch (...) {
            return failed(ErrorCode::Internal, featureLabel(f) + ": unexpected failure");
        }
    }
};

} // namespace

Result<AxisLine> evaluateDatumAxis(const Feature& f, RebuildContext& ctx, const DatumSource& datums)
{
    auto props = parseAxis(f, false);
    if (!props) {
        return tl::unexpected(props.error());
    }
    const std::string where = featureLabel(f);
    AxisLine axis;
    if (props->axis) {
        auto a = axisOf(*props->axis, ctx, datums, where);
        if (!a) {
            return tl::unexpected(a.error());
        }
        axis = *a;
    } else if (!props->points.empty()) {
        auto p0 = pointOf(props->points[0], ctx, datums, where + " (its first point)");
        if (!p0) {
            return tl::unexpected(p0.error());
        }
        auto p1 = pointOf(props->points[1], ctx, datums, where + " (its second point)");
        if (!p1) {
            return tl::unexpected(p1.error());
        }
        const auto d = vunit(vsub(*p1, *p0));
        if (!d || vnorm(vsub(*p1, *p0)) < 1e-9) {
            return invalid(where + ": the two points are the same; pick two different points.");
        }
        axis = AxisLine{*p0, *d};
    } else {
        auto a = planeOf(props->planes[0], ctx, datums, where + " (its first plane)");
        if (!a) {
            return tl::unexpected(a.error());
        }
        auto b = planeOf(props->planes[1], ctx, datums, where + " (its second plane)");
        if (!b) {
            return tl::unexpected(b.error());
        }
        const Vec3 cross = vcross(a->normal, b->normal);
        const auto d = vunit(cross);
        if (!d || vnorm(cross) < 1e-9) {
            return invalid(where + ": the two planes are parallel; they do not meet in a line.");
        }
        // The point of the line nearest the origin: x = (d1 (n2 x d) + d2 (d x n1)) / |n1 x n2|^2 ... with d = n1 x n2.
        const double d1 = vdot(a->normal, a->origin), d2 = vdot(b->normal, b->origin);
        const double c2 = vdot(cross, cross);
        const Vec3 p = vmul(vadd(vmul(vcross(b->normal, cross), d1), vmul(vcross(cross, a->normal), d2)), 1.0 / c2);
        axis = AxisLine{p, *d};
    }
    if (props->flip) {
        axis.dir = vmul(axis.dir, -1.0);
    }
    return axis;
}

Result<Vec3> evaluateDatumPoint(const Feature& f, RebuildContext& ctx, const DatumSource& datums)
{
    auto props = parsePoint(f, false);
    if (!props) {
        return tl::unexpected(props.error());
    }
    return pointOf(props->point, ctx, datums, featureLabel(f));
}

std::unique_ptr<IFeatureType> makeDatumAxisFeatureType()
{
    return std::make_unique<DatumAxisType>();
}

std::unique_ptr<IFeatureType> makeDatumPointFeatureType()
{
    return std::make_unique<DatumPointType>();
}

std::string_view datumAxisPropsSchema()
{
    static const std::string text = axisSchema();
    return text;
}

std::string_view datumPointPropsSchema()
{
    static const std::string text = pointSchema();
    return text;
}

} // namespace ray::doc::features
