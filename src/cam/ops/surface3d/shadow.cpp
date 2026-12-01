// The shadow of a mesh above a height, level by level going down (shadow.h).
#include "shadow.h"

#include <clipper2/clipper.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <functional>
#include <limits>
#include <string>
#include <utility>

namespace ray::cam::surface3d {

namespace {

tl::unexpected<Error> invalid(std::string message)
{
    return tl::unexpected(Error{ErrorCode::InvalidArgument, std::move(message), {}});
}

Clipper2Lib::Point64 toPoint(double xMm, double yMm)
{
    return Clipper2Lib::Point64(geom2d::roundNm(xMm * kNmPerMm), geom2d::roundNm(yMm * kNmPerMm), 0);
}

// Twice the signed area, from coordinates relative to the first point (exact for the sizes of mesh triangles).
double signedArea2(const Clipper2Lib::Path64& p)
{
    if (p.size() < 3) {
        return 0;
    }
    const double x0 = static_cast<double>(p[0].x), y0 = static_cast<double>(p[0].y);
    double a = 0;
    for (std::size_t i = 1; i + 1 < p.size(); ++i) {
        const double ax = static_cast<double>(p[i].x) - x0, ay = static_cast<double>(p[i].y) - y0;
        const double bx = static_cast<double>(p[i + 1].x) - x0, by = static_cast<double>(p[i + 1].y) - y0;
        a += ax * by - ay * bx;
    }
    return a;
}

geom2d::Path toPath(const Clipper2Lib::Path64& poly, bool ccw)
{
    std::vector<geom2d::Pt> pts;
    pts.reserve(poly.size());
    for (const auto& q : poly) {
        pts.push_back(geom2d::Pt{q.x, q.y});
    }
    if ((signedArea2(poly) > 0) != ccw) {
        std::reverse(pts.begin(), pts.end());
    }
    geom2d::Path p;
    p.start = pts.front();
    p.closed = true;
    for (std::size_t i = 1; i < pts.size(); ++i) {
        p.spans.push_back(geom2d::Span{geom2d::SpanKind::Line, pts[i], {}, 0});
    }
    p.spans.push_back(geom2d::Span{geom2d::SpanKind::Line, pts.front(), {}, 0});
    return geom2d::canonicalize(std::move(p));
}

bool lexLess(const Vec3& a, const Vec3& b)
{
    return a.x < b.x || (a.x == b.x && (a.y < b.y || (a.y == b.y && a.z < b.z)));
}

} // namespace

std::vector<TriangleKind> triangleKinds(const TriMesh& mesh, const std::vector<std::vector<FaceClass>>& faces)
{
    std::vector<TriangleKind> out(mesh.triangles.size());
    for (std::size_t t = 0; t < mesh.triangles.size(); ++t) {
        const Triangle& tri = mesh.triangles[t];
        if (tri.shape < faces.size() && tri.face < faces[tri.shape].size()) {
            const FaceClass& c = faces[tri.shape][tri.face];
            out[t] = TriangleKind{c.kind, c.level};
        }
    }
    return out;
}

struct ShadowBuilder::State {
    std::vector<TriangleKind> kinds;
    std::vector<double> zMin, zMax, offset; // per triangle: its Z range and its clip height's offset from h (mm)
    std::vector<std::uint32_t> clipped;     // Curved and Planar, by zMax - offset descending (ties: index)
    std::vector<std::uint32_t> level;       // Level, by height descending (ties: index)
    std::size_t nextClipped = 0, nextLevel = 0;
    std::vector<std::uint32_t> partial; // added, but only partly above their last clip height
    Clipper2Lib::Paths64 shadow;        // outers counter-clockwise, holes clockwise
    geom2d::Regions regions;            // the same, as regions
    bool started = false;
    Nm last = 0;
};

ShadowBuilder::ShadowBuilder(const TriMesh& mesh, std::vector<TriangleKind> kinds, Nm curvedMargin, Nm planarSlack)
    : mesh_(mesh), s_(new State)
{
    State& s = *s_;
    const std::size_t n = mesh.triangles.size();
    s.kinds = std::move(kinds);
    s.kinds.resize(n);
    s.zMin.resize(n);
    s.zMax.resize(n);
    s.offset.resize(n);
    for (std::size_t t = 0; t < n; ++t) {
        const auto& v = mesh.triangles[t].v;
        const double a = mesh.vertices[v[0]].z, b = mesh.vertices[v[1]].z, c = mesh.vertices[v[2]].z;
        s.zMin[t] = std::min({a, b, c});
        s.zMax[t] = std::max({a, b, c});
        switch (s.kinds[t].kind) {
        case FaceKind::Level:
            s.level.push_back(static_cast<std::uint32_t>(t));
            break;
        case FaceKind::Planar:
            s.offset[t] = static_cast<double>(planarSlack) / kNmPerMm;
            s.clipped.push_back(static_cast<std::uint32_t>(t));
            break;
        case FaceKind::Curved:
            s.offset[t] = -static_cast<double>(curvedMargin) / kNmPerMm;
            s.clipped.push_back(static_cast<std::uint32_t>(t));
            break;
        }
    }
    std::sort(s.clipped.begin(), s.clipped.end(), [&](std::uint32_t a, std::uint32_t b) {
        const double ka = s.zMax[a] - s.offset[a], kb = s.zMax[b] - s.offset[b];
        return ka > kb || (ka == kb && a < b);
    });
    std::sort(s.level.begin(), s.level.end(), [&](std::uint32_t a, std::uint32_t b) {
        return s.kinds[a].level > s.kinds[b].level || (s.kinds[a].level == s.kinds[b].level && a < b);
    });
}

ShadowBuilder::~ShadowBuilder() = default;

Result<geom2d::Regions> ShadowBuilder::lower(Nm h, JobContext& ctx)
{
    State& s = *s_;
    if (s.started && h > s.last) {
        return invalid("The shadow of the part was asked for at a height above the last one");
    }
    s.started = true;
    s.last = h;
    const double hm = static_cast<double>(h) / kNmPerMm;
    Clipper2Lib::Paths64 added;
    std::size_t step = 0;

    const auto keep = [&](Clipper2Lib::Path64 poly) {
        const double area = signedArea2(poly);
        if (area == 0) {
            return;
        }
        if (area < 0) {
            std::reverse(poly.begin(), poly.end());
        }
        added.push_back(std::move(poly));
        ++added_;
    };
    // The part of triangle t at or above its clip height c, projected.
    const auto addClipped = [&](std::uint32_t t, double c) {
        const auto& v = mesh_.triangles[t].v;
        Clipper2Lib::Path64 poly;
        for (int k = 0; k < 3; ++k) {
            const Vec3& a = mesh_.vertices[v[k]];
            const Vec3& b = mesh_.vertices[v[(k + 1) % 3]];
            const bool aIn = a.z >= c, bIn = b.z >= c;
            if (aIn) {
                poly.push_back(toPoint(a.x, a.y));
            }
            if (aIn != bIn) {
                const Vec3& p = lexLess(a, b) ? a : b;
                const Vec3& q = lexLess(a, b) ? b : a;
                const double u = (c - p.z) / (q.z - p.z);
                poly.push_back(toPoint(p.x + u * (q.x - p.x), p.y + u * (q.y - p.y)));
            }
        }
        keep(std::move(poly));
    };

    std::vector<std::uint32_t> stillPartial;
    for (const std::uint32_t t : s.partial) {
        if (++step % 256 == 0) {
            if (auto st = ctx.cancel.check(); !st) {
                return tl::unexpected(st.error());
            }
        }
        const double c = hm + s.offset[t];
        addClipped(t, c);
        if (s.zMin[t] < c) {
            stillPartial.push_back(t);
        }
    }
    while (s.nextClipped < s.clipped.size()) {
        const std::uint32_t t = s.clipped[s.nextClipped];
        const double c = hm + s.offset[t];
        if (!(s.zMax[t] > c)) {
            break;
        }
        ++s.nextClipped;
        if (++step % 256 == 0) {
            if (auto st = ctx.cancel.check(); !st) {
                return tl::unexpected(st.error());
            }
        }
        addClipped(t, c);
        if (s.zMin[t] < c) {
            stillPartial.push_back(t);
        }
    }
    std::sort(stillPartial.begin(), stillPartial.end());
    s.partial = std::move(stillPartial);
    while (s.nextLevel < s.level.size() && s.kinds[s.level[s.nextLevel]].level > h) {
        const std::uint32_t t = s.level[s.nextLevel++];
        const auto& v = mesh_.triangles[t].v;
        Clipper2Lib::Path64 poly;
        for (int k = 0; k < 3; ++k) {
            poly.push_back(toPoint(mesh_.vertices[v[k]].x, mesh_.vertices[v[k]].y));
        }
        keep(std::move(poly));
    }
    if (auto st = ctx.cancel.check(); !st) {
        return tl::unexpected(st.error());
    }
    if (added.empty()) {
        return s.regions; // nothing new: the shadow as it was
    }

    Clipper2Lib::PolyTree64 tree;
    try {
        Clipper2Lib::Clipper64 clipper;
        if (!s.shadow.empty()) {
            clipper.AddSubject(s.shadow);
        }
        clipper.AddSubject(added);
        if (!clipper.Execute(Clipper2Lib::ClipType::Union, Clipper2Lib::FillRule::Positive, tree)) {
            return tl::unexpected(Error{ErrorCode::Internal, "Clipper2 could not unite the part's shadow", {}});
        }
    } catch (const std::exception& e) {
        return tl::unexpected(
            Error{ErrorCode::Internal, std::string("Clipper2 failed on the part's shadow: ") + e.what(), {}});
    }
    Clipper2Lib::Paths64 next;
    geom2d::Regions out;
    std::function<void(const Clipper2Lib::PolyPath64&)> visit = [&](const Clipper2Lib::PolyPath64& node) {
        const Clipper2Lib::Path64& outer = node.Polygon();
        const bool keepOuter = outer.size() >= 3 && signedArea2(outer) != 0;
        geom2d::Region region;
        if (keepOuter) {
            region.outer = toPath(outer, true);
            Clipper2Lib::Path64 o = outer;
            if (signedArea2(o) < 0) {
                std::reverse(o.begin(), o.end());
            }
            next.push_back(std::move(o));
        }
        for (const auto& hole : node) {
            const Clipper2Lib::Path64& hp = hole->Polygon();
            if (keepOuter && hp.size() >= 3 && signedArea2(hp) != 0) {
                region.holes.push_back(toPath(hp, false));
                Clipper2Lib::Path64 hh = hp;
                if (signedArea2(hh) > 0) {
                    std::reverse(hh.begin(), hh.end());
                }
                next.push_back(std::move(hh));
            }
            for (const auto& island : *hole) {
                visit(*island);
            }
        }
        if (keepOuter) {
            out.push_back(std::move(region));
        }
    };
    for (const auto& child : tree) {
        visit(*child);
    }
    s.shadow = std::move(next);
    s.regions = geom2d::canonicalize(std::move(out));
    return s.regions;
}

} // namespace ray::cam::surface3d
