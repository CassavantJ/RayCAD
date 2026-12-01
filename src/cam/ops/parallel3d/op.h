// The "parallel3d" operation type (gap B3 of docs/reports/feature-gaps.md, "3D parallel finishing"), private to src/cam
// and its tests: raster finishing of a 3D part. Straight passes at an angle, one stepover apart, the tool's tip
// following the drop-cutter surface D of the part with the stock to leave (../surface3d/finishing.h, drop_cutter.h).
// Parameters: schemas/ops/parallel3d.schema.json. What it shares with waterline3d (checks, the surface D, reach,
// linking) is ../surface3d/finishing.h; every rule below that says "finishing.h" is there.
//
// THE TOOL. A flat, bull nose or ball end mill, its true shape (drop_cutter.h THE TOOL): no cylinder approximation.
//
// THE BOUNDARY. B = the outline (finishing.h: the picked faces' shadow, or the part's silhouette) grown by
// `boundaryOffset` (0: the tool's centre stays within the outline; the tool's radius: it runs off the part's edges).
// An empty B is refused.
//
// THE PASSES. Lines at `angle` (degrees, counter-clockwise from +X), `stepover` apart across B (n = ceil(width /
// stepover) equal steps across B's extent perpendicular to them, the first and last 1 um inside its edges); each line
// is cut by B's boundary (B polygonised at 0.1 um, crossings even-odd, in the frame turned by -angle) into segments.
// `crossPass`: then the same at angle + 90 degrees. Direction: "zigzag" reverses every other line (and its segments'
// order), "oneWay" runs every line along +angle.
//
// ALONG A SEGMENT (samples). The segment is sampled at most `sampleStep` apart (equal steps, both ends), each sample's
// XY rounded to the nanometre and its Z = D there (finishing.h THE SURFACE: never below the part with its stock to
// leave). ADAPTIVE REFINEMENT: for each pair of neighbours a, b with mid-point m, L(m) the chord's height there,
//   unsafe = D(m) - kFinishEpsNm > L(m) (the chord would cut below the surface by more than the raise's epsilon),
//   loose  = L(m) - D(m) > tolerance / 2 (the chord leaves too much),
// either one inserts m (Z = D(m)) and refines both halves, down to kMinStepNm (1 um). A pair still unsafe at that
// length (a vertical wall, a sharp edge: D jumps) becomes a STAIRCASE: H = tipAtGrown(m, |ab| / 2 + 2 nm), which is at
// least D anywhere on [a, b] (finishing.h THE SURFACE), and the moves a -> (a, H) -> (b, H) -> b, each vertical move
// above D at its own XY: proven free, never interpolated. Every mid-point evaluated (kept or not) is a CHECK point.
// SIMPLIFICATION: a greedy run from each kept point to the farthest later point whose chord keeps every sample and
// check point strictly between within [D - kFinishEpsNm, D + tolerance / 2] (a window of slopes, one pass); the
// points of a staircase are never merged across. So every emitted chord was checked against the exact drop-cutter at
// all the points it spans, at most sampleStep / 2 apart; nothing is ever interpolated below a drop result.
// NOT PROVEN between check points: a feature of D narrower than the check spacing that rises above the chord. D is
// the upper envelope of copies of the tool's lower surface (round, of radius at least the corner, or flat-topped at
// least the flat wide), so such a rise is bounded by the sagitta of the tool's own corner over that spacing (about
// (sampleStep / 2)^2 / (8 corner): 0.04 um for a 0.1 mm step and a 4 mm ball) or is the edge of a plateau, which the
// refinement isolates. Stated, not checked.
//
// SLOPE LIMITS (`minSlope`, `maxSlope`, degrees; 0 and 90, the defaults, are no limit and change nothing). Each
// evaluated point gets the slope of the part where the tool touches it: finishing.h SLOPE, the drop's contact triangle
// (0 where only the floor holds the tool; a staircase's raised points 90). A segment is cut into the runs of samples
// whose slope lies within [minSlope, maxSlope], each run with the check points between its samples, cut at its first
// and last sample (nothing is interpolated); each run is simplified and becomes a pass as a whole segment does, and the
// runs are linked as any passes (LINKING). So maxSlope 30 leaves steep flanks and walls (to waterline3d), minSlope 30
// leaves flats. A limit the wrong way round (minSlope above maxSlope) is refused.
//
// FIXTURES (finishing.h FIXTURES). With fixture bodies, every evaluated point also gets D over the part alone; a point
// where that is lower than D (by more than 10 nm of rounding) rides a fixture, and every move that spans such a point
// (sample or check point, its ends included) is left out, counted in a warning.
//
// REACH (finishing.h REACH). A pass whose box is not reachClear has each move tested along it (finishing.h REACH, a
// MOVE: points at most kReachSampleNm apart, the tip at the lower end's height); the move is cut at those points (on
// the chord, Z rounded up), the pieces touching a blocked point are left out (the pass is split there) and the
// blocked points counted in one warning per zone kind, naming the first place. (Testing only the kept points would
// miss the middle of a long straight move beside a wall taller than the flutes, neck, shank or holder reach.)
//
// LEADS (`leads` none, arc, line or vertical, `leadRadius`; both "x-storeDefault": false, off by default): finishing.h
// LEADS, added to every pass after the slope limits, fixtures and reach have cut it, where proven; an arc tried on the
// left of travel first. LINKING (finishing.h LINKING): each segment run is a pass; stay-down links where proven, else
// retract.
//
// CHECKS (finishing.h checkFinishing, then the parameters): the boundary offset not below minus the outline's size.
// VALIDATE and CHECK run the checks only (no mesh). DETERMINISM and CANCEL as finishing.h; cancel is polled per line.
// Progress: the mesh 5 %, the lines 90 %, linking 5 %.
#pragma once

#include "../surface3d/finishing.h"

#include <ray/cam.h>

#include <memory>
#include <string>
#include <vector>

namespace ray::cam::ops {

inline constexpr Nm kMinStepNm = 1'000; // parallel3d ALONG A SEGMENT: refinement stops at this length

enum class Parallel3dStage { Checks, Full };

struct Parallel3dPlan {
    surface3d::FinishSetup setup;
    std::unique_ptr<surface3d::FinishSurface> surface;
    std::vector<surface3d::FinishPass> passes;
    std::vector<std::string> warnings;
    geom2d::Regions boundary;
    std::size_t lines = 0, segments = 0, drops = 0, staircases = 0;
};

Result<Parallel3dPlan> planParallel3d(const GenerateInput& in, JobContext& ctx,
                                      Parallel3dStage stage = Parallel3dStage::Full);

std::unique_ptr<IOperationType> makeParallel3dOperationType();

} // namespace ray::cam::ops
