// The "split_body" feature type (split_body_feature.h).
#include "split_body_feature.h"

#include "feature_props.h"

#include <ray/naming.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <new>
#include <utility>

namespace ray::doc::features {
namespace {

const std::string& schema()
{
    static const std::string text =
        objectSchema(R"("body","plane","newBody")",
                     R"("body":)" + uuidSchema() + R"(,"plane":)" + planeSchema() + R"(,"newBody":)" + uuidSchema());
    return text;
}

struct Props {
    BodyId body;
    PlaneRef plane;
    BodyId newBody;
};

Result<Props> parse(const Feature& f, bool strict)
{
    const std::string where = featureLabel(f);
    auto root = PropsReader::parse(where, f.propsJson);
    if (!root) {
        return tl::unexpected(root.error());
    }
    const PropsReader r(where, *root);
    if (strict) {
        if (auto ok = r.onlyKeys({"body", "newBody", "plane"}); !ok) {
            return tl::unexpected(ok.error());
        }
    }
    Props out;
    auto body = r.uuid("body", "body");
    if (!body) {
        return tl::unexpected(body.error());
    }
    out.body = BodyId{*body};
    auto plane = readPlaneRef(r, "plane", "plane");
    if (!plane) {
        return tl::unexpected(plane.error());
    }
    out.plane = std::move(*plane);
    auto fresh = r.uuid("newBody", "newBody");
    if (!fresh) {
        return tl::unexpected(fresh.error());
    }
    out.newBody = BodyId{*fresh};
    if (out.newBody == out.body) {
        return r.error("newBody", "must be another body than the one split");
    }
    return out;
}

class SplitBodyType final : public IFeatureType, public ParametricType, public detail::BodyDeclaration {
public:
    std::string_view typeName() const override { return kSplitBodyType; }
    std::string_view propsSchemaJson() const override { return schema(); }
    std::string_view title() const override { return "Split Body"; }

    std::vector<naming::TopoRef> references(const Feature& f) const override
    {
        auto props = parse(f, false);
        if (!props || !props->plane.face) {
            return {};
        }
        return {*props->plane.face};
    }

    std::vector<BodyId> bodiesWritten(const Feature& f) const override
    {
        auto props = parse(f, false);
        return props ? std::vector<BodyId>{props->body, props->newBody} : std::vector<BodyId>{};
    }
    bool writesOnlyDeclared() const override { return true; }

    std::vector<BodyId> createdBodies(const Feature& f) const override
    {
        auto props = parse(f, false);
        return props ? std::vector<BodyId>{props->newBody} : std::vector<BodyId>{};
    }

