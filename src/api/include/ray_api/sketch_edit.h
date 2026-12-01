// What the desktop sketch mode (src/ui/sketch, task T-092) needs from doc and sketch, without Qt: a sketch feature's
// model, where its plane lies in the world, the JSON arguments of the sketch commands, and the solver for background
// solves and drags.
//
// src/ui may link only api and render (PLAN.md 1.1), so it never calls doc's private helpers or the sketch module
// itself; everything goes through here. Documents change only through the actions (feature.sketch.add,
// sketch.entity.add, sketch.set, ...); these helpers only read and format. Not one of the contract headers in
// include/ray/.
#pragma once

#include <ray/api.h>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ray::api::sketch_edit {

// The stored model of sketch feature `id` (its "sketch" props: the last solved coordinates). InvalidArgument when the
// feature is not a sketch, NotFound when the state has no such feature.
Result<sketch::Sketch> modelOf(const doc::DocState& state, const FeatureId& id);
// The feature's "plane" props as canonical JSON: {"principal": "xy"}, {"datum": "<id>"} or {"face": <TopoRef>}.
Result<std::string> planeJsonOf(const doc::DocState& state, const FeatureId& id);

// Where a plane reference lies in the world, as the rebuild places a sketch on it (origin, normal, x direction;
// sketch y is normal x xDir): a principal plane as doc defines it; a datum plane through its base and offset (and
// that base's own, recursively); a face as it is in `build` (the latest build: the face as it is now), with the
// outward normal, the origin nearest the world origin and x the world X projected onto the plane. A face needs kernel
// queries: run it on a worker. Errors name what is wrong (ReferenceBroken, InvalidArgument).
Result<kernel::Plane> resolvePlane(const doc::DocState& state, const doc::BuildResult* build,
                                   std::string_view planeJson, JobContext& ctx);
// Feature gap B9: a datum axis (a point on it and its unit direction) and a datum point, worked out as resolvePlane
// works out a datum plane (on the latest build). Run on a worker.
Result<std::pair<Vec3, Vec3>> resolveDatumAxis(const doc::DocState& state, const doc::BuildResult* build,
                                               const FeatureId& id, JobContext& ctx);
Result<Vec3> resolveDatumPoint(const doc::DocState& state, const doc::BuildResult* build, const FeatureId& id,
                               JobContext& ctx);

// ---------- Arguments of the commands (canonical JSON objects) ----------
// sketch.entity.add {"id", "entities", "constraints"?}.
std::string entityAddArgs(const FeatureId& sketch, const std::vector<sketch::Entity>& entities,
                          const std::vector<sketch::Constraint>& constraints);
// sketch.set {"id", "sketch"}.
std::string sketchSetArgs(const FeatureId& sketch, const sketch::Sketch& model);
// feature.sketch.add {"id", "name", "props": {"plane", "sketch"}}; `planeJson` as planeJsonOf gives it.
std::string sketchAddArgs(const FeatureId& id, std::string_view name, std::string_view planeJson,
                          const sketch::Sketch& model);
// feature.datum_plane.add {"id", "name", "props": {"base", "offset"}}.
std::string datumAddArgs(const FeatureId& id, std::string_view name, std::string_view basePlaneJson, double offsetMm);

// ---------- Dimensions (task T-093) ----------
// `text` evaluated as a dimension's expression over the document's parameters, in the feature props' expression
// language (numbers, unit suffixes, parameter names, functions): mm, or radians when `angle`. The error says why not.
Result<double> evaluateExpression(const doc::DocState& state, std::string_view text, bool angle);
// The model with each driving dimension that has an expression set to the expression's value now, as the rebuild
// solves it. An expression that does not evaluate keeps the stored value.
sketch::Sketch withEvaluatedDimensions(const doc::DocState& state, sketch::Sketch model);
// Where the value labels of a sketch feature's dimensions sit (its "labels" props): dimension id -> offset in mm
// from the dimension's anchor. Empty when there are none.
std::map<Uuid, Vec2> labelsOf(const doc::DocState& state, const FeatureId& id);
// sketch.constraint.add {"id", "constraints", "labels"?, "solved"?}.
std::string constraintAddArgs(const FeatureId& sketch, const std::vector<sketch::Constraint>& constraints,
                              const std::map<Uuid, Vec2>& labels = {}, const sketch::Sketch* solved = nullptr);
// A model as the sketch commands read it (sketch_json form), e.g. the "solved" argument.
std::string sketchJson(const sketch::Sketch& model);

