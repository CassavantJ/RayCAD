// Toolpath trimming and pass deletion (feature gap B16): toolpath_edit.h says what and why.
#include "toolpath_edit.h"

#include "geom2d.h"
#include "json.h"
#include "link.h"
#include "link_internal.h"
#include "ops/rest.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <sstream>

namespace ray::cam::trim {
namespace {

using geom2d::Coord;
using geom2d::Path;
using geom2d::Pt;
using geom2d::Regions;
using link::Pt3;

constexpr double kPi = 3.141592653589793238462643383279502884;
constexpr double kTiny = 1e-12;

tl::unexpected<Error> failure(ErrorCode code, std::string message)
{
    return tl::unexpected(Error{code, std::move(message), {}});
}

bool isArc(const Move& m)
{
    return m.kind == MoveKind::ArcCW || m.kind == MoveKind::ArcCCW;
}
bool cuttingRole(MoveRole r)
{
    return r == MoveRole::Cut || r == MoveRole::Plunge || r == MoveRole::Ramp || r == MoveRole::LeadIn ||
           r == MoveRole::LeadOut;
}
bool isCycleOrDwell(const Move& m)
{
    return m.kind != MoveKind::Rapid && m.kind != MoveKind::Linear && !isArc(m);
}

// "12.5": mm with up to 3 decimals, trailing zeros dropped.
std::string mmText(double v)
{
    std::ostringstream s;
    s.setf(std::ios::fixed);
    s.precision(3);
    s << (std::abs(v) < 0.0005 ? 0.0 : v);
    std::string t = s.str();
    if (t.find('.') != std::string::npos) {
        while (!t.empty() && t.back() == '0')
            t.pop_back();
        if (!t.empty() && t.back() == '.')
            t.pop_back();
    }
    return t;
}
std::string pointText(double xNm, double yNm, double zNm)
{
    return "X" + mmText(xNm / kNmPerMm) + " Y" + mmText(yNm / kNmPerMm) + " Z" + mmText(zNm / kNmPerMm);
}

// ---------- Move geometry (nanometres, as doubles) ----------
struct D3 {
    double x = 0, y = 0, z = 0;
};
D3 d3(const Move& m)
{
    return D3{static_cast<double>(m.x), static_cast<double>(m.y), static_cast<double>(m.z)};
}
D3 d3(const Pt3& p)
{
    return D3{static_cast<double>(p.x), static_cast<double>(p.y), static_cast<double>(p.z)};
}

// One move's path from `s`: a line, or an arc about (cx, cy) of radius r from angle a0 sweeping `sweep` (signed:
// counter-clockwise positive), Z linear along it.
struct Geo {
    D3 s, e;
    bool arc = false;
    double cx = 0, cy = 0, r = 0, a0 = 0, sweep = 0;
    double length = 0;
    D3 at(double t) const
    {
        if (!arc)
            return D3{s.x + t * (e.x - s.x), s.y + t * (e.y - s.y), s.z + t * (e.z - s.z)};
        const double a = a0 + t * sweep;
        return D3{cx + r * dmath::cos(a), cy + r * dmath::sin(a), s.z + t * (e.z - s.z)};
    }
};
Geo geoOf(const D3& s, const Move& m)
{
    Geo g;
    g.s = s;
    g.e = d3(m);
    if (!isArc(m) || m.plane != ArcPlane::XY) {
        g.length =
            dmath::sqrt((g.e.x - s.x) * (g.e.x - s.x) + (g.e.y - s.y) * (g.e.y - s.y) + (g.e.z - s.z) * (g.e.z - s.z));
        return g;
    }
    g.arc = true;
    g.cx = static_cast<double>(m.i);
    g.cy = static_cast<double>(m.j);
    g.r = dmath::hypot(s.x - g.cx, s.y - g.cy);
    g.a0 = dmath::atan2(s.y - g.cy, s.x - g.cx);
    const double a1 = dmath::atan2(g.e.y - g.cy, g.e.x - g.cx);
    const bool ccw = m.kind == MoveKind::ArcCCW;
    double sw = ccw ? a1 - g.a0 : g.a0 - a1;
    while (sw <= 0)
        sw += 2 * kPi;
    if (m.x == static_cast<Nm>(s.x) && m.y == static_cast<Nm>(s.y))
        sw = 2 * kPi;
    g.sweep = ccw ? sw : -sw;
    g.length = dmath::hypot(g.r * sw, g.e.z - s.z);
    return g;
}

// The parameter t in [0, 1] of the point of the path nearest p in XY (an arc: the nearest angle inside its sweep, else
// the nearer end), and the 3D distance there.
double distanceTo(const Geo& g, const D3& p, double* tOut = nullptr)
{
    double t = 0;
    if (!g.arc) {
        const double dx = g.e.x - g.s.x, dy = g.e.y - g.s.y, dz = g.e.z - g.s.z;
        const double len2 = dx * dx + dy * dy + dz * dz;
        if (len2 > 0)
            t = std::clamp(((p.x - g.s.x) * dx + (p.y - g.s.y) * dy + (p.z - g.s.z) * dz) / len2, 0.0, 1.0);
    } else {
        const double a = dmath::atan2(p.y - g.cy, p.x - g.cx);
        double d = g.sweep >= 0 ? a - g.a0 : g.a0 - a;
        while (d < 0)
            d += 2 * kPi;
        while (d >= 2 * kPi)
            d -= 2 * kPi;
        const double sw = std::abs(g.sweep);
        if (d <= sw) {
            t = sw > 0 ? d / sw : 0;
        } else {
            // Outside the sweep: the nearer end.
            const D3 s = g.at(0), e = g.at(1);
            const double ds = (s.x - p.x) * (s.x - p.x) + (s.y - p.y) * (s.y - p.y) + (s.z - p.z) * (s.z - p.z);
            const double de = (e.x - p.x) * (e.x - p.x) + (e.y - p.y) * (e.y - p.y) + (e.z - p.z) * (e.z - p.z);
            t = ds <= de ? 0 : 1;
        }
    }
    const D3 q = g.at(t);
    if (tOut != nullptr)
        *tOut = t;
    return dmath::sqrt((q.x - p.x) * (q.x - p.x) + (q.y - p.y) * (q.y - p.y) + (q.z - p.z) * (q.z - p.z));
}

// XY distance from p to the path (the nearest point of its XY projection).
double distanceXY(const Geo& g, double px, double py)
{
    if (!g.arc) {
        const double dx = g.e.x - g.s.x, dy = g.e.y - g.s.y;
        const double len2 = dx * dx + dy * dy;
        double t = 0;
        if (len2 > 0)
            t = std::clamp(((px - g.s.x) * dx + (py - g.s.y) * dy) / len2, 0.0, 1.0);
        const double qx = g.s.x + t * dx, qy = g.s.y + t * dy;
        return dmath::hypot(qx - px, qy - py);
    }
    const double a = dmath::atan2(py - g.cy, px - g.cx);
    double d = g.sweep >= 0 ? a - g.a0 : g.a0 - a;
    while (d < 0)
        d += 2 * kPi;
    while (d >= 2 * kPi)
        d -= 2 * kPi;
    if (d <= std::abs(g.sweep))
        return std::abs(dmath::hypot(px - g.cx, py - g.cy) - g.r);
    const D3 s = g.at(0), e = g.at(1);
    return std::min(dmath::hypot(s.x - px, s.y - py), dmath::hypot(e.x - px, e.y - py));
}

// ---------- Regions ----------
struct Poly {
    std::vector<std::pair<double, double>> pts; // nm
    std::optional<double> zMin, zMax;           // nm
    bool contains(double x, double y) const
    {
        bool in = false;
        const std::size_t n = pts.size();
        for (std::size_t i = 0, j = n - 1; i < n; j = i++) {
            const auto [xi, yi] = pts[i];
            const auto [xj, yj] = pts[j];
            if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi)
                in = !in;
        }
        return in;
    }
    bool inside(const D3& p) const
    {
        if (zMin && p.z < *zMin)
            return false;
        if (zMax && p.z > *zMax)
            return false;
        return contains(p.x, p.y);
    }
};
Poly polyOf(const RemoveRegion& r)
{
    Poly p;
    for (const Vec2& v : r.polygon)
        p.pts.emplace_back(v.x * kNmPerMm, v.y * kNmPerMm);
    if (r.zMin)
        p.zMin = *r.zMin * kNmPerMm;
    if (r.zMax)
        p.zMax = *r.zMax * kNmPerMm;
    return p;
}

// The parameters in (0, 1) where the path crosses the polygon's edges or its Z limits.
std::vector<double> crossings(const Geo& g, const Poly& poly)
{
    std::vector<double> ts;
    const std::size_t n = poly.pts.size();
    for (std::size_t i = 0; i < n; ++i) {
        const auto [px, py] = poly.pts[i];
        const auto [qx, qy] = poly.pts[(i + 1) % n];
        const double ex = qx - px, ey = qy - py;
        if (!g.arc) {
            const double dx = g.e.x - g.s.x, dy = g.e.y - g.s.y;
            const double den = dx * ey - dy * ex;
            if (std::abs(den) <= kTiny)
                continue; // parallel (a collinear overlap changes nothing inside/outside at its ends)
            const double t = ((px - g.s.x) * ey - (py - g.s.y) * ex) / den;
            const double u = ((px - g.s.x) * dy - (py - g.s.y) * dx) / den;
            if (t > 0 && t < 1 && u >= 0 && u <= 1)
                ts.push_back(t);
        } else {
            // |p + u e - c|^2 = r^2
            const double fx = px - g.cx, fy = py - g.cy;
            const double a = ex * ex + ey * ey;
            if (a <= 0)
                continue;
            const double b = 2 * (fx * ex + fy * ey);
            const double c = fx * fx + fy * fy - g.r * g.r;
            const double disc = b * b - 4 * a * c;
            if (disc < 0)
                continue;
            const double sq = dmath::sqrt(disc);
            for (const double u : {(-b - sq) / (2 * a), (-b + sq) / (2 * a)}) {
                if (u < 0 || u > 1)
                    continue;
                const double ang = dmath::atan2(fy + u * ey, fx + u * ex);
                double d = g.sweep >= 0 ? ang - g.a0 : g.a0 - ang;
                while (d < 0)
                    d += 2 * kPi;
                while (d >= 2 * kPi)
                    d -= 2 * kPi;
                const double sw = std::abs(g.sweep);
                if (sw > 0 && d > 0 && d < sw)
                    ts.push_back(d / sw);
            }
        }
    }
    const double dz = g.e.z - g.s.z;
    if (dz != 0) {
        for (const std::optional<double>& lim : {poly.zMin, poly.zMax}) {
            if (!lim)
                continue;
            const double t = (*lim - g.s.z) / dz;
            if (t > 0 && t < 1)
                ts.push_back(t);
        }
    }
    std::sort(ts.begin(), ts.end());
    ts.erase(std::unique(ts.begin(), ts.end()), ts.end());
    return ts;
}

using Intervals = std::vector<std::pair<double, double>>; // sorted, disjoint, within [0, 1]

// The intervals of the path inside the region (crossings near an end snapped onto it).
Intervals insideOf(const Geo& g, const Poly& poly)
{
    std::vector<double> cuts;
    for (const double t : crossings(g, poly)) {
        const double s = t * g.length;
        if (s < static_cast<double>(kSnapNm) || g.length - s < static_cast<double>(kSnapNm))
            continue;
        cuts.push_back(t);
    }
    std::vector<double> b{0.0};
    b.insert(b.end(), cuts.begin(), cuts.end());
    b.push_back(1.0);
    Intervals in;
    for (std::size_t k = 0; k + 1 < b.size(); ++k) {
        if (!poly.inside(g.at((b[k] + b[k + 1]) / 2)))
            continue;
        if (!in.empty() && in.back().second == b[k])
            in.back().second = b[k + 1];
        else
            in.emplace_back(b[k], b[k + 1]);
    }
    return in;
}

// a \ b, and whether they overlapped.
Intervals minus(const Intervals& a, const Intervals& b, bool* overlapped)
{
    Intervals out;
    for (auto [lo, hi] : a) {
        double cur = lo;
        for (const auto& [blo, bhi] : b) {
            if (bhi <= cur || blo >= hi)
                continue;
            *overlapped = true;
            if (blo > cur)
                out.emplace_back(cur, blo);
            cur = std::max(cur, bhi);
            if (cur >= hi)
                break;
        }
        if (cur < hi)
            out.emplace_back(cur, hi);
    }
    return out;
}

Nm roundNm(double v)
{
    return geom2d::roundNm(v);
}

// The piece [a, b] of move m (from s): a line, or an arc on the same centre (a line when its chord is under
// geom2d::kMinArcChord). Its start is the point at a (s itself when a is 0).
Move subMove(const Move& m, const Geo& g, double b)
{
    Move out = m;
    if (b >= 1)
        return out;
    const D3 e = g.at(b);
    out.x = roundNm(e.x);
    out.y = roundNm(e.y);
    out.z = roundNm(e.z);
    if (isArc(m) && m.plane == ArcPlane::XY && m.k == m.z)
        out.k = out.z;
    return out;
}
void fixShortArc(Move& m, const Pt3& start)
{
    if (!isArc(m))
        return;
    const double chord = dmath::hypot(static_cast<double>(m.x - start.x), static_cast<double>(m.y - start.y));
    if (chord < static_cast<double>(geom2d::kMinArcChord) && !(m.x == start.x && m.y == start.y)) {
        m.kind = MoveKind::Linear;
        m.plane = ArcPlane::XY;
        m.i = m.j = m.k = 0;
    }
}

// ---------- Pieces ----------
struct Piece {
    std::size_t pass = 0;
    std::size_t origFirst = 0, origLast = 0; // original indices of its first and last move
    bool startWhole = false, endWhole = false;
    Pt3 start;
    std::vector<Move> moves;
    bool removedBefore = false; // something was removed between the previous piece (or the toolpath start) and it
    Pt3 end() const { return moves.empty() ? start : Pt3{moves.back().x, moves.back().y, moves.back().z}; }
};

Pt3 pt3(const Vec3& v)
{
    return Pt3{static_cast<Nm>(v.x), static_cast<Nm>(v.y), static_cast<Nm>(v.z)};
}

double cutLength(const std::vector<Move>& moves, Pt3 from)
{
    return link::lengthsOf(moves, from).feed;
}
// The length of the Cut moves alone (what is cut, without entries, leads and links), nm.
double cutRoleLength(const std::vector<Move>& moves, Pt3 from)
{
    double total = 0;
    for (const Move& m : moves) {
        if (m.role == MoveRole::Cut && m.kind != MoveKind::Rapid)
            total += link::lengthsOf(std::span<const Move>(&m, 1), from).feed;
        from = Pt3{m.x, m.y, m.z};
    }
    return total;
}

std::int32_t feedOf(double mmPerMin)
{
    const double v = std::round(mmPerMin * 1000.0);
    if (!(v > 0))
        return 0;
    return static_cast<std::int32_t>(std::min(v, 2'147'483'647.0));
}

// The tool's end (link.h THE TOOL'S END): 0 flat, the corner radius, the ball's radius, a pointed tool's point length.
Nm tipHeightOf(const lib::Tool& t)
{
    const double r = t.diameter / 2;
    switch (t.type) {
    case lib::ToolType::FlatEndMill:
    case lib::ToolType::FaceMill:
        return t.cornerRadius > 0 ? toNm(std::min(t.cornerRadius, r)) : 0;
    case lib::ToolType::BullEndMill:
        return toNm(std::min(t.cornerRadius, r));
    case lib::ToolType::BallEndMill:
        return toNm(r);
    default: {
        // Pointed or unknown ends: the point's length when its angle is known, else the radius (more is safer).
        if (t.tipAngleDeg > 0 && t.tipAngleDeg < 180) {
            const double half = t.tipAngleDeg * kPi / 360;
            const double reach = std::max(0.0, r - t.tipDiameter / 2);
            return toNm(reach / dmath::tan(half));
        }
        return toNm(r);
    }
    }
}

// The original toolpath's heights and habits (LINKING, THE HEIGHTS).
struct Plan {
    Nm travel = 0, clearance = 0, feedPlane = 0;
    bool rapidRetract = true;
    Nm maxStayDown = 0;
    double rampAngleDeg = 2;
};

Nm boxTopInWcs(const Box3& b, const Xform& x)
{
    double top = -std::numeric_limits<double>::infinity();
    for (int k = 0; k < 8; ++k) {
        const double px = (k & 1) ? b.max.x : b.min.x;
        const double py = (k & 2) ? b.max.y : b.min.y;
        const double pz = (k & 4) ? b.max.z : b.min.z;
        top = std::max(top, x.m[8] * px + x.m[9] * py + x.m[10] * pz + x.m[11]);
    }
    return std::isfinite(top) ? toNm(top) : std::numeric_limits<Nm>::min();
}

std::optional<double> paramNumber(const Operation& op, std::string_view key)
{
    auto v = json::parse(op.paramsJson.empty() ? std::string_view("{}") : std::string_view(op.paramsJson));
    if (!v || !v->isObject())
        return std::nullopt;
    const json::Value* n = v->find(key);
    if (n == nullptr || !n->isNumber())
        return std::nullopt;
    return n->asNumber();
}

Plan planOf(const Toolpath& path, const std::vector<PassSpan>& passes, const Context& ctx, Nm maxPieceZ, bool part)
{
    Plan p;
    Nm highestAcross = std::numeric_limits<Nm>::min();
    Nm lowestRapid = std::numeric_limits<Nm>::max();
    bool feedRetract = false;
    double steepest = 0;
    Pt3 cur{path.startX, path.startY, path.startZ};
    for (const Move& m : path.moves) {
        if (m.kind == MoveKind::Rapid) {
            if (m.x != cur.x || m.y != cur.y)
                highestAcross = std::max({highestAcross, m.z, cur.z});
            lowestRapid = std::min(lowestRapid, m.z);
        } else if (m.role == MoveRole::Retract && m.kind != MoveKind::Dwell) {
            feedRetract = true;
        }
        if (m.role == MoveRole::Ramp && (m.kind == MoveKind::Linear || isArc(m))) {
            const Geo g = geoOf(d3(cur), m);
            const double xy = g.arc ? std::abs(g.sweep) * g.r : dmath::hypot(g.e.x - g.s.x, g.e.y - g.s.y);
            const double dz = std::abs(g.e.z - g.s.z);
            if (xy > 0)
                steepest = std::max(steepest, dmath::atan2(dz, xy) * 180 / kPi);
        }
        cur = Pt3{m.x, m.y, m.z};
    }
    // Stay-down links: runs of feed moves (no rapid) between two passes.
    for (std::size_t k = 0; k + 1 < passes.size(); ++k) {
        bool rapid = false;
        for (std::size_t i = passes[k].last + 1; i < passes[k + 1].first; ++i)
            rapid = rapid || path.moves[i].kind == MoveKind::Rapid;
        if (rapid)
            continue;
        const Move& a = path.moves[passes[k].last];
        const Vec3 b = startOfMove(path, passes[k + 1].first);
        const double d = dmath::hypot(b.x - static_cast<double>(a.x), b.y - static_cast<double>(a.y));
        p.maxStayDown = std::max(p.maxStayDown, static_cast<Nm>(std::ceil(d)));
    }
    p.rapidRetract = !feedRetract;
    // The highest of the stock, the part bodies and the fixtures, in the WCS.
    const ResolvedGeometry& g = ctx.geom;
    Nm top = toNm(g.stockBounds.max.z);
    for (const kernel::Shape& s : g.partShapes)
        if (!s.isNull())
            top = std::max(top, boxTopInWcs(kernel::bounds(s), g.wcsFromModel));
    for (const kernel::Shape& s : g.fixtureShapes)
        if (!s.isNull())
            top = std::max(top, boxTopInWcs(kernel::bounds(s), g.wcsFromModel));
    p.travel = std::max(highestAcross, top + kTravelMarginNm);
    p.clearance = std::max(p.travel, path.startZ);
    Nm fp = lowestRapid == std::numeric_limits<Nm>::max() ? maxPieceZ : lowestRapid;
    if (part)
        fp = std::max(fp, toNm(g.stockBounds.max.z));
    p.feedPlane = std::min(std::max(fp, maxPieceZ), p.travel);
    if (auto a = paramNumber(ctx.op, "rampAngle"))
        p.rampAngleDeg = std::clamp(*a, 0.0, 89.0);
    else if (steepest > 0)
        p.rampAngleDeg = std::min(steepest, 89.0);
    return p;
}

// ---------- The material before the first removal (STOCK MODE) ----------

// A uniform grid of the cutting moves' XY boxes grown by `grow`.
class MoveGrid {
public:
    MoveGrid(const Toolpath& path, Nm grow) : grow_(static_cast<double>(grow))
    {
        cell_ = std::max(4.0 * grow_, 1e6);
        D3 cur{static_cast<double>(path.startX), static_cast<double>(path.startY), static_cast<double>(path.startZ)};
        geos_.resize(path.moves.size());
        for (std::size_t i = 0; i < path.moves.size(); ++i) {
            const Move& m = path.moves[i];
            const Geo g = geoOf(cur, m);
            geos_[i] = g;
            cur = d3(m);
            if (!isCutting(m))
                continue;
            double x0, y0, x1, y1;
            if (g.arc) {
                x0 = g.cx - g.r, x1 = g.cx + g.r, y0 = g.cy - g.r, y1 = g.cy + g.r;
            } else {
                x0 = std::min(g.s.x, g.e.x), x1 = std::max(g.s.x, g.e.x);
                y0 = std::min(g.s.y, g.e.y), y1 = std::max(g.s.y, g.e.y);
            }
            const auto c0 = cellOf(x0 - grow_, y0 - grow_), c1 = cellOf(x1 + grow_, y1 + grow_);
            for (std::int64_t cx = c0.first; cx <= c1.first; ++cx)
                for (std::int64_t cy = c0.second; cy <= c1.second; ++cy)
                    cells_[{cx, cy}].push_back(i);
        }
    }
    // Whether a cutting move before `before` comes within `grow` of (x, y) in XY.
    bool near(double x, double y, std::size_t before) const
    {
        const auto it = cells_.find(cellOf(x, y));
        if (it == cells_.end())
            return false;
        for (const std::size_t i : it->second) {
            if (i >= before)
                break;
            if (distanceXY(geos_[i], x, y) < grow_)
                return true;
        }
        return false;
    }

private:
    std::pair<std::int64_t, std::int64_t> cellOf(double x, double y) const
    {
        return {static_cast<std::int64_t>(std::floor(x / cell_)), static_cast<std::int64_t>(std::floor(y / cell_))};
    }
    double grow_ = 0, cell_ = 1;
    std::vector<Geo> geos_;
    std::map<std::pair<std::int64_t, std::int64_t>, std::vector<std::size_t>> cells_;
};

Result<std::vector<link::Cleared>> clearedBefore(const Toolpath& path, const std::vector<PassSpan>& passes,
                                                 const std::vector<Piece>& pieces, std::size_t s0, Nm radius, Nm tip,
                                                 const ResolvedGeometry& geom, JobContext& ctx)
{
    std::vector<link::Cleared> out;
    // The setup's in-process stock (rest machining, a carried stock).
    if (geom.stockSlices && !geom.stockSlices->empty()) {
        const link::Stock box = link::stockOf(geom);
        auto slices = ops::rest::sliceMaterial(geom, box.region, ctx);
        if (!slices)
            return tl::unexpected(slices.error());
        out = slices->cleared;
    }
    // What the kept moves before the first removal cut, by height.
    std::map<Nm, std::vector<Path>> swept;
    for (std::size_t k = 0; k < s0; ++k) {
        const Piece& pc = pieces[k];
        Nm zMax = pc.start.z;
        for (const Move& m : pc.moves)
            zMax = std::max(zMax, m.z);
        swept[zMax + tip].push_back(link::detail::projection(pc.start, pc.moves));
    }
    // The columns the original toolpath descended into before any of its cuts came near them.
    const MoveGrid grid(path, 2 * radius + 2'000);
    for (const PassSpan& ps : passes) {
        const Vec3 s = startOfMove(path, ps.first);
        if (grid.near(s.x, s.y, ps.first))
            continue;
        Path disc;
        disc.start = Pt{static_cast<Coord>(s.x), static_cast<Coord>(s.y)};
        swept[static_cast<Nm>(s.z) + tip].push_back(disc);
    }
    for (auto& [z, paths] : swept) {
        if (auto st = ctx.cancel.check(); !st)
            return tl::unexpected(st.error());
        auto area = geom2d::sweptArea(paths, radius, ctx);
        if (!area)
            return tl::unexpected(area.error());
        out.push_back(link::Cleared{z, std::move(*area)});
    }
    return out;
}

// "Pass 12 ..." -> 11.
std::optional<std::size_t> passNamed(const std::string& message)
{
    if (message.rfind("Pass ", 0) != 0)
        return std::nullopt;
    std::size_t i = 5, n = 0;
    bool digits = false;
    while (i < message.size() && message[i] >= '0' && message[i] <= '9') {
        n = n * 10 + static_cast<std::size_t>(message[i] - '0');
        ++i;
        digits = true;
    }
    if (!digits || n == 0)
        return std::nullopt;
    return n - 1;
}

struct Emitter {
    std::vector<Move> out;
    Pt3 cur;
    void rapid(Pt3 p, MoveRole role)
    {
        if (p == cur)
            return;
        Move m{};
        m.kind = MoveKind::Rapid;
        m.role = role;
        m.x = p.x, m.y = p.y, m.z = p.z;
        out.push_back(m);
        cur = p;
    }
    void feed(Pt3 p, MoveRole role, std::int32_t f)
    {
        if (p == cur)
            return;
        Move m{};
        m.kind = MoveKind::Linear;
        m.role = role;
        m.feedMicronPerMin = f;
        m.x = p.x, m.y = p.y, m.z = p.z;
        out.push_back(m);
        cur = p;
    }
    void append(const std::vector<Move>& moves)
    {
        out.insert(out.end(), moves.begin(), moves.end());
        if (!moves.empty())
            cur = Pt3{moves.back().x, moves.back().y, moves.back().z};
    }
    // Straight up out of the cut: a feed to the feed plane first unless the type rapids out, then a rapid to `to`.
    void retract(const Plan& plan, Nm to, std::int32_t linkFeed)
    {
        if (!plan.rapidRetract && cur.z < plan.feedPlane)
            feed(Pt3{cur.x, cur.y, plan.feedPlane}, MoveRole::Retract, linkFeed);
        if (cur.z < to)
            rapid(Pt3{cur.x, cur.y, to}, MoveRole::Retract);
    }
};

std::string pieceText(const Piece& pc)
{
    return "a piece of pass " + std::to_string(pc.pass + 1) + " (from " +
           pointText(static_cast<double>(pc.start.x), static_cast<double>(pc.start.y),
                     static_cast<double>(pc.start.z)) +
           ", " + mmText(cutLength(pc.moves, pc.start) / kNmPerMm) + " mm of cut)";
}

std::string describe(const Edit& e, std::size_t index)
{
    std::string s = "Toolpath edit " + std::to_string(index + 1);
    if (const auto* p = std::get_if<RemovePass>(&e))
        return s + " (remove the pass through " +
               pointText(p->at.x * kNmPerMm, p->at.y * kNmPerMm, p->at.z * kNmPerMm) + ")";
    return s + " (remove a region)";
}

Result<Edit> readEdit(const json::Value& v)
{
    if (!v.isObject())
        return failure(ErrorCode::InvalidArgument, "is not an object");
    const json::Value* kind = v.find("kind");
    if (kind == nullptr || !kind->isString())
        return failure(ErrorCode::InvalidArgument, "has no \"kind\"");
    const auto num = [&](std::string_view key) -> std::optional<double> {
        const json::Value* n = v.find(key);
        if (n == nullptr || !n->isNumber() || !std::isfinite(n->asNumber()) || std::abs(n->asNumber()) > 1e5)
            return std::nullopt;
        return n->asNumber();
    };
    if (kind->asString() == "pass") {
        RemovePass p;
        const auto x = num("x"), y = num("y"), z = num("z");
        if (!x || !y || !z)
            return failure(ErrorCode::InvalidArgument, "needs the numbers x, y and z (mm, within 100 m)");
        p.at = Vec3{*x, *y, *z};
        if (const auto i = num("pass"))
            p.pass = static_cast<int>(*i);
        if (const auto n = num("moves"))
            p.moves = static_cast<int>(*n);
        return Edit{p};
    }
    if (kind->asString() == "region") {
        RemoveRegion r;
        const json::Value* poly = v.find("polygon");
        if (poly == nullptr || !poly->isArray() || poly->asArray().size() < 3 ||
            poly->asArray().size() > kMaxRegionPoints)
            return failure(ErrorCode::InvalidArgument, "needs a \"polygon\" of 3 to 1000 points");
        for (const json::Value& p : poly->asArray()) {
            if (!p.isArray() || p.asArray().size() != 2 || !p.asArray()[0].isNumber() || !p.asArray()[1].isNumber() ||
                !std::isfinite(p.asArray()[0].asNumber()) || !std::isfinite(p.asArray()[1].asNumber()) ||
                std::abs(p.asArray()[0].asNumber()) > 1e5 || std::abs(p.asArray()[1].asNumber()) > 1e5)
                return failure(ErrorCode::InvalidArgument, "has a polygon point that is not [x, y] within 100 m");
            r.polygon.push_back(Vec2{p.asArray()[0].asNumber(), p.asArray()[1].asNumber()});
        }
        if (v.find("zMin") != nullptr) {
            r.zMin = num("zMin");
            if (!r.zMin)
                return failure(ErrorCode::InvalidArgument, "has a zMin that is not a number within 100 m");
        }
        if (v.find("zMax") != nullptr) {
            r.zMax = num("zMax");
            if (!r.zMax)
                return failure(ErrorCode::InvalidArgument, "has a zMax that is not a number within 100 m");
        }
        return Edit{r};
    }
    return failure(ErrorCode::InvalidArgument, "has the unknown kind \"" + kind->asString() + "\"");
}

const json::Value* storedArray(const Operation& op, std::optional<json::Value>& holder)
{
    if (op.extraJson.empty() || op.extraJson.find(kEditsKey) == std::string::npos)
        return nullptr;
    auto v = json::parse(op.extraJson);
    if (!v || !v->isObject())
        return nullptr;
    holder = std::move(*v);
    return holder->find(kEditsKey);
}

} // namespace

// ---------- Public ----------

bool isCutting(const Move& m)
{
    return (m.kind == MoveKind::Linear || isArc(m)) && cuttingRole(m.role);
}

std::vector<PassSpan> passesOf(const Toolpath& path)
{
    std::vector<PassSpan> out;
    for (std::size_t i = 0; i < path.moves.size(); ++i) {
        if (!isCutting(path.moves[i]))
            continue;
        if (!out.empty() && out.back().last + 1 == i)
            out.back().last = i;
        else
            out.push_back(PassSpan{i, i});
    }
    return out;
}

std::optional<std::size_t> passOfMove(std::span<const PassSpan> passes, std::size_t move)
{
    const auto it = std::upper_bound(passes.begin(), passes.end(), move,
                                     [](std::size_t m, const PassSpan& p) { return m < p.first; });
    if (it == passes.begin())
        return std::nullopt;
    const PassSpan& p = *(it - 1);
    if (move > p.last)
        return std::nullopt;
    return static_cast<std::size_t>((it - 1) - passes.begin());
}

Vec3 startOfMove(const Toolpath& path, std::size_t index)
{
    if (index == 0 || index > path.moves.size())
        return Vec3{static_cast<double>(path.startX), static_cast<double>(path.startY),
                    static_cast<double>(path.startZ)};
    const Move& m = path.moves[index - 1];
    return Vec3{static_cast<double>(m.x), static_cast<double>(m.y), static_cast<double>(m.z)};
}

Vec3 middleOfMove(const Toolpath& path, std::size_t index)
{
    if (index >= path.moves.size())
        return Vec3{toMm(path.startX), toMm(path.startY), toMm(path.startZ)};
    const Vec3 s = startOfMove(path, index);
    const Geo g = geoOf(D3{s.x, s.y, s.z}, path.moves[index]);
    const D3 p = g.at(0.5);
    return Vec3{p.x / kNmPerMm, p.y / kNmPerMm, p.z / kNmPerMm};
}

Vec3 pickPoint(const Toolpath& path, const PassSpan& pass, std::size_t picked)
{
    std::optional<std::size_t> best;
    std::size_t bestGap = 0;
    for (std::size_t i = pass.first; i <= pass.last && i < path.moves.size(); ++i) {
        if (path.moves[i].role != MoveRole::Cut)
            continue;
        const std::size_t gap = i > picked ? i - picked : picked - i;
        if (!best || gap < bestGap) {
            best = i;
            bestGap = gap;
        }
    }
    return middleOfMove(path, best ? *best : picked);
}

double passTolerance(double toolDiameterMm)
{
    return std::max(0.001, std::min(kPassMatchMm, toolDiameterMm / 8));
}

bool partMode(std::string_view type)
{
    return type == "parallel3d" || type == "waterline3d" || type == "scallop3d" || type == "pencil3d" ||
           type == "flatarea3d";
}

Result<Edit> editFromJson(std::string_view text)
{
    auto v = json::parse(text);
    if (!v)
        return tl::unexpected(v.error());
    return readEdit(*v);
}

Stored editsOf(const Operation& op)
{
    Stored out;
    std::optional<json::Value> holder;
    const json::Value* arr = storedArray(op, holder);
    if (arr == nullptr)
        return out;
    if (!arr->isArray()) {
        out.problems.push_back("The toolpath edits are not a list: they are ignored.");
        return out;
    }
    for (std::size_t i = 0; i < arr->asArray().size(); ++i) {
        if (i >= kMaxEdits) {
            out.problems.push_back("More than " + std::to_string(kMaxEdits) +
                                   " toolpath edits: the ones after that are ignored.");
            break;
        }
        auto e = readEdit(arr->asArray()[i]);
        if (!e) {
            out.problems.push_back("Toolpath edit " + std::to_string(i + 1) + " " + e.error().message +
                                   ": it is ignored.");
            continue;
        }
        out.edits.push_back(std::move(*e));
    }
    return out;
}

std::string editsHashText(const Operation& op)
{
    std::optional<json::Value> holder;
    const json::Value* arr = storedArray(op, holder);
    if (arr == nullptr || (arr->isArray() && arr->asArray().empty()))
        return {};
    return json::write(*arr);
}

Result<Toolpath> applyEdits(const Toolpath& path, std::span<const Edit> edits, const Context& ctx, JobContext& jc)
{
    Toolpath out = path;
    if (edits.empty())
        return out;
    if (std::any_of(path.moves.begin(), path.moves.end(), isCycleOrDwell)) {
        out.warnings.push_back("Toolpath edits do not apply to canned cycles or dwells (drilling): the " +
                               std::to_string(edits.size()) + (edits.size() == 1 ? " edit is" : " edits are") +
                               " ignored. Leave holes out of the operation's picks instead.");
        return out;
    }
    const std::vector<PassSpan> passes = passesOf(path);
    if (passes.empty()) {
        out.warnings.push_back("The toolpath has no cutting moves: its edits remove nothing.");
        return out;
    }
    std::vector<Geo> geos(path.moves.size());
    {
        D3 cur{static_cast<double>(path.startX), static_cast<double>(path.startY), static_cast<double>(path.startZ)};
        for (std::size_t i = 0; i < path.moves.size(); ++i) {
            geos[i] = geoOf(cur, path.moves[i]);
            cur = d3(path.moves[i]);
        }
    }
    // What each cutting move keeps (MATCHING, CUTTING).
    std::vector<Intervals> kept(path.moves.size(), Intervals{{0.0, 1.0}});
    std::vector<std::string> notes;
    std::size_t passesRemoved = 0, regionsApplied = 0;
    std::set<std::size_t> removedPasses;
    const double tol = passTolerance(ctx.tool.diameter) * kNmPerMm;
    for (std::size_t ei = 0; ei < edits.size(); ++ei) {
        if (auto st = jc.cancel.check(); !st)
            return tl::unexpected(st.error());
        if (const auto* rp = std::get_if<RemovePass>(&edits[ei])) {
            const D3 p{rp->at.x * kNmPerMm, rp->at.y * kNmPerMm, rp->at.z * kNmPerMm};
            std::optional<std::size_t> best;
            double bestD = std::numeric_limits<double>::infinity();
            const auto rank = [&](std::size_t k) {
                return std::pair<int, int>{static_cast<int>(k) == rp->pass ? 0 : 1,
                                           static_cast<int>(passes[k].last - passes[k].first + 1) == rp->moves ? 0 : 1};
            };
            for (std::size_t k = 0; k < passes.size(); ++k) {
                double d = std::numeric_limits<double>::infinity();
                bool cuts = false;
                for (std::size_t i = passes[k].first; i <= passes[k].last; ++i)
                    cuts = cuts || path.moves[i].role == MoveRole::Cut;
                for (std::size_t i = passes[k].first; i <= passes[k].last; ++i)
                    if (!cuts || path.moves[i].role == MoveRole::Cut)
                        d = std::min(d, distanceTo(geos[i], p));
                if (d > tol)
                    continue;
                if (!best || d < bestD - 1.0 || (std::abs(d - bestD) <= 1.0 && rank(k) < rank(*best))) {
                    best = k;
                    bestD = d;
                }
            }
            if (!best) {
                notes.push_back(describe(edits[ei], ei) + " no longer matches the toolpath (no pass within " +
                                mmText(tol / kNmPerMm) +
                                " mm of that point): it is not applied. Edit or clear the toolpath edits.");
                continue;
            }
            if (removedPasses.insert(*best).second)
                ++passesRemoved;
            for (std::size_t i = passes[*best].first; i <= passes[*best].last; ++i)
                kept[i].clear();
        } else {
            const Poly poly = polyOf(std::get<RemoveRegion>(edits[ei]));
            bool any = false;
            for (const PassSpan& ps : passes) {
                for (std::size_t i = ps.first; i <= ps.last; ++i) {
                    if (kept[i].empty())
                        continue;
                    kept[i] = minus(kept[i], insideOf(geos[i], poly), &any);
                }
            }
            if (any)
                ++regionsApplied;
            else
                notes.push_back(describe(edits[ei], ei) + " removes nothing from this toolpath.");
        }
    }
    // Slivers of split moves go with what is removed.
    for (std::size_t i = 0; i < kept.size(); ++i) {
        if (kept[i].size() == 1 && kept[i].front() == std::pair<double, double>{0.0, 1.0})
            continue;
        Intervals keep;
        for (const auto& iv : kept[i])
            if ((iv.second - iv.first) * geos[i].length >= static_cast<double>(kSnapNm))
                keep.push_back(iv);
        kept[i] = std::move(keep);
    }
    // The pieces.
    // A piece continues while each kept fragment starts at its move's start and the one before ended at its move's
    // end; it joins the piece before it (nothing removed between) when it starts its pass and that piece ended the
    // pass before.
    std::vector<Piece> pieces;
    for (std::size_t k = 0; k < passes.size(); ++k) {
        const PassSpan& ps = passes[k];
        bool open = false;
        for (std::size_t i = ps.first; i <= ps.last; ++i) {
            const Intervals& iv = kept[i];
            for (const auto& [a, b] : iv) {
                const Geo& g = geos[i];
                if (!open || a > 0) {
                    Piece pc;
                    pc.pass = k;
                    pc.origFirst = i;
                    pc.startWhole = i == ps.first && a == 0;
                    const D3 s = g.at(a);
                    pc.start = a == 0 ? pt3(startOfMove(path, i)) : Pt3{roundNm(s.x), roundNm(s.y), roundNm(s.z)};
                    const bool joined =
                        pc.startWhole &&
                        (pieces.empty() ? k == 0 : pieces.back().endWhole && pieces.back().pass + 1 == k);
                    pc.removedBefore = !joined;
                    pieces.push_back(std::move(pc));
                }
                Piece& pc = pieces.back();
                Move m = subMove(path.moves[i], g, b);
                if (a > 0 || b < 1)
                    fixShortArc(m, pc.end());
                pc.moves.push_back(m);
                pc.origLast = i;
                pc.endWhole = i == ps.last && b >= 1;
                open = b >= 1;
            }
            if (iv.empty())
                open = false;
        }
    }
    const bool trailing = pieces.empty() || !pieces.back().endWhole || pieces.back().pass + 1 != passes.size();
    std::size_t s0 = pieces.size();
    for (std::size_t k = 0; k < pieces.size(); ++k) {
        if (pieces[k].removedBefore) {
            s0 = k;
            break;
        }
    }
    if (s0 == pieces.size() && !trailing) {
        out.warnings.insert(out.warnings.end(), notes.begin(), notes.end());
        return out; // nothing removed
    }
    const double cutBefore = cutRoleLength(path.moves, Pt3{path.startX, path.startY, path.startZ});

    // Pieces without a Cut move (an entry, a lead left alone) go with what is removed.
    std::vector<Piece> suffix;
    for (std::size_t k = s0; k < pieces.size(); ++k) {
        const bool cuts = std::any_of(pieces[k].moves.begin(), pieces[k].moves.end(),
                                      [](const Move& m) { return m.role == MoveRole::Cut; });
        if (cuts)
            suffix.push_back(std::move(pieces[k]));
    }
    pieces.resize(s0);
    Nm maxPieceZ = std::numeric_limits<Nm>::min();
    for (const Piece& pc : suffix) {
        maxPieceZ = std::max(maxPieceZ, pc.start.z);
        for (const Move& m : pc.moves)
            maxPieceZ = std::max(maxPieceZ, m.z);
    }
    const bool part = partMode(ctx.op.type);
    if (maxPieceZ == std::numeric_limits<Nm>::min())
        maxPieceZ = toNm(ctx.geom.stockBounds.max.z);
    const Plan plan = planOf(path, passes, ctx, maxPieceZ, part);
    const std::int32_t linkFeed = std::max<std::int32_t>(feedOf(ctx.op.cutting.feedCut), 1);
    const std::int32_t plungeFeed =
        feedOf(ctx.op.cutting.feedPlunge) > 0 ? feedOf(ctx.op.cutting.feedPlunge) : linkFeed;
    const Nm radius = toNm(ctx.tool.diameter) / 2;
    const Nm tip = tipHeightOf(ctx.tool);

    // The prefix: everything before the first removal, as it was.
    Emitter em;
    em.cur = Pt3{path.startX, path.startY, path.startZ};
    Pt3 start{path.startX, path.startY, path.startZ};
    if (s0 > 0) {
        em.out.assign(path.moves.begin(), path.moves.begin() + static_cast<std::ptrdiff_t>(pieces[s0 - 1].origFirst));
        em.cur = pt3(startOfMove(path, pieces[s0 - 1].origFirst));
        em.append(pieces[s0 - 1].moves);
    }
    std::vector<std::string> dropped;

    if (!suffix.empty() && part) {
        // PART MODE.
        for (std::size_t k = 0; k < suffix.size(); ++k) {
            const Piece& pc = suffix[k];
            const Piece* prev = k > 0 ? &suffix[k - 1] : nullptr;
            const bool intact = prev != nullptr && prev->endWhole && pc.startWhole && pc.pass == prev->pass + 1;
            if (intact) {
                em.out.insert(em.out.end(), path.moves.begin() + static_cast<std::ptrdiff_t>(prev->origLast + 1),
                              path.moves.begin() + static_cast<std::ptrdiff_t>(pc.origFirst));
                em.cur = pt3(startOfMove(path, pc.origFirst));
            } else {
                if (em.out.empty()) {
                    start = Pt3{pc.start.x, pc.start.y, plan.clearance};
                    em.cur = start;
                    Move m{};
                    m.kind = MoveKind::Rapid;
                    m.role = MoveRole::Approach;
                    m.x = start.x, m.y = start.y, m.z = start.z;
                    em.out.push_back(m);
                } else {
                    em.retract(plan, plan.travel, linkFeed);
                    em.rapid(Pt3{pc.start.x, pc.start.y, std::max(em.cur.z, plan.travel)}, MoveRole::Link);
                }
                const Nm stop = std::max(plan.feedPlane, pc.start.z + kApproachGapNm);
                if (stop < em.cur.z)
                    em.rapid(Pt3{pc.start.x, pc.start.y, stop}, MoveRole::Approach);
                em.feed(pc.start, MoveRole::Approach, plungeFeed);
            }
            em.append(pc.moves);
        }
        const Piece& last = suffix.back();
        if (last.endWhole && last.pass + 1 == passes.size()) {
            em.out.insert(em.out.end(), path.moves.begin() + static_cast<std::ptrdiff_t>(last.origLast + 1),
                          path.moves.end());
        } else {
            em.retract(plan, plan.clearance, linkFeed);
        }
    } else if (!suffix.empty()) {
        // STOCK MODE: linking proves the links and entries after the first removal.
        auto cleared = clearedBefore(path, passes, pieces, s0, radius, tip, ctx.geom, jc);
        if (!cleared)
            return tl::unexpected(cleared.error());
        link::Stock stock = link::stockOf(ctx.geom);
        stock.cleared = std::move(*cleared);
        link::Options o;
        o.clearance = plan.clearance;
        o.retract = plan.travel;
        o.feedPlane = plan.feedPlane;
        o.toolRadius = radius;
        o.centreCutting = ctx.tool.cutsAtCentre();
        o.feeds.plunge = plungeFeed;
        o.feeds.ramp = feedOf(ctx.op.cutting.feedRamp);
        o.feeds.link = linkFeed;
        o.maxStayDown = plan.maxStayDown;
        o.rapidRetract = plan.rapidRetract;
        o.rampAngleDeg = plan.rampAngleDeg;
        o.entryClearance = 500'000;
        o.keepOrder = true;
        o.tipHeight = tip;
        o.spindleClockwise = ctx.op.cutting.clockwise;
        const std::vector<EntryKind> freeOnly{EntryKind::PreDrill}; // no pre-drilled points: only a free start
        // 0: with its own entry moves, 1: without them, 2: left out.
        std::vector<int> variant(suffix.size(), 1);
        std::vector<bool> comp(suffix.size(), false);
        std::vector<std::string> why(suffix.size());
        for (std::size_t k = 0; k < suffix.size(); ++k) {
            const Piece& pc = suffix[k];
            comp[k] = std::any_of(pc.moves.begin(), pc.moves.end(), [](const Move& m) { return m.compensation != 0; });
            if (comp[k] && !(pc.startWhole && pc.endWhole)) {
                variant[k] = 2;
                why[k] = "cutter compensation in the control needs the pass's own lead-in and lead-out, and part of "
                         "it was removed";
                continue;
            }
            const bool entry = !pc.moves.empty() &&
                               (pc.moves.front().role == MoveRole::Ramp || pc.moves.front().role == MoveRole::Plunge);
            if (pc.startWhole && entry)
                variant[k] = 0;
        }
        const auto build = [&](std::size_t count, std::vector<std::size_t>& index) {
            std::vector<link::Pass> ps;
            index.clear();
            for (std::size_t k = 0; k < suffix.size() && ps.size() < count; ++k) {
                if (variant[k] == 2)
                    continue;
                const Piece& pc = suffix[k];
                link::Pass p;
                std::size_t from = 0;
                p.start = pc.start;
                const bool hadPlunge = !pc.moves.empty() && pc.moves.front().role == MoveRole::Plunge;
                if (variant[k] == 1) {
                    while (from < pc.moves.size() &&
                           (pc.moves[from].role == MoveRole::Ramp || pc.moves[from].role == MoveRole::Plunge)) {
                        p.start = Pt3{pc.moves[from].x, pc.moves[from].y, pc.moves[from].z};
                        ++from;
                    }
                }
                p.moves.assign(pc.moves.begin() + static_cast<std::ptrdiff_t>(from), pc.moves.end());
                for (Move& m : p.moves)
                    m.compensation = 0;
                if (variant[k] == 0 || comp[k]) {
                    p.entryOrder = freeOnly;
                } else if (hadPlunge && o.centreCutting) {
                    p.entryOrder = {EntryKind::Plunge, EntryKind::Ramp};
                } else {
                    p.entryOrder = {EntryKind::Ramp};
                    if (o.centreCutting)
                        p.entryOrder.push_back(EntryKind::Plunge);
                }
                ps.push_back(std::move(p));
                index.push_back(k);
            }
            return ps;
        };
        std::optional<link::Linked> linked;
        std::vector<std::size_t> index;
        std::size_t drops = 0;
        for (;;) {
            if (auto st = jc.cancel.check(); !st)
                return tl::unexpected(st.error());
            std::vector<link::Pass> ps = build(suffix.size(), index);
            if (ps.empty())
                break;
            JobContext quiet{jc.cancel, Progress{}};
            auto r = link::linkPasses(ps, o, stock, quiet);
            if (r) {
                linked = std::move(*r);
                break;
            }
            if (r.error().code == ErrorCode::Cancelled)
                return tl::unexpected(r.error());
            std::optional<std::size_t> bad = passNamed(r.error().message);
            if (!bad && r.error().code == ErrorCode::ToolpathFailed) {
                // The first prefix of the passes that fails ends with the pass to blame.
                std::size_t lo = 1, hi = ps.size();
                while (lo < hi) {
                    const std::size_t mid = (lo + hi) / 2;
                    std::vector<std::size_t> idx;
                    std::vector<link::Pass> sub = build(mid, idx);
                    if (auto t = link::linkPasses(sub, o, stock, quiet); t)
                        lo = mid + 1;
                    else if (t.error().code == ErrorCode::Cancelled)
                        return tl::unexpected(t.error());
                    else
                        hi = mid;
                }
                bad = lo - 1;
            }
            if (!bad || *bad >= index.size()) {
                out.warnings.push_back("Toolpath edits are not applied: the toolpath that is left cannot be linked "
                                       "again (" +
                                       r.error().message + ")");
                return out;
            }
            const std::size_t k = index[*bad];
            if (variant[k] == 0) {
                variant[k] = 1;
                continue;
            }
            variant[k] = 2;
            why[k] = r.error().message;
            if (++drops > kMaxDropped) {
                out.warnings.push_back("Toolpath edits are not applied: more than " + std::to_string(kMaxDropped) +
                                       " of the pieces left would have to be left out (no safe entry reaches them).");
                return out;
            }
        }
        for (std::size_t k = 0; k < suffix.size(); ++k)
            if (variant[k] == 2)
                dropped.push_back("Toolpath edits: " + pieceText(suffix[k]) + " was left out: " + why[k]);
        if (linked) {
            // Compensation back on the moves of the pieces that had it.
            for (std::size_t p = 0; p < index.size(); ++p) {
                const std::size_t k = index[p];
                if (!comp[k])
                    continue;
                const Piece& pc = suffix[k];
                const std::size_t at = linked->passMove[p];
                if (at + pc.moves.size() > linked->moves.size())
                    return failure(ErrorCode::Internal, "Toolpath edits: a compensated pass was not linked as given");
                for (std::size_t i = 0; i < pc.moves.size(); ++i) {
                    Move& m = linked->moves[at + i];
                    if (m.x != pc.moves[i].x || m.y != pc.moves[i].y || m.z != pc.moves[i].z ||
                        m.kind != pc.moves[i].kind)
                        return failure(ErrorCode::Internal,
                                       "Toolpath edits: a compensated pass was not linked as given");
                    m.compensation = pc.moves[i].compensation;
                }
            }
            if (em.out.empty()) {
                start = linked->start;
                em.out = std::move(linked->moves);
            } else {
                em.retract(plan, plan.clearance, linkFeed);
                em.out.insert(em.out.end(), linked->moves.begin(), linked->moves.end());
            }
            if (!em.out.empty())
                em.cur = Pt3{em.out.back().x, em.out.back().y, em.out.back().z};
        } else if (!em.out.empty()) {
            em.retract(plan, plan.clearance, linkFeed);
        }
    } else if (!em.out.empty()) {
        // Only the end was removed.
        em.retract(plan, plan.clearance, linkFeed);
    }

    out.moves = std::move(em.out);
    if (out.moves.empty())
        start = Pt3{path.startX, path.startY, path.startZ};
    out.startX = start.x;
    out.startY = start.y;
    out.startZ = start.z;
    const link::Lengths l = link::lengthsOf(out.moves, start);
    out.stats.cutLengthMm = l.feed / kNmPerMm;
    out.stats.rapidLengthMm = l.rapid / kNmPerMm;
    if (!out.moves.empty()) {
        Nm lo = out.moves.front().z, hi = lo;
        for (const Move& m : out.moves) {
            lo = std::min(lo, m.z);
            hi = std::max(hi, m.z);
        }
        out.stats.minZ = toMm(lo);
        out.stats.maxZ = toMm(hi);
    }
    const double cutAfter = cutRoleLength(out.moves, start);
    std::ostringstream summary;
    summary << kNotePrefix; // THE NOTE (toolpath_edit.h): no other entry begins with it
    if (passesRemoved > 0)
        summary << passesRemoved << (passesRemoved == 1 ? " pass" : " passes") << " removed";
    if (regionsApplied > 0)
        summary << (passesRemoved > 0 ? ", " : "") << regionsApplied << (regionsApplied == 1 ? " region" : " regions")
                << " cut out";
    const double removedMm = std::max(0.0, (cutBefore - cutAfter) / kNmPerMm);
    summary << ((passesRemoved > 0 || regionsApplied > 0) ? ": " : "") << mmText(removedMm) << " of the "
            << mmText(cutBefore / kNmPerMm) << " mm of cut taken out. The links after the first removal were made "
            << "again";
    summary << (part ? ": straight up, across at the travel height and straight down over each piece's start."
                     : ", with every entry into material checked against the stock box and what the kept cuts "
                       "cleared (not the removed ones).");
    out.warnings.push_back(summary.str());
    if (!part && !suffix.empty())
        out.warnings.push_back("Toolpath edits: the cuts after a removed one may meet material it would have taken "
                               "(a deeper or wider cut than the operation planned); their load is not checked again.");
    if (out.moves.empty())
        out.warnings.push_back("Toolpath edits: every cutting move was removed; the toolpath is empty.");
    out.warnings.insert(out.warnings.end(), notes.begin(), notes.end());
    out.warnings.insert(out.warnings.end(), dropped.begin(), dropped.end());
    return out;
}

Result<Toolpath> applyOperationEdits(const Toolpath& path, const Context& ctx, JobContext& jc)
{
    const Stored stored = editsOf(ctx.op);
    if (!stored.any())
        return path;
    auto r = applyEdits(path, stored.edits, ctx, jc);
    if (!r)
        return r;
    r->warnings.insert(r->warnings.end(), stored.problems.begin(), stored.problems.end());
    return r;
}

} // namespace ray::cam::trim
