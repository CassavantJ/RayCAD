// The "pencil3d" operation type (gap B3 of docs/reports/feature-gaps.md, "3D pencil finishing"), private to src/cam
// and its tests: passes along the concave corners of a 3D part where the tool touches it at two points at once (an
// internal edge, a fillet smaller than the tool's corner, the foot of a wall or of a slope), which the other finishing
// types leave with material in them; optionally offset passes either side. Parameters:
// schemas/ops/pencil3d.schema.json. What it shares with the other finishing types (checks, the surface D, reach,
// linking) is ../surface3d/finishing.h; the grid, its contours and the distance along the surface are
// ../surface3d/cl_grid.h; laying a pass on the surface with every move proven is ../surface3d/drape.h.
//
// THE TOOL. A ball or bull nose end mill, its true shape (drop_cutter.h THE TOOL); a flat end mill is refused (its
// corner is sharp: it touches a corner at one point, the corner of the tool).
//
// THE METHOD: where the drop-cutter's contact jumps. At a corner where the tool touches two faces at once, the surface
// D the tool's tip follows (finishing.h THE SURFACE) is the higher of two sheets, one from each face, which meet in a
// V-shaped valley; on one side of the valley the drop-cutter's result comes from one face, on the other from the
// other. So the corners are found where the face the result comes from changes between two grid nodes, located there
// exactly by bisection on the drop-cutter, and kept when the two faces' normals are far enough apart and D makes a
// valley there (a convex edge, which the tool rolls over, also changes the face but makes a ridge).
//
// THE BOUNDARY. B = the outline (finishing.h: the picked faces' shadow, or the part's silhouette) grown by
// `boundaryOffset` (0: the tool's centre stays within the outline). An empty B is refused.
//
// THE GRID (cl_grid.h THE GRID): nodes `gridStep` apart over B's box: D, the triangle the drop came from, inside B.
// THE LABEL of a node: the face of the part (shape and face index) its triangle lies on, when that triangle is the
// part's (not a fixture's) and D is above the floor (finishing.h FLOOR: no material within reach); else none.
//
// CORNER POINTS. On each grid edge whose two nodes lie inside B with labels A and B, both faces, A != B: bisection
// along the edge from its LOWER node (say A's: at a cliff of D the contact on the upper side can alternate between the
// two faces of the edge the tool rests on, while the lower side's face is one) on "the drop's face is A", down to
// kPencilBisectNm; the corner point c is the lower end of the last bracket (at a cliff, its foot), and the triangles
// of the bracket's two ends give the two contact normals nA and nB (each made to look up). c is a CORNER when
//   VALLEY: (D(c - h u) + D(c + h u)) / 2 - D(c) > kPencilValleyNm, h = gridStep / 2, for u along the edge or square to
//           it, whichever gives more (a corner that runs along the edge, through one of its nodes, bends D only across
//           it): D bends up there (a V of D), where over a convex edge, which the tool rolls over, it bends down. This
//           only tells a valley from a ridge; ANGLE is what leaves out faces that join smoothly (a fillet larger than
//           the tool's corner: the contact moves across it from one face to the next with their normals nearly the
//           same), and
//   ANGLE:  the larger of the angle between nA and nB and the turn of D's profile along that u, atan((D(c + h u) -
//           D(c)) / h) - atan((D(c) - D(c - h u)) / h), is at least `minAngle` (the faces meet at that much or more;
//           the profile's turn, never more than the true one, covers a cliff whose upper contact lies on an edge,
//           where the triangle that gave it may be either face's).
// CHAINS. In each grid cell the corner points on its edges are joined: two, to each other; three or four, those whose
// label pairs agree first, then the nearest (marching squares on the labels). Each point is joined at most once per
// cell, so the joins form chains, open or closed. A chain shorter than 2 grid steps is dropped (a lone crossing). Each
// point of a chain is then moved tolerance / 2 square to the chain toward its edge's lower node: the chords between
// the points of a curved corner cut across its inside (by step^2 / (8 rho), and the simplification's tolerance / 4),
// where at a cliff of D the tool would climb the wall; so the pass runs on the lower face's side of the corner, within
// the tolerance of touching the other.
//
// OFFSET PASSES (`passes` > 0): the distance T along the surface from the chains (cl_grid.h: seeds the two nodes of
// each corner point's grid edge, each at the 3D distance from its tip point (x, y, D) to the corner's), contoured at k
// `stepover`, k = 1 .. passes: so the passes either side are a constant stepover apart along the surface, up a wall or
// a slope as across a floor. A contour point is dropped where its nearer node was reached from the first or last point
// of a chain (no passes round the chains' ends), outside B, and on a CLIFF edge of the grid (scallop3d/op.h
// kCliffSlope: where D stands vertical the passes would crowd onto the foot of the wall). Runs of at least 2 points.
//
// ORDER: the offset passes outermost first (k = passes .. 1), then the corners themselves; within each, from where the
// tool is, the nearest run next (a closed loop started at its point nearest the tool, an open run from its nearer end:
// the tool cuts with both sides in a corner, so there is no climb or conventional).
// XY: each run is simplified (Douglas-Peucker, cl_grid.h) to within tolerance / 4, then laid on the surface (drape.h:
// at most `sampleStep` between samples, tolerance / 2 for the chords; every point and chord proven). So the tool runs
// exactly at D along the corner: touching both faces, never into either.
// FIXTURES and REACH: drape.h's, with their warnings ("of the corners").
// LEADS (`leads` none, arc, line or vertical, `leadRadius`; both "x-storeDefault": false, off by default): finishing.h
// LEADS, added to every pass after the drape, where proven; an arc tried on the left of travel first. Along a corner
// the tool touches both faces at the pass's own end, so a lead is proven only where the proof's growth can shrink below
// what the pass's height leaves (often a vertical lead, whose last pieces rise as they leave the pass). LINKING
// (finishing.h LINKING): stay-down links only where proven clear, else a retract.
//
// CHECKS (finishing.h checkFinishing, then: a ball or bull nose end mill; the sample and grid steps at least 1 um, the
// stepover too when there are offset passes; the grid at most kPencilMaxNodes). VALIDATE and CHECK run the checks only
// (no mesh). DETERMINISM and CANCEL as finishing.h; cancel polled per grid row, per corner row of the grid, in the
// distance every 4096 nodes, per offset level. Progress: the mesh 5 %, the grid 30 %, the corners 30 %, the offsets
// 30 %, linking 5 %. No corner found: an empty toolpath with a warning.
#pragma once

