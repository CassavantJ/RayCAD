// The sketch mode's helpers (ray_api/sketch_edit.h). They reuse doc's own readers and writers of the sketch props
// (src/doc/features, private to doc and its friends, as viewer.cpp uses naming's resolver), so the UI writes exactly
// the form the commands read.
#include <ray_api/feature_edit.h>
#include <ray_api/sketch_edit.h>

#include "../doc/features/datum_plane_feature.h"
#include "../doc/features/feature_props.h"
#include "../doc/features/reference_geometry.h"
#include "../doc/features/sketch_feature.h"
#include "../doc/features/sketch_json.h"
#include "../sketch/dxf.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <map>
#include <new>
#include <type_traits>
#include <utility>
#include <variant>

namespace ray::api::sketch_edit {
namespace {

namespace json = ray::doc::json;
namespace features = ray::doc::features;

tl::unexpected<Error> fail(ErrorCode code, std::string message)
{
    return tl::unexpected<Error>(Error{code, std::move(message), {}});
}

const doc::Feature* findFeature(const doc::DocState& state, const FeatureId& id)
{
    const auto it =
        std::find_if(state.features.begin(), state.features.end(), [&](const doc::Feature& f) { return f.id == id; });
    return it == state.features.end() ? nullptr : &*it;
}

// A rebuild context over a finished build: the bodies as they are now, for resolving a face reference.
class LatestBuild final : public doc::RebuildContext {
public:
    LatestBuild(const doc::DocState& state, const std::map<std::string, double>& params,
                const naming::IResolver& resolver, JobContext& job, const doc::BuildResult& build)
        : RebuildContext(state, params, resolver, job), build_(build)
    {
    }
    Result<kernel::Shape> shapeOf(BodyId body) const override
    {
        const auto it = build_.bodies.find(body);
        if (it == build_.bodies.end() || it->second.shape.isNull()) {
            return fail(ErrorCode::NotFound, "The body " + body.value.toString() + " is not in the latest build");
        }
        return it->second.shape;
    }
    const naming::ElementMap& mapOf(BodyId body) const override
    {
        static const naming::ElementMap empty{};
        const auto it = build_.bodies.find(body);
        return it == build_.bodies.end() ? empty : it->second.map;
    }
    Result<std::vector<std::byte>> blob(const Hash256&) const override
    {
        return fail(ErrorCode::NotFound, "No stored objects here");
    }

private:
    const doc::BuildResult& build_;
};

struct PlaneContext {
    const doc::DocState& state;
    const doc::BuildResult* build;
    std::map<std::string, double> params;
    JobContext& job;
    std::unique_ptr<naming::IResolver> resolver;
};

features::DatumSource datumsOf(PlaneContext& pc, int depth);

Result<kernel::Plane> planeOfRef(PlaneContext& pc, const features::PlaneRef& ref, int depth)
{
    if (!ref.principal.empty()) {
        if (auto p = features::principalPlane(ref.principal)) {
            return *p;
        }
        return fail(ErrorCode::InvalidArgument, "Unknown principal plane '" + ref.principal + "'");
    }
    if (ref.face) {
        if (pc.build == nullptr) {
            return fail(ErrorCode::NotFound, "The document has not been built yet, so the face cannot be found");
        }
        if (!pc.resolver) {
            std::vector<naming::ResolverBody> bodies;
            for (const auto& [id, body] : pc.build->bodies) {
                if (!body.shape.isNull()) {
                    bodies.push_back(naming::ResolverBody{id, body.map, body.shape});
                }
            }
            pc.resolver = naming::makeResolver(std::move(bodies));
            if (!pc.resolver) {
                return fail(ErrorCode::Internal, "Out of memory");
            }
        }
        LatestBuild ctx(pc.state, pc.params, *pc.resolver, pc.job, *pc.build);
        return features::facePlane(ctx, *ref.face, "The sketch plane");
    }
    if (!ref.datum) {
        return fail(ErrorCode::InvalidArgument, "The plane reference is empty");
    }
    return datumsOf(pc, depth).plane(*ref.datum);
}

// Datum planes, axes and points evaluated from their props on the latest build (feature gap B9: reference_geometry.h),
// each datum they are based on in turn.
features::DatumSource datumsOf(PlaneContext& pc, int depth)
{
    const auto datum = [&pc, depth](const FeatureId& id, std::string_view type,
                                    const char* noun) -> Result<const doc::Feature*> {
        if (depth > 64) {
            return fail(ErrorCode::InvalidArgument, "The datums are based on each other in a loop");
        }
        const doc::Feature* f = findFeature(pc.state, id);
        if (f == nullptr || f->type != type) {
            return fail(ErrorCode::ReferenceBroken,
                        std::string("The ") + noun + " " + id.value.toString() + " is not in the document any more");
        }
        if (!pc.resolver) {
            std::vector<naming::ResolverBody> bodies;
            if (pc.build != nullptr) {
                for (const auto& [bid, body] : pc.build->bodies) {
                    if (!body.shape.isNull()) {
                        bodies.push_back(naming::ResolverBody{bid, body.map, body.shape});
                    }
                }
            }
            pc.resolver = naming::makeResolver(std::move(bodies));
            if (!pc.resolver) {
                return fail(ErrorCode::Internal, "Out of memory");
            }
        }
        return f;
    };
    static const doc::BuildResult kNoBuild{};
    features::DatumSource out;
    out.plane = [&pc, depth, datum](const FeatureId& id) -> Result<kernel::Plane> {
        auto f = datum(id, features::kDatumPlaneType, "datum plane");
        if (!f) {
            return tl::unexpected(f.error());
        }
        LatestBuild ctx(pc.state, pc.params, *pc.resolver, pc.job, pc.build != nullptr ? *pc.build : kNoBuild);
        return features::evaluateDatumPlane(**f, ctx, datumsOf(pc, depth + 1));
    };
    out.axis = [&pc, depth, datum](const FeatureId& id) -> Result<features::AxisLine> {
        auto f = datum(id, features::kDatumAxisType, "datum axis");
        if (!f) {
            return tl::unexpected(f.error());
        }
        LatestBuild ctx(pc.state, pc.params, *pc.resolver, pc.job, pc.build != nullptr ? *pc.build : kNoBuild);
        return features::evaluateDatumAxis(**f, ctx, datumsOf(pc, depth + 1));
    };
    out.point = [&pc, depth, datum](const FeatureId& id) -> Result<Vec3> {
        auto f = datum(id, features::kDatumPointType, "datum point");
        if (!f) {
            return tl::unexpected(f.error());
        }
        LatestBuild ctx(pc.state, pc.params, *pc.resolver, pc.job, pc.build != nullptr ? *pc.build : kNoBuild);
        return features::evaluateDatumPoint(**f, ctx, datumsOf(pc, depth + 1));
    };
    return out;
}

// The "entities" and "constraints" arrays of a model in sketch_json.h form.
std::pair<json::Value, json::Value> arraysOf(const sketch::Sketch& model)
{
    json::Value all = features::sketchToJson(model);
    const json::Value* e = all.find("entities");
    const json::Value* c = all.find("constraints");
    return {e != nullptr ? *e : json::Value::array({}), c != nullptr ? *c : json::Value::array({})};
}

json::Value parsedOrNull(std::string_view text)
{
    auto v = json::parse(text);
    return v ? std::move(*v) : json::Value();
}

} // namespace

Result<sketch::Sketch> modelOf(const doc::DocState& state, const FeatureId& id)
{
    const doc::Feature* f = findFeature(state, id);
    if (f == nullptr) {
        return fail(ErrorCode::NotFound, "The document has no feature " + id.value.toString());
    }
    if (f->type != features::kSketchType) {
        return fail(ErrorCode::InvalidArgument,
                    "'" + features::featureLabel(*f) + "' is a " + f->type + ", not a sketch");
    }
    try {
        return features::sketchOfFeature(*f, false);
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::Internal, "Out of memory");
    }
}

