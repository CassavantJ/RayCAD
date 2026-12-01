// The "scallop3d" operation type (gap B3 of docs/reports/feature-gaps.md, "3D scallop finishing"), private to src/cam
// and its tests: passes one constant 3D stepover apart across a 3D part, each the previous one offset ALONG THE
// SURFACE the tool's tip follows, so the scallop between neighbouring passes is about the same on flat, sloped and
// steep areas alike (parallel3d's passes are a stepover apart seen from above, so they spread out on slopes).
// Parameters: schemas/ops/scallop3d.schema.json. What it shares with the other finishing types (checks, the surface D,
// reach, linking) is ../surface3d/finishing.h; the grid, its contours and the distance along the surface are
// ../surface3d/cl_grid.h; laying a pass on the surface with every move proven is ../surface3d/drape.h.
//
// THE METHOD: a distance field on the surface, contoured. The passes are the curves at a constant distance, measured
// along the surface D (finishing.h THE SURFACE), from the boundary: the boundary itself, then one stepover in, two, and
// so on, until the distance's largest value. The distance is a shortest-path distance over a grid of D (Dijkstra on a
// 16-neighbour stencil, each step costing the 3D distance between the two nodes' tip points); the contours of it come
// by marching squares; then each contour, an XY polyline, is laid on the exact surface by the drape, which proves every
// point and chord. The grid only places the passes: no emitted point or move relies on it for safety.
//
// THE TOOL. A flat, bull nose or ball end mill, its true shape (drop_cutter.h THE TOOL).
//
// THE STEPOVER s. "stepover": the distance along the surface between passes. "scallop": the stepover that leaves the
// given scallop height h between two passes of the tool's corner on a flat face (corner radius c, the flat ignored,
// which errs toward closer passes): s = 2 sqrt(h (2c - h)); a flat end mill (no corner) is refused, as is h >= c. The
// distance is measured on D, the surface of the tool's TIP: for a ball that is the surface of its centre lowered by its
// radius, so on a plane the passes are s apart along the plane exactly, and on a curved face s apart between the tool's
// centres (closer than s at the contact on a convex face, farther in a concave one, as with any constant-stepover
// finishing).
//
// THE BOUNDARY. B = the outline (finishing.h: the picked faces' shadow, or the part's silhouette) grown by
// `boundaryOffset` (0: the tool's centre stays within the outline; the tool's radius: it runs off the part's edges).
// An empty B is refused.
//
// THE GRID (cl_grid.h THE GRID): nodes `gridStep` apart over B's box, D and inside-B at every node.
//
// THE DISTANCE T. Seeds: every node inside B with one of its 8 neighbours outside B starts at its exact 2D distance to
// B's edge (cl_grid.h BoundaryDistance); every node outside B with a neighbour inside it is given minus its distance
// (so the contour near 0 runs along B's edge); other nodes outside have no value. Inside B, T is cl_grid.h's distance
// along the surface from those seeds. The stencil errs long (cl_grid.h: within 2.7 % on a plane), so passes come out
// up to that much closer than s, never farther (the safe side for the scallop).
//
// LEVELS: t_k = kScallopInsetNm (1 um, the first pass on B's edge, as parallel3d's lines 1 um inside it) + k s, while
// t_k is at most the largest T; at most kScallopMaxLevels.
//
// AT EACH LEVEL: the contours of T at t_k (cl_grid.h CONTOURS, the larger T on their left), SHARPENED (cl_grid.h: each
// point placed on its grid edge where the distance at that point equals t_k, and the sharp corners where two fronts of
// T meet restored, which a chord across the grid cell would cut off, leaving the passes farther apart there). A contour
// point is kept when
// it lies inside B (or on it) and its grid edge is not a CLIFF: |D(a) - D(b)| <= kCliffSlope * gridStep between the
// edge's two nodes (an 85 degree slope of D: beyond it the contours of many levels crowd onto the foot of a wall that D
// stands vertical at, where a flat end mill or a ball beside a wall taller than its radius cannot run along the wall
// anyway; waterline3d finishes those walls). Runs of kept points (at least 2) become passes; a loop kept whole stays
// closed. Points outside B and cliff points are not counted as warnings: they are where this type does not finish.
// CORNERS. Where a pass has a sharp convex corner (where two fronts of T meet, or at a convex corner of B), the area
// just outside it, between it and the pass before, is reached by its tip alone, so there the passes are farther apart
// than s (17 % at a 90 degree corner). Each corner turning by more than cl_grid.h kSharpTurnRad, inside angle theta, is
// therefore pushed out along its bisector by L = s (1 - sin(theta / 2)) / (2 sin(theta / 2)) (at most s), which brings
// the farthest point from any pass back to s / 2 (unless the pushed corner would leave B: then it stays).
// HALF PASSES. Where two fronts of T meet (a ridge of T: the middle of a strip, the top of a dome) the last contours
// of the two sides can be up to 2 s apart, as T there stays below the next level. So after level k, the contours of T
// at t_k + s / 2 are run too, kept only at points with no point of level k + 1's contours within s of them (seen from
// above): beside such a ridge the gaps are then at most s; elsewhere level k + 1 lies s / 2 from them and they are
// dropped. Where a ridge rises past the next level, the stretch within s of where level k + 1 appears keeps its gap.
// DIRECTION: "climb" (an M3 spindle): the side not yet finished, the larger T, on the tool's right, so each run is
// reversed; "conventional": as found. ORDER: the levels from B's edge inward; in a level, from where the tool is, the
// nearest run next (a closed loop started at its point nearest the tool; an open run keeps its direction, so it is
// chosen by its start), ties by index.
// XY: each run is simplified (Douglas-Peucker, cl_grid.h) to within tolerance / 4 in XY (the passes' spacing moves by
// at most that), then laid on the surface (drape.h, at most `sampleStep` between samples, tolerance / 2 for the
// chords). FIXTURES and REACH: drape.h's, with their warnings ("of the passes"). LINKING (finishing.h LINKING): from
// one level to the next the step is about one stepover, short and proven, so the tool stays down where the link is
// proven clear.
//
// LEADS (`leads` none, arc, line or vertical, `leadRadius`; both "x-storeDefault": false, off by default): finishing.h
// LEADS, added to every pass after the drape, where proven; an arc tried on the left for climb (right for conventional)
// first.
// CHECKS (finishing.h checkFinishing, then the parameters: the stepover, sample and grid steps at least 1 um; the
// scallop height below the corner radius; the boundary offset; the grid at most kScallopMaxNodes). VALIDATE and CHECK
// run the checks only (no mesh). DETERMINISM and CANCEL as finishing.h; cancel polled per grid row, in the distance
// every 4096 nodes, per level. Progress: the mesh 5 %, the grid 25 %, the distance 5 %, the levels 60 %, linking 5 %.
#pragma once

