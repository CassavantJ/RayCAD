// The "extrude" feature type and the sweep code it shares with "revolve" (extrude_feature.h).
#include "extrude_feature.h"

#include "reference_geometry.h"
#include "sketch_json.h"

#include <ray/naming.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <iterator>
#include <map>
#include <new>
#include <numbers>
#include <set>
#include <span>
#include <utility>

namespace ray::doc::features {

using json::Value;

namespace {

const std::string& schema()
{
    static const std::string text = [] {
        std::string s = objectSchema(
            R"("sketch","operation","target")",
            R"("sketch":)" + uuidSchema() + R"(,"regions":)" + regionsSchema() +
                R"(,"extent":{"enum":["distance","through_all","up_to_face","up_to_next","up_to_vertex",)"
                R"("offset_from_face"],"default":"distance","description":"distance: as long as 'distance'; )"
                R"(through_all: through the whole target body, worked out again at every rebuild (cut, join and )"
                R"(intersect only); up_to_face: to the planar or cylindrical face 'to' (its surface extended); )"
                R"(up_to_next: to where the target's material )"
                R"(next ends (cut) or begins (join); up_to_vertex: to the plane through the vertex 'to' square to )"
                R"(the direction; offset_from_face: 'offset' short of the planar or cylindrical face 'to'"},"to":)" +
                topoRefSchema() + R"(,"offset":)" +
                lengthSchema("offset_from_face: how far short of the face the extrusion ends (negative: past it)") +
                R"(,"distance2":)" +
                lengthSchema("Distance on the other side of the sketch as well (two directions), for the extent "
                             "distance") +
                R"(,"distance":)" + lengthSchema("Extrusion length, for the extent distance") +
                R"(,"direction":{"enum":["normal","reverse"],"default":"normal","description":"Along the sketch )"
                R"(normal or against it"},"symmetric":{"type":"boolean","default":false,"description":"Half the )"
                R"(distance to each side of the sketch; through_all: through the body on both sides"},"draft":)" +
                angleSchema("Draft angle; positive tapers inwards; default 0") + R"(,"operation":)" +
                operationSchema() + R"(,"target":)" + uuidSchema());
        // 'distance' is required unless the extent is through_all.
        s.pop_back();
        s += R"(,"anyOf":[{"required":["distance"]},{"required":["extent"],"properties":{"extent":)"
             R"({"enum":["through_all","up_to_face","up_to_next","up_to_vertex","offset_from_face"]}}}]})";
        return s;
    }();
    return text;
}

struct ExtrudeProps {
    SweepCommon common;
    std::string extent = "distance";   // feature gap B9: and the "up to" extents
    std::optional<naming::TopoRef> to; // up_to_face, offset_from_face (a face), up_to_vertex (a vertex)
    Value offset;                      // offset_from_face
    std::optional<Value> distance2;    // two directions
    bool throughAll = false;           // "extent": "through_all"
    Value distance;                    // unused when throughAll
    bool reverse = false;
    bool symmetric = false;
    Value draft;
};

Result<ExtrudeProps> parse(const Feature& f, bool strict)
{
    const std::string where = featureLabel(f);
    auto root = PropsReader::parse(where, f.propsJson);
    if (!root) {
        return tl::unexpected(root.error());
    }
    const PropsReader r(where, *root);
    if (strict) {
        if (auto ok = r.onlyKeys({"direction", "distance", "distance2", "draft", "extent", "offset", "operation",
                                  "regions", "sketch", "symmetric", "target", "to"});
            !ok) {
            return tl::unexpected(ok.error());
        }
    }
    ExtrudeProps out;
    auto common = readSweepCommon(r);
    if (!common) {
        return tl::unexpected(common.error());
    }
    out.common = std::move(*common);
    // A feature without "extent" (every one made before it existed) is a distance extrude.
    auto extent = r.choice("extent", "extent",
                           {"distance", "through_all", "up_to_face", "up_to_next", "up_to_vertex", "offset_from_face"},
                           "distance");
    if (!extent) {
        return tl::unexpected(extent.error());
    }
    out.extent = *extent;
    out.throughAll = *extent == "through_all";
    const bool byDistance = *extent == "distance";
    if (*extent == "up_to_face" || *extent == "offset_from_face" || *extent == "up_to_vertex") {
        const Value* to = r.find("to");
        if (to == nullptr) {
            return r.error("to", "is required: the " + std::string(*extent == "up_to_vertex" ? "vertex" : "face") +
                                     " the extrusion ends at");
        }
        auto ref = topoRefFromJson(r, *to, "to");
        if (!ref) {
            return tl::unexpected(ref.error());
        }
        const kernel::SubKind want = *extent == "up_to_vertex" ? kernel::SubKind::Vertex : kernel::SubKind::Face;
        if (ref->kind != want) {
            return r.error("to", std::string("must be a reference to a ") +
                                     (want == kernel::SubKind::Vertex ? "vertex" : "planar face"));
        }
        out.to = std::move(*ref);
    }
    auto offset = r.numeric("offset", "offset", Value::number(0.0));
    if (!offset) {
        return tl::unexpected(offset.error());
    }
    out.offset = std::move(*offset);
    if (r.find("distance2") != nullptr) {
        auto d2 = r.numeric("distance2", "distance2");
        if (!d2) {
            return tl::unexpected(d2.error());
        }
        out.distance2 = std::move(*d2);
    }
    auto distance =
        !byDistance ? r.numeric("distance", "distance", Value::number(0.0)) : r.numeric("distance", "distance");
    auto direction = r.choice("direction", "direction", {"normal", "reverse"}, "normal");
    auto symmetric = r.optBool("symmetric", "symmetric", false);
    auto draft = r.numeric("draft", "draft", Value::number(0.0));
    if (!distance || !direction || !symmetric || !draft) {
        return tl::unexpected(!distance    ? distance.error()
                              : !direction ? direction.error()
                              : !symmetric ? symmetric.error()
                                           : draft.error());
    }
    out.distance = std::move(*distance);
    out.reverse = *direction == "reverse";
    out.symmetric = *symmetric;
    out.draft = std::move(*draft);
    if (out.distance2 && (!byDistance || out.symmetric)) {
        return r.error("distance2", "goes with the extent distance, not symmetric: the second direction's length");
    }
    return out;
}

// ---------- The "up to" extents (feature gap B9) ----------

// Points of a profile in the world (curve points, a circle's extremes), to bound where it reaches.
std::vector<Vec3> profilePoints(const kernel::Profile& profile)
{
    std::vector<Vec3> out;
    for (const kernel::ProfileLoop& loop : profile.loops) {
        for (const kernel::ProfileCurve& c : loop.curves) {
            for (const Vec2& q : c.pts) {
                out.push_back(planePoint(profile.plane, q));
            }
            if (c.kind == kernel::ProfileCurve::Kind::Circle && !c.pts.empty()) {
                for (const Vec2 d : {Vec2{c.radius, 0}, Vec2{-c.radius, 0}, Vec2{0, c.radius}, Vec2{0, -c.radius}}) {
                    out.push_back(planePoint(profile.plane, Vec2{c.pts[0].x + d.x, c.pts[0].y + d.y}));
                }
            }
        }
    }
    return out;
}

