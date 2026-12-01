// The "revolve" feature type (revolve_feature.h).
#include "revolve_feature.h"

#include "extrude_feature.h"
#include "sketch_json.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <new>
#include <set>
#include <utility>
#include <vector>

namespace ray::doc::features {
namespace {

using json::Value;

constexpr double kTwoPi = 6.283185307179586476925286766559;

const std::string& schema()
{
    static const std::string text = objectSchema(
        R"("sketch","axis","operation","target")",
        R"("sketch":)" + uuidSchema() + R"(,"regions":)" + regionsSchema() +
            R"(,"axis":{"type":"object","minProperties":1,"maxProperties":1,"additionalProperties":false,)"
            R"("properties":{"entity":)" +
            uuidSchema() +
            R"(,"principal":{"enum":["x","y","z"]}},"description":"A line of the sketch, or a world axis through )"
            R"(the origin"},"angle":)" +
            angleSchema("Angle to turn; default one full turn") +
            R"(,"symmetric":{"type":"boolean","default":false,"description":"Half the angle to each side of the )"
            R"j(sketch, mid-plane"},"extent":{"enum":["angle","up_to_face"],"default":"angle","description":)j"
            R"("angle: turn by 'angle'; up_to_face: turn until the profile reaches the face 'to': a planar face )"
            R"(that holds the axis, or any other planar or cylindrical face (its surface extended) that stops the )"
            R"(whole profile within a turn"},"to":)" +
            topoRefSchema() + R"(,"direction":{"enum":["normal","reverse"],"default":"normal"},"operation":)" +
            operationSchema() + R"(,"target":)" + uuidSchema());
    return text;
}