#include "../surface3d/finishing.h"

#include <ray/cam.h>

#include <memory>
#include <string>
#include <vector>

namespace ray::cam::ops {

inline constexpr Nm kScallopInsetNm = 1'000;
inline constexpr double kCliffSlope = 11.430052302761343; // tan(85 degrees)
inline constexpr std::size_t kScallopMaxLevels = 100'000;
inline constexpr std::size_t kScallopMaxNodes = 16'000'000;

enum class Scallop3dStage { Checks, Full };

struct Scallop3dPlan {
    surface3d::FinishSetup setup;
    std::unique_ptr<surface3d::FinishSurface> surface;
    std::vector<surface3d::FinishPass> passes;
    std::vector<std::string> warnings;
    geom2d::Regions boundary;
    Nm stepover = 0; // s, nm
    double maxT = 0; // the largest distance inside B, nm
    std::size_t gridNodes = 0, levels = 0, runs = 0, halfRuns = 0, cornersExtended = 0, drops = 0, staircases = 0;
};

Result<Scallop3dPlan> planScallop3d(const GenerateInput& in, JobContext& ctx,
                                    Scallop3dStage stage = Scallop3dStage::Full);

std::unique_ptr<IOperationType> makeScallop3dOperationType();

} // namespace ray::cam::ops
