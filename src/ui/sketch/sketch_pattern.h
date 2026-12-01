// Sketch mirror, linear and circular patterns, and the regular polygon (feature gap A3), without Qt: each returns
// the entities and constraints to add (one sketch.entity.add, one undo step), or why not.
//
// The copies carry real constraints, so they follow the source when it is edited:
//  - Mirror: every copied point is Symmetric to its source about the axis line (a point on the axis is reused);
//    copied circles are Equal to their source. About the X or Y axis of the origin, a construction line from the
//    origin along that axis is added (held by a Fix on its far end) to be the axis.
//  - Linear pattern: a construction "step" line between the first point and its first copy holds the direction
//    (Horizontal, Vertical, or Parallel to a construction line) and the spacing (a Distance dimension, editable). The
//    further copies of that point are each Symmetric about the previous one (equal steps on one line); every other
//    point keeps the same offset from it (a construction midpoint with two Symmetric constraints: a parallelogram).
//  - Circular pattern: construction radial lines from the centre to each copy of the point farthest from it; the first
//    two are Equal and at an Angle (the step, editable); every further copy is the mirror of the one two steps back
//    about the radial line between (equal steps on one circle). The other points turn with them as two mirror images
//    (a construction point and two Symmetric constraints each).
// Copied points that stand alone (no curve uses them, not construction) stay alone, so a pattern of points feeds the
// hole feature: the construction lines end on construction points Coincident to them.
#pragma once

#include "sketch_tools.h"

#include <set>
#include <string>

namespace ray::ui::sketchui {

struct PatternResult {
    Batch batch;
    std::string error; // English; empty when the batch holds the result
    std::string label; // for the undo step
};

// axis: "x", "y" (the origin's axes) or "line": the one construction line in the selection.
PatternResult mirrorSelection(const sketch::Sketch& model, const std::set<SketchEntId>& selection,
                              const SketchEntId& origin, const std::string& axis);
// direction: "x", "y" or "line" (the one construction line in the selection). count: instances with the source.
PatternResult linearPattern(const sketch::Sketch& model, const std::set<SketchEntId>& selection,
                            const SketchEntId& origin, const std::string& direction, int count, double spacingMm);
// center: "origin" or "point" (the one construction point in the selection). totalAngle in radians: 2 pi spreads the
// copies round the full circle; less puts the last copy at that angle.
PatternResult circularPattern(const sketch::Sketch& model, const std::set<SketchEntId>& selection,
                              const SketchEntId& origin, const std::string& center, int count, double totalAngle);

// A regular polygon of `sides` sides about `center`: `at` is a corner (inscribed in the construction circle) or the
// middle of a side (circumscribed about it). Equal sides with every corner on a construction circle; circumscribed
// also adds the inner construction circle Tangent to the first side. `centerId` is the centre point (added by the
// caller); `construction` marks the sides.
Batch polygonBatch(const SketchEntId& centerId, Vec2 center, Vec2 at, int sides, bool inscribed, bool construction,
                   std::optional<double> diameter = std::nullopt);
// The outline the polygon tool shows.
std::vector<Vec2> polygonOutline(Vec2 center, Vec2 at, int sides, bool inscribed);

} // namespace ray::ui::sketchui
