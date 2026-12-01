// The "fillet" feature type and the blend code it shares with "chamfer" (fillet_feature.h).
#include "fillet_feature.h"

#include "feature_props.h"

#include <ray/naming.h>

#include <algorithm>
#include <array>
#include <exception>
#include <new>
#include <set>
#include <utility>

namespace ray::doc::features {
namespace {

using json::Value;

const std::string& filletSchema()
{
    static const std::string text = objectSchema(
        R"("radius")",
        R"("edges":{"type":"array","minItems":1,"items":)" + topoRefSchema() +
            R"(,"description":"The edges to round, all on one body"},"radius":)" + lengthSchema("Fillet radius") +
            R"(,"radius2":)" +
            lengthSchema(
                "Variable fillet: the radius at the end of each edge's run, 'radius' being the one at its start") +
            R"(,"faces1":{"type":"array","minItems":1,"items":)" + topoRefSchema() +
            R"(,"description":"Face fillet: the first set of faces, instead of 'edges'"},"faces2":{"type":"array",)"
            R"("minItems":1,"items":)" +
            topoRefSchema() +
            R"(,"description":"Face fillet: the second set; every edge between the sets is rounded"})");
    return text;
}

struct BlendProps {
    std::vector<naming::TopoRef> edges;
    Value size;
    std::optional<Value> size2;                  // fillet: the radius at the end (variable)
    std::vector<naming::TopoRef> faces1, faces2; // fillet: a face fillet, instead of edges
};

std::string ordinal(std::size_t i, std::size_t n)
{
    return n == 1 ? "its edge" : "edge " + std::to_string(i + 1) + " of " + std::to_string(n);
}

class BlendType final : public IFeatureType,
                        public ParametricType,
                        public detail::BodyDeclaration,
                        public detail::ParametersFromProps {
public:
    explicit BlendType(const BlendKind& kind) : kind_(kind) {}

    std::string_view typeName() const override { return kind_.type; }
    std::string_view propsSchemaJson() const override { return kind_.schema; }
    std::string_view title() const override { return kind_.title; }

    std::vector<naming::TopoRef> references(const Feature& f) const override
    {
        auto props = parse(f, false);
        if (!props) {
            return {};
        }
        std::vector<naming::TopoRef> out = props->edges;
        out.insert(out.end(), props->faces1.begin(), props->faces1.end());
        out.insert(out.end(), props->faces2.begin(), props->faces2.end());
        return out;
    }

    std::vector<BodyId> bodiesWritten(const Feature& f) const override
    {
        auto props = parse(f, false);
        if (!props) {
            return {};
        }
        return {props->edges.empty() ? props->faces1.front().body : props->edges.front().body};
    }
    bool writesOnlyDeclared() const override { return true; }

    Status validate(const DocState& state, std::size_t, const Feature& f) const override
    {
        auto props = parse(f, true);
        if (!props) {
            return tl::unexpected(props.error());
        }
        if (props->size2) {
            if (auto ok = checkNumeric(*props->size2, documentParams(state), Parameter::Kind::Length, featureLabel(f),
                                       "radius2");
                !ok) {
                return ok;
            }
        }
        return checkNumeric(props->size, documentParams(state), Parameter::Kind::Length, featureLabel(f),
                            std::string(kind_.size));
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
    Result<BlendProps> parse(const Feature& f, bool strict) const
    {
        const std::string where = featureLabel(f);
        auto root = PropsReader::parse(where, f.propsJson);
        if (!root) {
            return tl::unexpected(root.error());
        }
        const PropsReader r(where, *root);
        if (strict) {
            auto ok = kind_.fillet ? r.onlyKeys({"edges", "faces1", "faces2", "radius", "radius2"})
                                   : r.onlyKeys({"edges", kind_.size});
            if (!ok) {
                return tl::unexpected(ok.error());
            }
        }
        BlendProps out;
        if (kind_.fillet && r.find("radius2") != nullptr) {
            auto size2 = r.numeric("radius2", "radius2");
            if (!size2) {
                return tl::unexpected(size2.error());
            }
            out.size2 = std::move(*size2);
        }
        if (kind_.fillet && (r.find("faces1") != nullptr || r.find("faces2") != nullptr)) {
            // A face fillet: every edge between the two sets of faces.
            if (r.find("edges") != nullptr) {
                return r.error("edges", "does not go with 'faces1' and 'faces2': round edges, or the edges between "
                                        "two sets of faces");
            }
            for (const auto& [key, slot] :
                 {std::pair<const char*, std::vector<naming::TopoRef>*>{"faces1", &out.faces1},
                  std::pair<const char*, std::vector<naming::TopoRef>*>{"faces2", &out.faces2}}) {
                const Value* list = r.find(key);
                if (list == nullptr || !list->isArray() || list->asArray().empty()) {
                    return r.error(key, "must list at least one face");
                }
                for (std::size_t i = 0; i < list->asArray().size(); ++i) {
                    const std::string field = std::string(key) + "[" + std::to_string(i) + "]";
                    auto ref = topoRefFromJson(r, list->asArray()[i], field);
                    if (!ref) {
                        return tl::unexpected(ref.error());
                    }
                    if (ref->kind != kernel::SubKind::Face) {
                        return r.error(field, "must be a face");
                    }
                    if (!out.faces1.empty() && ref->body != out.faces1.front().body) {
                        return r.error(field, "is on another body; a fillet rounds one body");
                    }
                    slot->push_back(std::move(*ref));
                }
            }
            auto size = r.numeric(kind_.size, kind_.size);
            if (!size) {
                return tl::unexpected(size.error());
            }
            out.size = std::move(*size);
            return out;
        }
        const Value* edges = r.find("edges");
        if (edges == nullptr || !edges->isArray() || edges->asArray().empty()) {
            return r.error("edges", "must list at least one edge");
        }
        for (std::size_t i = 0; i < edges->asArray().size(); ++i) {
            const std::string field = "edges[" + std::to_string(i) + "]";
            auto ref = topoRefFromJson(r, edges->asArray()[i], field);
            if (!ref) {
                return tl::unexpected(ref.error());
            }
            if (ref->kind != kernel::SubKind::Edge) {
                return r.error(field, std::string("must be an edge; a ") + subKindName(ref->kind) + " cannot be " +
                                          (kind_.fillet ? "filleted" : "chamfered"));
            }
            if (!out.edges.empty() && ref->body != out.edges.front().body) {
                return r.error(field,
                               "is on another body; one " + std::string(kind_.type) + " blends edges of one body only");
            }
            out.edges.push_back(std::move(*ref));
        }
        auto size = r.numeric(kind_.size, kind_.size);
        if (!size) {
            return tl::unexpected(size.error());
        }
        out.size = std::move(*size);
        return out;
    }

    Result<FeatureOutput> build(const Feature& f, RebuildContext& ctx) const
    {
        const std::string where = featureLabel(f);
        auto props = parse(f, false);
        if (!props) {
            return tl::unexpected(props.error());
        }
        auto size = evaluateNumeric(props->size, ctx.paramValues, Parameter::Kind::Length, where, kind_.size);
        if (!size) {
            return tl::unexpected(size.error());
        }
        if (!(*size > 0)) {
            return invalid(where + ": the " + std::string(kind_.size) + " must be greater than 0.");
        }
        std::optional<double> size2;
        if (props->size2) {
            auto v = evaluateNumeric(*props->size2, ctx.paramValues, Parameter::Kind::Length, where, "radius2");
            if (!v) {
                return tl::unexpected(v.error());
            }
            if (!(*v > 0)) {
                return invalid(where + ": the 'radius2' must be greater than 0.");
            }
            size2 = *v;
        }
        const BodyId body = props->edges.empty() ? props->faces1.front().body : props->edges.front().body;
        auto shape = ctx.shapeOf(body);
        if (!shape) {
            return failed(shape.error().code, where + ": " + shape.error().message);
        }
        const naming::ElementMap& map = ctx.mapOf(body);
        FeatureOutput out;
        std::set<std::uint32_t> edges;
        std::set<std::uint32_t> exact; // given by a reference that resolved Exact (naming.h NamingInput::exactInputs)
        std::vector<std::string> broken;
        if (!props->faces1.empty()) {
            // A face fillet: the edges between the two sets, as the faces are where the feature stands.
            std::set<std::uint32_t> sides[2];
            for (int k = 0; k < 2; ++k) {
                const std::vector<naming::TopoRef>& set = k == 0 ? props->faces1 : props->faces2;
                for (std::size_t i = 0; i < set.size(); ++i) {
                    Result<naming::Resolved> r = ctx.resolver.resolve(set[i], ctx.job.cancel);
                    if (!r) {
                        return tl::unexpected(std::move(r.error()));
                    }
                    if (!r->usable()) {
                        broken.push_back("face " + std::to_string(i + 1) + " of set " + std::to_string(k + 1) +
                                         (r->state == naming::ResolveState::Repaired
                                              ? " could not be found exactly: confirm it in the reference review, or "
                                                "pick it again"
                                              : " no longer exists: pick it again or remove it"));
                        continue;
                    }
                    for (const kernel::SubId& face : r->elements) {
                        for (const kernel::SubId& e : kernel::adjacent(*shape, face, kernel::SubKind::Edge)) {
                            sides[k].insert(e.index);
                        }
                    }
                }
            }
            for (const std::uint32_t e : sides[0]) {
                if (sides[1].count(e) != 0) {
                    edges.insert(e);
                }
            }
            if (broken.empty() && edges.empty()) {
                return invalid(where + ": the two sets of faces share no edge; a face fillet rounds the edges where "
                                       "they meet.");
            }
        }
        const std::size_t n = props->edges.size();
        for (std::size_t i = 0; i < n; ++i) {
            Result<naming::Resolved> resolved = ctx.resolver.resolve(props->edges[i], ctx.job.cancel);
            if (!resolved) {
                return tl::unexpected(std::move(resolved.error())); // cancelled with the rebuild
            }
            const naming::Resolved& r = *resolved;
            if (!r.usable()) {
                if (r.state == naming::ResolveState::Repaired) {
                    broken.push_back(ordinal(i, n) + " could not be found exactly; a likely match was found (" +
                                     r.reason + "): confirm it in the reference review, or pick the edge again");
                } else {
                    broken.push_back(ordinal(i, n) + " no longer exists" +
                                     (r.reason.empty() ? std::string() : " (" + r.reason + ")") +
                                     ": pick it again or remove it");
                }
                continue;
            }
            for (const kernel::SubId& e : r.elements) {
                if (e.kind != kernel::SubKind::Edge) {
                    return failed(ErrorCode::ReferenceBroken,
                                  where + ": " + ordinal(i, n) + " now resolves to something that is not an edge.");
                }
                edges.insert(e.index);
                if (r.state == naming::ResolveState::Exact) {
                    exact.insert(e.index);
                }
            }
            if (r.state == naming::ResolveState::Split) {
                out.warnings.push_back(where + ": " + ordinal(i, n) + " was split by an earlier change; all " +
                                       std::to_string(r.elements.size()) + " pieces are blended.");
            } else if (r.state == naming::ResolveState::Merged) {
                // (The words of the reference review's row: a Merged edge may have grown, shrunk or been reshaped.)
                out.warnings.push_back(where + ": " + ordinal(i, n) + " changed shape; the whole edge is blended.");
            } else if (r.state == naming::ResolveState::Repaired) {
                out.warnings.push_back(where + ": " + ordinal(i, n) + " uses a repair the user confirmed.");
            }
        }
        if (!broken.empty()) {
            std::string message = where + ": ";
            for (std::size_t i = 0; i < broken.size(); ++i) {
                message += (i ? "; " : "") + broken[i];
            }
            return failed(ErrorCode::ReferenceBroken, message + ".");
        }
        std::vector<kernel::SubId> picked;
        for (const std::uint32_t e : edges) {
            picked.push_back(kernel::SubId{kernel::SubKind::Edge, e});
        }
        JobContext job{ctx.job.cancel, ctx.job.progress.sub(0.9)};
        auto op = !kind_.fillet ? kernel::chamfer(*shape, picked, *size, job)
                  : size2       ? kernel::filletVariable(*shape, picked, *size, *size2, job)
                                : kernel::fillet(*shape, picked, *size, job);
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
        naming::NamingInput input{f.id, std::string(kind_.type), maps, &op->history, &op->shape, {}, std::span(shapes)};
        std::vector<kernel::SubId> exactEdges;
        for (const std::uint32_t e : exact) {
            exactEdges.push_back(kernel::SubId{kernel::SubKind::Edge, e});
        }
        input.exactInputs = exactEdges;
        auto named = naming::propagate(input);
        if (!named) {
            return failed(ErrorCode::Internal, where + ": naming the result failed: " + named.error().message);
        }
        ctx.job.progress.set(1.0);
        out.bodies.push_back(BodyUpdate{body, op->shape, std::move(named->map), std::move(named->lineage)});
        return out;
    }

    BlendKind kind_;
};

} // namespace

std::unique_ptr<IFeatureType> makeBlendFeatureType(const BlendKind& kind)
{
    return std::make_unique<BlendType>(kind);
}

std::unique_ptr<IFeatureType> makeFilletFeatureType()
{
    return makeBlendFeatureType(BlendKind{kFilletType, "Fillet", "radius", filletSchema(), true});
}

std::string_view filletPropsSchema()
{
    return filletSchema();
}

} // namespace ray::doc::features
