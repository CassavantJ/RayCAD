// sim::DeviationField (gap B8): signed distance from points of the machined stock to the design part.
//
// DISTANCE. The part's triangles are bucketed in a uniform 3D grid whose cell is the clamp distance (at least 1/256 of
// the part's diagonal, so a part has at most 256^3 cells, most of them empty and never stored): a point's nearest
// triangle within the clamp lies in the 27 cells round its own. The buckets are one sorted vector of (cell, triangle)
// pairs, searched by binary search: no hash order anywhere. Point to triangle: the closest point on the triangle
// (Voronoi regions of its vertices, edges and face), the distance by dmath::sqrt.
// SIGN. Inside or outside by the parity of the part's triangles crossed by the ray from the point along +Z, found in
// a 2D grid of the triangles' XY boxes (64 x 64 over the part's box). The ray's XY is nudged by a fixed tiny offset
// (well under the part's tolerance) so that it does not run exactly through a shared edge or vertex of the soup.
#include <ray/core.h>
#include <ray/sim.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace ray::sim {

namespace {

struct V {
    double x, y, z;
};
V sub(V a, V b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
double dot(V a, V b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
V add(V a, V b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
V mul(V a, double s)
{
    return {a.x * s, a.y * s, a.z * s};
}

// The point of triangle abc closest to p (C. Ericson, Real-Time Collision Detection, 5.1.5: the regions in turn).
V closest(V p, V a, V b, V c)
{
    const V ab = sub(b, a), ac = sub(c, a), ap = sub(p, a);
    const double d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0)
        return a;
    const V bp = sub(p, b);
    const double d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3)
        return b;
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0)
        return add(a, mul(ab, d1 / (d1 - d3)));
    const V cp = sub(p, c);
    const double d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6)
        return c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0)
        return add(a, mul(ac, d2 / (d2 - d6)));
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0)
        return add(b, mul(sub(c, b), (d4 - d3) / ((d4 - d3) + (d5 - d6))));
    const double sum = va + vb + vc;
    if (!(sum != 0))
        return a; // degenerate
    const double v = vb / sum, w = vc / sum;
    return add(a, add(mul(ab, v), mul(ac, w)));
}

constexpr double kNudgeX = 1.37e-7, kNudgeY = 2.11e-7; // mm: the ray's fixed offset (SIGN)

} // namespace

struct DeviationField::Impl {
    std::vector<V> tri; // three per triangle
    double clamp = 1;
    // 3D grid.
    V origin{};
    double cell = 1;
    std::int64_t nx = 1, ny = 1, nz = 1;
    std::vector<std::pair<std::uint64_t, std::uint32_t>> buckets; // (cell key, triangle), sorted
    // 2D grid for the sign.
    V columnsOrigin{}; // the part's box corner
    double cell2x = 1, cell2y = 1;
    static constexpr std::int64_t kCols = 64;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> columns; // (column key, triangle), sorted

    std::int64_t clampIndex(double v, double o, double c, std::int64_t n) const
    {
        const auto i = static_cast<std::int64_t>(std::floor((v - o) / c));
        return std::clamp<std::int64_t>(i, 0, n - 1);
    }
    std::uint64_t key(std::int64_t i, std::int64_t j, std::int64_t k) const
    {
        return static_cast<std::uint64_t>((i * ny + j) * nz + k);
    }

