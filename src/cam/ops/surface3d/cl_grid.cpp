// The surface D on a grid, contours of fields on it, the distance along it and to a boundary (cl_grid.h).
#include "cl_grid.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <queue>
#include <utility>

namespace ray::cam::surface3d {

namespace {

using geom2d::Pt;

tl::unexpected<Error> failure(ErrorCode code, std::string message)
{
    return tl::unexpected(Error{code, std::move(message), {}});
}

std::vector<std::vector<Pt>> polygonsOf(const geom2d::Regions& regions)
{
    std::vector<std::vector<Pt>> out;
    for (const geom2d::Region& r : regions) {
        out.push_back(geom2d::polygonize(r.outer, 100));
        for (const geom2d::Path& h : r.holes) {
            out.push_back(geom2d::polygonize(h, 100));
        }
    }
    return out;
}

double len2(Pt a, Pt b)
{
    const double dx = static_cast<double>(b.x - a.x), dy = static_cast<double>(b.y - a.y);
    return dx * dx + dy * dy;
}

double segmentDistance(Pt p, Pt a, Pt b)
{
    const double ax = static_cast<double>(a.x), ay = static_cast<double>(a.y);
    const double dx = static_cast<double>(b.x) - ax, dy = static_cast<double>(b.y) - ay;
    const double px = static_cast<double>(p.x) - ax, py = static_cast<double>(p.y) - ay;
    const double l2 = dx * dx + dy * dy;
    double t = l2 > 0 ? (px * dx + py * dy) / l2 : 0.0;
    t = std::clamp(t, 0.0, 1.0);
    const double ex = px - t * dx, ey = py - t * dy;
    return std::sqrt(ex * ex + ey * ey);
}

} // namespace

// ---------- THE GRID ----------

Result<ClGrid> buildClGrid(const FinishSurface& surface, const geom2d::Regions& extent, const geom2d::Regions& b,
                           Nm step, std::size_t maxNodes, JobContext& ctx, Progress& progress, std::size_t* drops)
{
    ClGrid g;
    g.step = step;
    geom2d::Bounds bb;
    for (const geom2d::Region& r : extent) {
        const geom2d::Bounds rb = geom2d::bounds(r);
        if (rb.empty) {
            continue;
        }
        if (bb.empty) {
            bb = rb;
        } else {
            bb.min = Pt{std::min(bb.min.x, rb.min.x), std::min(bb.min.y, rb.min.y)};
            bb.max = Pt{std::max(bb.max.x, rb.max.x), std::max(bb.max.y, rb.max.y)};
        }
    }
    if (bb.empty || step <= 0) {
        return g;
    }
    g.x0 = bb.min.x - 2 * step;
    g.y0 = bb.min.y - 2 * step;
    g.nx = (bb.max.x - bb.min.x + 4 * step) / step + 2;
    g.ny = (bb.max.y - bb.min.y + 4 * step) / step + 2;
    const double nodes = static_cast<double>(g.nx) * static_cast<double>(g.ny);
    if (nodes > static_cast<double>(maxNodes)) {
        return failure(ErrorCode::InvalidArgument, "The grid step (" + mmText(step) + " mm) would need " +
                                                       std::to_string(static_cast<std::int64_t>(nodes)) +
                                                       " drop-cutter points over the boundary: make it larger");
    }
    const auto count = static_cast<std::size_t>(nodes);
    g.d.assign(count, 0);
    g.tri.assign(count, kNoHint);
    g.inB.assign(count, 0);
    const std::vector<std::vector<Pt>> polys = polygonsOf(b);
    std::uint32_t hint = kNoHint;
    for (std::int64_t j = 0; j < g.ny; ++j) {
        if (auto st = ctx.cancel.check(); !st) {
            return tl::unexpected(st.error());
        }
        progress.set(static_cast<double>(j) / static_cast<double>(g.ny));
        const double y = static_cast<double>(g.y0 + j * step);
        std::vector<double> xs;
        for (const auto& poly : polys) {
            for (std::size_t k = 0; k < poly.size(); ++k) {
                const Pt& a = poly[k];
                const Pt& c = poly[(k + 1) % poly.size()];
                const double ay = static_cast<double>(a.y), cy = static_cast<double>(c.y);
                if ((ay <= y && y < cy) || (cy <= y && y < ay)) {
                    xs.push_back(static_cast<double>(a.x) + (y - ay) * static_cast<double>(c.x - a.x) / (cy - ay));
                }
            }
        }
        std::sort(xs.begin(), xs.end());
        std::size_t crossings = 0;
        for (std::int64_t i = 0; i < g.nx; ++i) {
            const Pt q = g.node(i, j);
            const std::size_t k = g.index(i, j);
            std::uint32_t h = hint;
            g.d[k] = surface.tipAt(q, &h);
            g.tri[k] = h;
            if (h != kNoHint) {
                hint = h;
            }
            const double x = static_cast<double>(q.x);
            while (crossings < xs.size() && xs[crossings] <= x) {
                ++crossings;
            }
            g.inB[k] = (crossings % 2) == 1 ? 1 : 0;
        }
    }
    if (drops != nullptr) {
        *drops += count;
    }
    return g;
}

// ---------- CONTOURS ----------

std::vector<GridPolyline> contourField(const ClGrid& g, std::span<const double> f, double level)
{
    std::vector<GridPolyline> out;
    if (g.nx < 2 || g.ny < 2 || f.size() != g.size()) {
        return out;
    }
    std::vector<int> edgePoint(2 * g.size(), -1);
    std::vector<Pt> pts;
    std::vector<std::int64_t> edges;
    std::vector<int> succ;
    const auto crossing = [&](std::int64_t e) {
        int& slot = edgePoint[static_cast<std::size_t>(e)];
        if (slot >= 0) {
            return slot;
        }
        const auto [na, nb] = g.edgeNodes(e);
        const Pt pa = g.nodeAt(na), pb = g.nodeAt(nb);
        const double fa = f[na], fb = f[nb];
        double t = 0.5;
        if (fa <= kNoValue) {
            t = 1;
        } else if (fb <= kNoValue) {
            t = 0;
        } else if (fb != fa) {
            t = std::clamp((level - fa) / (fb - fa), 0.0, 1.0);
        }
        slot = static_cast<int>(pts.size());
        pts.push_back(Pt{pa.x + geom2d::roundNm(static_cast<double>(pb.x - pa.x) * t),
                         pa.y + geom2d::roundNm(static_cast<double>(pb.y - pa.y) * t)});
        edges.push_back(e);
        succ.push_back(-1);
        return slot;
    };
    for (std::int64_t j = 0; j + 1 < g.ny; ++j) {
        for (std::int64_t i = 0; i + 1 < g.nx; ++i) {
            const std::size_t n0 = g.index(i, j);
            const std::array<std::size_t, 4> c{n0, n0 + 1, n0 + static_cast<std::size_t>(g.nx) + 1,
                                               n0 + static_cast<std::size_t>(g.nx)};
            const std::array<bool, 4> a{f[c[0]] > level, f[c[1]] > level, f[c[2]] > level, f[c[3]] > level};
            if (a[0] == a[1] && a[1] == a[2] && a[2] == a[3]) {
                continue;
            }
            const std::int64_t e0 = 2 * static_cast<std::int64_t>(n0);
            const std::array<std::int64_t, 4> e{e0, 2 * static_cast<std::int64_t>(n0 + 1) + 1,
                                                2 * static_cast<std::int64_t>(c[3]), e0 + 1};
            std::array<int, 2> starts{-1, -1}, ends{-1, -1};
            int ns = 0, ne = 0;
            for (int k = 0; k < 4; ++k) {
                const int k1 = (k + 1) % 4;
                if (a[k] && !a[k1]) {
                    starts[ns++] = k;
                } else if (!a[k] && a[k1]) {
                    ends[ne++] = k;
                }
            }
            std::array<std::pair<int, int>, 2> segs{};
            int nseg = 0;
            if (ns == 1) {
                segs[nseg++] = {starts[0], ends[0]};
            } else {
                double mean = 0;
                for (const std::size_t n : c) {
                    mean += std::max(f[n], -1e30);
                }
                const bool centreAbove = mean / 4 > level;
                for (int q = 0; q < 2; ++q) {
                    const int sk = starts[q];
                    segs[nseg++] = {sk, centreAbove ? (sk + 1) % 4 : (sk + 3) % 4};
                }
            }
            for (int q = 0; q < nseg; ++q) {
                const int u = crossing(e[segs[q].first]);
                const int v = crossing(e[segs[q].second]);
                succ[static_cast<std::size_t>(u)] = v;
            }
        }
    }
    std::vector<char> hasPred(pts.size(), 0), seen(pts.size(), 0);
    for (const int v : succ) {
        if (v >= 0) {
            hasPred[static_cast<std::size_t>(v)] = 1;
        }
    }
    const auto follow = [&](std::size_t from, bool closed) {
        GridPolyline r;
        r.closed = closed;
        std::size_t u = from;
        while (true) {
            seen[u] = 1;
            r.pts.push_back(pts[u]);
            r.edge.push_back(edges[u]);
            const int v = succ[u];
            if (v < 0 || seen[static_cast<std::size_t>(v)] != 0) {
                break;
            }
            u = static_cast<std::size_t>(v);
        }
        out.push_back(std::move(r));
    };
    for (std::size_t u = 0; u < pts.size(); ++u) {
        if (hasPred[u] == 0 && seen[u] == 0) {
            follow(u, false);
        }
    }
    for (std::size_t u = 0; u < pts.size(); ++u) {
        if (seen[u] == 0) {
            follow(u, true);
        }
    }
    return out;
}

// ---------- THE DISTANCE ALONG THE SURFACE ----------

Status geodesicField(const ClGrid& g, std::span<const char> allowed, std::span<const Seed> seeds,
                     std::vector<double>& dist, std::vector<std::int32_t>& source, JobContext& ctx)
{
    const double inf = std::numeric_limits<double>::infinity();
    dist.assign(g.size(), inf);
    source.assign(g.size(), -1);
    using Item = std::pair<double, std::size_t>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> queue;
    for (const Seed& s : seeds) {
        if (s.node < g.size() && allowed[s.node] != 0 && s.value < dist[s.node]) {
            dist[s.node] = s.value;
            source[s.node] = s.source;
            queue.push(Item{s.value, s.node});
        }
    }
    static constexpr std::array<std::array<int, 2>, 16> kStencil{{{1, 0},
                                                                  {-1, 0},
                                                                  {0, 1},
                                                                  {0, -1},
                                                                  {1, 1},
                                                                  {1, -1},
                                                                  {-1, 1},
                                                                  {-1, -1},
                                                                  {1, 2},
                                                                  {1, -2},
                                                                  {-1, 2},
                                                                  {-1, -2},
                                                                  {2, 1},
                                                                  {2, -1},
                                                                  {-2, 1},
                                                                  {-2, -1}}};
    const double step = static_cast<double>(g.step);
    std::size_t popped = 0;
    while (!queue.empty()) {
        const auto [d, k] = queue.top();
        queue.pop();
        if (d > dist[k]) {
            continue;
        }
        if ((++popped % 4096) == 0) {
            if (auto st = ctx.cancel.check(); !st) {
                return st;
            }
        }
        const std::int64_t i = static_cast<std::int64_t>(k) % g.nx, j = static_cast<std::int64_t>(k) / g.nx;
        const double zk = static_cast<double>(g.d[k]);
        for (const auto& [di, dj] : kStencil) {
            const std::int64_t ii = i + di, jj = j + dj;
            if (ii < 0 || jj < 0 || ii >= g.nx || jj >= g.ny) {
                continue;
            }
            const std::size_t n = g.index(ii, jj);
            if (allowed[n] == 0) {
                continue;
            }
            const double dx = di * step, dy = dj * step, dz = static_cast<double>(g.d[n]) - zk;
            const double nd = d + std::sqrt(dx * dx + dy * dy + dz * dz);
            if (nd < dist[n]) {
                dist[n] = nd;
                source[n] = source[k];
                queue.push(Item{nd, n});
            }
        }
    }
    return {};
}

// ---------- THE DISTANCE AT A POINT, SHARPENED CONTOURS ----------

double distanceAt(const ClGrid& g, std::span<const double> dist, std::span<const char> allowed, Pt p, double z)
{
    double best = std::numeric_limits<double>::infinity();
    if (g.nx < 1 || g.step <= 0) {
        return best;
    }
    const std::int64_t ci = (p.x - g.x0) / g.step, cj = (p.y - g.y0) / g.step;
    for (std::int64_t j = cj - 2; j <= cj + 3; ++j) {
        for (std::int64_t i = ci - 2; i <= ci + 3; ++i) {
            if (i < 0 || j < 0 || i >= g.nx || j >= g.ny) {
                continue;
            }
            const std::size_t n = g.index(i, j);
            if (allowed[n] == 0 || !std::isfinite(dist[n])) {
                continue;
            }
            const Pt q = g.node(i, j);
            const double dx = static_cast<double>(q.x - p.x), dy = static_cast<double>(q.y - p.y);
            const double dz = static_cast<double>(g.d[n]) - z;
            best = std::min(best, dist[n] + std::sqrt(dx * dx + dy * dy + dz * dz));
        }
    }
    return best;
}

void sharpenContours(const ClGrid& g, std::span<const double> dist, std::span<const char> allowed, double level,
                     std::vector<GridPolyline>& loops)
{
    for (GridPolyline& l : loops) {
        // (1) On the edges.
        for (std::size_t k = 0; k < l.pts.size(); ++k) {
            const auto [na, nb] = g.edgeNodes(l.edge[k]);
            if (allowed[na] == 0 || allowed[nb] == 0 || !std::isfinite(dist[na]) || !std::isfinite(dist[nb])) {
                continue;
            }
            const Pt a = g.nodeAt(na), b = g.nodeAt(nb);
            const double za = static_cast<double>(g.d[na]), zb = static_cast<double>(g.d[nb]);
            const auto at = [&](double t) {
                return Pt{a.x + geom2d::roundNm(static_cast<double>(b.x - a.x) * t),
                          a.y + geom2d::roundNm(static_cast<double>(b.y - a.y) * t)};
            };
            const auto f = [&](double t) {
                return distanceAt(g, dist, allowed, at(t), za + (zb - za) * t) - level;
            };
            double lo = 0, hi = 1;
            double flo = f(lo), fhi = f(hi);
            if ((flo > 0) == (fhi > 0)) {
                continue; // no bracket: keep the interpolated point
            }
            const double span = static_cast<double>(g.step);
            while ((hi - lo) * span > 10) {
                const double mid = (lo + hi) / 2;
                const double fm = f(mid);
                if ((fm > 0) == (flo > 0)) {
                    lo = mid;
                    flo = fm;
                } else {
                    hi = mid;
                }
            }
            l.pts[k] = at((lo + hi) / 2);
        }
        // (2) Sharp corners.
        const std::size_t n = l.pts.size();
        if (n < 4) {
            continue;
        }
        GridPolyline out;
        out.closed = l.closed;
        const double reach = static_cast<double>(g.step);
        for (std::size_t k = 0; k < n; ++k) {
            out.pts.push_back(l.pts[k]);
            out.edge.push_back(l.edge[k]);
            if (!l.closed && (k == 0 || k + 2 >= n)) {
                continue;
            }
            const Pt p0 = l.pts[(k + n - 1) % n], p1 = l.pts[k], p2 = l.pts[(k + 1) % n], p3 = l.pts[(k + 2) % n];
            const double ux = static_cast<double>(p1.x - p0.x), uy = static_cast<double>(p1.y - p0.y);
            const double vx = static_cast<double>(p3.x - p2.x), vy = static_cast<double>(p3.y - p2.y);
            const double lu = std::sqrt(ux * ux + uy * uy), lv = std::sqrt(vx * vx + vy * vy);
            if (!(lu > 0) || !(lv > 0)) {
                continue;
            }
            const double cross = ux * vy - uy * vx, dot = ux * vx + uy * vy;
            if (std::abs(dmath::atan2(cross, dot)) <= kSharpTurnRad) {
                continue;
            }
            // p1 + s u = p2 + t v.
            const double wx = static_cast<double>(p2.x - p1.x), wy = static_cast<double>(p2.y - p1.y);
            const double s = (wx * vy - wy * vx) / cross, t = (wx * uy - wy * ux) / cross;
            const Pt x{p1.x + geom2d::roundNm(ux * s), p1.y + geom2d::roundNm(uy * s)};
            const double d1 = std::sqrt(len2(x, p1));
            const double d2 = std::sqrt(len2(x, p2));
            // On the right of the chord p1 -> p2 (the smaller distance), within a step of both ends.
            const double side = wx * static_cast<double>(x.y - p1.y) - wy * static_cast<double>(x.x - p1.x);
            if (s > 0 && t < 0 && d1 <= reach && d2 <= reach && side < 0) {
                out.pts.push_back(x);
                out.edge.push_back(l.edge[k]);
            }
        }
        l = std::move(out);
    }
}

// ---------- THE DISTANCE TO A BOUNDARY ----------

BoundaryDistance::BoundaryDistance(const geom2d::Regions& regions, Nm bucket) : bucket_(std::max<Nm>(bucket, 1))
{
    for (const auto& poly : polygonsOf(regions)) {
        for (std::size_t k = 0; k < poly.size(); ++k) {
            const Pt a = poly[k], b = poly[(k + 1) % poly.size()];
            if (!(a == b)) {
                edges_.push_back(Edge{a, b});
            }
        }
    }
    index();
}

BoundaryDistance::BoundaryDistance(std::span<const GridPolyline> lines, Nm bucket) : bucket_(std::max<Nm>(bucket, 1))
{
    for (const GridPolyline& l : lines) {
        const std::size_t n = l.pts.size();
        const std::size_t count = n < 2 ? 0 : (l.closed ? n : n - 1);
        for (std::size_t k = 0; k < count; ++k) {
            const Pt a = l.pts[k], b = l.pts[(k + 1) % n];
            if (!(a == b)) {
                edges_.push_back(Edge{a, b});
            }
        }
        if (n == 1) {
            edges_.push_back(Edge{l.pts[0], l.pts[0]});
        }
    }
    index();
}

void BoundaryDistance::index()
{
    geom2d::Bounds bb;
    for (const Edge& e : edges_) {
        for (const Pt& q : {e.a, e.b}) {
            if (bb.empty) {
                bb.empty = false;
                bb.min = bb.max = q;
            }
            bb.min = Pt{std::min(bb.min.x, q.x), std::min(bb.min.y, q.y)};
            bb.max = Pt{std::max(bb.max.x, q.x), std::max(bb.max.y, q.y)};
        }
    }
    if (bb.empty) {
        return;
    }
    bx0_ = bb.min.x;
    by0_ = bb.min.y;
    bnx_ = (bb.max.x - bb.min.x) / bucket_ + 1;
    bny_ = (bb.max.y - bb.min.y) / bucket_ + 1;
    buckets_.assign(static_cast<std::size_t>(bnx_ * bny_), {});
    for (std::size_t k = 0; k < edges_.size(); ++k) {
        const Edge& e = edges_[k];
        const std::int64_t i0 = (std::min(e.a.x, e.b.x) - bx0_) / bucket_,
                           i1 = (std::max(e.a.x, e.b.x) - bx0_) / bucket_;
        const std::int64_t j0 = (std::min(e.a.y, e.b.y) - by0_) / bucket_,
                           j1 = (std::max(e.a.y, e.b.y) - by0_) / bucket_;
        for (std::int64_t j = j0; j <= j1; ++j) {
            for (std::int64_t i = i0; i <= i1; ++i) {
                buckets_[static_cast<std::size_t>(j * bnx_ + i)].push_back(static_cast<std::uint32_t>(k));
            }
        }
    }
}

double BoundaryDistance::at(Pt p, Nm reach) const
{
    double best = std::numeric_limits<double>::infinity();
    if (buckets_.empty()) {
        return best;
    }
    const auto clampI = [](std::int64_t v, std::int64_t n) {
        return std::clamp<std::int64_t>(v, 0, n - 1);
    };
    const auto fl = [&](Nm v, Nm o) {
        const Nm r = v - o;
        return r >= 0 ? r / bucket_ : -((-r + bucket_ - 1) / bucket_);
    };
    const std::int64_t i0 = fl(p.x - reach, bx0_), i1 = fl(p.x + reach, bx0_);
    const std::int64_t j0 = fl(p.y - reach, by0_), j1 = fl(p.y + reach, by0_);
    if (i1 < 0 || j1 < 0 || i0 >= bnx_ || j0 >= bny_) {
        return best;
    }
    for (std::int64_t j = clampI(j0, bny_); j <= clampI(j1, bny_); ++j) {
        for (std::int64_t i = clampI(i0, bnx_); i <= clampI(i1, bnx_); ++i) {
            for (const std::uint32_t k : buckets_[static_cast<std::size_t>(j * bnx_ + i)]) {
                best = std::min(best, segmentDistance(p, edges_[k].a, edges_[k].b));
            }
        }
    }
    return best <= static_cast<double>(reach) ? best : std::numeric_limits<double>::infinity();
}

// ---------- Douglas-Peucker ----------

std::vector<Pt> simplifyPolyline(std::span<const Pt> in, bool closed, Nm tol)
{
    std::vector<Pt> pts;
    for (const Pt& q : in) {
        if (pts.empty() || !(q == pts.back())) {
            pts.push_back(q);
        }
    }
    if (closed && pts.size() > 1 && pts.front() == pts.back()) {
        pts.pop_back();
    }
    if (pts.size() < 3 || tol <= 0) {
        return pts;
    }
    // Work on an open list: a closed one is split at its first point and the point farthest from it.
    std::vector<Pt> work = pts;
    if (closed) {
        work.push_back(pts.front());
    }
    std::vector<char> keep(work.size(), 0);
    keep.front() = keep.back() = 1;
    std::vector<std::pair<std::size_t, std::size_t>> stack;
    if (closed) {
        std::size_t far = 1;
        double farD = -1;
        for (std::size_t k = 1; k + 1 < work.size(); ++k) {
            const double dx = static_cast<double>(work[k].x - work[0].x),
                         dy = static_cast<double>(work[k].y - work[0].y);
            const double d = dx * dx + dy * dy;
            if (d > farD) {
                farD = d;
                far = k;
            }
        }
        keep[far] = 1;
        stack.emplace_back(0, far);
        stack.emplace_back(far, work.size() - 1);
    } else {
        stack.emplace_back(0, work.size() - 1);
    }
    while (!stack.empty()) {
        const auto [a, b] = stack.back();
        stack.pop_back();
        if (b <= a + 1) {
            continue;
        }
        std::size_t far = a;
        double farD = -1;
        for (std::size_t k = a + 1; k < b; ++k) {
            const double d = segmentDistance(work[k], work[a], work[b]);
            if (d > farD) {
                farD = d;
                far = k;
            }
        }
        if (farD > static_cast<double>(tol)) {
            keep[far] = 1;
            stack.emplace_back(a, far);
            stack.emplace_back(far, b);
        }
    }
    std::vector<Pt> out;
    for (std::size_t k = 0; k < work.size(); ++k) {
        if (keep[k] != 0) {
            out.push_back(work[k]);
        }
    }
    if (closed) {
        out.pop_back();
    }
    return out;
}

} // namespace ray::cam::surface3d