#include "../surface3d/finishing.h"

#include <ray/cam.h>

#include <memory>
#include <string>
#include <vector>

namespace ray::cam::ops {

inline constexpr Nm kPencilBisectNm = 500; // CORNER POINTS: the bisection's last bracket
inline constexpr Nm kPencilValleyNm = 100; // CORNER POINTS: VALLEY's least excess
inline constexpr std::size_t kPencilMaxNodes = 16'000'000;
inline constexpr std::int64_t kPencilMaxPasses = 100;

enum class Pencil3dStage { Checks, Full };

struct Pencil3dPlan {
    surface3d::FinishSetup setup;
    std::unique_ptr<surface3d::FinishSurface> surface;
    std::vector<surface3d::FinishPass> passes;
    std::vector<std::string> warnings;
    geom2d::Regions boundary;
    std::vector<std::vector<geom2d::Pt>> chains; // the corners found, XY (before simplifying)
    std::size_t gridNodes = 0, crossings = 0, corners = 0, offsetRuns = 0, drops = 0, staircases = 0;
};

Result<Pencil3dPlan> planPencil3d(const GenerateInput& in, JobContext& ctx, Pencil3dStage stage = Pencil3dStage::Full);

std::unique_ptr<IOperationType> makePencil3dOperationType();

} // namespace ray::cam::ops