// ---------- The sketch's origin ----------
// Every sketch has an origin at its plane's (0, 0) to snap, constrain and dimension to: a construction Point entity
// held by a Fix, with ids derived from the sketch feature's id (doc's sketch_feature.h). It is stored only once
// something refers to it: the sketch commands add it when their arguments name its id, so the desktop app shows it
// (as if it were there) and sends constraints to its id without adding it itself.
SketchEntId originIdOf(const FeatureId& sketch);
Uuid originFixIdOf(const FeatureId& sketch); // the id of the Fix that holds it
// `model` with the origin and its Fix added when it has no origin.
sketch::Sketch withOrigin(sketch::Sketch model, const FeatureId& sketch);
// `model` with the origin added when something in it refers to the origin's id and it is missing (what a command
// that names it stores), else unchanged.
sketch::Sketch withOriginIfUsed(sketch::Sketch model, const FeatureId& sketch);
// `model` without the origin and its Fix when nothing else refers to it (what to send as a whole model, so a sketch
// that never used its origin is stored as it was).
sketch::Sketch withoutUnusedOrigin(sketch::Sketch model, const FeatureId& sketch);

// ---------- DXF (feature gap A1) ----------
// A DXF file read into sketch geometry (sketch.h importDxf, with what the reader reports): mm, end points that meet
// shared (the coincidence the reader infers), entities on a layer named CONSTRUCTION as construction geometry. With
// `freshIds` every entity gets a new random id (the reader derives ids from the file's bytes: the same file imported
// twice into one sketch would clash).
struct DxfRead {
    sketch::Sketch sketch;
    std::vector<std::string> warnings;       // what was left out or changed (the reader's lines), and the unit used
    std::optional<UnitSystem> declaredUnits; // the unit the file declares ($INSUNITS / $MEASUREMENT) when mm or inch
};
Result<DxfRead> readDxf(const std::string& utf8Path, UnitSystem assumeIfUnitless, bool freshIds);
// Writes sketch feature `sketch` of `state` as DXF (R2000) in the document's unit; the sketch's origin is left out.
Status writeDxf(const doc::DocState& state, const FeatureId& sketch, const std::string& utf8Path);

// ---------- Model geometry projected into a sketch (feature gap A4) ----------
// One pick in the model view: an edge, a vertex, or a face (projected by its boundary edges).
struct ProjectPick {
    BodyId body;
    kernel::Shape shape;
    std::optional<naming::ElementMap> map; // needed to make the references
    kernel::SubId element;
};
struct Projection {
    std::vector<sketch::Entity> entities; // the projected geometry, each curve (vertex: point) held by a Fix
    std::vector<sketch::Constraint> constraints;
    std::string projectionsJson;      // the "projections" entries to store with them (a JSON array)
    std::vector<std::string> refused; // what was not projected, and why
};
// The picks projected onto `plane` (doc sketch_feature.h projectElement: lines, arcs and circles; other curves are
// refused). Kernel queries: run it on a worker.
Result<Projection> projectPicks(const std::vector<ProjectPick>& picks, const kernel::Plane& plane);
// The same for sketch `sketch` of the document, which may be anywhere in the history: the picks (made in the model
// shown, the latest build) are found again in the model just before the sketch through their references, projected
// from there, and referenced there, so the rebuild resolves them where the sketch is. A pick that is not in that
// model (made by a later feature) is refused. Builds: run it on a worker.
Result<Projection> projectPicksInto(IApp& app, const std::string& documentId, const doc::DocStatePtr& state,
                                    const FeatureId& sketch, const std::vector<ProjectPick>& picks,
                                    const kernel::Plane& plane, JobContext& ctx);
// sketch.entity.add / feature.sketch.add arguments with the projections too.
std::string entityAddArgs(const FeatureId& sketch, const std::vector<sketch::Entity>& entities,
                          const std::vector<sketch::Constraint>& constraints, std::string_view projectionsJson);
std::string sketchAddArgs(const FeatureId& id, std::string_view name, std::string_view planeJson,
                          const sketch::Sketch& model, std::string_view projectionsJson);
// The stored model of sketch `sketch` with its projected geometry as the model is now (just before the sketch), or
// nullopt when it has none or nothing moved. A reference that does not resolve: ReferenceBroken. Builds: a worker.
Result<std::optional<sketch::Sketch>> refreshedProjections(IApp& app, const std::string& documentId,
                                                           const doc::DocStatePtr& state, const FeatureId& sketch,
                                                           JobContext& ctx);

// ---------- Solving ----------
// The sketch solver (PlaneGCS): full solves and drag sessions. Both run on workers (sketch.h).
std::unique_ptr<sketch::ISketchSolver> makeSolver();

} // namespace ray::api::sketch_edit
