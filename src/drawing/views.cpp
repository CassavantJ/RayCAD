// Making a drawing view's lines (views.h).
#include <ray_drawing/views.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <numbers>
#include <set>

namespace ray::drawing {
namespace {

constexpr double kPi = std::numbers::pi;

double dot(Vec3 a, Vec3 b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 cross(Vec3 a, Vec3 b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3 scaled(double k, Vec3 a)
{
    return {k * a.x, k * a.y, k * a.z};
}
Vec3 plus(Vec3 a, Vec3 b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
Vec3 unit(Vec3 a)
{
    const double n = std::sqrt(dot(a, a));
    return n > 0 ? scaled(1 / n, a) : a;
}

void hashDouble(Hasher& h, double v)
{
    if (v == 0) {
        v = 0;
    }
    h.bytes(std::as_bytes(std::span<const double>(&v, 1)));
}
void hashVec(Hasher& h, Vec3 v)
{
    hashDouble(h, v.x);
    hashDouble(h, v.y);
    hashDouble(h, v.z);
}

// ---------- Clipping to a circle (detail views) ----------
bool inside(Vec2 p, Vec2 c, double r)
{
    return (p.x - c.x) * (p.x - c.x) + (p.y - c.y) * (p.y - c.y) <= r * r;
}

// The parameters in (0, 1) where segment a-b crosses the circle, sorted.
std::vector<double> crossings(Vec2 a, Vec2 b, Vec2 c, double r)
{
    const double dx = b.x - a.x, dy = b.y - a.y;
    const double fx = a.x - c.x, fy = a.y - c.y;
    const double A = dx * dx + dy * dy;
    const double B = 2 * (fx * dx + fy * dy);
    const double C = fx * fx + fy * fy - r * r;
    std::vector<double> out;
    const double disc = B * B - 4 * A * C;
    if (A <= 0 || disc < 0) {
        return out;
    }
    const double s = std::sqrt(disc);
    for (const double t : {(-B - s) / (2 * A), (-B + s) / (2 * A)}) {
        if (t > 0 && t < 1) {
            out.push_back(t);
        }
    }
    return out;
}

// The pieces of a polyline inside the circle.
std::vector<std::vector<Vec2>> clipPolyline(const std::vector<Vec2>& pts, Vec2 c, double r)
{
    std::vector<std::vector<Vec2>> out;
    std::vector<Vec2> cur;
    for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
        const Vec2 a = pts[i], b = pts[i + 1];
        std::vector<double> ts{0};
        for (double t : crossings(a, b, c, r)) {
            ts.push_back(t);
        }
        ts.push_back(1);
        for (std::size_t k = 0; k + 1 < ts.size(); ++k) {
            const double t0 = ts[k], t1 = ts[k + 1];
            const Vec2 p0{a.x + t0 * (b.x - a.x), a.y + t0 * (b.y - a.y)};
            const Vec2 p1{a.x + t1 * (b.x - a.x), a.y + t1 * (b.y - a.y)};
            const Vec2 mid{(p0.x + p1.x) / 2, (p0.y + p1.y) / 2};
            if (inside(mid, c, r)) {
                if (cur.empty()) {
                    cur.push_back(p0);
                }
                cur.push_back(p1);
            } else if (!cur.empty()) {
                out.push_back(std::move(cur));
                cur.clear();
            }
        }
    }
    if (cur.size() >= 2) {
        out.push_back(std::move(cur));
    }
    return out;
}

std::vector<Vec2> arcPoints(const kernel::HlrCurve& c, double tol)
{
    const double a0 = std::atan2(c.pts[0].y - c.centre.y, c.pts[0].x - c.centre.x);
    const double a1 = std::atan2(c.pts[1].y - c.centre.y, c.pts[1].x - c.centre.x);
    double sweep = c.ccw ? a1 - a0 : a0 - a1;
    while (sweep <= 1e-12) {
        sweep += 2 * kPi;
    }
    const double step = 2 * std::acos(std::clamp(1 - tol / std::max(c.radius, 1e-9), -1.0, 1.0));
    const int n = std::clamp(static_cast<int>(std::ceil(sweep / std::max(step, 1e-3))), 2, 720);
    std::vector<Vec2> out;
    for (int i = 0; i <= n; ++i) {
        const double a = a0 + (c.ccw ? 1 : -1) * sweep * i / n;
        out.push_back({c.centre.x + c.radius * std::cos(a), c.centre.y + c.radius * std::sin(a)});
    }
    return out;
}

void clipToCircle(kernel::HlrResult& hlr, Vec2 c, double r)
{
    std::vector<kernel::HlrCurve> kept;
    for (const kernel::HlrCurve& curve : hlr.curves) {
        std::vector<Vec2> pts = curve.kind == kernel::HlrCurve::Kind::Arc ? arcPoints(curve, 0.002) : curve.pts;
        bool all = true;
        for (const Vec2& p : pts) {
            all = all && inside(p, c, r);
        }
        if (all) {
            kept.push_back(curve);
            continue;
        }
        for (auto& piece : clipPolyline(pts, c, r)) {
            kernel::HlrCurve k = curve;
            k.kind = piece.size() == 2 ? kernel::HlrCurve::Kind::Line : kernel::HlrCurve::Kind::Polyline;
            k.pts = std::move(piece);
            kept.push_back(std::move(k));
        }
    }
    hlr.curves = std::move(kept);
    std::vector<kernel::HlrCentreMark> marks;
    for (const auto& m : hlr.marks) {
        if (inside(m.centre, c, r)) {
            marks.push_back(m);
        }
    }
    hlr.marks = std::move(marks);
    std::vector<kernel::HlrCentreLine> axes;
    for (const auto& l : hlr.axes) {
        for (auto& piece : clipPolyline({l.a, l.b}, c, r)) {
            axes.push_back({piece.front(), piece.back(), l.radius, l.body});
        }
    }
    hlr.axes = std::move(axes);
}

// ---------- Sections ----------
Xform frameXform(Vec3 x, Vec3 y, Vec3 z, Vec3 o)
{
    // Maps local (a, b, c) to o + a x + b y + c z (row-major 3x4).
    Xform t{};
    const double m[12] = {x.x, y.x, z.x, o.x, x.y, y.y, z.y, o.y, x.z, y.z, z.z, o.z};
    std::copy(std::begin(m), std::end(m), t.m);
    return t;
}
// The inverse of a rigid frame: model -> local (a, b, c) = ((p - o).x, (p - o).y, (p - o).z).
Xform inverseXform(Vec3 x, Vec3 y, Vec3 z, Vec3 o)
{
    Xform t{};
    const double m[12] = {x.x, x.y, x.z, -dot(x, o), y.x, y.y, y.z, -dot(y, o), z.x, z.y, z.z, -dot(z, o)};
    std::copy(std::begin(m), std::end(m), t.m);
    return t;
}

std::vector<Vec2> loopPoints(const kernel::ProfileLoop& loop)
{
    std::vector<Vec2> out;
    for (const kernel::ProfileCurve& c : loop.curves) {
        if (c.kind == kernel::ProfileCurve::Kind::Line && c.pts.size() >= 2) {
            if (out.empty()) {
                out.push_back(c.pts[0]);
            }
            out.push_back(c.pts[1]);
        } else if (c.kind == kernel::ProfileCurve::Kind::Circle && !c.pts.empty()) {
            const int n = 96;
            for (int i = 0; i <= n; ++i) {
                const double a = 2 * kPi * i / n;
                out.push_back({c.pts[0].x + c.radius * std::cos(a), c.pts[0].y + c.radius * std::sin(a)});
            }
        } else if (c.kind == kernel::ProfileCurve::Kind::Arc && c.pts.size() >= 3) {
            kernel::HlrCurve arc;
            arc.kind = kernel::HlrCurve::Kind::Arc;
            arc.pts = {c.pts[0], c.pts[1]};
            arc.centre = c.pts[2];
            arc.radius = std::hypot(c.pts[0].x - c.pts[2].x, c.pts[0].y - c.pts[2].y);
            arc.ccw = c.ccw;
            auto pts = arcPoints(arc, 0.005);
            if (!out.empty()) {
                pts.erase(pts.begin());
            }
            out.insert(out.end(), pts.begin(), pts.end());
        } else {
            for (std::size_t i = out.empty() ? 0 : 1; i < c.pts.size(); ++i) {
                out.push_back(c.pts[i]);
            }
        }
    }
    return out;
}

// Where a cut body's elements came from (the boolean's history): its edges and vertices on the input's, its cut
// elements named from the input's faces (views.h).
void readHistory(const ViewInput& in, const kernel::OpResult& cut, Vec3 n, CutBody& b)
{
    using kernel::SubId;
    using kernel::SubKind;
    const kernel::Shape& shape = b.shape;
    std::set<SubId> cutFaces;
    std::map<SubId, std::vector<SubId>> faceOrigins, elementOrigins;
    for (const kernel::HistoryEntry& e : cut.history.entries) {
        if (e.relation != kernel::HistoryEntry::Relation::Modified) {
            continue;
        }
        for (const SubId& r : e.results) {
            if (r.kind != e.source.kind) {
                continue;
            }
            if (e.inputIndex == 1) {
                if (r.kind == SubKind::Face) {
                    cutFaces.insert(r);
                }
            } else if (e.inputIndex == 0) {
                if (r.kind == SubKind::Face) {
                    faceOrigins[r].push_back(e.source);
                } else if (r.kind == SubKind::Edge || r.kind == SubKind::Vertex) {
                    b.pieces[e.source].push_back(r);
                    elementOrigins[r].push_back(e.source);
                }
            }
        }
    }
    for (auto& [r, from] : elementOrigins) {
        std::sort(from.begin(), from.end());
        from.erase(std::unique(from.begin(), from.end()), from.end());
        if (from.size() == 1) {
            b.origins.emplace(r, from[0]);
        }
    }
    for (auto& [src, list] : b.pieces) {
        std::sort(list.begin(), list.end());
        list.erase(std::unique(list.begin(), list.end()), list.end());
    }
    // A planar face lying in the plane is a cut face too (one the boolean made of the box's face and the body's).
    for (std::uint32_t f = 0; f < shape.count(SubKind::Face); ++f) {
        const SubId face{SubKind::Face, f};
        auto info = kernel::surfaceInfo(shape, face);
        if (!info || info->type != kernel::SurfaceType::Plane) {
            continue;
        }
        const Vec3 d{info->centroid.x - in.planePoint.x, info->centroid.y - in.planePoint.y,
                     info->centroid.z - in.planePoint.z};
        if (std::abs(dot(d, n)) <= 1e-6 && std::abs(std::abs(dot(unit(info->axis), n)) - 1) <= 1e-9) {
            cutFaces.insert(face);
        }
    }
    // The input face of a cut body's face (none for a cut face, or one made of several).
    const auto originFace = [&](const SubId& f) -> std::optional<SubId> {
        if (cutFaces.count(f) != 0) {
            return std::nullopt;
        }
        const auto it = faceOrigins.find(f);
        if (it == faceOrigins.end()) {
            return std::nullopt;
        }
        std::vector<SubId> from = it->second;
        std::sort(from.begin(), from.end());
        from.erase(std::unique(from.begin(), from.end()), from.end());
        return from.size() == 1 ? std::optional<SubId>(from[0]) : std::nullopt;
    };
    std::set<SubId> onPlane;
    for (const SubId& f : cutFaces) {
        for (const SubKind k : {SubKind::Edge, SubKind::Vertex}) {
            for (const SubId& s : kernel::adjacent(shape, f, k)) {
                onPlane.insert(s);
            }
        }
    }
    // Where each lies in the view, to put siblings in order.
    const Vec3 right = cross(in.frame.dir, in.frame.up);
    const auto viewKey = [&](Vec3 p) {
        return std::pair{std::llround(dot(p, right) * 1e4), std::llround(dot(p, in.frame.up) * 1e4)};
    };
    struct Found {
        CutElement e;
        std::pair<long long, long long> at;
    };
    std::map<std::pair<SubKind, std::vector<SubId>>, std::vector<Found>> groups;
    for (const SubId& s : onPlane) {
        std::set<SubId> faces;
        bool named = true;
        for (const SubId& f : kernel::adjacent(shape, s, SubKind::Face)) {
            if (cutFaces.count(f) != 0) {
                continue;
            }
            const auto o = originFace(f);
            named = named && o.has_value();
            if (o) {
                faces.insert(*o);
            }
        }
        const std::size_t need = s.kind == SubKind::Edge ? 1 : 2;
        if (!named || (s.kind == SubKind::Edge ? faces.size() != 1 : faces.size() < need)) {
            continue;
        }
        Found found;
        found.e.sub = s;
        found.e.faces.assign(faces.begin(), faces.end());
        if (s.kind == SubKind::Vertex) {
            auto p = kernel::vertexPoint(shape, s);
            if (!p) {
                continue;
            }
            found.at = viewKey(*p);
        } else {
            auto c = kernel::curveInfo(shape, s);
            if (!c) {
                continue;
            }
            found.at = viewKey(
                c->type == kernel::CurveType::Circle
                    ? c->center
                    : Vec3{(c->start.x + c->end.x) / 2, (c->start.y + c->end.y) / 2, (c->start.z + c->end.z) / 2});
        }
        groups[{s.kind, found.e.faces}].push_back(std::move(found));
    }
    for (auto& [key, list] : groups) {
        std::sort(list.begin(), list.end(),
                  [](const Found& a, const Found& b) { return a.at != b.at ? a.at < b.at : a.e.sub < b.e.sub; });
        for (std::size_t i = 0; i < list.size(); ++i) {
            CutElement e = std::move(list[i].e);
            e.siblings = static_cast<std::uint32_t>(list.size());
            e.ordinal = list.size() == 1 ? 0 : static_cast<std::uint32_t>(i + 1);
            b.cuts.push_back(std::move(e));
        }
    }
    std::sort(b.cuts.begin(), b.cuts.end(), [](const CutElement& a, const CutElement& c) { return a.sub < c.sub; });
}

Result<SectionCutPtr> makeCut(const ViewInput& in, JobContext& ctx)
{
    const Vec3 n = unit(in.planeNormal);
    if (dot(n, n) < 0.5) {
        return tl::unexpected(Error{ErrorCode::InvalidArgument, "A section needs a cutting plane", {}});
    }
    auto made = std::make_shared<SectionCut>();
    made->key = cutKey(in);
    std::vector<Loop>& hatch = made->hatch;
    // A box on the removed side, larger than every body.
    double size = 1;
    for (const kernel::Shape& s : in.shapes) {
        const Box3 b = kernel::bounds(s);
        size = std::max({size, std::abs(b.min.x), std::abs(b.min.y), std::abs(b.min.z), std::abs(b.max.x),
                         std::abs(b.max.y), std::abs(b.max.z)});
    }
    size = 4 * size + 4 * std::sqrt(dot(in.planePoint, in.planePoint));
    const Vec3 e1 = unit(std::abs(n.z) < 0.9 ? cross({0, 0, 1}, n) : cross({1, 0, 0}, n));
    const Vec3 e2 = cross(n, e1);
    auto box = kernel::makeBox({-size, -size, 0}, {size, size, size});
    if (!box) {
        return tl::unexpected(box.error());
    }
    auto tool = kernel::transformed(*box, frameXform(e1, e2, n, in.planePoint));
    if (!tool) {
        return tl::unexpected(tool.error());
    }
    // The view frame: x right, y up, z towards the eye; the cut faces' loops come out in view coordinates.
    const Vec3 right = cross(in.frame.dir, in.frame.up);
    const Xform viewFrame = inverseXform(right, in.frame.up, scaled(-1, in.frame.dir), {0, 0, 0});
    for (std::uint32_t index = 0; index < in.shapes.size(); ++index) {
        const kernel::Shape& s = in.shapes[index];
        auto cut = kernel::boolean(kernel::BoolOp::Cut, s, tool->shape, ctx);
        if (!cut) {
            if (cut.error().code == ErrorCode::Cancelled) {
                return tl::unexpected(cut.error());
            }
            // The plane misses the body (a no-op cut fails): a body wholly behind the plane is seen beyond the cut,
            // whole; one wholly on the removed side is gone. Its vertices say which side it is on (a body with none,
            // a sphere, by its box's centre).
            double side = 0;
            const std::uint32_t vertices = s.count(kernel::SubKind::Vertex);
            for (std::uint32_t v = 0; v < vertices && std::abs(side) <= 1e-6; ++v) {
                if (auto p = kernel::vertexPoint(s, kernel::SubId{kernel::SubKind::Vertex, v})) {
                    side = dot({p->x - in.planePoint.x, p->y - in.planePoint.y, p->z - in.planePoint.z}, n);
                }
            }
            if (vertices == 0) {
                const Box3 b = kernel::bounds(s);
                side = dot({(b.min.x + b.max.x) / 2 - in.planePoint.x, (b.min.y + b.max.y) / 2 - in.planePoint.y,
                            (b.min.z + b.max.z) / 2 - in.planePoint.z},
                           n);
            }
            if (side < 0) {
                CutBody b;
                b.input = index;
                b.shape = s;
                b.whole = true;
                made->bodies.push_back(std::move(b));
            }
            continue;
        }
        CutBody b;
        b.input = index;
        b.shape = cut->shape;
        readHistory(in, *cut, n, b);
        made->bodies.push_back(std::move(b));
        for (std::uint32_t f = 0; f < cut->shape.count(kernel::SubKind::Face); ++f) {
            const kernel::SubId face{kernel::SubKind::Face, f};
            auto info = kernel::surfaceInfo(cut->shape, face);
            if (!info || info->type != kernel::SurfaceType::Plane) {
                continue;
            }
            const Vec3 d{info->centroid.x - in.planePoint.x, info->centroid.y - in.planePoint.y,
                         info->centroid.z - in.planePoint.z};
            if (std::abs(dot(d, n)) > 1e-6 || std::abs(std::abs(dot(unit(info->axis), n)) - 1) > 1e-9) {
                continue;
            }
            auto loops = kernel::faceLoops(cut->shape, face, viewFrame);
            if (!loops) {
                continue;
            }
            for (const kernel::ProfileLoop& l : loops->loops) {
                hatch.push_back(loopPoints(l));
            }
        }
    }
    return SectionCutPtr(std::move(made));
}

// The last cuts made, newest last.
struct CutCache {
    std::mutex mutex;
    std::vector<SectionCutPtr> cuts;
};
CutCache& cutCache()
{
    static CutCache c;
    return c;
}
constexpr std::size_t kCutCacheSize = 8;

} // namespace

std::vector<kernel::SubId> CutBody::piecesOf(kernel::SubId element) const
{
    if (whole) {
        return {element};
    }
    const auto it = pieces.find(element);
    return it == pieces.end() ? std::vector<kernel::SubId>{} : it->second;
}

std::optional<kernel::SubId> CutBody::originOf(kernel::SubId sub) const
{
    if (whole) {
        return sub;
    }
    if (cutOf(sub) != nullptr) {
        return std::nullopt;
    }
    const auto it = origins.find(sub);
    return it == origins.end() ? std::nullopt : std::optional<kernel::SubId>(it->second);
}

const CutElement* CutBody::cutOf(kernel::SubId sub) const
{
    const auto it = std::lower_bound(cuts.begin(), cuts.end(), sub,
                                     [](const CutElement& e, const kernel::SubId& s) { return e.sub < s; });
    return it != cuts.end() && it->sub == sub ? &*it : nullptr;
}

const CutBody* SectionCut::body(std::uint32_t input) const
{
    for (const CutBody& b : bodies) {
        if (b.input == input) {
            return &b;
        }
    }
    return nullptr;
}

bool sectioned(const ViewInput& in)
{
    return dot(in.planeNormal, in.planeNormal) > 0.5;
}

Hash256 cutKey(const ViewInput& in)
{
    Hasher h;
    const std::string tag = "ray.drawing.cut.v1";
    h.bytes(std::as_bytes(std::span<const char>(tag.data(), tag.size())));
    for (const kernel::Shape& s : in.shapes) {
        const Hash256 c = s.isNull() ? Hash256{} : s.contentHash();
        h.bytes(std::as_bytes(std::span<const std::uint8_t>(c.bytes.data(), c.bytes.size())));
    }
    hashVec(h, in.frame.dir);
    hashVec(h, in.frame.up);
    hashVec(h, in.planePoint);
    hashVec(h, in.planeNormal);
    return h.finish();
}

Result<SectionCutPtr> sectionCut(const ViewInput& in, JobContext& ctx)
{
    if (!sectioned(in)) {
        return tl::unexpected(Error{ErrorCode::InvalidArgument, "The view is not a section", {}});
    }
    const Hash256 key = cutKey(in);
    CutCache& cache = cutCache();
    {
        const std::lock_guard<std::mutex> lock(cache.mutex);
        for (auto it = cache.cuts.begin(); it != cache.cuts.end(); ++it) {
            if ((*it)->key == key) {
                SectionCutPtr found = *it;
                cache.cuts.erase(it);
                cache.cuts.push_back(found);
                return found;
            }
        }
    }
    auto made = makeCut(in, ctx);
    if (!made) {
        return tl::unexpected(made.error());
    }
    const std::lock_guard<std::mutex> lock(cache.mutex);
    cache.cuts.push_back(*made);
    if (cache.cuts.size() > kCutCacheSize) {
        cache.cuts.erase(cache.cuts.begin());
    }
    return *made;
}

naming::TopoName sectionCutName(const ViewId& view, kernel::SubKind kind, std::vector<Hash256> parents,
                                std::uint32_t ordinal, std::uint32_t siblings)
{
    std::sort(parents.begin(), parents.end());
    naming::TopoName n{};
    n.kind = kind;
    n.origin = FeatureId{view.value};
    n.role = kind == kernel::SubKind::Vertex ? "section.vertex" : "section.cut";
    n.parents = std::move(parents);
    n.ordinal = ordinal;
    n.siblingCount = siblings;
    const auto text = [](Hasher& h, const std::string& s) {
        const std::uint64_t size = s.size();
        h.bytes(std::as_bytes(std::span<const std::uint64_t>(&size, 1)));
        h.bytes(std::as_bytes(std::span<const char>(s.data(), s.size())));
    };
    Hasher family;
    text(family, "ray.drawing.section.name.v1");
    const std::uint8_t k = static_cast<std::uint8_t>(kind);
    family.bytes(std::as_bytes(std::span<const std::uint8_t>(&k, 1)));
    family.bytes(
        std::as_bytes(std::span<const std::uint8_t>(n.origin.value.bytes.data(), n.origin.value.bytes.size())));
    text(family, n.role);
    for (const Hash256& p : n.parents) {
        family.bytes(std::as_bytes(std::span<const std::uint8_t>(p.bytes.data(), p.bytes.size())));
    }
    n.family = family.finish();
    Hasher id;
    id.bytes(std::as_bytes(std::span<const std::uint8_t>(n.family.bytes.data(), n.family.bytes.size())));
    const std::uint32_t counts[] = {ordinal, siblings};
    id.bytes(std::as_bytes(std::span<const std::uint32_t>(counts, 2)));
    n.id = id.finish();
    return n;
}

Hash256 ViewInput::key() const
{
    Hasher h;
    const std::string tag = "ray.drawing.view.v1";
    h.bytes(std::as_bytes(std::span<const char>(tag.data(), tag.size())));
    for (const kernel::Shape& s : shapes) {
        const Hash256 c = s.isNull() ? Hash256{} : s.contentHash();
        h.bytes(std::as_bytes(std::span<const std::uint8_t>(c.bytes.data(), c.bytes.size())));
    }
    hashVec(h, frame.dir);
    hashVec(h, frame.up);
    const std::uint8_t flags[] = {static_cast<std::uint8_t>(kind), static_cast<std::uint8_t>(hidden),
                                  static_cast<std::uint8_t>(tangent), static_cast<std::uint8_t>(centres)};
    h.bytes(std::as_bytes(std::span<const std::uint8_t>(flags, 4)));
    hashVec(h, planePoint);
    hashVec(h, planeNormal);
    hashDouble(h, detailCentre.x);
    hashDouble(h, detailCentre.y);
    hashDouble(h, detailRadius);
    return h.finish();
}

Result<Vec2> viewAnchor(const ViewInput& in)
{
    if (in.kind == ViewKind::Detail) {
        return in.detailCentre;
    }
    // The centre of the (uncut) bodies' box, so a section lines up with its parent.
    auto box = kernel::projectedBounds(in.shapes, kernel::HlrView{in.frame.dir, in.frame.up});
    if (!box) {
        return tl::unexpected(box.error());
    }
    if (box->min.x <= box->max.x) {
        return Vec2{(box->min.x + box->max.x) / 2, (box->min.y + box->max.y) / 2};
    }
    return Vec2{};
}

Result<ViewGeometryPtr> makeViewGeometry(const ViewInput& in, JobContext& ctx)
{
    auto out = std::make_shared<ViewGeometry>();
    out->key = in.key();
    const kernel::HlrView hv{in.frame.dir, in.frame.up};
    // The anchor: the centre of the (uncut) bodies' box, so a section lines up with its parent.
    auto box = kernel::projectedBounds(in.shapes, hv);
    if (!box) {
        return tl::unexpected(box.error());
    }
    if (box->min.x <= box->max.x) {
        out->anchor = {(box->min.x + box->max.x) / 2, (box->min.y + box->max.y) / 2};
    }
    std::vector<kernel::Shape> shapes = in.shapes;
    if (in.kind == ViewKind::Section || (in.kind == ViewKind::Detail && sectioned(in))) {
        auto cut = sectionCut(in, ctx);
        if (!cut) {
            return tl::unexpected(cut.error());
        }
        out->cut = *cut;
        out->hatch = (*cut)->hatch;
        shapes.clear();
        for (const CutBody& b : (*cut)->bodies) {
            shapes.push_back(b.shape);
        }
    }
    kernel::HlrOptions options;
    options.hidden = in.hidden;
    options.smooth = in.tangent;
    options.centres = in.centres;
    auto hlr = kernel::projectHidden(shapes, hv, options, ctx);
    if (!hlr) {
        return tl::unexpected(hlr.error());
    }
    out->hlr = std::move(*hlr);
    if (in.kind == ViewKind::Detail) {
        clipToCircle(out->hlr, in.detailCentre, in.detailRadius);
        out->anchor = in.detailCentre;
    }
    return ViewGeometryPtr(std::move(out));
}

SheetInputs sheetInputs(const Sheet& sheet, const std::vector<std::pair<BodyId, kernel::Shape>>& bodyShapes)
{
    SheetInputs out;
    auto frames = viewFrames(sheet);
    for (const View& v : sheet.views) {
        if (!frames) {
            out.errors.emplace(v.id, frames.error());
            continue;
        }
        // A detail view shows its parent's bodies and options; a projected or section view its own options.
        const View* source = &v;
        if (v.kind == ViewKind::Detail && v.parent) {
            if (const View* p = findView(sheet, *v.parent)) {
                source = p;
            }
        }
        ViewInput in;
        in.frame = frames->at(source->id);
        in.kind = v.kind;
        in.hidden = v.showHidden;
        in.tangent = v.showTangent;
        in.centres = v.showCentreLines;
        for (const auto& [id, shape] : bodyShapes) {
            if (source->bodies.empty() ||
                std::find(source->bodies.begin(), source->bodies.end(), id) != source->bodies.end()) {
                in.shapes.push_back(shape);
                in.bodies.push_back(id);
            }
        }
        // A section, and a detail of a section (it shows the section's cut too): the plane and the bodies of the
        // view the section was cut from.
        const View* section = v.kind == ViewKind::Section ? &v : source->kind == ViewKind::Section ? source : nullptr;
        if (section != nullptr) {
            const View* parent = section->parent ? findView(sheet, *section->parent) : nullptr;
            if (parent == nullptr) {
                out.errors.emplace(v.id, Error{ErrorCode::InvalidArgument, "The section has no parent view", {}});
                continue;
            }
            const ViewFrame pf = frames->at(parent->id);
            const Vec3 r = pf.right();
            in.planePoint = plus(scaled(section->cutA.x, r), scaled(section->cutA.y, pf.up));
            in.planeNormal = scaled(-1, in.frame.dir); // the material between the eye and the plane goes
            in.shapes.clear();
            in.bodies.clear();
            for (const auto& [id, shape] : bodyShapes) {
                if (parent->bodies.empty() ||
                    std::find(parent->bodies.begin(), parent->bodies.end(), id) != parent->bodies.end()) {
                    in.shapes.push_back(shape);
                    in.bodies.push_back(id);
                }
            }
        }
        if (v.kind == ViewKind::Detail) {
            in.detailCentre = v.detailCentre;
            in.detailRadius = v.detailRadius;
        }
        out.inputs.emplace(v.id, std::move(in));
    }
    return out;
}

} // namespace ray::drawing
