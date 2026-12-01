// The "mirror" feature type (mirror_feature.h).
#include "mirror_feature.h"

#include "feature_props.h"
#include "replicate.h"

#include <algorithm>
#include <exception>
#include <new>
#include <utility>

namespace ray::doc::features {
namespace {

using json::Value;

const std::string& schema()
{
    static const std::string text = objectSchema(
        R"("plane")",
        R"("plane":)" + planeSchema() + R"(,"features":)" +
            idListSchema("Earlier features of one body to mirror (extrudes and revolves that join or cut, holes)") +
            R"(,"body":)" + uuidSchema() + R"(,"bodies":)" + idListSchema("Whole bodies to mirror") +
            R"(,"merge":{"type":"boolean","description":"Bodies: join the mirror image to its body (default) or make )"
            R"(it a new body"},"newBodies":)" +
            idListSchema("Bodies: the new bodies the images go to when they are not joined"));
    return text;
}

struct Props {
    PlaneRef plane;
    std::vector<FeatureId> features;
    BodyId body;
    std::vector<BodyId> bodies;
    bool merge = true;
    std::vector<BodyId> newBodies;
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
        if (auto ok = r.onlyKeys({"bodies", "body", "features", "merge", "newBodies", "plane"}); !ok) {
            return tl::unexpected(ok.error());
        }
    }
    Props out;
    auto plane = readPlaneRef(r, "plane", "plane");
    if (!plane) {
        return tl::unexpected(plane.error());
    }
    out.plane = std::move(*plane);
    const bool hasFeatures = r.find("features") != nullptr;
    const bool hasBodies = r.find("bodies") != nullptr;
    if (hasFeatures == hasBodies) {
        return r.error("features", "or 'bodies' must be given, not both: mirror features of a body, or whole bodies");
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
        return out;
    }
    auto ids = readIdList(r, "bodies");
    if (!ids) {
        return tl::unexpected(ids.error());
    }
    for (const Uuid& id : *ids) {
        out.bodies.push_back(BodyId{id});
    }
    auto merge = r.optBool("merge", "merge", true);
    if (!merge) {
        return tl::unexpected(merge.error());
    }
    out.merge = *merge;
    if (!out.merge) {
        auto fresh = readIdList(r, "newBodies");
        if (!fresh) {
            return tl::unexpected(fresh.error());
        }
        for (const Uuid& id : *fresh) {
            out.newBodies.push_back(BodyId{id});
        }
        if (out.newBodies.size() != out.bodies.size()) {
            return r.error("newBodies", "must name one new body for every body mirrored (" +
                                            std::to_string(out.bodies.size()) + ")");
        }
        for (const BodyId& b : out.newBodies) {
            if (std::find(out.bodies.begin(), out.bodies.end(), b) != out.bodies.end()) {
                return r.error("newBodies", "must be bodies other than those mirrored");
            }
        }
    }
    return out;
}

class MirrorType final : public IFeatureType, public ParametricType, public detail::BodyDeclaration {
public:
    std::string_view typeName() const override { return kMirrorType; }
    std::string_view propsSchemaJson() const override { return schema(); }
    std::string_view title() const override { return "Mirror"; }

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
        if (!props) {
            return {};
        }
        if (!props->features.empty()) {
            return {props->body};
        }
        return props->merge ? props->bodies : props->newBodies;
    }
    bool writesOnlyDeclared() const override { return true; }

    std::vector<BodyId> createdBodies(const Feature& f) const override
    {
        auto props = parse(f, false);
        return props && props->features.empty() && !props->merge ? props->newBodies : std::vector<BodyId>{};
    }

    Status validate(const DocState& state, std::size_t, const Feature& f) const override
    {
        auto props = parse(f, true);
        if (!props) {
            return tl::unexpected(props.error());
        }
        const std::string where = featureLabel(f);
        if (props->plane.datum) {
            if (auto datum = earlierFeature(state, f, *props->plane.datum, "datum_plane", "datum plane"); !datum) {
                return tl::unexpected(datum.error());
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
    static Result<FeatureOutput> build(const Feature& f, RebuildContext& ctx)
    {
        const std::string where = featureLabel(f);
        auto props = parse(f, false);
        if (!props) {
            return tl::unexpected(props.error());
        }
        auto plane = resolvePlaneRef(props->plane, ctx, f, where + ": the mirror plane");
        if (!plane) {
            return tl::unexpected(plane.error());
        }
        InstanceMove move;
        move.mirror = true;
        move.plane = *plane;
        const std::vector<InstanceMove> moves{move};
        if (!props->features.empty()) {
            return replicateFeatures(f, "mirror", props->features, props->body, moves, ctx);
        }
        return replicateBodies(f, "mirror", props->bodies, moves, props->merge, props->newBodies, ctx);
    }
};

} // namespace

std::unique_ptr<IFeatureType> makeMirrorFeatureType()
{
    return std::make_unique<MirrorType>();
}

std::string_view mirrorPropsSchema()
{
    return schema();
}

} // namespace ray::doc::features
