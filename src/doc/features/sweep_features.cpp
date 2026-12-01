// The "rib", "sweep" and "loft" feature types (sweep_features.h).
#include "sweep_features.h"

#include "extrude_feature.h"
#include "feature_props.h"
#include "sketch_feature.h"

#include <ray/naming.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <map>
#include <new>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <variant>

namespace ray::doc::features {
namespace {

using json::Value;

constexpr double kTwoPi = 6.283185307179586476925286766559;

Result<std::vector<SketchEntId>> readEntityList(const PropsReader& r, std::string_view key)
{
    std::vector<SketchEntId> out;
    const Value* list = r.find(key);
    if (list == nullptr) {
        return out;
    }
    if (!list->isArray()) {
        return r.error(key, "must list sketch entity ids");
    }
    for (const Value& v : list->asArray()) {
        const Uuid id = v.isString() ? Uuid::fromString(v.asString()) : Uuid{};
        if (!v.isString() || id.toString() != v.asString() || id == Uuid{}) {
            return r.error(key, "must list sketch entity ids (lower-case UUIDs)");
        }
        out.push_back(SketchEntId{id});
    }
    return out;
}

std::string entityList(const std::string& extra)
{
    return R"({"type":"array","items":)" + uuidSchema() + R"(,"description":")" + extra + R"("})";
}

std::optional<Vec2> pointOf(const sketch::Sketch& s, const SketchEntId& id)
{
    for (const sketch::Entity& e : s.entities) {
        if (e.id == id) {
            if (const auto* p = std::get_if<sketch::Point>(&e.geom)) {
                return p->p;
            }
        }
    }
    return std::nullopt;
}

// ---------- The path of a sweep ----------

struct PathPiece {
    kernel::PathCurve curve;
    Vec3 a, b; // its ends
};

// A path piece run the other way.
void turn(PathPiece& p)
{
    std::swap(p.a, p.b);
    if (p.curve.kind == kernel::PathCurve::Kind::Arc) {
        std::swap(p.curve.pts[0], p.curve.pts[1]); // start and end; the middle point stays
    } else {
        std::reverse(p.curve.pts.begin(), p.curve.pts.end());
    }
}

// Orders `pieces` into one chain (each may be turned round); InvalidArgument when they do not make one.
Result<std::vector<kernel::PathCurve>> chain(std::vector<PathPiece> pieces, const std::string& where)
{
    if (pieces.empty()) {
        return invalid(where + ": the path has no lines, arcs or splines.");
    }
    constexpr double kJoin = 1e-6;
    const auto same = [](Vec3 p, Vec3 q) {
        return vnorm(vsub(p, q)) <= kJoin;
    };
    // Start at an end that no other piece shares (an open chain), else anywhere (a closed one).
    std::size_t first = 0;
    bool open = false;
    for (std::size_t i = 0; i < pieces.size() && !open; ++i) {
        for (const bool atA : {true, false}) {
            const Vec3 end = atA ? pieces[i].a : pieces[i].b;
            bool shared = false;
            for (std::size_t j = 0; j < pieces.size(); ++j) {
                shared = shared || (j != i && (same(end, pieces[j].a) || same(end, pieces[j].b)));
            }
            if (!shared) {
                first = i;
                open = true;
                if (!atA) {
                    turn(pieces[i]);
                }
                break;
            }
        }
    }
    std::vector<kernel::PathCurve> out{pieces[first].curve};
    Vec3 at = pieces[first].b;
    std::vector<bool> used(pieces.size(), false);
    used[first] = true;
    for (std::size_t n = 1; n < pieces.size(); ++n) {
        bool found = false;
        for (std::size_t j = 0; j < pieces.size() && !found; ++j) {
            if (used[j]) {
                continue;
            }
            PathPiece p = pieces[j];
            if (same(p.b, at)) {
                turn(p);
            }
            if (same(p.a, at)) {
                out.push_back(p.curve);
                at = p.b;
                used[j] = found = true;
            }
        }
        if (!found) {
            return invalid(where + ": the path is not one chain: its curves must meet end to end without branches "
                                   "or gaps.");
        }
    }
    return out;
}

// The pieces of a path drawn in a sketch.
Result<std::vector<PathPiece>> sketchPath(const SketchArtifact& sketch, const std::vector<SketchEntId>& only,
                                          const std::string& where)
{
    std::vector<PathPiece> out;
    const sketch::Sketch& s = sketch.solved;
    const auto world = [&](Vec2 p) {
        return planePoint(sketch.plane, p);
    };
    for (const sketch::Entity& e : s.entities) {
        if (!only.empty() ? std::find(only.begin(), only.end(), e.id) == only.end() : e.construction) {
            continue;
        }
        if (const auto* l = std::get_if<sketch::Line>(&e.geom)) {
            const auto a = pointOf(s, l->a), b = pointOf(s, l->b);
            if (a && b) {
                out.push_back({{kernel::PathCurve::Kind::Line, {world(*a), world(*b)}}, world(*a), world(*b)});
            }
        } else if (const auto* arc = std::get_if<sketch::Arc>(&e.geom)) {
            const auto c = pointOf(s, arc->center), a = pointOf(s, arc->start), b = pointOf(s, arc->end);
            if (!c || !a || !b) {
                continue;
            }
            const double r = std::hypot(a->x - c->x, a->y - c->y);
            const double a0 = std::atan2(a->y - c->y, a->x - c->x);
            double span = std::atan2(b->y - c->y, b->x - c->x) - a0;
            if (arc->ccw) {
                while (span <= 0) {
                    span += kTwoPi;
                }
            } else {
                while (span >= 0) {
                    span -= kTwoPi;
                }
            }
            const Vec2 mid{c->x + r * std::cos(a0 + span / 2), c->y + r * std::sin(a0 + span / 2)};
            out.push_back({{kernel::PathCurve::Kind::Arc, {world(*a), world(*b), world(mid)}}, world(*a), world(*b)});
        } else if (const auto* sp = std::get_if<sketch::Spline>(&e.geom)) {
            kernel::PathCurve curve{kernel::PathCurve::Kind::Bspline, {}};
            for (const SketchEntId& id : sp->controlPoints) {
                if (const auto p = pointOf(s, id)) {
                    curve.pts.push_back(world(*p));
                }
            }
            if (curve.pts.size() >= 2) {
                out.push_back({curve, curve.pts.front(), curve.pts.back()});
            }
        } else if (!only.empty() && !std::holds_alternative<sketch::Point>(e.geom)) {
            return invalid(where + ": the path may hold lines, arcs and splines only.");
        }
    }
    return out;
}

// ---------- rib ----------

const std::string& ribSchema()
{
    static const std::string text = objectSchema(
        R"("sketch","thickness","target")",
        R"("sketch":)" + uuidSchema() + R"(,"entities":)" +
            entityList("The lines of the sketch that grow into ribs; every line that is not construction when absent") +
            R"(,"thickness":)" + lengthSchema("Rib thickness") +
            R"(,"sides":{"enum":["both","first","second"],"default":"both","description":"both: centred on the )"
            R"(sketch plane; first: on the side its normal points to; second: the other side"},)"
            R"("flip":{"type":"boolean","default":false,"description":"Grow the other way from the line"},)"
            R"("direction":{"enum":["parallel","normal"],"default":"parallel","description":"parallel: the rib grows )"
            R"(from the line in the sketch plane, 'thickness' across the plane; normal: it grows square to the )"
            R"(sketch plane, 'thickness' across the line in the plane; sides: first is the side to the left of the )"
            R"(line seen down the normal"},"target":)" +
            uuidSchema());
    return text;
}