Result<std::string> planeJsonOf(const doc::DocState& state, const FeatureId& id)
{
    const doc::Feature* f = findFeature(state, id);
    if (f == nullptr) {
        return fail(ErrorCode::NotFound, "The document has no feature " + id.value.toString());
    }
    auto root = features::PropsReader::parse(features::featureLabel(*f), f->propsJson);
    if (!root) {
        return tl::unexpected(root.error());
    }
    const json::Value* plane = root->find("plane");
    if (plane == nullptr) {
        return fail(ErrorCode::InvalidArgument, "'" + features::featureLabel(*f) + "' has no plane");
    }
    return json::write(*plane);
}

Result<kernel::Plane> resolvePlane(const doc::DocState& state, const doc::BuildResult* build,
                                   std::string_view planeJson, JobContext& ctx)
{
    try {
        auto plane = json::parse(planeJson);
        if (!plane || !plane->isObject()) {
            return fail(ErrorCode::InvalidArgument, "The plane reference is not a JSON object");
        }
        const json::Value holder = json::Value::object({json::Member{"plane", std::move(*plane)}});
        const features::PropsReader r("The sketch plane", holder);
        auto ref = features::readPlaneRef(r, "plane", "plane");
        if (!ref) {
            return tl::unexpected(ref.error());
        }
        PlaneContext pc{state, build, {}, ctx, nullptr};
        if (auto params = doc::evaluateParameters(state.parameters)) {
            pc.params = std::move(*params);
        }
        return planeOfRef(pc, *ref, 0);
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::Internal, "Out of memory");
    } catch (const std::exception& e) {
        return fail(ErrorCode::Internal, std::string("Unexpected failure: ") + e.what());
    }
}

