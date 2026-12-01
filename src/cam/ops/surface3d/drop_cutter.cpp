// The drop-cutter (drop_cutter.h): exact contact of a flat, ball or bull nose tool with a triangle's vertices, facet
// and edges, and the pruned walk over the BVH.
#include "drop_cutter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace ray::cam::surface3d {

namespace {

constexpr int kBisections = 40; // EDGE: halvings of the bracket (the bound stays an upper bound whatever its width)
constexpr double kBallRoundMm = 1e-11; // EDGE: a ball's closed form is raised by this for its rounding

// h'(d) for flat < d < R: (d - flat) / sqrt(corner^2 - (d - flat)^2); +inf at the rim of the cylinder.
double slopeAt(const Cutter& t, double d)
{
    const double w = d - t.flat;
    if (w <= 0) {
        return 0;
    }
    const double s2 = t.corner * t.corner - w * w;
    if (s2 <= 0) {
        return std::numeric_limits<double>::infinity();
    }
    return w / std::sqrt(s2);
}

struct EdgeLine {
    double pz = 0, m = 0, s0 = 0, e = 0;
    double z(double u) const { return pz + m * (u + s0); }
};

double gValue(const Cutter& t, const EdgeLine& l, double u)
{
    const double d = std::sqrt(l.e * l.e + u * u);
    return l.z(u) - t.heightAt(d);
}

// g'(u) = m - h'(d) u / d.
double gSlope(const Cutter& t, const EdgeLine& l, double u)
{
    const double d = std::sqrt(l.e * l.e + u * u);
    if (d <= 0) {
        return l.m;
    }
    const double hp = slopeAt(t, d);
    const double du = u / d;
    if (std::isinf(hp)) {
        if (du == 0) {
            return l.m;
        }
        return du > 0 ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity();
    }
    return l.m - hp * du;
}

// An upper bound of the largest g over [lo, hi], g concave there (drop_cutter.h EDGE).
double concaveMax(const Cutter& t, const EdgeLine& l, double lo, double hi)
{
    if (hi < lo) {
        return kNoContact;
    }
    if (t.flat == 0) {
        // A ball: g' = m - u / sqrt(c^2 - e^2 - u^2) vanishes at u* = m sqrt(c^2 - e^2) / sqrt(1 + m^2); g concave, so
        // its largest value on [lo, hi] is at u* clamped there. Exact but for rounding, which kBallRoundMm covers.
        const double w2 = std::max(0.0, t.corner * t.corner - l.e * l.e);
        const double u = std::clamp(l.m * std::sqrt(w2) / std::sqrt(1 + l.m * l.m), lo, hi);
        return gValue(t, l, u) + kBallRoundMm;
    }
    double gl = gSlope(t, l, lo);
    if (!(gl > 0)) {
        return gValue(t, l, lo);
    }
    double gh = gSlope(t, l, hi);
    if (!(gh < 0)) {
        return gValue(t, l, hi);
    }
    for (int i = 0; i < kBisections && hi - lo > 0; ++i) {
        const double mid = lo + (hi - lo) / 2;
        if (mid <= lo || mid >= hi) {
            break;
        }
        const double gm = gSlope(t, l, mid);
        if (gm > 0) {
            lo = mid;
            gl = gm;
        } else {
            hi = mid;
            gh = gm;
        }
    }
    const double vl = gValue(t, l, lo);
    const double vh = gValue(t, l, hi);
    const double width = hi - lo;
    double bound = std::numeric_limits<double>::infinity();
    if (std::isfinite(gl)) {
        bound = std::min(bound, vl + gl * width);
    }
    if (std::isfinite(gh)) {
        bound = std::min(bound, vh - gh * width);
    }
    const double floorValue = std::max(vl, vh);
    return std::isfinite(bound) ? std::max(bound, floorValue) : floorValue;
}

double edgeContact(const Cutter& t, double x, double y, const Vec3& p, const Vec3& q, double floor)
{
    const double R = t.radius() + kReachEpsMm;
    const double dx = q.x - p.x, dy = q.y - p.y;
    const double l2 = dx * dx + dy * dy;
    if (!(l2 > 1e-24)) {
        return kNoContact; // vertical: its top vertex is the vertex case
    }
    const double len = std::sqrt(l2);
    const double tx = dx / len, ty = dy / len;
    const double rx = x - p.x, ry = y - p.y;
    EdgeLine l;
    l.s0 = rx * tx + ry * ty;
    l.e = std::abs(rx * ty - ry * tx);
    if (l.e > R) {
        return kNoContact;
    }
    // Every point of the line is at least e from the axis: no more than the higher end less h(e).
    if (!(std::max(p.z, q.z) - t.heightAt(l.e) > floor)) {
        return kNoContact;
    }
    l.pz = p.z;
    l.m = (q.z - p.z) / len;
    const double uA = -l.s0, uB = len - l.s0;
    double best = kNoContact;
    const double f = t.flat;
    double wf = 0;
    if (f > 0 && l.e < f) {
        wf = std::sqrt(f * f - l.e * l.e);
        const double lo = std::max(uA, -wf), hi = std::min(uB, wf);
        if (lo <= hi) {
            best = std::max({best, l.z(lo), l.z(hi)});
        }
    }
    if (t.corner > 0) {
        const double wr = std::sqrt(std::max(0.0, R * R - l.e * l.e));
        best = std::max(best, concaveMax(t, l, std::max(uA, wf), std::min(uB, wr)));
        best = std::max(best, concaveMax(t, l, std::max(uA, -wr), std::min(uB, -wf)));
    } else if (f > 0 && l.e <= R) {
        // A flat end: the rim (d = flat) is the whole reach; covered above when e < flat, else the foot alone.
        if (!(l.e < f) && uA <= 0 && 0 <= uB) {
            best = std::max(best, l.z(0));
        }
    }
    return best;
}

double orient(double ax, double ay, double bx, double by, double cx, double cy)
{
    return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
}

double facetContact(const Cutter& t, double x, double y, const Vec3& a, const Vec3& b, const Vec3& c)
{
    const double ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z;
    const double vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
    double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
    if (nz < 0) {
        nx = -nx;
        ny = -ny;
        nz = -nz;
    }
    const double len = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (!(len > 0) || nz <= 1e-12 * len) {
        return kNoContact;
    }
    nx /= len;
    ny /= len;
    nz /= len;
    const double s = std::sqrt(nx * nx + ny * ny);
    double qx = x, qy = y;
    if (s > 0) {
        qx -= nx / s * t.flat + t.corner * nx;
        qy -= ny / s * t.flat + t.corner * ny;
    }
    const double o1 = orient(a.x, a.y, b.x, b.y, qx, qy);
    const double o2 = orient(b.x, b.y, c.x, c.y, qx, qy);
    const double o3 = orient(c.x, c.y, a.x, a.y, qx, qy);
    const bool inside = (o1 >= 0 && o2 >= 0 && o3 >= 0) || (o1 <= 0 && o2 <= 0 && o3 <= 0);
    if (!inside) {
        return kNoContact;
    }
    const double zq = a.z - (nx * (qx - a.x) + ny * (qy - a.y)) / nz;
    const double zmin = std::min({a.z, b.z, c.z}), zmax = std::max({a.z, b.z, c.z});
    if (!(zq >= zmin - 1e-9 && zq <= zmax + 1e-9)) {
        return kNoContact; // ill-conditioned (drop_cutter.h FACET)
    }
    return std::clamp(zq, zmin, zmax) - t.corner * (1 - nz);
}

// Distance from (x, y) to a box's XY rectangle (0 inside).
double boxDistance(const Box3& b, double x, double y)
{
    const double dx = x < b.min.x ? b.min.x - x : (x > b.max.x ? x - b.max.x : 0);
    const double dy = y < b.min.y ? b.min.y - y : (y > b.max.y ? y - b.max.y : 0);
    return std::sqrt(dx * dx + dy * dy);
}

} // namespace