struct RibProps {
    FeatureId sketch;
    std::vector<SketchEntId> entities;
    Value thickness;
    std::string sides = "both";
    bool flip = false;
    bool normal = false; // grows square to the sketch plane (direction "normal")
    BodyId target;
};

Result<RibProps> parseRib(const Feature& f, bool strict)
{
    const std::string where = featureLabel(f);
    auto root = PropsReader::parse(where, f.propsJson);
    if (!root) {
        return tl::unexpected(root.error());
    }
    const PropsReader r(where, *root);
    if (strict) {
        if (auto ok = r.onlyKeys({"direction", "entities", "flip", "sides", "sketch", "target", "thickness"}); !ok) {
            return tl::unexpected(ok.error());
        }
    }
    RibProps out;
    auto sketch = r.uuid("sketch", "sketch");
    auto target = r.uuid("target", "target");
    auto thickness = r.numeric("thickness", "thickness");
    auto sides = r.choice("sides", "sides", {"both", "first", "second"}, "both");
    auto flip = r.optBool("flip", "flip", false);
    auto direction = r.choice("direction", "direction", {"parallel", "normal"}, "parallel");
    auto entities = readEntityList(r, "entities");
    for (const Status& st : {sketch ? Status{} : Status(tl::unexpected(sketch.error())),
                             target ? Status{} : Status(tl::unexpected(target.error())),
                             thickness ? Status{} : Status(tl::unexpected(thickness.error())),
                             sides ? Status{} : Status(tl::unexpected(sides.error())),
                             flip ? Status{} : Status(tl::unexpected(flip.error())),
                             direction ? Status{} : Status(tl::unexpected(direction.error())),
                             entities ? Status{} : Status(tl::unexpected(entities.error()))}) {
        if (!st) {
            return tl::unexpected(st.error());
        }
    }
    out.sketch = FeatureId{*sketch};
    out.target = BodyId{*target};
    out.thickness = std::move(*thickness);
    out.sides = *sides;
    out.flip = *flip;
    out.normal = *direction == "normal";
    out.entities = std::move(*entities);
    return out;
}

// Whether solid `s` of `shape` holds the point `p` (or touches it within 1e-6 mm).
bool holds(const kernel::Shape& shape, std::uint32_t s, Vec3 p)
{
    constexpr double h = 1e-6;
    auto box = kernel::makeBox(vsub(p, Vec3{h, h, h}), vadd(p, Vec3{h, h, h}));
    if (!box) {
        return false;
    }
    auto d = kernel::minDistance(shape, kernel::SubId{kernel::SubKind::Solid, s}, *box,
                                 kernel::SubId{kernel::SubKind::Solid, 0});
    return d && d->value <= 1e-7;
}