Result<std::pair<Vec3, Vec3>> resolveDatumAxis(const doc::DocState& state, const doc::BuildResult* build,
                                               const FeatureId& id, JobContext& ctx)
{
    try {
        PlaneContext pc{state, build, {}, ctx, nullptr};
        if (auto params = doc::evaluateParameters(state.parameters)) {
            pc.params = std::move(*params);
        }
        auto axis = datumsOf(pc, 0).axis(id);
        if (!axis) {
            return tl::unexpected(axis.error());
        }
        return std::pair<Vec3, Vec3>(axis->origin, axis->dir);
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::Internal, "Out of memory");
    } catch (const std::exception& e) {
        return fail(ErrorCode::Internal, std::string("Unexpected failure: ") + e.what());
    }
}

Result<Vec3> resolveDatumPoint(const doc::DocState& state, const doc::BuildResult* build, const FeatureId& id,
                               JobContext& ctx)
{
    try {
        PlaneContext pc{state, build, {}, ctx, nullptr};
        if (auto params = doc::evaluateParameters(state.parameters)) {
            pc.params = std::move(*params);
        }
        return datumsOf(pc, 0).point(id);
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::Internal, "Out of memory");
    } catch (const std::exception& e) {
        return fail(ErrorCode::Internal, std::string("Unexpected failure: ") + e.what());
    }
}

std::string entityAddArgs(const FeatureId& sketchId, const std::vector<sketch::Entity>& entities,
                          const std::vector<sketch::Constraint>& constraints)
{
    sketch::Sketch part{entities, constraints};
    auto [e, c] = arraysOf(part);
    json::Value::Object members{{"id", json::Value::string(sketchId.value.toString())}, {"entities", std::move(e)}};
    if (!constraints.empty()) {
        members.push_back({"constraints", std::move(c)});
    }
    return json::write(json::Value::object(std::move(members)));
}

std::string sketchSetArgs(const FeatureId& sketchId, const sketch::Sketch& model)
{
    return json::write(json::Value::object(
        {{"id", json::Value::string(sketchId.value.toString())}, {"sketch", features::sketchToJson(model)}}));
}

std::string sketchAddArgs(const FeatureId& id, std::string_view name, std::string_view planeJson,
                          const sketch::Sketch& model)
{
    json::Value props =
        json::Value::object({{"plane", parsedOrNull(planeJson)}, {"sketch", features::sketchToJson(model)}});
    return json::write(json::Value::object({{"id", json::Value::string(id.value.toString())},
                                            {"name", json::Value::string(std::string(name))},
                                            {"props", std::move(props)}}));
}

std::string datumAddArgs(const FeatureId& id, std::string_view name, std::string_view basePlaneJson, double offsetMm)
{
    json::Value props =
        json::Value::object({{"base", parsedOrNull(basePlaneJson)}, {"offset", json::Value::number(offsetMm)}});
    return json::write(json::Value::object({{"id", json::Value::string(id.value.toString())},
                                            {"name", json::Value::string(std::string(name))},
                                            {"props", std::move(props)}}));
}