// Feature gap B9: a revolve up to a face whose surface (a plane off the axis, or a cylinder) cuts the turn: almost a
// whole turn (the caps stay apart), cut by the solid on the profile's side of that surface (the half-space of the
// plane, or the cylinder's inside or outside), and the pieces that hold the start cap kept (piecesAsSweep: the faces
// it leaves from the surface are the end cap). Refused when the surface crosses the profile or does not stop the whole
// profile within the turn.
Result<kernel::SweepResult> revolveUpTo(const kernel::Profile& profile, Vec3 origin, Vec3 dir, double sign,
                                        const std::optional<kernel::Plane>& face, const std::optional<Cylinder>& cyl,
                                        const std::string& where, JobContext& job)
{
    auto turned = kernel::revolve(profile, origin, dir, sign * (kTwoPi - 1e-3), job);
    if (!turned) {
        return turned;
    }
    const Box3 box = kernel::bounds(turned->op.shape);
    const double size = vnorm(vsub(box.max, box.min)) + 1.0;
    // The profile's points (a circle's: its centre and the ends of two diameters).
    std::vector<Vec3> points;
    const Vec3 y = planeYDir(profile.plane);
    for (const kernel::ProfileLoop& loop : profile.loops) {
        for (const kernel::ProfileCurve& c : loop.curves) {
            for (const Vec2& q : c.pts) {
                points.push_back(planePoint(profile.plane, q));
            }
            if (c.kind == kernel::ProfileCurve::Kind::Circle && !c.pts.empty()) {
                const Vec3 m = planePoint(profile.plane, c.pts[0]);
                for (const Vec3& off : {profile.plane.xDir, y}) {
                    points.push_back(vadd(m, vmul(off, c.radius)));
                    points.push_back(vsub(m, vmul(off, c.radius)));
                }
            }
        }
    }
    Result<kernel::Shape> region = kernel::Shape{};
    kernel::BoolOp op = kernel::BoolOp::Intersect;
    if (cyl) {
        const auto fromAxis = [&](Vec3 q) {
            const Vec3 v = vsub(q, cyl->origin);
            return vnorm(vsub(v, vmul(cyl->axis, vdot(v, cyl->axis))));
        };
        bool inside = false, outside = false;
        for (const Vec3& q : points) {
            inside = inside || fromAxis(q) < cyl->radius - 1e-6;
            outside = outside || fromAxis(q) > cyl->radius + 1e-6;
        }
        if (inside == outside) {
            return invalid(where + ": the face's cylinder crosses the profile; pick a face the whole profile lies "
                                   "inside or outside of.");
        }
        op = inside ? kernel::BoolOp::Intersect : kernel::BoolOp::Cut;
        // Its seam away from the revolve's axis (or anywhere square to its own axis when they meet).
        Vec3 seam = vsub(vsub(cyl->origin, origin), vmul(dir, vdot(vsub(cyl->origin, origin), dir)));
        if (vnorm(vsub(seam, vmul(cyl->axis, vdot(seam, cyl->axis)))) < 1e-6) {
            seam = std::abs(cyl->axis.x) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
        }
        const double half = size + vnorm(vsub(cyl->origin, vmul(vadd(box.min, box.max), 0.5)));
        region = cylinderSolid(*cyl, cyl->radius, half, seam, job);
    } else {
        // The half-space on the profile's side of the plane: a box on it.
        double lo = 1e300, hi = -1e300;
        for (const Vec3& q : points) {
            const double s = vdot(vsub(q, face->origin), face->normal);
            lo = std::min(lo, s);
            hi = std::max(hi, s);
        }
        if (lo < -1e-6 && hi > 1e-6) {
            return invalid(where + ": the face's plane crosses the profile; pick a face the whole profile lies on one "
                                   "side of.");
        }
        kernel::Plane keep = *face;
        if (hi <= 1e-6) {
            keep.normal = vmul(face->normal, -1.0);
            keep.xDir = vmul(face->xDir, -1.0);
        }
        const double h = 2 * (size + vnorm(vsub(face->origin, vmul(vadd(box.min, box.max), 0.5))));
        kernel::ProfileLoop square;
        const std::array<Vec2, 4> c{Vec2{-h, -h}, Vec2{h, -h}, Vec2{h, h}, Vec2{-h, h}};
        for (std::size_t i = 0; i < 4; ++i) {
            square.curves.push_back(kernel::ProfileCurve{kernel::ProfileCurve::Kind::Line,
                                                         {c[i], c[(i + 1) % 4]},
                                                         0.0,
                                                         false,
                                                         static_cast<std::uint64_t>(i + 1)});
        }
        auto half = kernel::extrude(kernel::Profile{keep, {square}}, h, 0.0, job);
        if (!half) {
            return tl::unexpected(half.error());
        }
        region = half->op.shape;
    }
    if (!region) {
        return tl::unexpected(region.error());
    }
    auto cut = kernel::boolean(op, turned->op.shape, *region, job);
    if (!cut) {
        if (cut.error().code == ErrorCode::Cancelled) {
            return tl::unexpected(cut.error());
        }
        return invalid(where + ": the turn does not meet the face; reverse the direction or pick another face.");
    }
    // The images of the caps in the cut.
    std::set<kernel::SubId> starts, ends;
    for (const kernel::HistoryEntry& e : cut->history.entries) {
        if (e.relation != kernel::HistoryEntry::Relation::Modified || e.inputIndex != 0 ||
            e.source.kind != kernel::SubKind::Face) {
            continue;
        }
        for (const kernel::SweepFaceOrigin& o : turned->origins) {
            if (o.face == e.source && o.role != kernel::SweepFaceOrigin::Role::Side) {
                (o.role == kernel::SweepFaceOrigin::Role::StartCap ? starts : ends)
                    .insert(e.results.begin(), e.results.end());
            }
        }
    }
    std::vector<std::uint32_t> keep;
    for (std::uint32_t s = 0; s < cut->shape.count(kernel::SubKind::Solid); ++s) {
        bool start = false, end = false;
        for (const kernel::SubId& f :
             kernel::adjacent(cut->shape, kernel::SubId{kernel::SubKind::Solid, s}, kernel::SubKind::Face)) {
            start = start || starts.count(f) != 0;
            end = end || ends.count(f) != 0;
        }
        if (!start) {
            continue;
        }
        if (end) {
            return invalid(where + ": the face does not stop the whole profile within a turn; pick a face every "
                                   "point of the profile meets as it turns.");
        }
        keep.push_back(s);
    }
    if (keep.empty()) {
        return invalid(where + ": the turn does not meet the face; reverse the direction or pick another face.");
    }
    return piecesAsSweep(*turned, *cut, 0, keep, origin, Vec3{0, 0, 0});
}

