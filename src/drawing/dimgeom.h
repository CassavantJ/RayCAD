// The geometry of dimensions, private to src/drawing: what a dimension measures between resolved references and where
// its lines go, shared by measuring (annotations.cpp) and drawing (annotate.cpp) so the two agree. View coordinates
// (model mm in the view's frame) unless said otherwise.
#pragma once

#include <ray_drawing/annotations.h>

#include <cstdint>
#include <string>

namespace ray::drawing::dimgeom {

// A linear dimension: the extension lines' origins, the measuring direction (unit) and the value.
struct LinearGeom {
    Vec2 p1{}, p2{};
    Vec2 u{1, 0};
    double value = 0;
};
// One line edge's length: horizontal, vertical or along it.
Result<LinearGeom> edgeLength(const RefGeom&, LinearDir, Vec2 textAt);
// Between two references: points (a circle by its centre) and lines square to the direction; aligned, between two
// points, two parallel lines (square to them) or a point and a line.
Result<LinearGeom> linearPair(const RefGeom&, const RefGeom&, LinearDir, Vec2 textAt);

// The sector of an angle between two lines that holds the text: from `start` (radians, counter-clockwise from +x)
// through `sweep` (0 to pi), about the lines' crossing.
struct Sector {
    Vec2 centre{};
    double start = 0, sweep = 0;
};
Result<Sector> angleSector(const RefGeom&, const RefGeom&, Vec2 textAt);

// A reference's x (or y): a point's, a circle's centre's, or a line's that is square to that axis.
Result<double> coordinate(const RefGeom&, bool x);

// The point of a reference nearest `to` (a leader's end): a point, the nearest point of an edge (a circle seen end on:
// towards `to`).
Vec2 nearestOn(const RefGeom&, Vec2 to);

// The code point at byte `i` of UTF-8 `s`; moves `i` past it.
std::uint32_t codePoint(const std::string& s, std::size_t& i);

} // namespace ray::drawing::dimgeom