Result<double> evaluateExpression(const doc::DocState& state, std::string_view text, bool angle)
{
    try {
        const features::DocumentParams params = features::documentParams(state);
        const doc::Parameter::Kind kind = angle ? doc::Parameter::Kind::Angle : doc::Parameter::Kind::Length;
        auto v = features::evaluateNumeric(json::Value::string(std::string(text)), params.values, kind, "The dimension",
                                           "value");
        if (!v && params.error) {
            return fail(v.error().code, v.error().message + " (" + *params.error + ")");
        }
        return v;
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::Internal, "Out of memory");
    } catch (const std::exception& e) {
        return fail(ErrorCode::Internal, std::string("Unexpected failure: ") + e.what());
    }
}

sketch::Sketch withEvaluatedDimensions(const doc::DocState& state, sketch::Sketch model)
{
    bool any = false;
    for (const sketch::Constraint& c : model.constraints) {
        any = any || (c.expression && !c.driven);
    }
    if (!any) {
        return model;
    }
    try {
        const features::DocumentParams params = features::documentParams(state);
        for (sketch::Constraint& c : model.constraints) {
            if (!c.expression || c.driven) {
                continue;
            }
            const doc::Parameter::Kind kind =
                c.type == sketch::ConstraintType::Angle ? doc::Parameter::Kind::Angle : doc::Parameter::Kind::Length;
            if (auto v = features::evaluateNumeric(json::Value::string(*c.expression), params.values, kind,
                                                   "The dimension", "value")) {
                c.value = *v;
            }
        }
    } catch (const std::exception&) {
        // The stored values stand.
    }
    return model;
}

std::map<Uuid, Vec2> labelsOf(const doc::DocState& state, const FeatureId& id)
{
    std::map<Uuid, Vec2> out;
    const doc::Feature* f = findFeature(state, id);
    if (f == nullptr) {
        return out;
    }
    auto root = features::PropsReader::parse(features::featureLabel(*f), f->propsJson);
    if (!root) {
        return out;
    }
    const json::Value* labels = root->find("labels");
    if (labels == nullptr || !labels->isObject()) {
        return out;
    }
    for (const json::Member& m : labels->asObject()) {
        const json::Value* x = m.value.find("x");
        const json::Value* y = m.value.find("y");
        if (x != nullptr && y != nullptr && x->isNumber() && y->isNumber()) {
            out[Uuid::fromString(m.key)] = Vec2{x->asNumber(), y->asNumber()};
        }
    }
    return out;
}

std::string sketchJson(const sketch::Sketch& model)
{
    return json::write(features::sketchToJson(model));
}

std::string constraintAddArgs(const FeatureId& sketchId, const std::vector<sketch::Constraint>& constraints,
                              const std::map<Uuid, Vec2>& labels, const sketch::Sketch* solved)
{
    sketch::Sketch part{{}, constraints};
    auto [e, c] = arraysOf(part);
    (void)e;
    json::Value::Object members{{"id", json::Value::string(sketchId.value.toString())}, {"constraints", std::move(c)}};
    if (!labels.empty()) {
        json::Value::Object l;
        for (const auto& [id, at] : labels) {
            l.push_back({id.toString(),
                         json::Value::object({{"x", json::Value::number(at.x)}, {"y", json::Value::number(at.y)}})});
        }
        members.push_back({"labels", json::Value::object(std::move(l))});
    }
    if (solved != nullptr) {
        members.push_back({"solved", features::sketchToJson(*solved)});
    }
    return json::write(json::Value::object(std::move(members)));
}

SketchEntId originIdOf(const FeatureId& sketch)
{
    return features::sketchOriginId(sketch);
}

Uuid originFixIdOf(const FeatureId& sketch)
{
    return features::sketchOriginFixId(sketch);
}

sketch::Sketch withOrigin(sketch::Sketch model, const FeatureId& sketch)
{
    return features::withSketchOrigin(std::move(model), sketch);
}

sketch::Sketch withOriginIfUsed(sketch::Sketch model, const FeatureId& sketch)
{
    if (features::hasSketchOrigin(model, sketch) || !features::sketchOriginUsed(model, sketch)) {
        return model;
    }
    return features::withSketchOrigin(std::move(model), sketch);
}