class RibType final : public IFeatureType,
                      public ParametricType,
                      public detail::BodyDeclaration,
                      public detail::ParametersFromProps {
public:
    std::string_view typeName() const override { return kRibType; }
    std::string_view propsSchemaJson() const override { return ribSchema(); }
    std::string_view title() const override { return "Rib"; }
    std::vector<naming::TopoRef> references(const Feature&) const override { return {}; }
    std::vector<BodyId> bodiesWritten(const Feature& f) const override
    {
        auto props = parseRib(f, false);
        return props ? std::vector<BodyId>{props->target} : std::vector<BodyId>{};
    }
    bool writesOnlyDeclared() const override { return true; }

    Status validate(const DocState& state, std::size_t, const Feature& f) const override
    {
        auto props = parseRib(f, true);
        if (!props) {
            return tl::unexpected(props.error());
        }
        if (auto sketch = earlierFeature(state, f, props->sketch, kSketchType, "sketch"); !sketch) {
            return tl::unexpected(sketch.error());
        }
        if (std::none_of(state.bodies.begin(), state.bodies.end(),
                         [&](const Body& b) { return b.id == props->target; })) {
            return invalid(featureLabel(f) + ": 'target' names a body that is not in the document");
        }
        return checkNumeric(props->thickness, documentParams(state), Parameter::Kind::Length, featureLabel(f),
                            "thickness");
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
    static Result<FeatureOutput> build(const Feature& f, RebuildContext& ctx)
    {
        const std::string where = featureLabel(f);
        auto props = parseRib(f, false);
        if (!props) {
            return tl::unexpected(props.error());
        }
        auto thickness =
            evaluateNumeric(props->thickness, ctx.paramValues, Parameter::Kind::Length, where, "thickness");
        if (!thickness) {
            return tl::unexpected(thickness.error());
        }
        if (!(*thickness > 1e-6)) {
            return invalid(where + ": the 'thickness' must be greater than 0.");
        }
        const Feature* sketchFeature = nullptr;
        auto artifact = sketchFor(f, ctx, props->sketch, &sketchFeature);
        if (!artifact) {
            return tl::unexpected(artifact.error());
        }
        auto start = ctx.shapeOf(props->target);
        if (!start) {
            return failed(start.error().code, where + ": the body it joins is not available: " + start.error().message);
        }
        kernel::Shape body = *start;
        naming::ElementMap map = ctx.mapOf(props->target);
        std::vector<naming::LineageEvent> lineage;
        FeatureOutput out;
        const SketchArtifact& sketch = **artifact;
        const kernel::Plane& plane = sketch.plane;
        const Vec3 n = *vunit(plane.normal);
        const Box3 box = kernel::bounds(body);
        const Vec3 centre = vmul(vadd(box.min, box.max), 0.5);
        const double reach = 2 * std::max(1.0, vnorm(vsub(box.max, box.min)));
        // The lines, in the sketch's order.
        std::vector<std::pair<SketchEntId, std::pair<Vec2, Vec2>>> lines;
        for (const sketch::Entity& e : sketch.solved.entities) {
            const bool listed =
                std::find(props->entities.begin(), props->entities.end(), e.id) != props->entities.end();
            if (props->entities.empty() ? e.construction : !listed) {
                continue;
            }
            if (const auto* l = std::get_if<sketch::Line>(&e.geom)) {
                const auto a = pointOf(sketch.solved, l->a), b = pointOf(sketch.solved, l->b);
                if (a && b) {
                    lines.push_back({e.id, {*a, *b}});
                }
            }
        }
        if (lines.empty()) {
            return invalid(where + ": the sketch '" + featureLabel(*sketchFeature) +
                           "' has no line to grow into a rib.");
        }
        double low = 0, depth = *thickness;
        if (props->sides == "both") {
            low = -*thickness / 2;
        } else if (props->sides == "second") {
            low = -*thickness;
        }
        for (const auto& [id, ends] : lines) {
            const std::string what = where + " (line " + id.value.toString() + ")";
            const Vec3 p0 = planePoint(plane, ends.first), p1 = planePoint(plane, ends.second);
            const auto u = vunit(vsub(p1, p0));
            if (!u) {
                return invalid(what + ": the line has no length.");
            }
            const Vec3 mid = vmul(vadd(p0, p1), 0.5);
            // Across the line in the sketch plane (left of it seen down the normal).
            const Vec3 across = vcross(n, *u);
            // Toward the centre of the body's box first; the other way when that never meets the body. In the sketch
            // plane, or square to it (direction "normal").
            Vec3 toward = props->normal ? n : across;
            if (vdot(vsub(centre, mid), toward) < 0) {
                toward = vmul(toward, -1.0);
            }
            struct Grown {
                kernel::SweepResult slab;
                naming::NamingOutput named;
                kernel::OpResult pieces, chosen;
            };
            const auto grow = [&](Vec3 g) -> Result<Grown> {
                // The slab: the line, out along g past the body, `thickness` across the sketch plane.
                const Vec3 y = planeYDir(plane);
                const auto local = [&](Vec3 p) {
                    const Vec3 d = vsub(p, plane.origin);
                    return Vec2{vdot(d, plane.xDir), vdot(d, y)};
                };
                const std::uint64_t tag = regionTag({id});
                // Parallel: the line out along g, extruded `thickness` across the plane. Normal: the line widened
                // `thickness` across it in the plane, extruded along g (the normal, or against it).
                const Vec3 a0 = vadd(p0, vmul(across, low)), a1 = vadd(p1, vmul(across, low));
                const Vec3 b0 = vadd(p0, vmul(across, low + depth)), b1 = vadd(p1, vmul(across, low + depth));
                const std::array<Vec2, 4> q =
                    props->normal ? std::array<Vec2, 4>{local(a0), local(a1), local(b1), local(b0)}
                                  : std::array<Vec2, 4>{local(p0), local(p1), local(vadd(p1, vmul(g, reach))),
                                                        local(vadd(p0, vmul(g, reach)))};
                kernel::ProfileLoop loop;
                loop.tag = tag;
                for (std::size_t i = 0; i < 4; ++i) {
                    loop.curves.push_back(kernel::ProfileCurve{
                        kernel::ProfileCurve::Kind::Line, {q[i], q[(i + 1) % 4]}, 0.0, false, tag + i});
                }
                kernel::Plane slabPlane = plane;
                if (!props->normal) {
                    slabPlane.origin = vadd(plane.origin, vmul(n, low));
                }
                JobContext job{ctx.job.cancel, ctx.job.progress.sub(1.0 / static_cast<double>(lines.size() + 1))};
                const double length = props->normal ? (vdot(g, n) > 0 ? reach : -reach) : depth;
                auto slab = kernel::extrude(kernel::Profile{slabPlane, {loop}}, length, 0.0, job);
                if (!slab) {
                    return failed(slab.error().code, what + ": " + slab.error().message);
                }
                naming::NamingInput slabInput{f.id, "rib", {}, nullptr, &slab->op.shape, slab->origins};
                auto slabNamed = naming::propagate(slabInput);
                if (!slabNamed) {
                    return failed(ErrorCode::Internal, what + ": naming the rib failed: " + slabNamed.error().message);
                }
                auto pieces = kernel::boolean(kernel::BoolOp::Cut, slab->op.shape, body, job);
                if (!pieces) {
                    if (pieces.error().code == ErrorCode::Cancelled) {
                        return tl::unexpected(pieces.error());
                    }
                    return invalid(what + ": the rib does not reach the body that way" +
                                   (pieces.error().message.find("whole body") != std::string::npos
                                        ? std::string(": its line lies inside the material")
                                        : std::string("; flip it")) +
                                   ".");
                }
                // The piece that starts at the line: it holds a point just off the line's middle, in the slab's middle.
                const Vec3 probe = vadd(vadd(mid, vmul(g, 1e-3)), vmul(props->normal ? across : n, low + depth / 2));
                std::vector<std::uint32_t> keep;
                for (std::uint32_t s = 0; s < pieces->shape.count(kernel::SubKind::Solid); ++s) {
                    if (holds(pieces->shape, s, probe)) {
                        keep.push_back(s);
                    }
                }
                if (keep.empty()) {
                    return invalid(what +
                                   ": the line lies in the material; draw it where the rib starts, in free space.");
                }
                auto chosen = kernel::selectSolids(pieces->shape, keep);
                if (!chosen) {
                    return failed(chosen.error().code, what + ": " + chosen.error().message);
                }
                const Box3 kept = kernel::bounds(chosen->shape);
                const double far = std::max({vdot(vsub(kept.min, mid), g), vdot(vsub(kept.max, mid), g)});
                if (far > reach * 0.9) {
                    return invalid(what + ": the rib does not meet the body that way; flip it.");
                }
                return Grown{std::move(*slab), std::move(*slabNamed), std::move(*pieces), std::move(*chosen)};
            };
            Result<Grown> grown = grow(props->flip ? vmul(toward, -1.0) : toward);
            if (!grown && !props->flip && grown.error().code == ErrorCode::InvalidArgument) {
                if (auto other = grow(vmul(toward, -1.0))) {
                    grown = std::move(other);
                }
            }
            if (!grown) {
                return tl::unexpected(grown.error());
            }
            const kernel::SweepResult* slab = &grown->slab;
            const naming::NamingOutput* slabNamed = &grown->named;
            const kernel::OpResult* pieces = &grown->pieces;
            const kernel::OpResult* chosen = &grown->chosen;
            JobContext job{ctx.job.cancel, ctx.job.progress.sub(1.0 / static_cast<double>(lines.size() + 1))};
            // Name the piece through the cut and the selection, then join it.
            const std::array<const naming::ElementMap*, 2> cutMaps{&slabNamed->map, &map};
            const std::array<const kernel::Shape*, 2> cutShapes{&slab->op.shape, &body};
            naming::NamingInput cutInput{
                f.id, "rib", cutMaps, &pieces->history, &pieces->shape, {}, std::span(cutShapes)};
            auto cutNamed = naming::propagate(cutInput);
            if (!cutNamed) {
                return failed(ErrorCode::Internal, what + ": naming the rib failed: " + cutNamed.error().message);
            }
            const std::array<const naming::ElementMap*, 1> selMaps{&cutNamed->map};
            const std::array<const kernel::Shape*, 1> selShapes{&pieces->shape};
            naming::NamingInput selInput{
                f.id, "rib", selMaps, &chosen->history, &chosen->shape, {}, std::span(selShapes)};
            auto selNamed = naming::propagate(selInput);
            if (!selNamed) {
                return failed(ErrorCode::Internal, what + ": naming the rib failed: " + selNamed.error().message);
            }
            auto joined = kernel::boolean(kernel::BoolOp::Union, body, chosen->shape, job);
            if (!joined) {
                if (joined.error().code == ErrorCode::Cancelled) {
                    return tl::unexpected(joined.error());
                }
                return failed(joined.error().code, what + ": " + joined.error().message);
            }
            for (const std::string& w : joined->warnings) {
                out.warnings.push_back(what + ": " + w);
            }
            const std::array<const naming::ElementMap*, 2> maps{&map, &selNamed->map};
            const std::array<const kernel::Shape*, 2> shapes{&body, &chosen->shape};
            naming::NamingInput input{f.id, "rib", maps, &joined->history, &joined->shape, {}, std::span(shapes)};
            auto named = naming::propagate(input);
            if (!named) {
                return failed(ErrorCode::Internal, what + ": naming the result failed: " + named.error().message);
            }
            body = joined->shape;
            map = std::move(named->map);
            lineage.insert(lineage.end(), named->lineage.begin(), named->lineage.end());
        }
        ctx.job.progress.set(1.0);
        out.bodies.push_back(BodyUpdate{props->target, body, std::move(map), std::move(lineage)});
        return out;
    }
};

// ---------- sweep ----------

const std::string& sweepSchema()
{
    static const std::string text = objectSchema(
        R"("sketch","path","operation","target")",
        R"("sketch":)" + uuidSchema() + R"(,"regions":)" + regionsSchema() +
            R"(,"path":{"type":"object","minProperties":1,"maxProperties":2,"additionalProperties":false,)"
            R"("properties":{"sketch":)" +
            uuidSchema() + R"(,"entities":)" +
            entityList("The path's curves; all that are not construction when absent") +
            R"(,"edges":{"type":"array","minItems":1,"items":)" + topoRefSchema() +
            R"(}},"description":"A sketch's lines, arcs and splines, or model edges, end to end"},"twist":)" +
            angleSchema("The profile turns this much about a straight path from its start to its end") +
            R"(,"guide":{"type":"object","minProperties":1,"maxProperties":2,"additionalProperties":false,)"
            R"("properties":{"sketch":)" +
            uuidSchema() + R"(,"entities":)" +
            entityList("The guide's curves; all that are not construction when absent") +
            R"(,"edges":{"type":"array","minItems":1,"items":)" + topoRefSchema() +
            R"(}},"description":"A guide curve, as the path: the profile's outline follows it, scaled as it goes; it )"
            R"(starts on the outline. Not with a twist, nor with a profile with holes"},"operation":)" +
            operationSchema() + R"(,"target":)" + uuidSchema());
    return text;
}