    Status validate(const DocState& state, std::size_t, const Feature& f) const override
    {
        auto props = parse(f, true);
        if (!props) {
            return tl::unexpected(props.error());
        }
        if (props->plane.datum) {
            if (auto datum = earlierFeature(state, f, *props->plane.datum, "datum_plane", "datum plane"); !datum) {
                return tl::unexpected(datum.error());
            }
        }
        if (std::none_of(state.bodies.begin(), state.bodies.end(),
                         [&](const Body& b) { return b.id == props->body; })) {
            return invalid(featureLabel(f) + ": 'body' names body " + props->body.value.toString() +
                           ", which is not in the document");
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
    static Result<FeatureOutput> build(const Feature& f, RebuildContext& ctx)
    {
        const std::string where = featureLabel(f);
        auto props = parse(f, false);
        if (!props) {
            return tl::unexpected(props.error());
        }
        auto plane = resolvePlaneRef(props->plane, ctx, f, where + ": the splitting plane");
        if (!plane) {
            return tl::unexpected(plane.error());
        }
        auto shape = ctx.shapeOf(props->body);
        if (!shape) {
            return failed(shape.error().code, where + ": " + shape.error().message);
        }
        if (shape->isNull() || shape->count(kernel::SubKind::Solid) == 0) {
            return failed(ErrorCode::ReferenceBroken, where + ": the body to split is not built.");
        }
        const naming::ElementMap& map = ctx.mapOf(props->body);
        // A plane that clearly misses the body is told from the body's box in the plane's frame (z along the normal),
        // before any boolean; one that only grazes it is told by the booleans' own messages below.
        {
            const Vec3 y = planeYDir(*plane);
            Xform frame{};
            const std::array<Vec3, 3> rows{plane->xDir, y, plane->normal};
            for (int i = 0; i < 3; ++i) {
                const Vec3 r = rows[static_cast<std::size_t>(i)];
                frame.m[i * 4 + 0] = r.x;
                frame.m[i * 4 + 1] = r.y;
                frame.m[i * 4 + 2] = r.z;
                frame.m[i * 4 + 3] = -vdot(r, plane->origin);
            }
            if (auto inPlane = kernel::boundsIn(*shape, frame)) {
                constexpr double kClear = 1e-3;
                if (inPlane->max.z < -kClear || inPlane->min.z > kClear) {
                    return failed(ErrorCode::KernelFailure,
                                  where + ": the plane does not cut the body: all of it lies " +
                                      (inPlane->min.z > kClear ? "on the side the plane's normal points to"
                                                               : "behind the plane") +
                                      ". Move the plane through the body.");
                }
            }
        }
        // The box on the normal side: a square on the plane around the body's centre, wider and deeper than the body.
        const Box3 box = kernel::bounds(*shape);
        const Vec3 centre = vmul(vadd(box.min, box.max), 0.5);
        const double size = std::max(1.0, vnorm(vsub(box.max, box.min)));
        const Vec3 y = planeYDir(*plane);
        const Vec3 d = vsub(centre, plane->origin);
        const double u = vdot(d, plane->xDir);
        const double v = vdot(d, y);
        const double h = 2 * size;
        const std::array<Vec2, 4> corners{Vec2{u - h, v - h}, Vec2{u + h, v - h}, Vec2{u + h, v + h},
                                          Vec2{u - h, v + h}};
        kernel::ProfileLoop loop;
        loop.tag = 1;
        for (std::size_t i = 0; i < 4; ++i) {
            loop.curves.push_back(kernel::ProfileCurve{kernel::ProfileCurve::Kind::Line,
                                                       {corners[i], corners[(i + 1) % 4]},
                                                       0.0,
                                                       false,
                                                       static_cast<std::uint64_t>(i + 1)});
        }
        const double depth = std::abs(vdot(d, plane->normal)) + 2 * size;
        const kernel::Profile profile{*plane, {loop}};
        JobContext sweepJob{ctx.job.cancel, ctx.job.progress.sub(0.2)};
        auto swept = kernel::extrude(profile, depth, 0.0, sweepJob);
        if (!swept) {
            if (swept.error().code == ErrorCode::Cancelled) {
                return tl::unexpected(swept.error());
            }
            return failed(swept.error().code,
                          where + ": the splitting box could not be made: " + swept.error().message);
        }
        naming::NamingInput toolInput{f.id, std::string("split"), {}, nullptr, &swept->op.shape, swept->origins};
        auto toolNamed = naming::propagate(toolInput);
        if (!toolNamed) {
            return failed(ErrorCode::Internal,
                          where + ": naming the splitting box failed: " + toolNamed.error().message);
        }
        FeatureOutput out;
        const std::array<const naming::ElementMap*, 2> maps{&map, &toolNamed->map};
        const std::array<const kernel::Shape*, 2> shapes{&*shape, &swept->op.shape};
        const auto piece = [&](kernel::BoolOp op, const BodyId& to) -> Status {
            JobContext job{ctx.job.cancel, ctx.job.progress.sub(0.4)};
            auto made = kernel::boolean(op, *shape, swept->op.shape, job);
            if (!made) {
                if (made.error().code == ErrorCode::Cancelled) {
                    return tl::unexpected(made.error());
                }
                const std::string& m = made.error().message;
                const bool allFront = m.find("whole body") != std::string::npos; // cut: all removed; common: all kept
                const bool allBehind =
                    m.find("does not remove") != std::string::npos || m.find("is empty") != std::string::npos;
                if (allFront || allBehind) {
                    return failed(ErrorCode::KernelFailure,
                                  where + ": the plane does not cut the body: all of it lies " +
                                      (allFront ? "on the side the plane's normal points to" : "behind the plane") +
                                      ". Move the plane through the body.");
                }
                return failed(made.error().code, where + ": " + m);
            }
            for (const std::string& w : made->warnings) {
                out.warnings.push_back(where + ": " + w);
            }
            naming::NamingInput input{
                f.id, std::string(kSplitBodyType), maps, &made->history, &made->shape, {}, std::span(shapes)};
            auto named = naming::propagate(input);
            if (!named) {
                return failed(ErrorCode::Internal, where + ": naming the result failed: " + named.error().message);
            }
            out.bodies.push_back(BodyUpdate{to, made->shape, std::move(named->map), std::move(named->lineage)});
            return {};
        };
        if (auto ok = piece(kernel::BoolOp::Cut, props->body); !ok) {
            return tl::unexpected(ok.error());
        }
        if (auto ok = piece(kernel::BoolOp::Intersect, props->newBody); !ok) {
            return tl::unexpected(ok.error());
        }
        ctx.job.progress.set(1.0);
        return out;
    }
};

} // namespace

std::unique_ptr<IFeatureType> makeSplitBodyFeatureType()
{
    return std::make_unique<SplitBodyType>();
}

std::string_view splitBodyPropsSchema()
{
    return schema();
}

} // namespace ray::doc::features