sketch::Sketch withoutUnusedOrigin(sketch::Sketch model, const FeatureId& sketch)
{
    if (!features::hasSketchOrigin(model, sketch) || features::sketchOriginUsed(model, sketch)) {
        return model;
    }
    const SketchEntId origin = features::sketchOriginId(sketch);
    std::erase_if(model.entities, [&](const sketch::Entity& e) { return e.id == origin; });
    std::erase_if(model.constraints, [&](const sketch::Constraint& c) {
        return std::find(c.refs.begin(), c.refs.end(), origin) != c.refs.end();
    });
    return model;
}

Result<DxfRead> readDxf(const std::string& utf8Path, UnitSystem assumeIfUnitless, bool freshIds)
{
    auto read = sketch::importDxfFile(utf8Path, assumeIfUnitless);
    if (!read) {
        return tl::unexpected<Error>(read.error());
    }
    DxfRead out;
    out.warnings = read->warnings;
    if (read->unitSource != "assumed") {
        if (std::abs(read->mmPerUnit - 25.4) < 1e-9) {
            out.declaredUnits = UnitSystem::Inch;
        } else if (std::abs(read->mmPerUnit - 1.0) < 1e-12) {
            out.declaredUnits = UnitSystem::Metric;
        }
    }
    if (read->unitSource == "assumed") {
        out.warnings.push_back(std::string("The file names no unit: read as ") +
                               (assumeIfUnitless == UnitSystem::Inch ? "inches" : "millimetres"));
    }
    out.sketch = std::move(read->sketch);
    if (freshIds) {
        std::map<SketchEntId, SketchEntId> ids;
        for (sketch::Entity& e : out.sketch.entities) {
            const SketchEntId fresh{Uuid::generate()};
            ids[e.id] = fresh;
            e.id = fresh;
        }
        const auto map = [&](SketchEntId& id) {
            const auto it = ids.find(id);
            if (it != ids.end()) {
                id = it->second;
            }
        };
        for (sketch::Entity& e : out.sketch.entities) {
            std::visit(
                [&](auto& g) {
                    using T = std::decay_t<decltype(g)>;
                    if constexpr (std::is_same_v<T, sketch::Line> || std::is_same_v<T, sketch::Slot>) {
                        map(g.a);
                        map(g.b);
                    } else if constexpr (std::is_same_v<T, sketch::Arc>) {
                        map(g.center);
                        map(g.start);
                        map(g.end);
                    } else if constexpr (std::is_same_v<T, sketch::Circle>) {
                        map(g.center);
                    } else if constexpr (std::is_same_v<T, sketch::Ellipse>) {
                        map(g.center);
                        map(g.majorEnd);
                    } else if constexpr (std::is_same_v<T, sketch::EllipseArc>) {
                        map(g.center);
                        map(g.majorEnd);
                        map(g.start);
                        map(g.end);
                    } else if constexpr (std::is_same_v<T, sketch::Spline>) {
                        for (SketchEntId& p : g.controlPoints) {
                            map(p);
                        }
                    }
                },
                e.geom);
        }
        for (sketch::Constraint& c : out.sketch.constraints) {
            c.id = Uuid::generate();
            for (SketchEntId& r : c.refs) {
                map(r);
            }
        }
        std::sort(out.sketch.entities.begin(), out.sketch.entities.end(),
                  [](const sketch::Entity& a, const sketch::Entity& b) { return a.id < b.id; });
    }
    return out;
}

Status writeDxf(const doc::DocState& state, const FeatureId& sketchId, const std::string& utf8Path)
{
    auto model = modelOf(state, sketchId);
    if (!model) {
        return tl::unexpected<Error>(model.error());
    }
    const SketchEntId origin = features::sketchOriginId(sketchId);
    std::erase_if(model->entities, [&](const sketch::Entity& e) { return e.id == origin; });
    std::erase_if(model->constraints, [&](const sketch::Constraint& c) {
        return std::find(c.refs.begin(), c.refs.end(), origin) != c.refs.end();
    });
    return sketch::exportDxf(utf8Path, *model, state.settings.units);
}

