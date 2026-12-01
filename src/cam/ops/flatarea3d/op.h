// The "flatarea3d" operation type (gap B3 of docs/reports/feature-gaps.md, "3D flat-area finishing"), private to
// src/cam and its tests: finishes only the flat faces of a 3D part that look up (planes square to the setup's Z), each
// at its own height, with the flat of a flat or bull nose end mill: offset rings over the part of each face the tool
// reaches at that height without touching the part anywhere else. Parameters: schemas/ops/flatarea3d.schema.json.
// What it shares with the other finishing types (checks, the surface D, reach, linking) is ../surface3d/finishing.h;
// the rings are geom2d's offsets as pocket2d's (../pocket2d.h RINGS, COVERAGE).
//
// THE TOOL. A flat or bull nose end mill (a ball end mill has no flat: refused), its true shape for the proof below;
// f = its flat's radius (R for a flat end mill, R - corner for a bull nose).
//
// THE FACES. The part's faces that are planes square to Z looking up (part_mesh.h classifyFaces: Level, facesUp): the
// picked ones (a pick that is not such a face is refused, naming it) or, none picked, every one. Faces at the same
// height form one LEVEL (their outlines united). Levels are cut from the highest down.
//
// THE HEIGHT of a level: z = the highest Z of its faces' mesh vertices plus the axial stock plus the raise, rounded up
// to the nanometre, plus kFlatClipNm (finishing.h THE SURFACE: the drop-cutter's D over those faces, which are planes
// and mesh exactly, so D <= z over them, and over any mesh within kFlatClipNm above them). Every cut of the level is at
// z: never below the faces with their axial stock, and above them by no more than the raise and 0.1 um (the chord and
// 1.1 um, within the tolerance).
//
// THE ROOM at a level, where the tool's centre may go: A = (the level's faces grown by f) minus the OBSTACLE: the
// shadow (shadow.h; the surface's mesh, part and fixtures) of the mesh above the level (planes square to Z when
// strictly above it, every other triangle clipped kFlatClipNm above it, so the faces' own walls going down are no
// obstacle) grown by R + radial + kFlatMarginNm. With the centre in A every mesh point more than kFlatClipNm above the
// level lies farther than R + radial from the tool's axis, and every other one is at most that above it, which z allows
// for: the tool (a cylinder of radius R from its tip up holds it) is clear of the mesh with its stock to leave. That
// places the rings; the PROOF below checks every one against the exact drop-cutter, which also covers the mesh lying up
// to its chord inside a curved face (the raise).
//
// RINGS (as pocket2d's). A shrunk by k s, k = 0, 1, ... while anything is left, s = toNm(D * stepover / 100) (at most
// 2 f: refused above); every loop of every ring a closed pass at z, as geom2d's offsets and startAt make it (no arc to
// its own start inside a path, arc ends on their circles: geom2d.h Span) and appendMoves writes it (an arc a post
// would round to one point written as a line). COVERAGE: the area the flat can reach, T = the
// faces within A grown by f; what the rings' flats sweep (each ring is the edge of a region R of A shrunk, so its flat
// sweeps exactly R grown by f less R shrunk by f); what is left of T, shrunk by kFlatScallopNm (an uncut strip narrower
// than 10 um is accepted), in pieces of kFlatLeftMm2 or more (smaller ones are the offsets' own rounding where arcs
// meet), must be empty; when not (the middle of a band when
// s > f), the ring at (k + 1/2) s of each band is added where it comes within s of what is left, and the check run
// again; what is still left is reported (a warning with its area and place). UNREACHED: the part of the faces farther
// than R from all the tool reaches (the faces minus A grown by R + the obstacle's growth, shrunk by kFlatScallopNm, in
// pieces of kFlatLeftMm2 or more) is reported too (under an overhang, a face narrower than the tool), never silently;
// corner remnants of radius R are not reported.
// DIRECTION: each ring with A on its left (outer loops counter-clockwise, islands clockwise): climb with an M3 spindle;
// "conventional" reverses them. ORDER: levels top down; in a level, the pieces of A nearest next, each piece's rings
// from the innermost out to its edge, each ring started at its vertex nearest the tool.
//
// PROOF of every move. Each ring is sampled along its spans (arcs exact) at most kFlatProofNm apart, both ends of each
// span included; at each sample p: tipAtGrown(p, kFlatProofNm / 2 + 2 nm) <= z (finishing.h: every point of the ring is
// within kFlatProofNm / 2 of a sample, and the tool there lies inside the tool grown by that much at the sample, so D
// <= z along the whole ring, fixtures included), and REACH (finishing.h: no zone blocked at z, tested when the ring's
// box is not reachClear). The ring is cut at failing samples, the stretches between proven samples kept (a ring proven
// whole stays closed), and the failures counted in a warning; kFlatMarginNm (more than kFlatProofNm / 2) keeps the
// rings that far beyond what the proof's grown tool needs, so it fails only where the obstacle's cylinder is wrong.
// LEADS (`leads` none, arc, line or vertical, `leadRadius`; both "x-storeDefault": false, off by default): finishing.h
// LEADS, added to every pass after the proof, where proven; an arc tried on the room's side of the ring (left for
// climb) first. LINKING (finishing.h LINKING): from ring to ring the step is a stepover, short and proven, so the tool
// stays down.
//
// CHECKS (finishing.h checkFinishing, then: a flat or bull nose end mill; the stepover at most twice the flat; the
// picks; at most kFlatMaxRings rings per level). VALIDATE and CHECK run the checks up to the picks (no mesh).
// DETERMINISM and CANCEL as finishing.h; cancel polled per level and per ring. Progress: the mesh 5 %, the faces and
// the shadow 10 %, the levels 80 %, linking 5 %. No flat face looking up: an empty toolpath with a warning.
#pragma once