// Curves of a sketch (some or all of them), or model edges: a sweep's path, or its guide.
struct CurveSource {
    std::optional<FeatureId> sketch;
    std::vector<SketchEntId> entities;
    std::vector<naming::TopoRef> edges;
};

struct SweepProps {
    SweepCommon common;
    std::optional<FeatureId> pathSketch;
    std::vector<SketchEntId> pathEntities;
    std::vector<naming::TopoRef> pathEdges;
    std::optional<Value> twist;       // an angle
    std::optional<CurveSource> guide; // a guide curve
};

Result<CurveSource> readCurveSource(const PropsReader& r, const Value* v, const std::string& key)
{
    if (v == nullptr || !v->isObject()) {
        return r.error(key, "must be {\"sketch\": \"<sketch id>\"} or {\"edges\": [<edge>, ...]}");
    }
    CurveSource out;
    const PropsReader p = r.child(*v);
    if (v->find("sketch") != nullptr) {
        auto id = p.uuid("sketch", key + ".sketch");
        if (!id) {
            return tl::unexpected(id.error());
        }
        out.sketch = FeatureId{*id};
        auto entities = readEntityList(p, "entities");
        if (!entities) {
            return tl::unexpected(entities.error());
        }
        out.entities = std::move(*entities);
    } else if (const Value* edges = v->find("edges"); edges != nullptr && edges->isArray()) {
        for (std::size_t i = 0; i < edges->asArray().size(); ++i) {
            auto ref = topoRefFromJson(r, edges->asArray()[i], key + ".edges[" + std::to_string(i) + "]");
            if (!ref) {
                return tl::unexpected(ref.error());
            }
            if (ref->kind != kernel::SubKind::Edge) {
                return r.error(key + ".edges", "must list edges");
            }
            out.edges.push_back(std::move(*ref));
        }
        if (out.edges.empty()) {
            return r.error(key + ".edges", "must list at least one edge");
        }
    } else {
        return r.error(key, "must be {\"sketch\": \"<sketch id>\"} or {\"edges\": [<edge>, ...]}");
    }
    return out;
}