// How far along `d` (unit) from `o` a solid of `shape` reaches: [min, max] over its vertices and the extremes of its
// round edges.
std::pair<double, double> solidSpan(const kernel::Shape& shape, std::uint32_t solid, Vec3 o, Vec3 d,
                                    bool wholeCircles = false)
{
    double lo = 1e300, hi = -1e300;
    const auto take = [&](Vec3 p) {
        const double t = vdot(vsub(p, o), d);
        lo = std::min(lo, t);
        hi = std::max(hi, t);
    };
    for (const kernel::SubId& e :
         kernel::adjacent(shape, kernel::SubId{kernel::SubKind::Solid, solid}, kernel::SubKind::Edge)) {
        auto c = kernel::curveInfo(shape, e);
        if (!c) {
            continue;
        }
        take(c->start);
        take(c->end);
        if (c->type == kernel::CurveType::Circle) {
            const auto a = vunit(c->axis);
            const double across = a ? std::sqrt(std::max(0.0, 1 - vdot(*a, d) * vdot(*a, d))) : 1.0;
            const double mid = vdot(vsub(c->center, o), d);
            // The circle's extremes along d, where they lie on the arc (feature gap B9: an arc of a curved end face
            // reaches no further than its ends).
            const auto onArc = [&](double sense) {
                if (wholeCircles || !a || c->closed || !(c->radius > 0)) {
                    return true;
                }
                const auto e1 = vunit(vsub(c->start, c->center));
                const auto w = vunit(vsub(d, vmul(*a, vdot(d, *a))));
                if (!e1 || !w) {
                    return true;
                }
                const Vec3 e2 = vcross(*a, *e1);
                const auto angle = [&](Vec3 v) {
                    const double t = std::atan2(vdot(v, e2), vdot(v, *e1));
                    return t < 0 ? t + 2 * std::numbers::pi : t;
                };
                const double toEnd = angle(vsub(c->end, c->center));
                const double sweep = c->length / c->radius;
                if (std::abs(toEnd - std::numbers::pi) < 1e-6) {
                    return true; // a half circle: either way round
                }
                const bool ccw = std::abs(sweep - toEnd) < std::abs(sweep - (2 * std::numbers::pi - toEnd));
                const double at = angle(vmul(*w, sense));
                return ccw ? at <= toEnd : at >= toEnd;
            };
            if (onArc(-1.0)) {
                lo = std::min(lo, mid - c->radius * across);
            }
            if (onArc(1.0)) {
                hi = std::max(hi, mid + c->radius * across);
            }
        }
    }
    return {lo, hi};
}

// The swept tool cut down to the side of `keep` its normal points to (a box of `size` on that plane): the end of an
// extrusion up to a face that is not parallel to the sketch. The faces keep their sweep origins through the cut, and
// the face it leaves on the plane is the region's end cap.
Result<kernel::SweepResult> trimToPlane(const kernel::SweepResult& tool, const kernel::Plane& keep, double size,
                                        JobContext& job)
{
    const double h = 2 * size;
    kernel::ProfileLoop square;
    const std::array<Vec2, 4> c{Vec2{-h, -h}, Vec2{h, -h}, Vec2{h, h}, Vec2{-h, h}};
    for (std::size_t i = 0; i < 4; ++i) {
        square.curves.push_back(kernel::ProfileCurve{
            kernel::ProfileCurve::Kind::Line, {c[i], c[(i + 1) % 4]}, 0.0, false, static_cast<std::uint64_t>(i + 1)});
    }
    auto box = kernel::extrude(kernel::Profile{keep, {square}}, h, 0.0, job);
    if (!box) {
        return tl::unexpected(box.error());
    }
    auto cut = kernel::boolean(kernel::BoolOp::Intersect, tool.op.shape, box->op.shape, job);
    if (!cut) {
        return tl::unexpected(cut.error());
    }
    std::uint64_t loopTag = 0;
    for (const kernel::SweepFaceOrigin& o : tool.origins) {
        if (o.role == kernel::SweepFaceOrigin::Role::StartCap) {
            loopTag = o.loopTag;
        }
    }
    kernel::SweepResult out;
    out.op = *cut;
    std::set<kernel::SubId> named;
    for (const kernel::HistoryEntry& e : cut->history.entries) {
        if (e.relation != kernel::HistoryEntry::Relation::Modified || e.source.kind != kernel::SubKind::Face) {
            continue;
        }
        if (e.inputIndex == 0) {
            for (const kernel::SweepFaceOrigin& o : tool.origins) {
                if (o.face == e.source) {
                    for (const kernel::SubId& r : e.results) {
                        if (named.insert(r).second) {
                            out.origins.push_back(kernel::SweepFaceOrigin{r, o.curveTag, o.loopTag, o.role});
                        }
                    }
                }
            }
        }
    }
    for (const kernel::HistoryEntry& e : cut->history.entries) {
        if (e.inputIndex == 1 && e.relation == kernel::HistoryEntry::Relation::Modified &&
            e.source.kind == kernel::SubKind::Face) {
            for (const kernel::SubId& r : e.results) {
                if (named.insert(r).second) {
                    out.origins.push_back(
                        kernel::SweepFaceOrigin{r, 0, loopTag, kernel::SweepFaceOrigin::Role::EndCap});
                }
            }
        }
    }
    std::sort(out.origins.begin(), out.origins.end(),
              [](const kernel::SweepFaceOrigin& a, const kernel::SweepFaceOrigin& b) { return a.face < b.face; });
    return out;
}

std::string kernelMessage(const std::string& where, const Error& e)
{
    return where + ": " + e.message;
}

} // namespace

