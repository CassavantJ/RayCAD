// Private to src/cam (3D finishing: scallop3d and pencil3d): THE DRAPE, an XY polyline laid on the surface D
// (finishing.h THE SURFACE) as feed moves whose every point and chord is proven against the exact drop-cutter, cut
// where a fixture holds the tool up or its body or holder would reach the part. It is parallel3d's ALONG A SEGMENT,
// SIMPLIFICATION, FIXTURES and REACH (../parallel3d/op.h) for a polyline instead of one straight line: the same rules
// on each of its straight edges.
//
// ALONG AN EDGE. Each straight XY edge of the polyline is sampled at most `step` apart (equal steps, both ends), each
// sample's XY rounded to the nanometre and its Z = D there. ADAPTIVE REFINEMENT between neighbours a, b with
// mid-point m (on the edge) and L(m) the chord's height there:
//   unsafe = D(m) - kFinishEpsNm > L(m), loose = L(m) - D(m) > tolFit (half the tolerance);
// either one inserts m (Z = D(m)) and refines both halves, down to kDrapeMinStepNm (1 um). A pair still unsafe at that
// length becomes a STAIRCASE: H = tipAtGrown(m, |ab| / 2 + 2 nm) (at least D anywhere on [a, b]) and the moves
// a -> (a, H) -> (b, H) -> b, each vertical move above D at its own XY. Every mid-point evaluated is a CHECK point.
// SIMPLIFICATION: a greedy run from each kept point to the farthest later point of the SAME EDGE whose chord keeps
// every sample and check point between within [D - kFinishEpsNm, D + tolFit] (a window of slopes); the polyline's
// corners and a staircase's points are never merged across. So every emitted chord was checked against the exact
// drop-cutter at all the points it spans, at most step / 2 apart. NOT PROVEN between check points: a feature of D
// narrower than the check spacing that rises above the chord, bounded by the sagitta of the tool's own corner over
// that spacing (D is the upper envelope of copies of the tool's lower surface); stated, not checked (as parallel3d).
//
// FIXTURES (finishing.h FIXTURES). With fixture bodies every evaluated point also gets D over the part alone; a point
// where that is lower than D by more than 10 nm rides a fixture, and every move that spans one is left out (counted).
// REACH (finishing.h REACH). A polyline whose box is not reachClear has each move tested along it at points at most
// kReachSampleNm apart (the tip at the lower end's height); the move is cut at those points (on the chord, Z rounded
// up) and the pieces touching a blocked point are left out (counted per zone kind, the first place kept).
// The runs left are FinishPasses (Linear moves of role Cut; a move straight down at the plunge feed).
#pragma once

#include "finishing.h"

#include <map>
#include <span>
#include <string>
#include <vector>

namespace ray::cam::surface3d {

inline constexpr Nm kDrapeMinStepNm = 1'000; // ALONG AN EDGE: refinement stops at this length

class Drape {
public:
    Drape(const FinishSurface& surface, const FinishSetup& setup, Nm step, Nm tolFit)
        : surf_(surface), setup_(setup), step_(step), tolFit_(tolFit)
    {
    }

    // The passes of the XY polyline `xy` (consecutive duplicates ignored; nothing for fewer than two distinct
    // points), appended to `out`. A closed polyline is given with its first point repeated at its end.
    void lay(std::span<const geom2d::Pt> xy, std::vector<FinishPass>& out);

    // REACH (one per zone kind: "N points of <what> left uncut where the part reaches the tool's ...") and FIXTURES
    // ("N stretches of <what> left out where a fixture ..."), in that order.
    void warnings(std::vector<std::string>& out, const std::string& what) const;

    std::size_t drops() const { return drops_; }
    std::size_t staircases() const { return staircases_; }
    std::size_t blockedPoints() const;
    std::size_t fixtureMoves() const { return fixtureMoves_; }

private:
    struct Sample {
        double t = 0; // nm along the polyline
        geom2d::Pt xy;
        Nm z = 0;
        bool sample = true;
        bool hard = false;
        bool fixture = false;
    };
    struct Blocked {
        std::size_t count = 0;
        geom2d::Pt at;
        Nm z = 0;
    };
    Sample sampleAt(double u, const geom2d::Pt* exact = nullptr); // u: nm along the current edge
    void refine(const Sample& a, const Sample& b, std::vector<Sample>& out);
    std::vector<std::size_t> simplify(const std::vector<Sample>& all) const;
    void emit(const std::vector<link::Pt3>& pts, const std::vector<char>& fixture, std::vector<FinishPass>& out);
    void flush(const std::vector<link::Pt3>& pts, std::vector<FinishPass>& out) const;

    const FinishSurface& surf_;
    const FinishSetup& setup_;
    Nm step_ = 0, tolFit_ = 0;
    // The edge being laid: its start, unit direction and start along the polyline.
    geom2d::Pt ea_;
    double edx_ = 0, edy_ = 0, et0_ = 0;
    std::uint32_t hint_ = kNoHint;
    std::size_t drops_ = 0, staircases_ = 0, fixtureMoves_ = 0;
    geom2d::Pt fixtureAt_;
    std::map<std::string, Blocked> blocked_;
};

} // namespace ray::cam::surface3d