Result<SweepProps> parseSweep(const Feature& f, bool strict)
{
    const std::string where = featureLabel(f);
    auto root = PropsReader::parse(where, f.propsJson);
    if (!root) {
        return tl::unexpected(root.error());
    }
    const PropsReader r(where, *root);
    if (strict) {
        if (auto ok = r.onlyKeys({"guide", "operation", "path", "regions", "sketch", "target", "twist"}); !ok) {
            return tl::unexpected(ok.error());
        }
    }
    SweepProps out;
    auto common = readSweepCommon(r);
    if (!common) {
        return tl::unexpected(common.error());
    }
    out.common = std::move(*common);
    auto path = readCurveSource(r, r.find("path"), "path");
    if (!path) {
        return tl::unexpected(path.error());
    }
    out.pathSketch = path->sketch;
    out.pathEntities = std::move(path->entities);
    out.pathEdges = std::move(path->edges);
    if (r.find("twist") != nullptr) {
        auto twist = r.numeric("twist", "twist");
        if (!twist) {
            return tl::unexpected(twist.error());
        }
        out.twist = std::move(*twist);
    }
    if (const Value* guide = r.find("guide")) {
        auto source = readCurveSource(r, guide, "guide");
        if (!source) {
            return tl::unexpected(source.error());
        }
        out.guide = std::move(*source);
    }
    if (out.twist && out.guide) {
        return r.error("guide", "does not go with 'twist': a sweep takes a twist or a guide");
    }
    return out;
}

