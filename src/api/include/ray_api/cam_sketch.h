// Machining sketch curves directly (gap B7), without Qt: the CAM snapshot with the sketches operations machine curves
// of (cam::CamSnapshot::sketches), which the app's CAM engine reads, and what the operation panel lists.
//
// A sketch's curves are its line, arc, circle and spline entities that are not construction geometry, at their stored
// (last solved) coordinates, on the sketch's plane as the build places it now (sketch_edit::resolvePlane: a face
// plane follows its face); a slot entity counts as its four curves and an ellipse or elliptical arc as cubic pieces.
// Points that no curve uses (and none of an ellipse's or elliptical arc's own) are places to drill. Not one of the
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

// The curves of a sketch model, by entity id, in the plane (mm). A slot gives four: its sides and end half circles,
// under ids slotCurveId derives from the slot's (k = 0 side from a, 1 end at b, 2 side back, 3 end at a).
// An ellipse gives kEllipsePieces cubic Bezier pieces (Kind::Bspline, four poles each) counter-clockwise from the end
// of its major axis, within 1e-7 of its major radius of the ellipse, under ids ellipseCurveId derives from the
// ellipse's (k = 0 from the major axis end on). An elliptical arc likewise, from its start point to its end point in
// its own direction, one piece per 2 pi / kEllipsePieces of the ellipse's angle or less (so up to kEllipsePieces).
std::map<Uuid, kernel::ProfileCurve> curvesOf(const sketch::Sketch& model);
Uuid slotCurveId(const Uuid& slot, int k);
inline constexpr int kEllipsePieces = 16;
Uuid ellipseCurveId(const Uuid& ellipse, int k);
// The curves of curvesOf that are pieces of one entity, picked together (an ellipse's or an elliptical arc's), by curve
// id: that entity, and whether it closes on itself (an ellipse) or is open (an arc, chained by its ends).
struct PieceOwner {
    Uuid entity;
    bool closed = false;
};
std::map<Uuid, PieceOwner> pieceOwners(const sketch::Sketch& model);
// The standalone points of a sketch model (not construction, used by no curve), by entity id: places to drill.
std::map<Uuid, Vec2> pointsOf(const sketch::Sketch& model);

// The sketches of a document with curves to machine, in document order.
struct SketchInfo {
    FeatureId id;
    std::string name;
    std::vector<Uuid> curves; // the curve entities (a slot's four), in the sketch's order
    std::vector<Uuid> points; // the standalone points
};
std::vector<SketchInfo> sketchesOf(const doc::DocState& state);

} // namespace ray::api::cam_sketch
