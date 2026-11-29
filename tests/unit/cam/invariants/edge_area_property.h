// The "bounded by picked edges" area of adaptive2d and pocket2d (gap G1 of docs/proving/parts.md, after T-104;
// src/cam/ops/edge_areas.h) in the seeded property harness: half the cases pick the plate's bottom outline (the area
// outside the plate, from the stock's edge in, down to a floor partway up the plate's side, with stock beyond the
// plate on every side), half the rim of the part's first pocket at its top (the area inside the rim, down to a floor
// partway down the pocket). Which one a case is follows from the sign of its "bottomOffset" (above the bottom outline,
// below the rim), so the claims can be made without keeping anything else.
#pragma once

#include "property.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace ray::cam::invariants::edge_area {

inline std::string paramOf(const std::string& json, const std::string& key)
{
    const std::string k = "\"" + key + "\":";
    const auto at = json.find(k);
    if (at == std::string::npos) {
        return {};
    }
    const auto from = at + k.size();
    return json.substr(from, json.find_first_of(",}", from) - from);
}

inline void setParamOf(std::string& json, const std::string& key, const std::string& value)
{
    const std::string k = "\"" + key + "\":";
    const auto at = json.find(k);
    if (at == std::string::npos) {
        json.insert(json.size() - 1, std::string(json.size() > 2 ? "," : "") + k + value);
        return;
    }
    const auto from = at + k.size();
    json.replace(from, json.find_first_of(",}", from) - from, value);
}

// The part's first pocket feature, or nullptr.
inline const Feature* firstPocket(const PropertyCase& c)
{
    for (const Feature& f : c.part.features) {
        if (f.kind == Feature::Kind::Pocket && !f.region.empty()) {
            return &f;
        }
    }
    return nullptr;
}

// Distance from (x, y) to a closed polyline.
inline double distanceToLoop(const std::vector<Vec2>& loop, double x, double y)
{
    double best = 1e300;
    for (std::size_t i = 0; i < loop.size(); ++i) {
        const Vec2& a = loop[i];
        const Vec2& b = loop[(i + 1) % loop.size()];
        const double dx = b.x - a.x, dy = b.y - a.y;
        const double len2 = dx * dx + dy * dy;
        const double t = len2 > 0 ? std::clamp(((x - a.x) * dx + (y - a.y) * dy) / len2, 0.0, 1.0) : 0;
        best = std::min(best, std::hypot(x - (a.x + t * dx), y - (a.y + t * dy)));
    }
    return best;
}

// The picked edges: the bottom outline (coin) or the first pocket's rim at Z 0; the choice is the sign of
// bottomOffset, set by adjust() below from what was picked (it reads the edges' height).
inline std::vector<kernel::SubId> pickEdges(PropertyCase& c)
{
    const kernel::Shape& s = c.part.shape;
    const Feature* pocket = firstPocket(c);
    const bool outline = pocket == nullptr || c.rng.coin();
    std::vector<kernel::SubId> out;
    for (std::uint32_t i = 0; i < s.count(kernel::SubKind::Edge); ++i) {
        const kernel::SubId e{kernel::SubKind::Edge, i};
        auto ci = kernel::curveInfo(s, e);
        if (!ci) {
            continue;
        }
        const double z = outline ? -c.part.thickness : 0.0;
        if (std::abs(ci->start.z - z) > 1e-6 || std::abs(ci->end.z - z) > 1e-6) {
            continue;
        }
        // A point on the edge: a line's middle; an arc's point over its chord's middle (the arcs here turn less than
        // half a circle); a whole circle's point at +X.
        double mx = (ci->start.x + ci->end.x) / 2, my = (ci->start.y + ci->end.y) / 2;
        if (ci->type == kernel::CurveType::Circle) {
            const double dx = mx - ci->center.x, dy = my - ci->center.y, d = std::hypot(dx, dy);
            mx = d > 1e-9 ? ci->center.x + dx / d * ci->radius : ci->center.x + ci->radius;
            my = d > 1e-9 ? ci->center.y + dy / d * ci->radius : ci->center.y;
        }
        if (outline) {
            const bool onX = std::abs(ci->start.x - ci->end.x) < 1e-9 &&
                             (std::abs(mx) < 1e-6 || std::abs(mx - c.part.length) < 1e-6);
            const bool onY =
                std::abs(ci->start.y - ci->end.y) < 1e-9 && (std::abs(my) < 1e-6 || std::abs(my - c.part.width) < 1e-6);
            if (ci->type == kernel::CurveType::Line && (onX || onY)) {
                out.push_back(e);
            }
        } else if (distanceToLoop(pocket->region[0], mx, my) < 0.05) {
            out.push_back(e);
        }
    }
    return out;
}