// A chain of curves run the other way.
std::vector<kernel::PathCurve> reversed(std::vector<kernel::PathCurve> curves)
{
    std::reverse(curves.begin(), curves.end());
    for (kernel::PathCurve& c : curves) {
        if (c.kind == kernel::PathCurve::Kind::Arc) {
            std::swap(c.pts[0], c.pts[1]);
        } else {
            std::reverse(c.pts.begin(), c.pts.end());
        }
    }
    return curves;
}

// The pieces of a path of model edges (lines and arcs).
Result<std::vector<PathPiece>> edgePath(RebuildContext& ctx, const std::vector<naming::TopoRef>& refs,
                                        const std::string& where)
{
    std::vector<PathPiece> out;
    for (std::size_t i = 0; i < refs.size(); ++i) {
        const std::string what = where + ": path edge " + std::to_string(i + 1);
        Result<naming::Resolved> answer = ctx.resolver.resolve(refs[i], ctx.job.cancel);
        if (!answer) {
            return tl::unexpected(std::move(answer.error()));
        }
        if (!answer->usable() || answer->elements.empty()) {
            return failed(ErrorCode::ReferenceBroken,
                          what + (answer->state == naming::ResolveState::Repaired
                                      ? " could not be found exactly; confirm the likely match in the reference "
                                        "review, or pick it again."
                                      : " no longer exists; pick it again."));
        }
        auto shape = ctx.shapeOf(refs[i].body);
        if (!shape) {
            return failed(shape.error().code, what + ": " + shape.error().message);
        }
        for (const kernel::SubId& sub : answer->elements) {
            auto c = kernel::curveInfo(*shape, sub);
            if (!c) {
                return failed(c.error().code, what + ": " + c.error().message);
            }
            if (c->type == kernel::CurveType::Line) {
                out.push_back({{kernel::PathCurve::Kind::Line, {c->start, c->end}}, c->start, c->end});
            } else if (c->type == kernel::CurveType::Circle && !c->closed) {
                const auto axis = vunit(c->axis);
                if (!axis) {
                    return invalid(what + ": the arc has no usable axis.");
                }
                const Vec3 a = vsub(c->start, c->center), b = vsub(c->end, c->center);
                double angle = std::atan2(vdot(vcross(a, b), *axis), vdot(a, b));
                if (angle <= 0) {
                    angle += kTwoPi;
                }
                const double cs = std::cos(angle / 2), sn = std::sin(angle / 2);
                const Vec3 m =
                    vadd(vadd(vmul(a, cs), vmul(vcross(*axis, a), sn)), vmul(*axis, vdot(*axis, a) * (1 - cs)));
                out.push_back(
                    {{kernel::PathCurve::Kind::Arc, {c->start, c->end, vadd(c->center, m)}}, c->start, c->end});
            } else {
                return invalid(what + ": only straight edges and arcs can make a path.");
            }
        }
    }
    return out;
}