Result<kernel::SweepResult> piecesAsSweep(const kernel::SweepResult& sweep, const kernel::OpResult& op,
                                          std::int32_t sweepInput, const std::vector<std::uint32_t>& solids, Vec3 o,
                                          Vec3 d)
{
    const bool all = solids.size() == op.shape.count(kernel::SubKind::Solid);
    kernel::SweepResult out;
    out.op = op;
    out.op.warnings.clear(); // they are about the whole boolean ("leaves 2 separate solids"), not the pieces kept
    std::map<kernel::SubId, std::vector<kernel::SubId>> kept; // a face of `op` to its face in the pieces
    if (!all) {
        auto picked = kernel::selectSolids(op.shape, solids);
        if (!picked) {
            return tl::unexpected(picked.error());
        }
        for (const kernel::HistoryEntry& e : picked->history.entries) {
            if (e.relation == kernel::HistoryEntry::Relation::Modified && e.source.kind == kernel::SubKind::Face) {
                kept[e.source] = e.results;
            }
        }
        out.op.shape = picked->shape;
        out.op.history = picked->history;
    }
    const auto into = [&](const kernel::SubId& f) {
        if (all) {
            return std::vector<kernel::SubId>{f};
        }
        const auto it = kept.find(f);
        return it == kept.end() ? std::vector<kernel::SubId>{} : it->second;
    };
    std::uint64_t loopTag = 0;
    for (const kernel::SweepFaceOrigin& origin : sweep.origins) {
        if (origin.role == kernel::SweepFaceOrigin::Role::StartCap) {
            loopTag = origin.loopTag;
        }
    }
    std::set<kernel::SubId> named;
    for (const kernel::HistoryEntry& e : op.history.entries) {
        if (e.relation != kernel::HistoryEntry::Relation::Modified || e.source.kind != kernel::SubKind::Face ||
            e.inputIndex != sweepInput) {
            continue;
        }
        for (const kernel::SweepFaceOrigin& origin : sweep.origins) {
            if (origin.face != e.source) {
                continue;
            }
            for (const kernel::SubId& r : e.results) {
                for (const kernel::SubId& face : into(r)) {
                    if (named.insert(face).second) {
                        out.origins.push_back(
                            kernel::SweepFaceOrigin{face, origin.curveTag, origin.loopTag, origin.role});
                    }
                }
            }
        }
    }
    double lo = 1e300, hi = -1e300;
    for (std::uint32_t s = 0; s < out.op.shape.count(kernel::SubKind::Solid); ++s) {
        const auto [a, b] = solidSpan(out.op.shape, s, o, d);
        lo = std::min(lo, a);
        hi = std::max(hi, b);
    }
    for (const kernel::HistoryEntry& e : op.history.entries) {
        if (e.relation != kernel::HistoryEntry::Relation::Modified || e.source.kind != kernel::SubKind::Face ||
            e.inputIndex == sweepInput) {
            continue;
        }
        for (const kernel::SubId& r : e.results) {
            for (const kernel::SubId& face : into(r)) {
                if (!named.insert(face).second) {
                    continue;
                }
                auto info = kernel::surfaceInfo(out.op.shape, face);
                const bool start = info && vdot(vsub(info->centroid, o), d) < (lo + hi) / 2;
                out.origins.push_back(kernel::SweepFaceOrigin{face, 0, loopTag,
                                                              start ? kernel::SweepFaceOrigin::Role::StartCap
                                                                    : kernel::SweepFaceOrigin::Role::EndCap});
            }
        }
    }
    std::sort(out.origins.begin(), out.origins.end(),
              [](const kernel::SweepFaceOrigin& a, const kernel::SweepFaceOrigin& b) { return a.face < b.face; });
    return out;
}

Result<std::optional<Cylinder>> faceCylinder(const RebuildContext& ctx, const naming::TopoRef& ref,
                                             const std::string& what)
{
    if (ref.kind != kernel::SubKind::Face) {
        return std::optional<Cylinder>{};
    }
    Result<naming::Resolved> answer = ctx.resolver.resolve(ref, ctx.job.cancel);
    if (!answer) {
        return tl::unexpected(std::move(answer.error()));
    }
    auto shape = ctx.shapeOf(ref.body);
    if (!answer->usable() || !shape) {
        return std::optional<Cylinder>{};
    }
    std::optional<Cylinder> out;
    for (const kernel::SubId& face : answer->elements) {
        auto info = kernel::surfaceInfo(*shape, face);
        if (!info || info->type == kernel::SurfaceType::Plane) {
            return std::optional<Cylinder>{};
        }
        if (info->type != kernel::SurfaceType::Cylinder) {
            return invalid(what + ": the face is neither flat nor cylindrical; pick a planar or a cylindrical face.");
        }
        const auto axis = vunit(info->axis);
        if (!axis || !(info->radius > 0)) {
            return failed(ErrorCode::KernelFailure, what + ": the cylinder has no usable axis.");
        }
        if (!out) {
            out = Cylinder{info->origin, *axis, info->radius};
            continue;
        }
        const Vec3 v = vsub(info->origin, out->origin);
        if (std::abs(std::abs(vdot(*axis, out->axis)) - 1) > 1e-9 || std::abs(info->radius - out->radius) > 1e-6 ||
            vnorm(vsub(v, vmul(out->axis, vdot(v, out->axis)))) > 1e-6) {
            return failed(ErrorCode::ReferenceBroken, what + ": the face was split into pieces that are no longer on "
                                                             "one cylinder. Pick the face again.");
        }
    }
    return out;
}

Result<kernel::Shape> cylinderSolid(const Cylinder& cyl, double radius, double half, Vec3 seam, JobContext& job)
{
    const auto x = vunit(vsub(seam, vmul(cyl.axis, vdot(seam, cyl.axis))));
    if (!x) {
        return invalid("the cylinder's seam direction runs along its axis.");
    }
    kernel::ProfileLoop circle;
    circle.curves.push_back(kernel::ProfileCurve{kernel::ProfileCurve::Kind::Circle, {Vec2{0, 0}}, radius, false, 1});
    const kernel::Plane base{vsub(cyl.origin, vmul(cyl.axis, half)), cyl.axis, *x};
    auto solid = kernel::extrude(kernel::Profile{base, {circle}}, 2 * half, 0.0, job);
    if (!solid) {
        return tl::unexpected(solid.error());
    }
    return solid->op.shape;
}