// After the parameters are drawn: the area bounded by the edges, its floor partway (above the bottom outline, below
// the rim), stock beyond the plate on every side, a tool of 3 to 8 mm (the outside has room; inside, one that fits
// the pocket), long enough for the plate.
inline void adjust(PropertyCase& c, const std::vector<double>& insideFit)
{
    std::string& json = c.op.paramsJson;
    setParamOf(json, "area", "\"outside\"");
    if (paramOf(json, "entry") == "\"preDrill\"") {
        setParamOf(json, "entry", c.rng.coin() ? "\"helix\"" : "\"ramp\"");
    }
    bool outline = true;
    for (const kernel::SubId& e : c.geom.selected) {
        if (auto ci = kernel::curveInfo(c.part.shape, e)) {
            outline = ci->start.z < -1e-6;
        }
        break;
    }
    double offset = 0;
    if (outline) {
        offset = std::round(c.rng.uniform(0.3, 0.9) * c.part.thickness * 1000) / 1000;
        Box3& b = c.geom.stockBounds;
        const double side = std::round(c.rng.uniform(1, 6) * 10) / 10;
        b.min.x = std::min(b.min.x, -side);
        b.min.y = std::min(b.min.y, -side);
        b.max.x = std::max(b.max.x, c.part.length + side);
        b.max.y = std::max(b.max.y, c.part.width + side);
    } else {
        const Feature* pocket = firstPocket(c);
        offset = std::round(c.rng.uniform(0.3, 0.9) * pocket->floorZ * 1000) / 1000; // floorZ < 0: below the rim
    }
    setParamOf(json, "bottomOffset", std::to_string(offset));
    const std::vector<double> fit = outline ? std::vector<double>{3.0, 4.0, 5.0, 6.0, 8.0} : insideFit;
    const double d = fit.empty() ? 3.0 : c.rng.pick(fit);
    const lib::ToolType type = c.tool.type;
    c.tool = randomTool(c.rng, type, d);
    c.tool.fluteLength = std::max(c.tool.fluteLength, c.part.thickness + 1);
    c.tool.shoulderLength = std::max(c.tool.shoulderLength, c.tool.fluteLength);
    c.tool.overallLength = std::max(c.tool.overallLength, c.tool.shoulderLength + 30);
    c.op.tool.stickOut = std::round(std::max(c.op.tool.stickOut, c.part.thickness + 6));
}

// The coverage claim: the ring between the stock and the plate down to the floor (outline), or the pocket's region
// (rim; its islands even-odd) down to the floor.
inline ClearClaim coverage(const PropertyCase& c, double allowedAbove)
{
    const double offset = std::stod(paramOf(c.op.paramsJson, "bottomOffset"));
    ClearClaim k;
    k.allowedAbove = allowedAbove;
    if (offset > 0) {
        const Box3& b = c.geom.stockBounds;
        k.region = Region::of({{{b.min.x, b.min.y}, {b.max.x, b.min.y}, {b.max.x, b.max.y}, {b.min.x, b.max.y}},
                               {{0, 0}, {c.part.length, 0}, {c.part.length, c.part.width}, {0, c.part.width}}});
        k.floorZ = -c.part.thickness + offset;
    } else {
        k.region = Region::of(firstPocket(c)->region);
        k.floorZ = offset;
    }
    return k;
}

} // namespace ray::cam::invariants::edge_area