class SweepType final : public IFeatureType,
                        public ParametricType,
                        public detail::BodyDeclaration,
                        public detail::ParametersFromProps {
public:
    std::string_view typeName() const override { return kSweepType; }
    std::string_view propsSchemaJson() const override { return sweepSchema(); }
    std::string_view title() const override { return "Sweep"; }
    std::vector<naming::TopoRef> references(const Feature& f) const override
    {
        auto props = parseSweep(f, false);
        if (!props) {
            return {};
        }
        std::vector<naming::TopoRef> out = props->pathEdges;
        if (props->guide) {
            out.insert(out.end(), props->guide->edges.begin(), props->guide->edges.end());
        }
        return out;
    }
    std::vector<BodyId> bodiesWritten(const Feature& f) const override
    {
        auto props = parseSweep(f, false);
        return props ? std::vector<BodyId>{props->common.target} : std::vector<BodyId>{};
    }
    bool writesOnlyDeclared() const override { return true; }
    std::vector<BodyId> createdBodies(const Feature& f) const override
    {
        auto props = parseSweep(f, false);
        return props && props->common.operation == "new" ? std::vector<BodyId>{props->common.target}
                                                         : std::vector<BodyId>{};
    }

    Status validate(const DocState& state, std::size_t index, const Feature& f) const override
    {
        auto props = parseSweep(f, true);
        if (!props) {
            return tl::unexpected(props.error());
        }
        if (props->pathSketch) {
            if (auto s = earlierFeature(state, f, *props->pathSketch, kSketchType, "path sketch"); !s) {
                return tl::unexpected(s.error());
            }
        }
        if (props->guide && props->guide->sketch) {
            if (auto s = earlierFeature(state, f, *props->guide->sketch, kSketchType, "guide sketch"); !s) {
                return tl::unexpected(s.error());
            }
        }
        if (props->twist) {
            if (auto ok = checkNumeric(*props->twist, documentParams(state), Parameter::Kind::Angle, featureLabel(f),
                                       "twist");
                !ok) {
                return ok;
            }
        }
        return validateSweepCommon(state, index, f, props->common);
    }

    Result<FeatureOutput> rebuild(const Feature& f, RebuildContext& ctx) const override
    {
        try {
            const std::string where = featureLabel(f);
            auto props = parseSweep(f, false);
            if (!props) {
                return tl::unexpected(props.error());
            }
            const Feature* sketchFeature = nullptr;
            auto artifact = sketchFor(f, ctx, props->common.sketch, &sketchFeature);
            if (!artifact) {
                return tl::unexpected(artifact.error());
            }
            auto regions = selectRegions(**artifact, props->common, where, featureLabel(*sketchFeature));
            if (!regions) {
                return tl::unexpected(regions.error());
            }
            Result<std::vector<PathPiece>> pieces = std::vector<PathPiece>{};
            if (props->pathSketch) {
                auto path = sketchFor(f, ctx, *props->pathSketch, nullptr);
                if (!path) {
                    return tl::unexpected(path.error());
                }
                pieces = sketchPath(**path, props->pathEntities, where);
            } else {
                pieces = edgePath(ctx, props->pathEdges, where);
            }
            if (!pieces) {
                return tl::unexpected(pieces.error());
            }
            auto path = chain(std::move(*pieces), where);
            if (!path) {
                return tl::unexpected(path.error());
            }
            std::vector<kernel::ProfileLoop> loops;
            for (const auto& region : *regions) {
                loops.insert(loops.end(), region.begin(), region.end());
            }
            const Xform placement =
                naming::sweepPlacement((*artifact)->plane, std::span<const kernel::ProfileLoop>(loops));
            const std::vector<kernel::PathCurve> curves = std::move(*path);
            kernel::SweepOptions options;
            if (props->twist) {
                auto twist = evaluateNumeric(*props->twist, ctx.paramValues, Parameter::Kind::Angle, where, "twist");
                if (!twist) {
                    return tl::unexpected(twist.error());
                }
                options.twist = *twist;
            }
            if (props->guide) {
                Result<std::vector<PathPiece>> guidePieces = std::vector<PathPiece>{};
                if (props->guide->sketch) {
                    auto guideSketch = sketchFor(f, ctx, *props->guide->sketch, nullptr);
                    if (!guideSketch) {
                        return tl::unexpected(guideSketch.error());
                    }
                    guidePieces = sketchPath(**guideSketch, props->guide->entities, where + ": the guide");
                } else {
                    guidePieces = edgePath(ctx, props->guide->edges, where + ": the guide");
                }
                if (!guidePieces) {
                    return tl::unexpected(guidePieces.error());
                }
                auto guide = chain(std::move(*guidePieces), where + ": the guide");
                if (!guide) {
                    return tl::unexpected(guide.error());
                }
                // It runs the path's way: from the end nearer the path's start.
                const Vec3 start = curves.front().pts.front();
                const Vec3 g0 = guide->front().pts.front();
                const kernel::PathCurve& last = guide->back();
                const Vec3 g1 = last.kind == kernel::PathCurve::Kind::Arc ? last.pts[1] : last.pts.back();
                options.guide =
                    vnorm(vsub(g1, start)) < vnorm(vsub(g0, start)) ? reversed(std::move(*guide)) : std::move(*guide);
            }
            return buildSweep(
                f, ctx, props->common, (*artifact)->plane, *regions, "sweep",
                [&](const kernel::Profile& profile, JobContext& job) {
                    return kernel::sweep(profile, curves, options, job);
                },
                placement);
        } catch (const std::bad_alloc&) {
            return failed(ErrorCode::Internal, featureLabel(f) + ": out of memory");
        } catch (...) {
            return failed(ErrorCode::Internal, featureLabel(f) + ": unexpected failure");
        }
    }
};

// ---------- loft ----------

const std::string& loftSchema()
{
    static const std::string text = objectSchema(
        R"("sections","operation","target")",
        R"("sections":{"type":"array","minItems":2,"items":{"type":"object","additionalProperties":false,)"
        R"("required":["sketch"],"properties":{"sketch":)" +
            uuidSchema() + R"(,"region":)" +
            entityList("The entities of the region's outline; the sketch's only region when absent") +
            R"(}},"description":"The sections in order, each a closed region of a sketch"},)"
            R"("ruled":{"type":"boolean","default":false,"description":"Straight between sections instead of )"
            R"(smooth"},"operation":)" +
            operationSchema() + R"(,"target":)" + uuidSchema());
    return text;
}

struct Section {
    FeatureId sketch;
    std::vector<SketchEntId> region;
};

struct LoftProps {
    std::vector<Section> sections;
    bool ruled = false;
    SweepCommon common; // the first section as the sweep's sketch and region
};

Result<LoftProps> parseLoft(const Feature& f, bool strict)
{
    const std::string where = featureLabel(f);
    auto root = PropsReader::parse(where, f.propsJson);
    if (!root) {
        return tl::unexpected(root.error());
    }
    const PropsReader r(where, *root);
    if (strict) {
        if (auto ok = r.onlyKeys({"operation", "ruled", "sections", "target"}); !ok) {
            return tl::unexpected(ok.error());
        }
    }
    LoftProps out;
    const Value* sections = r.find("sections");
    if (sections == nullptr || !sections->isArray() || sections->asArray().size() < 2) {
        return r.error("sections", "must list two sections or more");
    }
    for (std::size_t i = 0; i < sections->asArray().size(); ++i) {
        const Value& s = sections->asArray()[i];
        if (!s.isObject()) {
            return r.error("sections", "must list {\"sketch\": ..., \"region\"?: [...]} objects");
        }
        const PropsReader sr = r.child(s);
        auto id = sr.uuid("sketch", "sections[" + std::to_string(i) + "].sketch");
        if (!id) {
            return tl::unexpected(id.error());
        }
        auto region = readEntityList(sr, "region");
        if (!region) {
            return tl::unexpected(region.error());
        }
        out.sections.push_back(Section{FeatureId{*id}, std::move(*region)});
    }
    auto ruled = r.optBool("ruled", "ruled", false);
    if (!ruled) {
        return tl::unexpected(ruled.error());
    }
    out.ruled = *ruled;
    // The sweep-common fields: the operation and target as written, the first section as the sketch.
    auto operation = r.choice("operation", "operation", {"new", "join", "cut", "intersect"}, std::nullopt);
    auto target = r.uuid("target", "target");
    if (!operation || !target) {
        return tl::unexpected(!operation ? operation.error() : target.error());
    }
    out.common.sketch = out.sections.front().sketch;
    if (!out.sections.front().region.empty()) {
        out.common.regions = std::vector<std::vector<SketchEntId>>{out.sections.front().region};
    }
    out.common.operation = *operation;
    out.common.target = BodyId{*target};
    return out;
}