struct RevolveProps {
    SweepCommon common;
    std::optional<SketchEntId> axisEntity;
    std::string axisPrincipal;
    Value angle;
    bool reverse = false;
    bool symmetric = false;            // feature gap B9: mid-plane
    std::optional<naming::TopoRef> to; // feature gap B9: up to a face through the axis
};

Result<RevolveProps> parse(const Feature& f, bool strict)
{
    const std::string where = featureLabel(f);
    auto root = PropsReader::parse(where, f.propsJson);
    if (!root) {
        return tl::unexpected(root.error());
    }
    const PropsReader r(where, *root);
    if (strict) {
        if (auto ok = r.onlyKeys({"angle", "axis", "direction", "extent", "operation", "regions", "sketch", "symmetric",
                                  "target", "to"});
            !ok) {
            return tl::unexpected(ok.error());
        }
    }
    RevolveProps out;
    auto common = readSweepCommon(r);
    if (!common) {
        return tl::unexpected(common.error());
    }
    out.common = std::move(*common);
    const Value* axis = r.find("axis");
    if (axis == nullptr || !axis->isObject() || axis->asObject().size() != 1) {
        return r.error("axis", "must be {\"entity\": \"<line id of the sketch>\"} or {\"principal\": \"x\" | \"y\" | "
                               "\"z\"}");
    }
    if (const Value* principal = axis->find("principal")) {
        if (!principal->isString() ||
            (principal->asString() != "x" && principal->asString() != "y" && principal->asString() != "z")) {
            return r.error("axis.principal", "must be one of x, y, z");
        }
        out.axisPrincipal = principal->asString();
    } else {
        auto entity = r.child(*axis).uuid("entity", "axis.entity");
        if (!entity) {
            return tl::unexpected(entity.error());
        }
        out.axisEntity = SketchEntId{*entity};
    }
    auto angle = r.numeric("angle", "angle", Value::number(kTwoPi));
    auto direction = r.choice("direction", "direction", {"normal", "reverse"}, "normal");
    if (!angle || !direction) {
        return tl::unexpected(!angle ? angle.error() : direction.error());
    }
    out.angle = std::move(*angle);
    out.reverse = *direction == "reverse";
    auto symmetric = r.optBool("symmetric", "symmetric", false);
    if (!symmetric) {
        return tl::unexpected(symmetric.error());
    }
    out.symmetric = *symmetric;
    auto extent = r.choice("extent", "extent", {"angle", "up_to_face"}, "angle");
    if (!extent) {
        return tl::unexpected(extent.error());
    }
    if (*extent == "up_to_face") {
        const Value* to = r.find("to");
        if (to == nullptr) {
            return r.error("to", "is required: the planar face, through the axis, the revolve turns up to");
        }
        auto ref = topoRefFromJson(r, *to, "to");
        if (!ref) {
            return tl::unexpected(ref.error());
        }
        if (ref->kind != kernel::SubKind::Face) {
            return r.error("to", "must be a reference to a planar face");
        }
        if (out.symmetric) {
            return r.error("symmetric", "does not go with up_to_face: the face sets one end");
        }
        out.to = std::move(*ref);
    }
    return out;
}