Result<Projection> projectPicks(const std::vector<ProjectPick>& picks, const kernel::Plane& plane)
{
    Projection out;
    json::Value::Array entries;
    for (const ProjectPick& pick : picks) {
        if (!pick.map) {
            out.refused.push_back("a body without naming data cannot be referenced");
            continue;
        }
        std::vector<kernel::SubId> elements;
        if (pick.element.kind == kernel::SubKind::Face) {
            elements = kernel::adjacent(pick.shape, pick.element, kernel::SubKind::Edge);
        } else {
            elements.push_back(pick.element);
        }
        const auto resolver = naming::makeResolver({naming::ResolverBody{pick.body, *pick.map, pick.shape}});
        for (const kernel::SubId& element : elements) {
            auto projected = features::projectElement(pick.shape, element, plane);
            if (!projected) {
                out.refused.push_back(projected.error().message);
                continue;
            }
            const naming::TopoRef ref = resolver->makeRef(pick.body, element);
            auto refJson = json::parse(naming::toJson(ref));
            if (!refJson) {
                out.refused.push_back("the reference could not be written");
                continue;
            }
            json::Value::Array ids;
            for (const sketch::Entity& e : projected->entities) {
                ids.push_back(json::Value::string(e.id.value.toString()));
                out.entities.push_back(e);
            }
            out.constraints.push_back(projected->fix);
            entries.push_back(
                json::Value::object({{"ref", std::move(*refJson)}, {"entities", json::Value::array(ids)}}));
        }
    }
    out.projectionsJson = json::write(json::Value::array(std::move(entries)));
    return out;
}

Result<Projection> projectPicksInto(IApp& app, const std::string& documentId, const doc::DocStatePtr& state,
                                    const FeatureId& sketchId, const std::vector<ProjectPick>& picks,
                                    const kernel::Plane& plane, JobContext& ctx)
{
    auto build = feature_edit::buildSnapshot(app, documentId, feature_edit::stateBefore(*state, sketchId), ctx);
    if (!build) {
        return tl::unexpected<Error>(build.error());
    }
    const doc::BuildResultPtr before = *build;
    std::vector<naming::ResolverBody> bodies;
    for (const auto& [id, body] : before->bodies) {
        bodies.push_back(naming::ResolverBody{id, body.map, body.shape});
    }
    const auto resolverBefore = naming::makeResolver(std::move(bodies));
    Projection out;
    json::Value::Array entries;
    for (const ProjectPick& pick : picks) {
        if (!pick.map) {
            out.refused.push_back("a body without naming data cannot be referenced");
            continue;
        }
        std::vector<kernel::SubId> elements;
        if (pick.element.kind == kernel::SubKind::Face) {
            elements = kernel::adjacent(pick.shape, pick.element, kernel::SubKind::Edge);
        } else {
            elements.push_back(pick.element);
        }
        const auto shown = naming::makeResolver({naming::ResolverBody{pick.body, *pick.map, pick.shape}});
        const auto body = before->bodies.find(pick.body);
        for (const kernel::SubId& element : elements) {
            if (body == before->bodies.end()) {
                out.refused.push_back("the body is made after this sketch");
                continue;
            }
            auto there = resolverBefore->resolve(shown->makeRef(pick.body, element), ctx.cancel);
            if (!there) {
                return tl::unexpected<Error>(there.error());
            }
            if (!there->usable() || there->elements.size() != 1) {
                out.refused.push_back("an edge or vertex made after this sketch (in a later feature)");
                continue;
            }
            const kernel::SubId at = there->elements.front();
            auto projected = features::projectElement(body->second.shape, at, plane);
            if (!projected) {
                out.refused.push_back(projected.error().message);
                continue;
            }
            auto refJson = json::parse(naming::toJson(resolverBefore->makeRef(pick.body, at)));
            if (!refJson) {
                out.refused.push_back("the reference could not be written");
                continue;
            }
            json::Value::Array ids;
            for (const sketch::Entity& e : projected->entities) {
                ids.push_back(json::Value::string(e.id.value.toString()));
                out.entities.push_back(e);
            }
            out.constraints.push_back(projected->fix);
            entries.push_back(
                json::Value::object({{"ref", std::move(*refJson)}, {"entities", json::Value::array(ids)}}));
        }
    }
    out.projectionsJson = json::write(json::Value::array(std::move(entries)));
    return out;
}

