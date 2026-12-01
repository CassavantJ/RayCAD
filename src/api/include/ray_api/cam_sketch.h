// Machining sketch curves directly (gap B7), without Qt: the CAM snapshot with the sketches operations machine curves
// of (cam::CamSnapshot::sketches), which the app's CAM engine reads, and what the operation panel lists.
//
// A sketch's curves are its line, arc, circle and spline entities that are not construction geometry, at their stored
// (last solved) coordinates, on the sketch's plane as the build places it now (sketch_edit::resolvePlane: a face
// plane follows its face). Slots are not offered yet (their lines and arcs exist only in a solve). Not one of the
// contract headers in include/ray/.
#pragma once

#include <ray/api.h>

#include <map>
#include <string>
#include <vector>

namespace ray::api::cam_sketch {

// doc::camSnapshot, and CamSnapshot::sketches for every sketch an operation of the state names in its sketchGeometry
// (a sketch whose plane does not resolve is left out: its operations' references are broken).
cam::CamSnapshot camSnapshot(const doc::DocStatePtr& state, const doc::BuildResultPtr& build);

// The curves of a sketch model, by entity id, in the plane (mm).
std::map<Uuid, kernel::ProfileCurve> curvesOf(const sketch::Sketch& model);

// The sketches of a document with curves to machine, in document order.
struct SketchInfo {
    FeatureId id;
    std::string name;
    std::vector<Uuid> curves; // the curve entities, in the sketch's order
};
std::vector<SketchInfo> sketchesOf(const doc::DocState& state);

} // namespace ray::api::cam_sketch