namespace {

// An extrusion of `profile` along `d` (sign: `sign` times the plane normal) up to the cylinder `cyl` extended (`offset`
// short of it): the long sweep is cut by the cylinder as a solid (kept inside it when the profile is inside, else
// outside it), and the pieces that start at the sketch are the tool. Refused when the cylinder crosses the profile,
// runs along the direction, or does not stop every line of the sweep.
Result<kernel::SweepResult> upToCylinder(const kernel::Profile& profile, const Cylinder& cyl, double offset, Vec3 d,
                                         double sign, double draftAngle, const std::string& where, JobContext& job)
{
    constexpr double kTiny = 1e-7;
    const double sinA = vnorm(vcross(cyl.axis, d));
    if (sinA < 1e-6) {
        return invalid(where + ": the face's cylinder runs along the extrusion's direction, so it cannot end it; "
                               "pick a face across it.");
    }
    const auto fromAxis = [&](Vec3 q) {
        const Vec3 v = vsub(q, cyl.origin);
        return vnorm(vsub(v, vmul(cyl.axis, vdot(v, cyl.axis))));
    };
    const std::vector<Vec3> points = profilePoints(profile);
    bool inside = false, outside = false;
    double far = 0, along = 0;
    for (const Vec3& q : points) {
        const double r = fromAxis(q);
        inside = inside || r < cyl.radius - 1e-6;
        outside = outside || r > cyl.radius + 1e-6;
        far = std::max(far, r);
        along = std::max(along, std::abs(vdot(vsub(q, cyl.origin), cyl.axis)));
    }
    // Short of the face: a smaller cylinder from inside, a larger one from outside.
    const double radius = inside ? cyl.radius - offset : cyl.radius + offset;
    if (inside == outside || !(radius > kTiny) ||
        std::any_of(points.begin(), points.end(), [&](Vec3 q) { return (fromAxis(q) < radius) != inside; })) {
        return invalid(where + ": the face's cylinder" + std::string(offset != 0 ? " (with the offset)" : "") +
                       " crosses the profile; pick a face the whole profile lies inside or outside of.");
    }
    // Past where any line of the sweep can leave the cylinder.
    const double length = (far + radius) / sinA + 1.0;
    auto longer = kernel::extrude(profile, sign * length, draftAngle, job);
    if (!longer) {
        return longer;
    }
    // The cylinder as a solid, long enough to hold every line of the sweep.
    // Its seam on the side the sweep does not reach: behind the axis seen from the profile outside, before the axis
    // inside (a face across the seam would be two).
    const double half = along + length + radius + 1.0;
    auto solid = cylinderSolid(cyl, radius, half, vmul(d, inside ? -1.0 : 1.0), job);
    if (!solid) {
        return tl::unexpected(solid.error());
    }
    auto op = kernel::boolean(inside ? kernel::BoolOp::Intersect : kernel::BoolOp::Cut, longer->op.shape, *solid, job);
    if (!op) {
        if (op.error().code == ErrorCode::Cancelled) {
            return tl::unexpected(op.error());
        }
        return invalid(where + ": the extrusion does not meet the face's cylinder on that side; reverse the "
                               "direction or pick another face.");
    }
    // The pieces that start at the sketch; one that runs the whole length goes past the cylinder.
    std::vector<std::uint32_t> keep;
    for (std::uint32_t s = 0; s < op->shape.count(kernel::SubKind::Solid); ++s) {
        const auto [lo, hi] = solidSpan(op->shape, s, profile.plane.origin, d);
        if (std::abs(lo) > 1e-4) {
            continue;
        }
        if (hi > length - 1e-4) {
            return invalid(where + ": the face's cylinder does not stop the whole profile on that side; pick a face "
                                   "every line of the extrusion meets.");
        }
        keep.push_back(s);
    }
    if (keep.empty()) {
        return invalid(where + ": the extrusion does not meet the face's cylinder on that side; reverse the "
                               "direction or pick another face.");
    }
    return piecesAsSweep(*longer, *op, 0, keep, profile.plane.origin, d);
}

// A through-all extrude: where the profile starts along the sketch normal (an offset from the sketch plane) and the
// signed length that takes it through every part of the target body on the chosen side (both sides when
// symmetric), from the body's bounding box as it is before this feature. A cut or intersect goes a margin past it so
// it leaves no skin; a join ends at the box, so it adds nothing beyond the body.
Result<std::pair<double, double>> throughAllSpan(const Feature& f, RebuildContext& ctx, const BodyId& target,
                                                 const kernel::Plane& plane, bool bothSides, bool reverse, bool join)
{
    const std::string where = featureLabel(f);
    auto shape = ctx.shapeOf(target);
    if (!shape) {
        return failed(shape.error().code,
                      where + ": the body it goes through is not available: " + shape.error().message);
    }
    const std::optional<Vec3> normal = vunit(plane.normal);
    if (!normal) {
        return failed(ErrorCode::Internal, where + ": the sketch plane has no normal.");
    }
    const Box3 box = kernel::bounds(*shape);
    double lo = 0, hi = 0;
    bool first = true;
    for (int corner = 0; corner < 8; ++corner) {
        const Vec3 p{(corner & 1) ? box.max.x : box.min.x, (corner & 2) ? box.max.y : box.min.y,
                     (corner & 4) ? box.max.z : box.min.z};
        const double d = vdot(vsub(p, plane.origin), *normal);
        lo = first ? d : std::min(lo, d);
        hi = first ? d : std::max(hi, d);
        first = false;
    }
    const double size = vnorm(vsub(box.max, box.min));
    if (!(size > 0) || !std::isfinite(size)) {
        return invalid(where + ": the body it goes through is empty.");
    }
    const double margin = join ? 0.0 : 1.0 + 0.01 * size; // mm past the body
    constexpr double kTiny = 1e-7;
    if (bothSides) {
        const double from = std::min(lo, 0.0) - margin;
        const double to = std::max(hi, 0.0) + margin;
        return std::pair<double, double>(from, to - from);
    }
    if (!reverse) {
        if (!(hi > kTiny)) {
            return invalid(where + ": no part of the body lies on that side of the sketch; reverse the direction.");
        }
        return std::pair<double, double>(0.0, std::max(hi + margin, kTiny));
    }
    if (!(lo < -kTiny)) {
        return invalid(where + ": no part of the body lies on that side of the sketch; reverse the direction.");
    }
    return std::pair<double, double>(0.0, lo - margin);
}

Result<FeatureOutput> buildUpTo(const Feature& f, RebuildContext& ctx, const ExtrudeProps& props,
                                const kernel::Plane& plane,
                                const std::vector<std::vector<kernel::ProfileLoop>>& regions, double draftAngle,
                                const std::optional<Xform>& placement);

class ExtrudeType final : public IFeatureType,
                          public ParametricType,
                          public detail::BodyDeclaration,
                          public detail::ParametersFromProps {
public:
    std::string_view typeName() const override { return kExtrudeType; }
    std::string_view propsSchemaJson() const override { return schema(); }
    std::string_view title() const override { return "Extrude"; }
    std::vector<naming::TopoRef> references(const Feature& f) const override
    {
        auto props = parse(f, false);
        return props && props->to ? std::vector<naming::TopoRef>{*props->to} : std::vector<naming::TopoRef>{};
    }

    std::vector<BodyId> bodiesWritten(const Feature& f) const override
    {
        auto props = parse(f, false);
        return props ? std::vector<BodyId>{props->common.target} : std::vector<BodyId>{};
    }
    bool writesOnlyDeclared() const override { return true; }

    std::vector<BodyId> createdBodies(const Feature& f) const override
    {
        auto props = parse(f, false);
        return props && props->common.operation == "new" ? std::vector<BodyId>{props->common.target}
                                                         : std::vector<BodyId>{};
    }

    Status validate(const DocState& state, std::size_t index, const Feature& f) const override
    {
        auto props = parse(f, true);
        if (!props) {
            return tl::unexpected(props.error());
        }
        const DocumentParams params = documentParams(state);
        const std::string where = featureLabel(f);
        if (props->extent == "up_to_next" && props->common.operation == "new") {
            return invalid(where + ": 'extent' up_to_next ends where the target body's material next ends or begins: "
                                   "cut, join or intersect one (a new body needs another extent).");
        }
        if (props->extent == "offset_from_face") {
            if (auto ok = checkNumeric(props->offset, params, Parameter::Kind::Length, where, "offset"); !ok) {
                return ok;
            }
        }
        if (props->distance2) {
            if (auto ok = checkNumeric(*props->distance2, params, Parameter::Kind::Length, where, "distance2"); !ok) {
                return ok;
            }
        }
        if (props->throughAll && props->common.operation == "new") {
            return invalid(where + ": 'extent' through_all goes through a body: cut, join or intersect one (a new "
                                   "body needs a distance).");
        }
        if (props->extent == "distance") {
            if (auto ok = checkNumeric(props->distance, params, Parameter::Kind::Length, where, "distance"); !ok) {
                return ok;
            }
        }
        if (auto ok = checkNumeric(props->draft, params, Parameter::Kind::Angle, where, "draft"); !ok) {
            return ok;
        }
        return validateSweepCommon(state, index, f, props->common);
    }

    Result<FeatureOutput> rebuild(const Feature& f, RebuildContext& ctx) const override
    {
        try {
            const std::string where = featureLabel(f);
            auto props = parse(f, false);
            if (!props) {
                return tl::unexpected(props.error());
            }
            const bool byDistance = props->extent == "distance";
            auto distance = !byDistance ? Result<double>(0.0)
                                        : evaluateNumeric(props->distance, ctx.paramValues, Parameter::Kind::Length,
                                                          where, "distance");
            // (through_all: the length comes from the body below)
            if (!distance) {
                return tl::unexpected(distance.error());
            }
            auto draft = evaluateNumeric(props->draft, ctx.paramValues, Parameter::Kind::Angle, where, "draft");
            if (!draft) {
                return tl::unexpected(draft.error());
            }
            if (byDistance && !(std::abs(*distance) > 1e-7)) {
                return invalid(where + ": the distance must not be zero.");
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
            kernel::Plane plane = (*artifact)->plane;
            // The sketch's plane, before through-all or symmetric shift it along the normal: the frame the profile
            // is drawn in, at the centre of the profile's box in it (naming::sweepPlacement, the naming oracle's
            // harness calls the same: a profile moved or resized in its sketch is another placement).
            std::vector<kernel::ProfileLoop> loops;
            for (const std::vector<kernel::ProfileLoop>& region : *regions) {
                loops.insert(loops.end(), region.begin(), region.end());
            }
            const Xform placement = naming::sweepPlacement(plane, std::span<const kernel::ProfileLoop>(loops));
            double signedDistance = props->reverse ? -*distance : *distance;
            if (props->throughAll) {
                // Through the whole target as it is now, so it stays through-all after edits upstream.
                auto span = throughAllSpan(f, ctx, props->common.target, plane, props->symmetric, props->reverse,
                                           props->common.operation == "join");
                if (!span) {
                    return tl::unexpected(span.error());
                }
                plane.origin = vadd(plane.origin, vmul(plane.normal, span->first));
                signedDistance = span->second;
            } else if (props->symmetric && byDistance) {
                const double full = std::abs(*distance);
                plane.origin = vsub(plane.origin, vmul(plane.normal, full / 2));
                signedDistance = full;
            } else if (props->distance2) {
                // Two directions: `distance2` on the other side of the sketch as well.
                auto d2 =
                    evaluateNumeric(*props->distance2, ctx.paramValues, Parameter::Kind::Length, where, "distance2");
                if (!d2) {
                    return tl::unexpected(d2.error());
                }
                const double back = std::abs(*d2) * (props->reverse ? -1.0 : 1.0);
                plane.origin = vsub(plane.origin, vmul(plane.normal, back));
                signedDistance += back;
            }
            const double draftAngle = *draft;
            if (byDistance || props->throughAll) {
                return buildSweep(
                    f, ctx, props->common, plane, *regions, "extrude",
                    [&](const kernel::Profile& profile, JobContext& job) {
                        return kernel::extrude(profile, signedDistance, draftAngle, job);
                    },
                    placement);
            }
            return buildUpTo(f, ctx, *props, plane, *regions, draftAngle, placement);
        } catch (const std::bad_alloc&) {
            return failed(ErrorCode::Internal, featureLabel(f) + ": out of memory");
        } catch (...) {
            return failed(ErrorCode::Internal, featureLabel(f) + ": unexpected failure");
        }
    }
};

Result<std::vector<SketchEntId>> readIds(const PropsReader& r, const Value& list, const std::string& field)
{
    std::vector<SketchEntId> out;
    if (!list.isArray() || list.asArray().empty()) {
        return r.error(field, "must list the sketch entities of the region's outline");
    }
    for (const Value& v : list.asArray()) {
        const Uuid id = v.isString() ? Uuid::fromString(v.asString()) : Uuid{};
        if (!v.isString() || id.toString() != v.asString() || id == Uuid{}) {
            return r.error(field, "must list sketch entity ids (lower-case UUIDs)");
        }
        out.push_back(SketchEntId{id});
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

// Extrudes up to a face, the next material, a vertex or short of a face (feature gap B9). The length is worked out
// for each region from where it stands: square to a parallel face, or through a vertex, it is a distance; a planar
// face at an angle trims a longer sweep on its plane (trimToPlane), a cylindrical face cuts it where each line meets
// the cylinder (upToCylinder); "next" sweeps through the target and takes the run of material (cut) or of air (join)
// that starts at the sketch as the tool, which so ends exactly where that run ends (piecesAsSweep).
Result<FeatureOutput> buildUpTo(const Feature& f, RebuildContext& ctx, const ExtrudeProps& props,
                                const kernel::Plane& plane,
                                const std::vector<std::vector<kernel::ProfileLoop>>& regions, double draftAngle,
                                const std::optional<Xform>& placement)
{
    const std::string where = featureLabel(f);
    const auto n = vunit(plane.normal);
    if (!n) {
        return failed(ErrorCode::Internal, where + ": the sketch plane has no normal.");
    }
    const double sign = props.reverse ? -1.0 : 1.0;
    const Vec3 d = vmul(*n, sign);
    constexpr double kTiny = 1e-7;
    const DatumSource datums = rebuildDatums(ctx, f);
    std::optional<kernel::Plane> face; // up_to_face, offset_from_face: the face's plane moved by the offset
    std::optional<double> fixed;       // a length that does not depend on the region
    if (props.extent == "up_to_vertex") {
        PointRef ref;
        ref.vertex = *props.to;
        auto p = pointOf(ref, ctx, datums, where + ": the vertex it ends at");
        if (!p) {
            return tl::unexpected(p.error());
        }
        fixed = vdot(vsub(*p, plane.origin), d);
        if (!(*fixed > kTiny)) {
            return invalid(where + ": the vertex lies behind the sketch on that side; reverse the direction.");
        }
    } else if (props.extent == "up_to_face" || props.extent == "offset_from_face") {
        double offset = 0;
        if (props.extent == "offset_from_face") {
            auto o = evaluateNumeric(props.offset, ctx.paramValues, Parameter::Kind::Length, where, "offset");
            if (!o) {
                return tl::unexpected(o.error());
            }
            offset = *o;
        }
        auto cylinder = faceCylinder(ctx, *props.to, where + ": the face it ends at");
        if (!cylinder) {
            return tl::unexpected(cylinder.error());
        }
        if (*cylinder) {
            // A cylindrical face (its surface extended): cut where each line of the sweep meets it.
            const Cylinder cyl = **cylinder;
            return buildSweep(
                f, ctx, props.common, plane, regions, "extrude",
                [&](const kernel::Profile& profile, JobContext& job) -> Result<kernel::SweepResult> {
                    return upToCylinder(profile, cyl, offset, d, sign, draftAngle, where, job);
                },
                placement);
        }
        auto fp = facePlane(ctx, *props.to, where + ": the face it ends at");
        if (!fp) {
            return tl::unexpected(fp.error());
        }
        const double along = vdot(fp->normal, d);
        if (std::abs(along) < 1e-9) {
            return invalid(where + ": the face runs along the extrusion's direction, so it cannot end it; pick a face "
                                   "across it.");
        }
        // The end plane: the face's, moved `offset` back toward the sketch.
        kernel::Plane end = *fp;
        end.origin = vsub(fp->origin, vmul(fp->normal, offset * (along > 0 ? 1.0 : -1.0)));
        if (std::abs(std::abs(along) - 1) < 1e-9) {
            fixed = vdot(vsub(fp->origin, plane.origin), d) - offset;
            if (!(*fixed > kTiny)) {
                return invalid(where + ": the face (with the offset) lies behind the sketch on that side; reverse the "
                                       "direction or pick another face.");
            }
        } else {
            face = end;
        }
    }
    std::optional<kernel::Shape> target;
    if (props.extent == "up_to_next") {
        auto t = ctx.shapeOf(props.common.target);
        if (!t) {
            return failed(t.error().code, where + ": the body it ends in is not available: " + t.error().message);
        }
        target = *t;
    }
    return buildSweep(
        f, ctx, props.common, plane, regions, "extrude",
        [&](const kernel::Profile& profile, JobContext& job) -> Result<kernel::SweepResult> {
            if (fixed) {
                return kernel::extrude(profile, sign * *fixed, draftAngle, job);
            }
            const std::vector<Vec3> points = profilePoints(profile);
            if (face) {
                // To the plane of a face at an angle: sweep past its farthest point over the profile, then trim.
                const double along = vdot(face->normal, d);
                double lo = 1e300, hi = -1e300;
                for (const Vec3& q : points) {
                    const double t = vdot(vsub(face->origin, q), face->normal) / along;
                    lo = std::min(lo, t);
                    hi = std::max(hi, t);
                }
                if (!(lo > kTiny)) {
                    return invalid(where + ": the face's plane crosses the profile or lies behind it; pick a face "
                                           "ahead of the whole profile.");
                }
                auto longer = kernel::extrude(profile, sign * (hi + 1.0), draftAngle, job);
                if (!longer) {
                    return longer;
                }
                // Keep the side of the face's plane the sketch is on.
                kernel::Plane keep = *face;
                if (along > 0) {
                    keep.normal = vmul(face->normal, -1.0);
                    keep.xDir = vmul(face->xDir, -1.0);
                }
                return trimToPlane(*longer, keep, hi + 10.0, job);
            }
            // Up to next: sweep through the target on that side, and find the run that starts at the sketch.
            const Box3 box = kernel::bounds(*target);
            double reach = 0;
            for (int corner = 0; corner < 8; ++corner) {
                const Vec3 c{(corner & 1) ? box.max.x : box.min.x, (corner & 2) ? box.max.y : box.min.y,
                             (corner & 4) ? box.max.z : box.min.z};
                reach = std::max(reach, vdot(vsub(c, plane.origin), d));
            }
            const bool cut = props.common.operation != "join";
            if (!(reach > kTiny)) {
                return invalid(where + (cut ? ": no part of the body lies on that side of the sketch; reverse the "
                                              "direction."
                                            : ": up to next found nothing in the way to stop at on that side of the "
                                              "sketch."));
            }
            auto longer = kernel::extrude(profile, sign * (reach + 1.0), draftAngle, job);
            if (!longer) {
                return longer;
            }
            auto run = kernel::boolean(cut ? kernel::BoolOp::Intersect : kernel::BoolOp::Cut,
                                       cut ? *target : longer->op.shape, cut ? longer->op.shape : *target, job);
            if (!run) {
                if (run.error().code == ErrorCode::Cancelled) {
                    return tl::unexpected(run.error());
                }
                return invalid(where + ": up to next found " +
                               std::string(cut ? "no material in the way" : "nothing in the way to stop at") +
                               " on that side of the sketch.");
            }
            // Cut: the first run of material along the direction (it may start past the sketch); join: the free space
            // that starts at the sketch. Those pieces are the tool, so it ends exactly where they end, on a curved face
            // too (it ended on a plane square to the direction through their farthest point before).
            std::vector<std::pair<double, double>> spans;
            double first = 1e300;
            for (std::uint32_t s = 0; s < run->shape.count(kernel::SubKind::Solid); ++s) {
                spans.push_back(solidSpan(run->shape, s, plane.origin, d));
                first = std::min(first, spans.back().first);
            }
            double end = -1;
            std::vector<std::uint32_t> pieces;
            for (std::uint32_t s = 0; s < spans.size(); ++s) {
                const auto& [lo, hi] = spans[s];
                if (cut ? lo <= first + 1e-4 : std::abs(lo) <= 1e-4) {
                    end = std::max(end, hi);
                    pieces.push_back(s);
                }
            }
            if (!(end > kTiny)) {
                return invalid(where + ": up to next found no " + std::string(cut ? "material" : "free space") +
                               " starting at the sketch on that side.");
            }
            if (!cut && end >= reach + 0.5) {
                return invalid(where + ": up to next found nothing in the way to stop at on that side of the sketch.");
            }
            // COMPATIBILITY: where the run ends on planes square to the direction, all at its far end, the tool is the
            // extrusion to that end as it was before the exact end (so documents made then keep their names). The
            // faces the run takes from the target at its far half must all lie on that one square plane; the length
            // is worked out as it was then (round edges counted as whole circles).
            {
                const std::int32_t targetInput = cut ? 0 : 1;
                std::set<kernel::SubId> fromTarget;
                for (const kernel::HistoryEntry& e : run->history.entries) {
                    if (e.relation == kernel::HistoryEntry::Relation::Modified && e.inputIndex == targetInput &&
                        e.source.kind == kernel::SubKind::Face) {
                        fromTarget.insert(e.results.begin(), e.results.end());
                    }
                }
                double start = 1e300;
                for (const std::uint32_t s : pieces) {
                    start = std::min(start, spans[s].first);
                }
                bool square = true, any = false;
                double oldEnd = -1;
                for (const std::uint32_t s : pieces) {
                    oldEnd = std::max(oldEnd, solidSpan(run->shape, s, plane.origin, d, true).second);
                    for (const kernel::SubId& bound : kernel::adjacent(
                             run->shape, kernel::SubId{kernel::SubKind::Solid, s}, kernel::SubKind::Face)) {
                        if (fromTarget.count(bound) == 0) {
                            continue;
                        }
                        auto info = kernel::surfaceInfo(run->shape, bound);
                        if (!info) {
                            square = false;
                            break;
                        }
                        const double at = vdot(vsub(info->centroid, plane.origin), d);
                        if (at <= (start + end) / 2) {
                            continue; // where the run starts
                        }
                        const auto axis = vunit(info->axis);
                        any = true;
                        square = square && info->type == kernel::SurfaceType::Plane && axis &&
                                 std::abs(std::abs(vdot(*axis, d)) - 1) <= 1e-9 && std::abs(at - end) <= 1e-6;
                    }
                }
                if (square && any) {
                    return kernel::extrude(profile, sign * oldEnd, draftAngle, job);
                }
            }
            return piecesAsSweep(*longer, *run, cut ? 1 : 0, pieces, plane.origin, d);
        },
        placement);
}

std::size_t shared(const std::vector<SketchEntId>& a, const std::vector<SketchEntId>& b)
{
    std::vector<SketchEntId> both;
    std::set_intersection(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(both));
    return both.size();
}

} // namespace

Result<SweepCommon> readSweepCommon(const PropsReader& r)
{
    SweepCommon out;
    auto sketch = r.uuid("sketch", "sketch");
    if (!sketch) {
        return tl::unexpected(sketch.error());
    }
    out.sketch = FeatureId{*sketch};
    if (const Value* regions = r.find("regions")) {
        if (!regions->isArray() || regions->asArray().empty()) {
            return r.error("regions", "must list at least one region (or be left out for all regions)");
        }
        std::vector<std::vector<SketchEntId>> list;
        for (std::size_t i = 0; i < regions->asArray().size(); ++i) {
            auto ids = readIds(r, regions->asArray()[i], "regions[" + std::to_string(i) + "]");
            if (!ids) {
                return tl::unexpected(ids.error());
            }
            list.push_back(std::move(*ids));
        }
        out.regions = std::move(list);
    }
    auto operation = r.choice("operation", "operation", {"new", "join", "cut", "intersect"}, std::nullopt);
    if (!operation) {
        return tl::unexpected(operation.error());
    }
    out.operation = *operation;
    auto target = r.uuid("target", "target");
    if (!target) {
        return tl::unexpected(target.error());
    }
    out.target = BodyId{*target};
    return out;
}

std::uint64_t regionTag(std::vector<SketchEntId> entities)
{
    std::sort(entities.begin(), entities.end());
    Hasher h;
    h.str("ray.doc.sweep.region/1");
    for (const SketchEntId& e : entities) {
        h.bytes(std::as_bytes(std::span<const std::uint8_t>(e.value.bytes)));
    }
    const Hash256 d = h.finish();
    std::uint64_t v = 0;
    for (int i = 7; i >= 0; --i) {
        v = (v << 8) | d.bytes[static_cast<std::size_t>(i)];
    }
    return v;
}

Result<std::vector<std::vector<kernel::ProfileLoop>>> selectRegions(const SketchArtifact& sketch,
                                                                    const SweepCommon& props, const std::string& where,
                                                                    const std::string& sketchName)
{
    if (sketch.regions.empty()) {
        return invalid(where + ": the sketch '" + sketchName + "' has no closed outline to sweep" +
                       (sketch.regionError ? " (" + *sketch.regionError + ")." : "."));
    }
    auto loopsOf = [](const SketchRegion& region, std::uint64_t tag) {
        std::vector<kernel::ProfileLoop> loops;
        loops.push_back(region.outer);
        loops.front().tag = tag;
        loops.insert(loops.end(), region.holes.begin(), region.holes.end());
        return loops;
    };
    std::vector<std::vector<kernel::ProfileLoop>> out;
    if (!props.regions) {
        // Every region that does not fill a hole of another one, so a circle inside a rectangle makes a hole; a
        // region inside that hole (an island) again counts, one inside the island's hole does not, and so on.
        auto tagsOf = [](const kernel::ProfileLoop& loop) {
            std::set<std::uint64_t> tags;
            for (const kernel::ProfileCurve& c : loop.curves) {
                tags.insert(c.tag);
            }
            return tags;
        };
        const std::size_t n = sketch.regions.size();
        std::vector<int> parent(n, -1);
        for (std::size_t i = 0; i < n; ++i) {
            const std::set<std::uint64_t> outer = tagsOf(sketch.regions[i].outer);
            for (std::size_t j = 0; j < n && parent[i] < 0; ++j) {
                for (const kernel::ProfileLoop& hole : sketch.regions[j].holes) {
                    if (j != i && tagsOf(hole) == outer) {
                        parent[i] = static_cast<int>(j);
                        break;
                    }
                }
            }
        }
        for (std::size_t i = 0; i < n; ++i) {
            int depth = 0;
            for (int p = parent[i]; p >= 0 && depth <= static_cast<int>(n); p = parent[static_cast<std::size_t>(p)]) {
                ++depth;
            }
            if (depth % 2 == 0) {
                out.push_back(loopsOf(sketch.regions[i], regionTag(sketch.regions[i].outerEntities)));
            }
        }
        return out;
    }
    std::set<std::size_t> taken;
    for (std::size_t k = 0; k < props.regions->size(); ++k) {
        const std::vector<SketchEntId>& wanted = (*props.regions)[k];
        std::size_t best = 0;
        std::size_t bestScore = 0;
        bool tie = false;
        for (std::size_t i = 0; i < sketch.regions.size(); ++i) {
            const std::size_t score = shared(wanted, sketch.regions[i].outerEntities);
            if (score > bestScore) {
                best = i;
                bestScore = score;
                tie = false;
            } else if (score == bestScore && score > 0) {
                tie = true;
            }
        }
        const std::string which = props.regions->size() == 1 ? "the region" : "region " + std::to_string(k + 1);
        if (bestScore == 0) {
            return invalid(where + ": " + which + " it sweeps is no longer in the sketch '" + sketchName +
                           "' (its outline curves were deleted); pick the region again.");
        }
        if (tie) {
            return invalid(where + ": " + which + " it sweeps can no longer be told apart in the sketch '" +
                           sketchName + "' (a new curve divides it); pick the region again.");
        }
        if (!taken.insert(best).second) {
            return invalid(where + ": two of its regions are now the same region of the sketch '" + sketchName +
                           "'; pick the regions again.");
        }
        out.push_back(loopsOf(sketch.regions[best], regionTag(wanted)));
    }
    return out;
}

Result<std::shared_ptr<const SketchArtifact>> sketchFor(const Feature& self, RebuildContext& ctx,
                                                        const FeatureId& sketch, const Feature** sketchFeature)
{
    auto feature = earlierFeature(ctx.state, self, sketch, kSketchType, "sketch");
    if (!feature) {
        return tl::unexpected(feature.error());
    }
    if (sketchFeature != nullptr) {
        *sketchFeature = *feature;
    }
    auto artifact = std::dynamic_pointer_cast<const SketchArtifact>(detail::artifactOf(ctx, sketch));
    if (!artifact) {
        return failed(ErrorCode::ReferenceBroken,
                      featureLabel(self) + ": its sketch '" + featureLabel(**feature) + "' did not build.");
    }
    return artifact;
}

Result<FeatureOutput> buildSweep(const Feature& self, RebuildContext& ctx, const SweepCommon& props,
                                 const kernel::Plane& plane,
                                 const std::vector<std::vector<kernel::ProfileLoop>>& regions, std::string_view role,
                                 const SweepOne& sweepOne, const std::optional<Xform>& placement)
{
    const std::string where = featureLabel(self);
    const std::string featureRole(role);
    FeatureOutput out;
    std::vector<naming::LineageEvent> lineage;
    std::optional<kernel::Shape> shape;
    naming::ElementMap map;
    if (props.operation == "join" || props.operation == "cut" || props.operation == "intersect") {
        auto target = ctx.shapeOf(props.target);
        if (!target) {
            return failed(target.error().code, where + ": the body it " +
                                                   (props.operation == "join"  ? "joins"
                                                    : props.operation == "cut" ? "cuts"
                                                                               : "intersects") +
                                                   " is not available: " + target.error().message);
        }
        shape = *target;
        map = ctx.mapOf(props.target);
    }
    // For "intersect" the regions are fused into one tool first.
    std::optional<kernel::Shape> tool;
    naming::ElementMap toolMap;
    const double share = 1.0 / static_cast<double>(regions.size() + 1);
    for (const std::vector<kernel::ProfileLoop>& loops : regions) {
        if (auto ok = ctx.job.cancel.check(); !ok) {
            return tl::unexpected(ok.error());
        }
        JobContext job{ctx.job.cancel, ctx.job.progress.sub(share)};
        const kernel::Profile profile{plane, loops};
        auto swept = sweepOne(profile, job);
        if (!swept) {
            if (swept.error().code == ErrorCode::Cancelled) {
                return tl::unexpected(swept.error());
            }
            return failed(swept.error().code, kernelMessage(where, swept.error()));
        }
        out.warnings.insert(out.warnings.end(), swept->op.warnings.begin(), swept->op.warnings.end());
        naming::NamingInput toolInput{self.id, featureRole, {}, nullptr, &swept->op.shape, swept->origins};
        toolInput.placement = placement;
        auto named = naming::propagate(toolInput);
        if (!named) {
            return failed(ErrorCode::Internal, where + ": naming the swept faces failed: " + named.error().message);
        }
        // The shape and map this region goes into, and the operation.
        std::optional<kernel::Shape>& into = props.operation == "intersect" ? tool : shape;
        naming::ElementMap& intoMap = props.operation == "intersect" ? toolMap : map;
        if (!into) {
            into = swept->op.shape;
            intoMap = std::move(named->map);
            continue;
        }
        const kernel::BoolOp op = props.operation == "cut" ? kernel::BoolOp::Cut : kernel::BoolOp::Union;
        auto combined = kernel::boolean(op, *into, swept->op.shape, job);
        if (!combined) {
            if (combined.error().code == ErrorCode::Cancelled) {
                return tl::unexpected(combined.error());
            }
            return failed(combined.error().code, kernelMessage(where, combined.error()));
        }
        out.warnings.insert(out.warnings.end(), combined->warnings.begin(), combined->warnings.end());
        const std::array<const naming::ElementMap*, 2> maps{&intoMap, &named->map};
        const std::array<const kernel::Shape*, 2> shapes{&*into, &swept->op.shape};
        naming::NamingInput input{self.id, featureRole,      maps, &combined->history, &combined->shape,
                                  {},      std::span(shapes)};
        input.placement = placement;
        auto result = naming::propagate(input);
        if (!result) {
            return failed(ErrorCode::Internal, where + ": naming the result failed: " + result.error().message);
        }
        into = combined->shape;
        intoMap = std::move(result->map);
        lineage.insert(lineage.end(), result->lineage.begin(), result->lineage.end());
    }
    if (props.operation == "intersect") {
        JobContext job{ctx.job.cancel, ctx.job.progress.sub(share)};
        auto combined = kernel::boolean(kernel::BoolOp::Intersect, *shape, *tool, job);
        if (!combined) {
            if (combined.error().code == ErrorCode::Cancelled) {
                return tl::unexpected(combined.error());
            }
            return failed(combined.error().code, kernelMessage(where, combined.error()));
        }
        out.warnings.insert(out.warnings.end(), combined->warnings.begin(), combined->warnings.end());
        const std::array<const naming::ElementMap*, 2> maps{&map, &toolMap};
        const std::array<const kernel::Shape*, 2> shapes{&*shape, &*tool};
        naming::NamingInput input{self.id, featureRole,      maps, &combined->history, &combined->shape,
                                  {},      std::span(shapes)};
        input.placement = placement;
        auto result = naming::propagate(input);
        if (!result) {
            return failed(ErrorCode::Internal, where + ": naming the result failed: " + result.error().message);
        }
        shape = combined->shape;
        map = std::move(result->map);
        lineage.insert(lineage.end(), result->lineage.begin(), result->lineage.end());
    }
    for (std::string& w : out.warnings) {
        w = where + ": " + w;
    }
    ctx.job.progress.set(1.0);
    out.bodies.push_back(BodyUpdate{props.target, *shape, std::move(map), std::move(lineage)});
    return out;
}

Status validateSweepCommon(const DocState& state, std::size_t index, const Feature& self, const SweepCommon& props)
{
    auto sketch = earlierFeature(state, self, props.sketch, kSketchType, "sketch");
    if (!sketch) {
        return tl::unexpected(sketch.error());
    }
    if (props.operation == "new") {
        return {};
    }
    // The target must be a body the document has, or one an earlier feature makes.
    if (std::any_of(state.bodies.begin(), state.bodies.end(), [&](const Body& b) { return b.id == props.target; })) {
        return {};
    }
    const auto registry = builtinFeatureRegistry();
    for (std::size_t i = 0; i < index && i < state.features.size() && registry; ++i) {
        const IFeatureType* t = registry->find(state.features[i].type);
        std::vector<BodyId> made;
        if (const auto* d = dynamic_cast<const detail::BodyDeclaration*>(t)) {
            made = d->bodiesWritten(state.features[i]);
        }
        if (std::find(made.begin(), made.end(), props.target) != made.end()) {
            return {};
        }
    }
    return invalid(featureLabel(self) + ": the body to " + props.operation + " (" + props.target.value.toString() +
                   ") is not in the document; pick a body.");
}

std::unique_ptr<IFeatureType> makeExtrudeFeatureType()
{
    return std::make_unique<ExtrudeType>();
}

std::string_view extrudePropsSchema()
{
    return schema();
}

std::string regionsSchema()
{
    return R"({"type":"array","minItems":1,"items":{"type":"array","minItems":1,"items":)" + uuidSchema() +
           R"(},"description":"Each region is picked by the sketch entities of its outline; all regions when )"
           R"(omitted"})";
}

std::string operationSchema()
{
    return R"({"enum":["new","join","cut","intersect"],"description":"new: a new body with the id in target; join, )"
           R"(cut, intersect: change the body target"})";
}

} // namespace ray::doc::features