#include "../surface3d/finishing.h"

#include <ray/cam.h>

#include <memory>
#include <string>
#include <vector>

namespace ray::cam::ops {

inline constexpr Nm kFlatMarginNm = 20'000;  // THE ROOM: beyond the proof's grown tool
inline constexpr Nm kFlatProofNm = 30'000;   // PROOF: samples at most this far apart
inline constexpr Nm kFlatScallopNm = 5'000;  // COVERAGE: an uncut strip narrower than 10 um is accepted
inline constexpr double kFlatLeftMm2 = 0.01; // COVERAGE: smaller pieces left are the offsets' rounding
inline constexpr Nm kFlatClipNm = 100;       // THE ROOM: mesh rising more than this above the level
inline constexpr std::size_t kFlatMaxRings = 20'000;
static_assert(kFlatProofNm / 2 + 2 < kFlatMarginNm, "PROOF: the margin covers the grown tool");

enum class Flatarea3dStage { Checks, Full };

struct Flatarea3dLevel {
    Nm face = 0, z = 0; // the faces' height (part_mesh.h Level), the cutting height
    std::size_t faces = 0, rings = 0, halfRings = 0, failed = 0;
    double faceArea = 0, leftArea = 0, unreachedArea = 0; // mm^2
};

struct Flatarea3dPlan {
    surface3d::FinishSetup setup;
    std::unique_ptr<surface3d::FinishSurface> surface;
    std::vector<surface3d::FinishPass> passes;
    std::vector<std::string> warnings;
    std::vector<Flatarea3dLevel> levels;
    Nm stepover = 0;
    std::size_t drops = 0;
};

Result<Flatarea3dPlan> planFlatarea3d(const GenerateInput& in, JobContext& ctx,
                                      Flatarea3dStage stage = Flatarea3dStage::Full);

std::unique_ptr<IOperationType> makeFlatarea3dOperationType();

} // namespace ray::cam::ops
