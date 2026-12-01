// The "waterline3d" operation type (gap B3 of docs/reports/feature-gaps.md, "3D waterline finishing"), private to
// src/cam and its tests: closed contours at Z levels from the top down, each the boundary of where the tool's tip may
// stand at that level without touching the part with its stock to leave, kept where the part is steeper than a slope
// limit (shallow areas are left to parallel3d). Parameters: schemas/ops/waterline3d.schema.json. What it shares with
// parallel3d (checks, the surface D, reach, linking) is ../surface3d/finishing.h.
//
// THE TOOL. A flat, bull nose or ball end mill, its true shape (drop_cutter.h THE TOOL).
//
// THE FREE AREA at level z: F(z) = {p : D(p) <= z} (finishing.h THE SURFACE: D is the drop-cutter's lowest tip height
// with the stock to leave, raised for the mesh). Its boundary is the waterline: the tool at z on it touches the part
// (with its stock) and is free of it.
//
// THE BOUNDARY. Faces picked: B = their outline (finishing.h) grown by R + radial + kReachMarginMm + `boundaryOffset`:
// the contours whose tool reaches the picked faces from beside them. None picked: B = the part's silhouette from above
// grown by `boundaryOffset` alone (as parallel3d's), so the tool's centre stays over the part: the contours round its
// outer walls and down the bores of its through holes, which lie outside the silhouette, are left out (they would run
// the outer walls down to the part's bottom, usually into the vise); a boundary offset of R + radial + 0.05 brings them
// back. Contour points outside B are left out.
//
// THE GRID. Nodes `sampleStep` apart over the box of the outline grown by R + radial + kReachMarginMm (and a positive
// boundary offset), grown by two steps, whatever B is (so its edge stays free); D at every node (the drop-cutter,
// exact). The grid only finds where contours are: no emitted point and no chord relies on it for safety.
//
// LEVELS (`stepdownMode` "constant", the default: constant stepdown, not constant scallop). Top: the highest D at a
// node inside B. Bottom: the part's lowest point plus the axial stock (finishing.h FLOOR). z_i = top - i stepdown while
// above the bottom, then the bottom. At most kWaterlineMaxLevels.
// SCALLOP (`stepdownMode` "scallop", `scallopHeight` h; both "x-storeDefault": false). The levels are chosen one at a
// time from the top down so the scallop between neighbouring contours stays at most h where the part is within the
// slope limit; `stepdown` is then the largest step. On a slope at angle a from level, two contacts of the tool's corner
// (radius c) dz apart in height are dz / sin a apart along the slope, and the cusp between them is c - sqrt(c^2 -
// (dz / sin a)^2 / 4) (the plane's formula; on a convex face the true cusp is smaller): it is at most h when dz <=
// s sin a, s = 2 sqrt(h (2c - h)) (2c when h >= c). A flat end mill (c = 0) leaves a step whose corner stands
// dz cos a off the slope: dz <= h / cos a. Each kept point of a level (KEPT below; a is its SLOPE angle, taken as at
// least max(minSlope, kWaterlineScallopMinSlopeDeg): a waterline at a shallower slope would need levels closer than the
// stepdown's purpose, so there the scallop is not held) allows such a step; the next level is the smallest of them (and
// the stepdown) below this one, at least kWaterlineMinScallopStepNm, and is worked out; if its own kept points allow
// less (a slope that gets shallower going down), it is tried again that much below this level, at most
// kWaterlineScallopTries times. A level with no kept point allows the stepdown. The last level is the bottom.
//
// AT EACH LEVEL:
//   CONTOURS. Marching squares on the nodes (free: D <= z), saddles decided by D at the cell's centre; each crossing
//     of a cell edge is found EXACTLY with the drop-cutter on that edge, keeping the free end (D <= z): two probes
//     2 kBisectNm either side of where the nodes' heights interpolate to z, then bisection in the bracket that leaves,
//     down to kBisectNm. A crossing in a cell whose grid gradient is under half the slope limit is SHALLOW: placed by
//     interpolation, never kept (it only carries its loop's shape), and costs no drop. Segments are oriented with the
//     free area on their left, joined into loops (open chains only at the grid's edge, which is free all round as
//     nothing lies within the tool's reach there). Climb (an M3 spindle: the part on the right) is that orientation;
//     conventional reverses each run at the end (every check below runs with the free side known).
//   PUSH-OUT. Each point is moved mu = tolerance / 2 farther into the free area along the loop's left normal when D
//     there is still <= z (else it stays where the bisection put it): chords between neighbours then stay out of a
//     round obstacle's boundary (a chord of length l on a circle of radius rho sinks l^2 / (8 rho) into it).
//   SLOPE. At each point, with n the left normal and h = sampleStep / 2: the larger of (D(p - h n) - z) / h
//     (towards the part) and (z - D(p + h n)) / h (away from it), as an angle; steep when at least `minSlope`. One
//     shallow point between steep ones counts as steep.
//   FIXTURES (finishing.h FIXTURES): with fixture bodies, a point is kept only where the part holds the tool: D over
//     the part alone, the cutter grown by 2 mu + 2 kBisectNm + 1 um (which covers the not-free point its bisection
//     found and its push-out), is above z. A contour only a fixture's wall shapes is left out, counted in a warning.
//   KEPT: steep, inside B, held by the part, and not blocked (finishing.h REACH; a loop whose box is reachClear is
//     not tested point by point). Runs of kept points of at least 3 points (a whole loop when every point is kept)
//     become passes; blocked points are counted in a warning per zone kind.
//   ORDER. Levels top down; in a level, from where the tool is, the nearest run next (a closed loop is started at its
//     point nearest the tool), ties by index.
//   ARCS. Each run (3 points or more) is fitted with geom2d::fitArcs at mu / 2 (a closed loop as closed; arcs and
//     lines); the fitted path is sampled at most sigma = min(sampleStep / 4, 0.05 mm) apart (every span, its ends
//     included) and used when every sample has D <= z.
//   CHORDS (when the fitted path is refused). Each chord of the run (and a closed loop's closing chord) is sampled at
//     most sigma apart; a sample with D > z is pushed out along the chord's normal to the free side (bisection to the
//     free area, out to at most 2 sampleStep, plus mu when that is free) and inserted, and both new chords are checked
//     again, at most 10 deep. A sample that cannot be pushed out ends the run there (the chord is left out), counted
//     in a warning. The run is then lines.
//   REACH OF THE PATH: each path (fitted, or the checked chords) whose box is not reachClear is tested along its
//     length at points at most kReachSampleNm apart (finishing.h REACH, a MOVE) and split there: the stretches between
//     clear points kept (a closed path wholly clear stays closed), the blocked points counted in the warning.
//   So every emitted point has D <= z, and every move was checked against the exact drop-cutter at most sigma apart;
//   nothing is inferred from the grid. NOT PROVEN between those samples: an obstacle narrower than sigma (a round
//   obstacle's sagitta over sigma: sigma^2 / (8 rho), 0.06 um for sigma 0.0625 mm and rho 4 mm); stated, not checked.
// LEADS (`leads` none, arc, line or vertical, `leadRadius`; both "x-storeDefault": false, off by default): finishing.h
// LEADS, added to every pass after reach has cut it, where proven; an arc tried on the free side (left for climb, right
// for conventional) first. LINKING (finishing.h LINKING): from one level to the next round the same feature the link is
// short and proven, so the tool steps down without retracting.
//
// CHECKS (finishing.h checkFinishing, then the parameters: stepdown and sample step at least 1 um, the grid at most
// kWaterlineMaxNodes). VALIDATE and CHECK run the checks only. DETERMINISM and CANCEL as finishing.h; cancel is polled
// per grid row and per level. Progress: the mesh 5 %, the grid 25 %, the levels 65 %, linking 5 %.
#pragma once