class LoftType final : public IFeatureType,
                       public ParametricType,
                       public detail::BodyDeclaration,
                       public detail::ParametersFromProps {
public:
    std::string_view typeName() const override { return kLoftType; }
    std::string_view propsSchemaJson() const override { return loftSchema(); }
    std::string_view title() const override { return "Loft"; }
    std::vector<naming::TopoRef> references(const Feature&) const override { return {}; }
    std::vector<BodyId> bodiesWritten(const Feature& f) const override
    {
        auto props = parseLoft(f, false);
        return props ? std::vector<BodyId>{props->common.target} : std::vector<BodyId>{};
    }
    bool writesOnlyDeclared() const override { return true; }
    std::vector<BodyId> createdBodies(const Feature& f) const override
    {
        auto props = parseLoft(f, false);
        return props && props->common.operation == "new" ? std::vector<BodyId>{props->common.target}
                                                         : std::vector<BodyId>{};
    }

    Status validate(const DocState& state, std::size_t index, const Feature& f) const override
    {
        auto props = parseLoft(f, true);
        if (!props) {
            return tl::unexpected(props.error());
        }
        for (std::size_t i = 1; i < props->sections.size(); ++i) {
            if (auto s = earlierFeature(state, f, props->sections[i].sketch, kSketchType, "section sketch"); !s) {
                return tl::unexpected(s.error());
            }
        }
        return validateSweepCommon(state, index, f, props->common);
    }

    Result<FeatureOutput> rebuild(const Feature& f, RebuildContext& ctx) const override
    {
        try {
            const std::string where = featureLabel(f);
            auto props = parseLoft(f, false);
            if (!props) {
                return tl::unexpected(props.error());
            }
            std::vector<kernel::Profile> sections;
            std::vector<std::vector<kernel::ProfileLoop>> firstRegions;
            kernel::Plane firstPlane;
            for (std::size_t i = 0; i < props->sections.size(); ++i) {
                const Section& s = props->sections[i];
                const Feature* sketchFeature = nullptr;
                auto artifact = sketchFor(f, ctx, s.sketch, &sketchFeature);
                if (!artifact) {
                    return tl::unexpected(artifact.error());
                }
                SweepCommon pick = props->common;
                pick.sketch = s.sketch;
                pick.regions = s.region.empty() ? std::nullopt
                                                : std::optional<std::vector<std::vector<SketchEntId>>>(
                                                      std::vector<std::vector<SketchEntId>>{s.region});
                auto regions = selectRegions(**artifact, pick, where, featureLabel(*sketchFeature));
                if (!regions) {
                    return tl::unexpected(regions.error());
                }
                if (regions->size() != 1) {
                    return invalid(where + ": section " + std::to_string(i + 1) + " ('" + featureLabel(*sketchFeature) +
                                   "') has " + std::to_string(regions->size()) +
                                   " regions; pick the one the loft goes through.");
                }
                sections.push_back(kernel::Profile{(*artifact)->plane, regions->front()});
                if (i == 0) {
                    firstRegions = *regions;
                    firstPlane = (*artifact)->plane;
                }
            }
            const bool ruled = props->ruled;
            std::vector<kernel::ProfileLoop> loops;
            for (const auto& region : firstRegions) {
                loops.insert(loops.end(), region.begin(), region.end());
            }
            // Placed by its first section, as an extrude is by its profile (naming.h NamingInput::placement).
            const Xform placement = naming::sweepPlacement(firstPlane, std::span<const kernel::ProfileLoop>(loops));
            return buildSweep(
                f, ctx, props->common, firstPlane, firstRegions, "loft",
                [&](const kernel::Profile& profile, JobContext& job) {
                    std::vector<kernel::Profile> all = sections;
                    all.front() = profile;
                    return kernel::loft(all, ruled, job);
                },
                placement);
        } catch (const std::bad_alloc&) {
            return failed(ErrorCode::Internal, featureLabel(f) + ": out of memory");
        } catch (...) {
            return failed(ErrorCode::Internal, featureLabel(f) + ": unexpected failure");
        }
    }
};

} // namespace

std::unique_ptr<IFeatureType> makeRibFeatureType()
{
    return std::make_unique<RibType>();
}
std::unique_ptr<IFeatureType> makeSweepFeatureType()
{
    return std::make_unique<SweepType>();
}
std::unique_ptr<IFeatureType> makeLoftFeatureType()
{
    return std::make_unique<LoftType>();
}
std::string_view ribPropsSchema()
{
    return ribSchema();
}
std::string_view sweepPropsSchema()
{
    return sweepSchema();
}
std::string_view loftPropsSchema()
{
    return loftSchema();
}

} // namespace ray::doc::features
