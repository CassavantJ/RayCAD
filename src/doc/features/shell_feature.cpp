// The "shell" feature type (shell_feature.h).
#include "shell_feature.h"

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
        R"("faces","thickness")",
        R"("faces":)" + faceListSchema("The faces to remove, all on one body: the shell is open there") +
            R"(,"thickness":)" + lengthSchema("Wall thickness") +
            R"(,"outward":{"type":"boolean","description":"Walls outside the body's surface instead of inside"})");
    return text;
}

struct Props {
    std::vector<naming::TopoRef> faces;
    Value thickness;
    bool outward = false;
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
        if (auto ok = r.onlyKeys({"faces", "outward", "thickness"}); !ok) {
            return tl::unexpected(ok.error());
        }
    }
    Props out;
    auto faces = readFaceRefs(r, "faces");
    if (!faces) {
        return tl::unexpected(faces.error());
    }
    out.faces = std::move(*faces);
    auto thickness = r.numeric("thickness", "thickness");
    if (!thickness) {
        return tl::unexpected(thickness.error());
    }
    out.thickness = std::move(*thickness);
    auto outward = r.optBool("outward", "outward", false);
    if (!outward) {
        return tl::unexpected(outward.error());
    }
    out.outward = *outward;
    return out;
}

class ShellType final : public IFeatureType,
                        public ParametricType,
                        public detail::BodyDeclaration,
                        public detail::ParametersFromProps {
public:
    std::string_view typeName() const override { return kShellType; }
    std::string_view propsSchemaJson() const override { return schema(); }
    std::string_view title() const override { return "Shell"; }

    std::vector<naming::TopoRef> references(const Feature& f) const override
    {
        auto props = parse(f, false);
        return props ? props->faces : std::vector<naming::TopoRef>{};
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
        auto props = parse(f, false);
        if (!props) {
            return tl::unexpected(props.error());
        }
        auto thickness =
            evaluateNumeric(props->thickness, ctx.paramValues, Parameter::Kind::Length, where, "thickness");
        if (!thickness) {
            return tl::unexpected(thickness.error());
        }
        if (!(*thickness > 0)) {
            return invalid(where + ": the 'thickness' must be greater than 0.");
        }
        const BodyId body = props->faces.front().body;
        auto shape = ctx.shapeOf(body);
        if (!shape) {
            return failed(shape.error().code, where + ": " + shape.error().message);
        }
        const naming::ElementMap& map = ctx.mapOf(body);
        auto faces = resolveFaceRefs(ctx, props->faces, where, "face to remove");
        if (!faces) {
            return tl::unexpected(faces.error());
        }
        FeatureOutput out;
        out.warnings = std::move(faces->warnings);
        JobContext job{ctx.job.cancel, ctx.job.progress.sub(0.9)};
        auto op = kernel::shell(*shape, faces->faces, props->outward ? -*thickness : *thickness, job);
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
        naming::NamingInput input{f.id, std::string(kShellType), maps, &op->history, &op->shape, {}, std::span(shapes)};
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

std::unique_ptr<IFeatureType> makeShellFeatureType()
{
    return std::make_unique<ShellType>();
}

std::string_view shellPropsSchema()
{
    return schema();
}

} // namespace ray::doc::features