#include "../surface3d/finishing.h"

#include <ray/cam.h>

#include <memory>
#include <string>
#include <vector>

namespace ray::cam::ops {

inline constexpr Nm kBisectNm = 500; // waterline3d CONTOURS: the bisection's last bracket
inline constexpr std::size_t kWaterlineMaxLevels = 10'000;
inline constexpr std::size_t kWaterlineMaxNodes = 16'000'000;
inline constexpr double kWaterlineScallopMinSlopeDeg = 5; // waterline3d LEVELS, SCALLOP: shallower counts as this
inline constexpr Nm kWaterlineMinScallopStepNm = 1'000;   // waterline3d LEVELS, SCALLOP: the smallest step
inline constexpr int kWaterlineScallopTries = 4;          // waterline3d LEVELS, SCALLOP: tries of the next level

enum class Waterline3dStage { Checks, Full };

struct Waterline3dLevel {
    Nm z = 0;
    std::size_t loops = 0, runs = 0, points = 0;
};

struct Waterline3dPlan {
    surface3d::FinishSetup setup;
    std::unique_ptr<surface3d::FinishSurface> surface;
    std::vector<surface3d::FinishPass> passes;
    std::vector<std::string> warnings;
    std::vector<Waterline3dLevel> levels;
    geom2d::Regions boundary;
    std::size_t gridNodes = 0, drops = 0, pushed = 0, arcsFitted = 0, arcsRefused = 0;
    Nm top = 0, bottom = 0;
};

Result<Waterline3dPlan> planWaterline3d(const GenerateInput& in, JobContext& ctx,
                                        Waterline3dStage stage = Waterline3dStage::Full);

std::unique_ptr<IOperationType> makeWaterline3dOperationType();

} // namespace ray::cam::ops
