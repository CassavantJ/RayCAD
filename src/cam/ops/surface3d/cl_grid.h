// Private to src/cam (3D finishing: scallop3d and pencil3d): the surface D (finishing.h THE SURFACE) on a grid of
// nodes, scalar fields on that grid contoured by marching squares, a distance measured along the surface D, and the
// distance from a node to a boundary seen from above. The grid only says WHERE passes go: no emitted point and no move
// relies on it for safety (drape.h proves them against the exact drop-cutter).
//
// THE GRID (buildClGrid). Nodes `step` apart over the box of `extent` grown by two steps; D at every node
// (FinishSurface::tipAt, exact, with the last node's triangle as the hint along a row) and the triangle that gave it,
// and whether the node lies inside B (B polygonised at 0.1 um, crossings even-odd along each row, as waterline3d's).
// At most `maxNodes` nodes (InvalidArgument naming the step otherwise). Cancel polled per row.
//
// CONTOURS (contourField). Marching squares on a field f at the nodes, at a level: a node is ABOVE when f > level; a
// saddle cell is decided by the mean of its four values. Each crossing of a cell edge lies where f interpolates
// linearly to the level between its two nodes (rounded to the nanometre). Segments are oriented with the ABOVE side
// on their left and joined into loops (open chains only where a contour leaves the grid). Each point keeps the grid
// edge it lies on (2 * node for the edge to the node's +X neighbour, 2 * node + 1 to its +Y neighbour), so a caller
// can look at the two nodes either side. Values at or below kNoValue are "no value" and are below every level (they
// are never interpolated: a crossing beside one lies at the other node's end of the edge).
//
// THE DISTANCE ALONG THE SURFACE (geodesicField). Dijkstra over the nodes a caller allows, from seed nodes with their
// own starting values, each step to one of the 16 neighbours (+-1, 0), (0, +-1), (+-1, +-1), (+-1, +-2), (+-2, +-1)
// costing the straight 3D distance between the two nodes' points (x, y, D). On a plane it is the distance along the
// plane within 2.7 % (the stencil's largest angular gap, 26.6 degrees: 1 / cos(13.3 deg) - 1), never less; across a
// curved D its chords underestimate the arc by (step / rho)^2 / 24. Each node also keeps the seed it was reached from.
// Ties are broken by node index (deterministic). Cancel polled every 4096 nodes.
//
// THE DISTANCE TO A BOUNDARY (BoundaryDistance). The polygons of a set of regions (polygonised at 0.1 um) in buckets;
// the exact 2D distance from a point to the nearest polygon edge within a given reach (or infinity).
//
// DETERMINISM: integer nanometres for positions, doubles in a fixed order, std containers with total orders.
#pragma once

#include "finishing.h"

#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace ray::cam::surface3d {

inline constexpr double kNoValue = -1e300; // contourField: no value at this node

struct ClGrid {
    Nm x0 = 0, y0 = 0, step = 0;
    std::int64_t nx = 0, ny = 0;
    std::vector<Nm> d;              // D at each node (index j * nx + i)
    std::vector<std::uint32_t> tri; // the triangle that gave each node's drop (kNoHint: none within reach)
    std::vector<char> inB;          // the node lies inside B
    geom2d::Pt node(std::int64_t i, std::int64_t j) const { return geom2d::Pt{x0 + i * step, y0 + j * step}; }
    geom2d::Pt nodeAt(std::size_t k) const
    {
        return node(static_cast<std::int64_t>(k) % nx, static_cast<std::int64_t>(k) / nx);
    }
    std::size_t index(std::int64_t i, std::int64_t j) const { return static_cast<std::size_t>(j * nx + i); }
    std::size_t size() const { return d.size(); }
    // The two nodes of grid edge `e` (CONTOURS).
    std::pair<std::size_t, std::size_t> edgeNodes(std::int64_t e) const
    {
        const auto a = static_cast<std::size_t>(e / 2);
        return {a, (e % 2) == 0 ? a + 1 : a + static_cast<std::size_t>(nx)};
    }
};