Vec3 turnAbout(Vec3 v, Vec3 axis, double angle)
{
    const double c = dmath::cos(angle), s = dmath::sin(angle);
    return vadd(vadd(vmul(v, c), vmul(vcross(axis, v), s)), vmul(axis, vdot(axis, v) * (1 - c)));
}

// The axis in world coordinates: origin and direction.
Result<std::pair<Vec3, Vec3>> axisOf(const RevolveProps& props, const SketchArtifact& sketch, const std::string& where)
{
    if (!props.axisPrincipal.empty()) {
        const Vec3 dir = props.axisPrincipal == "x"   ? Vec3{1, 0, 0}
                         : props.axisPrincipal == "y" ? Vec3{0, 1, 0}
                                                      : Vec3{0, 0, 1};
        return std::pair<Vec3, Vec3>{Vec3{0, 0, 0}, dir};
    }
    const sketch::Entity* line = nullptr;
    for (const sketch::Entity& e : sketch.solved.entities) {
        if (e.id == *props.axisEntity) {
            line = &e;
        }
    }
    if (line == nullptr) {
        return invalid(where + ": its axis line (" + entityText(*props.axisEntity) +
                       ") is no longer in the sketch; pick the axis again.");
    }
    const auto* l = std::get_if<sketch::Line>(&line->geom);
    if (l == nullptr) {
        return invalid(where + ": its axis (" + entityText(*props.axisEntity) + ") is not a line of the sketch.");
    }
    std::optional<Vec2> a, b;
    for (const sketch::Entity& e : sketch.solved.entities) {
        if (const auto* p = std::get_if<sketch::Point>(&e.geom)) {
            if (e.id == l->a) {
                a = p->p;
            }
            if (e.id == l->b) {
                b = p->p;
            }
        }
    }
    if (!a || !b) {
        return invalid(where + ": its axis line has no end points.");
    }
    const Vec3 pa = planePoint(sketch.plane, *a);
    const Vec3 pb = planePoint(sketch.plane, *b);
    const auto dir = vunit(vsub(pb, pa));
    if (!dir) {
        return invalid(where + ": its axis line has no length.");
    }
    return std::pair<Vec3, Vec3>{pa, *dir};
}