double Cutter::heightAt(double d) const
{
    const double w = d - flat;
    if (w <= 0) {
        return 0;
    }
    if (w >= corner) {
        return corner;
    }
    return corner - std::sqrt(corner * corner - w * w);
}

double triangleContact(const Cutter& t, double x, double y, const Vec3& a, const Vec3& b, const Vec3& c, double floor)
{
    const double R = t.radius() + kReachEpsMm;
    double best = kNoContact;
    for (const Vec3* v : {&a, &b, &c}) {
        const double dx = v->x - x, dy = v->y - y;
        const double d = std::sqrt(dx * dx + dy * dy);
        if (d <= R) {
            best = std::max(best, v->z - t.heightAt(d));
        }
    }
    best = std::max(best, facetContact(t, x, y, a, b, c));
    const double above = std::max(best, floor);
    best = std::max(best, edgeContact(t, x, y, a, b, above));
    best = std::max(best, edgeContact(t, x, y, b, c, std::max(best, floor)));
    best = std::max(best, edgeContact(t, x, y, c, a, std::max(best, floor)));
    // No contact lies above the triangle's highest point (the edge's upper bound may round past it).
    return std::min(best, std::max({a.z, b.z, c.z}));
}

double DropCutter::drop(const Cutter& t, double x, double y, std::uint32_t* hint) const
{
    const auto& nodes = bvh_.nodes();
    if (nodes.empty()) {
        return kNoContact;
    }
    const auto& order = bvh_.order();
    const auto& boxes = bvh_.boxes();
    const double R = t.radius() + kReachEpsMm;
    const auto bound = [&](const Box3& b) {
        const double d = boxDistance(b, x, y);
        return d > R ? kNoContact : b.max.z - t.heightAt(d);
    };
    double best = kNoContact;
    std::uint32_t bestTri = kNoHint;
    if (hint != nullptr && *hint < mesh_.triangles.size()) {
        const Triangle& tr = mesh_.triangles[*hint];
        best = triangleContact(t, x, y, mesh_.vertices[tr.v[0]], mesh_.vertices[tr.v[1]], mesh_.vertices[tr.v[2]]);
        if (best != kNoContact) {
            bestTri = *hint;
        }
    }
    std::array<std::uint32_t, 128> stack{};
    std::size_t top = 0;
    stack[top++] = 0;
    std::vector<std::uint32_t> overflow;
    while (top > 0 || !overflow.empty()) {
        std::uint32_t ni = 0;
        if (!overflow.empty()) {
            ni = overflow.back();
            overflow.pop_back();
        } else {
            ni = stack[--top];
        }
        const Bvh::Node& n = nodes[ni];
        const double nb = bound(n.box);
        if (!(nb > best)) {
            continue;
        }
        if (n.count > 0) {
            for (std::uint32_t i = 0; i < n.count; ++i) {
                const std::uint32_t tri = order[n.first + i];
                if (!(bound(boxes[tri]) > best)) {
                    continue;
                }
                const Triangle& tr = mesh_.triangles[tri];
                const double c = triangleContact(t, x, y, mesh_.vertices[tr.v[0]], mesh_.vertices[tr.v[1]],
                                                 mesh_.vertices[tr.v[2]], best);
                if (c > best) {
                    best = c;
                    bestTri = tri;
                }
            }
            continue;
        }
        const std::uint32_t l = n.first, r = n.first + 1;
        const double bl = bound(nodes[l].box), br = bound(nodes[r].box);
        // The larger bound is popped first.
        const std::pair<std::uint32_t, std::uint32_t> push = bl >= br ? std::pair{r, l} : std::pair{l, r};
        for (const std::uint32_t c : {push.first, push.second}) {
            if (top < stack.size()) {
                stack[top++] = c;
            } else {
                overflow.push_back(c);
            }
        }
    }
    if (hint != nullptr) {
        *hint = bestTri;
    }
    return best;
}

double DropCutter::highestOver(double x0, double y0, double x1, double y1) const
{
    const auto& nodes = bvh_.nodes();
    if (nodes.empty()) {
        return kNoContact;
    }
    const auto& order = bvh_.order();
    const auto& boxes = bvh_.boxes();
    const auto meetsXY = [&](const Box3& b) {
        return b.min.x <= x1 && x0 <= b.max.x && b.min.y <= y1 && y0 <= b.max.y;
    };
    double best = kNoContact;
    std::vector<std::uint32_t> stack{0};
    while (!stack.empty()) {
        const Bvh::Node& n = nodes[stack.back()];
        stack.pop_back();
        if (!meetsXY(n.box) || !(n.box.max.z > best)) {
            continue;
        }
        if (n.count > 0) {
            for (std::uint32_t i = 0; i < n.count; ++i) {
                const std::uint32_t tri = order[n.first + i];
                if (meetsXY(boxes[tri])) {
                    best = std::max(best, boxes[tri].max.z);
                }
            }
            continue;
        }
        stack.push_back(n.first + 1);
        stack.push_back(n.first);
    }
    return best;
}

} // namespace ray::cam::surface3d