// THE GRID. `drops` (optional) counts the drop-cutter calls.
Result<ClGrid> buildClGrid(const FinishSurface& surface, const geom2d::Regions& extent, const geom2d::Regions& b,
                           Nm step, std::size_t maxNodes, JobContext& ctx, Progress& progress,
                           std::size_t* drops = nullptr);

struct GridPolyline {
    std::vector<geom2d::Pt> pts;
    std::vector<std::int64_t> edge; // per point: the grid edge it lies on
    bool closed = false;
};

// CONTOURS of `f` (one value per node) at `level`.
std::vector<GridPolyline> contourField(const ClGrid& grid, std::span<const double> f, double level);

struct Seed {
    std::size_t node = 0;
    double value = 0; // the node's starting distance (nm)
    std::int32_t source = 0;
};

// THE DISTANCE ALONG THE SURFACE: `dist` (one per node, nm; infinity where not reached) and `source` (the seed's source
// of the nearest seed; -1 where not reached), over the nodes with allowed[k] != 0.
Status geodesicField(const ClGrid& grid, std::span<const char> allowed, std::span<const Seed> seeds,
                     std::vector<double>& dist, std::vector<std::int32_t>& source, JobContext& ctx);

// THE DISTANCE AT A POINT: the smallest dist(n) + |(p, z) - (n, D(n))| over the nodes n allowed with a finite distance
// within two steps of p (each coordinate): one more step of the shortest path, onto p. Where two fronts of the distance
// meet (a shock, where the distance is the smaller of two and its contours have sharp corners) it keeps that
// structure, which a linear interpolation between two nodes on either side of the shock does not (it puts the contour
// on the side of the larger distance). Infinity when no such node.
double distanceAt(const ClGrid& grid, std::span<const double> dist, std::span<const char> allowed, geom2d::Pt p,
                  double z);

// SHARPENED CONTOURS of a distance field (contourField of `dist`, then): (1) each point whose grid edge has both nodes
// allowed is moved along its edge to where distanceAt (D interpolated linearly along the edge) equals the level, by
// bisection to 10 nm; (2) a SHARP CORNER is restored between two neighbouring points p_i, p_i+1 where the lines through
// (p_i-1, p_i) and (p_i+1, p_i+2) turn by more than kSharpTurnRad, meet within one grid step of both points and on the
// side of the smaller distance (the right of the chord): their intersection is inserted (with p_i's grid edge). So a
// corner where two fronts meet is not cut off by a chord across its grid cell, which would leave the passes farther
// apart there than everywhere else.
inline constexpr double kSharpTurnRad = 0.35; // 20 degrees
void sharpenContours(const ClGrid& grid, std::span<const double> dist, std::span<const char> allowed, double level,
                     std::vector<GridPolyline>& loops);

class BoundaryDistance {
public:
    BoundaryDistance(const geom2d::Regions& regions, Nm bucket);
    // The edges of polylines instead (a closed one's closing edge included).
    BoundaryDistance(std::span<const GridPolyline> lines, Nm bucket);
    // The distance (nm) from p to the nearest edge of the polygons, if one lies within `reach`; else infinity.
    double at(geom2d::Pt p, Nm reach) const;

private:
    struct Edge {
        geom2d::Pt a, b;
    };
    void index();
    std::vector<Edge> edges_;
    std::vector<std::vector<std::uint32_t>> buckets_;
    Nm bucket_ = 1, bx0_ = 0, by0_ = 0;
    std::int64_t bnx_ = 0, bny_ = 0;
};

// Douglas-Peucker: the points of `pts` kept so every dropped point lies within `tol` of the line between the kept
// points either side (the first and last kept; for a closed polyline, given without its first point repeated, the
// first point and the one farthest from it kept). Deterministic (the first farthest point wins a tie).
std::vector<geom2d::Pt> simplifyPolyline(std::span<const geom2d::Pt> pts, bool closed, Nm tol);

} // namespace ray::cam::surface3d