    double distance(V p) const
    {
        double best = clamp * clamp;
        const std::int64_t i0 = clampIndex(p.x - clamp, origin.x, cell, nx),
                           i1 = clampIndex(p.x + clamp, origin.x, cell, nx);
        const std::int64_t j0 = clampIndex(p.y - clamp, origin.y, cell, ny),
                           j1 = clampIndex(p.y + clamp, origin.y, cell, ny);
        const std::int64_t k0 = clampIndex(p.z - clamp, origin.z, cell, nz),
                           k1 = clampIndex(p.z + clamp, origin.z, cell, nz);
        for (std::int64_t i = i0; i <= i1; ++i) {
            for (std::int64_t j = j0; j <= j1; ++j) {
                for (std::int64_t k = k0; k <= k1; ++k) {
                    const std::uint64_t kk = key(i, j, k);
                    auto it = std::lower_bound(buckets.begin(), buckets.end(),
                                               std::pair<std::uint64_t, std::uint32_t>{kk, 0});
                    for (; it != buckets.end() && it->first == kk; ++it) {
                        const std::size_t t = static_cast<std::size_t>(it->second) * 3;
                        const V q = closest(p, tri[t], tri[t + 1], tri[t + 2]);
                        const V d = sub(p, q);
                        best = std::min(best, dot(d, d));
                    }
                }
            }
        }
        return dmath::sqrt(best);
    }

    bool inside(V p) const
    {
        const double x = p.x + kNudgeX, y = p.y + kNudgeY;
        const std::int64_t ci = clampIndex(x, columnsOrigin.x, cell2x, kCols);
        const std::int64_t cj = clampIndex(y, columnsOrigin.y, cell2y, kCols);
        const auto kk = static_cast<std::uint32_t>(ci * kCols + cj);
        int crossings = 0;
        auto it = std::lower_bound(columns.begin(), columns.end(), std::pair<std::uint32_t, std::uint32_t>{kk, 0});
        for (; it != columns.end() && it->first == kk; ++it) {
            const std::size_t t = static_cast<std::size_t>(it->second) * 3;
            const V& a = tri[t];
            const V& b = tri[t + 1];
            const V& c = tri[t + 2];
            // Barycentric coordinates of (x, y) in the triangle's XY projection.
            const double det = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
            if (!(std::abs(det) > 1e-18))
                continue; // a vertical triangle: the ray runs along it
            const double l1 = ((b.y - c.y) * (x - c.x) + (c.x - b.x) * (y - c.y)) / det;
            const double l2 = ((c.y - a.y) * (x - c.x) + (a.x - c.x) * (y - c.y)) / det;
            const double l3 = 1 - l1 - l2;
            if (l1 < 0 || l2 < 0 || l3 < 0)
                continue;
            const double z = l1 * a.z + l2 * b.z + l3 * c.z;
            if (z > p.z)
                ++crossings;
        }
        return (crossings % 2) == 1;
    }
};