std::string entityAddArgs(const FeatureId& sketchId, const std::vector<sketch::Entity>& entities,
                          const std::vector<sketch::Constraint>& constraints, std::string_view projectionsJson)
{
    auto base = json::parse(entityAddArgs(sketchId, entities, constraints));
    auto extra = json::parse(projectionsJson);
    if (!base || !extra || !base->isObject()) {
        return entityAddArgs(sketchId, entities, constraints);
    }
    json::Value::Object members = base->asObject();
    members.push_back({"projections", std::move(*extra)});
    return json::write(json::Value::object(std::move(members)));
}

std::string sketchAddArgs(const FeatureId& id, std::string_view name, std::string_view planeJson,
                          const sketch::Sketch& model, std::string_view projectionsJson)
{
    json::Value props = json::Value::object({{"plane", parsedOrNull(planeJson)},
                                             {"projections", parsedOrNull(projectionsJson)},
                                             {"sketch", features::sketchToJson(model)}});
    return json::write(json::Value::object({{"id", json::Value::string(id.value.toString())},
                                            {"name", json::Value::string(std::string(name))},
                                            {"props", std::move(props)}}));
}

Result<std::optional<sketch::Sketch>> refreshedProjections(IApp& app, const std::string& documentId,
                                                           const doc::DocStatePtr& state, const FeatureId& sketchId,
                                                           JobContext& ctx)
{
    const doc::Feature* feature = nullptr;
    for (const doc::Feature& f : state->features) {
        if (f.id == sketchId) {
            feature = &f;
        }
    }
    if (feature == nullptr) {
        return std::optional<sketch::Sketch>{};
    }
    auto projections = features::sketchProjections(*feature);
    if (!projections) {
        return tl::unexpected<Error>(projections.error());
    }
    if (projections->empty()) {
        return std::optional<sketch::Sketch>{};
    }
    auto model = modelOf(*state, sketchId);
    auto planeJson = planeJsonOf(*state, sketchId);
    if (!model || !planeJson) {
        return tl::unexpected<Error>(!model ? model.error() : planeJson.error());
    }
    auto build = feature_edit::buildSnapshot(app, documentId, feature_edit::stateBefore(*state, sketchId), ctx);
    if (!build) {
        return tl::unexpected<Error>(build.error());
    }
    auto plane = resolvePlane(*state, build->get(), *planeJson, ctx);
    if (!plane) {
        return tl::unexpected<Error>(plane.error());
    }
    std::vector<naming::ResolverBody> bodies;
    for (const auto& [id, body] : (*build)->bodies) {
        bodies.push_back(naming::ResolverBody{id, body.map, body.shape});
    }
    const auto resolver = naming::makeResolver(std::move(bodies));
    const doc::BuildResultPtr built = *build;
    sketch::Sketch next = *model;
    std::vector<std::string> warnings;
    auto ok = features::applyProjections(
        next, *projections, *plane, *resolver,
        [built](BodyId id) -> Result<kernel::Shape> {
            const auto it = built->bodies.find(id);
            if (it == built->bodies.end()) {
                return tl::unexpected(Error{ErrorCode::ReferenceBroken, "the body is not in the model", {}});
            }
            return it->second.shape;
        },
        ctx.cancel, "The sketch", &warnings);
    if (!ok) {
        return tl::unexpected<Error>(ok.error());
    }
    bool moved = false;
    for (std::size_t i = 0; i < next.entities.size() && !moved; ++i) {
        const auto* a = std::get_if<sketch::Point>(&next.entities[i].geom);
        const auto* b = std::get_if<sketch::Point>(&model->entities[i].geom);
        if (a != nullptr && b != nullptr) {
            moved = std::abs(a->p.x - b->p.x) > 1e-9 || std::abs(a->p.y - b->p.y) > 1e-9;
        }
        const auto* ca = std::get_if<sketch::Circle>(&next.entities[i].geom);
        const auto* cb = std::get_if<sketch::Circle>(&model->entities[i].geom);
        if (ca != nullptr && cb != nullptr) {
            moved = moved || std::abs(ca->radius - cb->radius) > 1e-9;
        }
    }
    if (!moved) {
        return std::optional<sketch::Sketch>{};
    }
    return std::optional<sketch::Sketch>{std::move(next)};
}

std::unique_ptr<sketch::ISketchSolver> makeSolver()
{
    return sketch::makePlaneGcsSolver();
}

} // namespace ray::api::sketch_edit
