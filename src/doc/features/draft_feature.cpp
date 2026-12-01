// The "draft" feature type (draft_feature.h).
#include "draft_feature.h"

#include "face_refs.h"
#include "feature_props.h"

#include <ray/naming.h>

#include <array>
#include <exception>
#include <new>
#include <utility>

namespace ray::doc::features {
namespace {

using json::Value;

const std::string& schema()
{
    static const std::string text = objectSchema(
        R"("faces","neutral","angle")",
        R"("faces":)" + faceListSchema("The faces to draft, all on one body (planar, cylindrical or conical)") +
            R"(,"neutral":)" + planeSchema() + R"(,"angle":)" + angleSchema("Draft angle") +
            R"(,"reverse":{"type":"boolean","description":"Pull against the neutral plane's normal"})");
    return text;
}

struct Props {
    std::vector<naming::TopoRef> faces;
    PlaneRef neutral;
    Value angle;
    bool reverse = false;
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
        if (auto ok = r.onlyKeys({"angle", "faces", "neutral", "reverse"}); !ok) {
            return tl::unexpected(ok.error());
        }
    }
    Props out;
    auto faces = readFaceRefs(r, "faces");
    if (!faces) {
        return tl::unexpected(faces.error());
    }
    out.faces = std::move(*faces);
    auto neutral = readPlaneRef(r, "neutral", "neutral");
    if (!neutral) {
        return tl::unexpected(neutral.error());
    }
    out.neutral = std::move(*neutral);
    auto angle = r.numeric("angle", "angle");
    if (!angle) {
        return tl::unexpected(angle.error());
    }
    out.angle = std::move(*angle);
    auto reverse = r.optBool("reverse", "reverse", false);
    if (!reverse) {
        return tl::unexpected(reverse.error());
    }
    out.reverse = *reverse;
    return out;
}

class DraftType final : public IFeatureType, public ParametricType, public detail::BodyDeclaration {
public:
    std::string_view typeName() const override { return kDraftType; }
    std::string_view propsSchemaJson() const override { return schema(); }
    std::string_view title() const override { return "Draft"; }

    std::vector<naming::TopoRef> references(const Feature& f) const override
    {
        auto props = parse(f, false);
        if (!props) {
            return {};
        }
        std::vector<naming::TopoRef> out = props->faces;
        if (props->neutral.face) {
            out.push_back(*props->neutral.face);
        }
        return out;
    }

    std::vector<BodyId> bodiesWritten(const Feature& f) const override
    {
        auto props = parse(f, false);
        return props ? std::vector<BodyId>{props->faces.front().body} : std::vector<BodyId>{};
    }
    bool writesOnlyDeclared() const override { return true; }

    Status validate(const DocState& state, std::size_t, const Feature& f) const override
    {
        auto props = parse(f, true);
        if (!props) {
            return tl::unexpected(props.error());
        }
        if (props->neutral.datum) {
            if (auto datum = earlierFeature(state, f, *props->neutral.datum, "datum_plane", "datum plane"); !datum) {
                return tl::unexpected(datum.error());
            }
        }
        return checkNumeric(props->angle, documentParams(state), Parameter::Kind::Angle, featureLabel(f), "angle");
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
        auto angle = evaluateNumeric(props->angle, ctx.paramValues, Parameter::Kind::Angle, where, "angle");
        if (!angle) {
            return tl::unexpected(angle.error());
        }
        auto neutral = resolvePlaneRef(props->neutral, ctx, f, where + ": the neutral plane");
        if (!neutral) {
            return tl::unexpected(neutral.error());
        }
        if (props->reverse) {
            neutral->normal = vmul(neutral->normal, -1.0);
        }
        const BodyId body = props->faces.front().body;
        auto shape = ctx.shapeOf(body);
        if (!shape) {
            return failed(shape.error().code, where + ": " + shape.error().message);
        }
        const naming::ElementMap& map = ctx.mapOf(body);
        auto faces = resolveFaceRefs(ctx, props->faces, where, "face to draft");
        if (!faces) {
            return tl::unexpected(faces.error());
        }
        FeatureOutput out;
        out.warnings = std::move(faces->warnings);
        JobContext job{ctx.job.cancel, ctx.job.progress.sub(0.9)};
        auto op = kernel::draft(*shape, faces->faces, *neutral, *angle, job);
        if (!op) {
            if (op.error().code == ErrorCode::Cancelled) {
                return tl::unexpected(op.error());
            }
            return failed(op.error().code, where + ": " + op.error().message);
        }
        for (const std::string& w : op->warnings) {
            out.warnings.push_back(where + ": " + w);
        }
        const std::array<const naming::ElementMap*, 1> maps{&map};
        const std::array<const kernel::Shape*, 1> shapes{&*shape};
        naming::NamingInput input{f.id, std::string(kDraftType), maps, &op->history, &op->shape, {}, std::span(shapes)};
        auto named = naming::propagate(input);
        if (!named) {
            return failed(ErrorCode::Internal, where + ": naming the result failed: " + named.error().message);
        }
        ctx.job.progress.set(1.0);
        out.bodies.push_back(BodyUpdate{body, op->shape, std::move(named->map), std::move(named->lineage)});
        return out;
    }
};

} // namespace

std::unique_ptr<IFeatureType> makeDraftFeatureType()
{
    return std::make_unique<DraftType>();
}

std::string_view draftPropsSchema()
{
    return schema();
}

} // namespace ray::doc::features