DeviationField::DeviationField(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
DeviationField::~DeviationField() = default;

Result<std::shared_ptr<const DeviationField>> DeviationField::make(const kernel::TriSoup& part, double maxDistanceMm)
{
    if (part.indices.size() < 3 || part.positions.size() < 9)
        return tl::unexpected(Error{ErrorCode::InvalidArgument, "There is no design part to compare with", {}});
    if (!(maxDistanceMm > 0))
        return tl::unexpected(Error{ErrorCode::InvalidArgument, "The largest distance must be above 0", {}});
    auto impl = std::make_unique<Impl>();
    impl->clamp = maxDistanceMm;
    const std::size_t triangles = part.indices.size() / 3;
    impl->tri.reserve(triangles * 3);
    V lo{std::numeric_limits<double>::max(), std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
    V hi{-lo.x, -lo.y, -lo.z};
    for (std::size_t i = 0; i < triangles * 3; ++i) {
        const std::size_t k = static_cast<std::size_t>(part.indices[i]) * 3;
        if (k + 2 >= part.positions.size())
            return tl::unexpected(Error{ErrorCode::InvalidArgument, "The part's soup has an index out of range", {}});
        const V v{part.positions[k], part.positions[k + 1], part.positions[k + 2]};
        impl->tri.push_back(v);
        lo = {std::min(lo.x, v.x), std::min(lo.y, v.y), std::min(lo.z, v.z)};
        hi = {std::max(hi.x, v.x), std::max(hi.y, v.y), std::max(hi.z, v.z)};
    }
    const V size = sub(hi, lo);
    const double diag = dmath::sqrt(dot(size, size));
    impl->cell = std::max(maxDistanceMm, diag / 256.0);
    impl->origin = sub(lo, V{impl->cell, impl->cell, impl->cell});
    const auto count = [&](double extent) {
        return static_cast<std::int64_t>(std::floor((extent + 2 * impl->cell) / impl->cell)) + 1;
    };
    impl->nx = count(size.x);
    impl->ny = count(size.y);
    impl->nz = count(size.z);
    impl->columnsOrigin = lo;
    impl->cell2x = std::max(size.x, 1e-6) / static_cast<double>(Impl::kCols);
    impl->cell2y = std::max(size.y, 1e-6) / static_cast<double>(Impl::kCols);
    for (std::size_t t = 0; t < triangles; ++t) {
        const V& a = impl->tri[t * 3];
        const V& b = impl->tri[t * 3 + 1];
        const V& c = impl->tri[t * 3 + 2];
        const V tlo{std::min({a.x, b.x, c.x}), std::min({a.y, b.y, c.y}), std::min({a.z, b.z, c.z})};
        const V thi{std::max({a.x, b.x, c.x}), std::max({a.y, b.y, c.y}), std::max({a.z, b.z, c.z})};
        const Impl& m = *impl;
        for (std::int64_t i = m.clampIndex(tlo.x, m.origin.x, m.cell, m.nx);
             i <= m.clampIndex(thi.x, m.origin.x, m.cell, m.nx); ++i)
            for (std::int64_t j = m.clampIndex(tlo.y, m.origin.y, m.cell, m.ny);
                 j <= m.clampIndex(thi.y, m.origin.y, m.cell, m.ny); ++j)
                for (std::int64_t k = m.clampIndex(tlo.z, m.origin.z, m.cell, m.nz);
                     k <= m.clampIndex(thi.z, m.origin.z, m.cell, m.nz); ++k)
                    impl->buckets.emplace_back(m.key(i, j, k), static_cast<std::uint32_t>(t));
        for (std::int64_t i = m.clampIndex(tlo.x, lo.x, m.cell2x, Impl::kCols);
             i <= m.clampIndex(thi.x, lo.x, m.cell2x, Impl::kCols); ++i)
            for (std::int64_t j = m.clampIndex(tlo.y, lo.y, m.cell2y, Impl::kCols);
                 j <= m.clampIndex(thi.y, lo.y, m.cell2y, Impl::kCols); ++j)
                impl->columns.emplace_back(static_cast<std::uint32_t>(i * Impl::kCols + j),
                                           static_cast<std::uint32_t>(t));
    }
    std::sort(impl->buckets.begin(), impl->buckets.end());
    std::sort(impl->columns.begin(), impl->columns.end());
    return std::shared_ptr<const DeviationField>(new DeviationField(std::move(impl)));
}

double DeviationField::maxDistanceMm() const
{
    return impl_->clamp;
}

double DeviationField::at(Vec3 p) const
{
    const V q{p.x, p.y, p.z};
    const double d = impl_->distance(q);
    return impl_->inside(q) ? -d : d;
}

Result<DeviationMap> DeviationField::map(std::span<const double> positions, JobContext& ctx) const
{
    DeviationMap out{{}, 0, 0};
    out.perVertexMm.reserve(positions.size() / 3);
    for (std::size_t i = 0; i + 2 < positions.size(); i += 3) {
        if ((i / 3) % 4096 == 0) {
            if (auto ok = ctx.cancel.check(); !ok)
                return tl::unexpected(ok.error());
        }
        const double d = at(Vec3{positions[i], positions[i + 1], positions[i + 2]});
        out.perVertexMm.push_back(static_cast<float>(d));
        out.maxLeftover = std::max(out.maxLeftover, d);
        out.maxGouge = std::max(out.maxGouge, -d);
    }
    return out;
}

} // namespace ray::sim