class RevolveType final : public IFeatureType,
                          public ParametricType,
                          public detail::BodyDeclaration,
                          public detail::ParametersFromProps {
public:
    std::string_view typeName() const override { return kRevolveType; }
    std::string_view propsSchemaJson() const override { return schema(); }
    std::string_view title() const override { return "Revolve"; }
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
        if (auto ok =
                checkNumeric(props->angle, documentParams(state), Parameter::Kind::Angle, featureLabel(f), "angle");
            !ok) {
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
            auto angle = evaluateNumeric(props->angle, ctx.paramValues, Parameter::Kind::Angle, where, "angle");
            if (!angle) {
                return tl::unexpected(angle.error());
            }
            if (!(std::abs(*angle) > 1e-9) || std::abs(*angle) > kTwoPi + 1e-9) {
                return invalid(where + ": the angle must be more than 0 and at most 360 degrees.");
            }
            const Feature* sketchFeature = nullptr;
            auto artifact = sketchFor(f, ctx, props->common.sketch, &sketchFeature);
            if (!artifact) {
                return tl::unexpected(artifact.error());
            }
            auto axis = axisOf(*props, **artifact, where);
            if (!axis) {
                return tl::unexpected(axis.error());
            }
            auto regions = selectRegions(**artifact, props->common, where, featureLabel(*sketchFeature));
            if (!regions) {
                return tl::unexpected(regions.error());
            }
            double signedAngle = props->reverse ? -*angle : *angle;
            const Vec3 origin = axis->first;
            const Vec3 dir = axis->second;
            kernel::Plane plane = (*artifact)->plane;
            if (props->to) {
                // Feature gap B9: up to a planar face through the axis: the turn from the profile to it. Any other
                // planar face, or a cylindrical one: revolveUpTo.
                auto cyl = faceCylinder(ctx, *props->to, where + ": the face it turns up to");
                if (!cyl) {
                    return tl::unexpected(cyl.error());
                }
                std::optional<kernel::Plane> other;
                if (!*cyl) {
                    auto fp = facePlane(ctx, *props->to, where + ": the face it turns up to");
                    if (!fp) {
                        return tl::unexpected(fp.error());
                    }
                    other = *fp;
                }
                if (*cyl || std::abs(vdot(other->normal, dir)) > 1e-6 ||
                    std::abs(vdot(vsub(origin, other->origin), other->normal)) > 1e-4) {
                    const double sign = props->reverse ? -1.0 : 1.0;
                    const std::optional<Cylinder> c = *cyl;
                    return buildSweep(f, ctx, props->common, plane, *regions, "revolve",
                                      [&](const kernel::Profile& profile, JobContext& job) {
                                          return revolveUpTo(profile, origin, dir, sign, other, c, where, job);
                                      });
                }
                // The profile's side of the axis, and the face's (from its centre).
                Vec3 sum{};
                int count = 0;
                for (const auto& region : *regions) {
                    for (const kernel::ProfileLoop& loop : region) {
                        for (const kernel::ProfileCurve& c : loop.curves) {
                            for (const Vec2& q : c.pts) {
                                sum = vadd(sum, planePoint(plane, q));
                                ++count;
                            }
                        }
                    }
                }
                auto shape = ctx.shapeOf(props->to->body);
                auto resolved = ctx.resolver.resolve(*props->to, ctx.job.cancel);
                if (!resolved) {
                    return tl::unexpected(resolved.error());
                }
                if (!shape || resolved->elements.empty() || count == 0) {
                    return failed(ErrorCode::ReferenceBroken, where + ": the face it turns up to cannot be found.");
                }
                auto info = kernel::surfaceInfo(*shape, resolved->elements.front());
                if (!info) {
                    return failed(info.error().code, where + ": " + info.error().message);
                }
                const auto radial = [&](Vec3 p) {
                    const Vec3 w = vsub(p, origin);
                    return vunit(vsub(w, vmul(dir, vdot(w, dir))));
                };
                const auto a = radial(vmul(sum, 1.0 / count));
                const auto b = radial(info->centroid);
                if (!a || !b) {
                    return invalid(where + ": the profile or the face lies on the axis; the turn cannot be found.");
                }
                double turn = std::atan2(vdot(vcross(*a, *b), dir), vdot(*a, *b));
                if (props->reverse) {
                    turn = -turn;
                }
                if (turn <= 1e-9) {
                    turn += kTwoPi;
                }
                signedAngle = props->reverse ? -turn : turn;
            } else if (props->symmetric) {
                // Mid-plane: start half the angle back, by turning the sketch plane about the axis.
                const double back = -signedAngle / 2;
                plane.origin = vadd(origin, turnAbout(vsub(plane.origin, origin), dir, back));
                plane.normal = turnAbout(plane.normal, dir, back);
                plane.xDir = turnAbout(plane.xDir, dir, back);
            }
            return buildSweep(f, ctx, props->common, plane, *regions, "revolve",
                              [&](const kernel::Profile& profile, JobContext& job) {
                                  return kernel::revolve(profile, origin, dir, signedAngle, job);
                              });
        } catch (const std::bad_alloc&) {
            return failed(ErrorCode::Internal, featureLabel(f) + ": out of memory");
        } catch (...) {
            return failed(ErrorCode::Internal, featureLabel(f) + ": unexpected failure");
        }
    }
};

} // namespace

std::unique_ptr<IFeatureType> makeRevolveFeatureType()
{
    return std::make_unique<RevolveType>();
}

std::string_view revolvePropsSchema()
{
    return schema();
}

} // namespace ray::doc::features
