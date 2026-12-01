// Machining sketch curves directly (ray_api/cam_sketch.h, gap B7).
#include <ray_api/cam_sketch.h>
#include <ray_api/sketch_edit.h>

#include <ray/cam.h>
#include <ray/document.h>
#include <ray/sketch.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <span>
#include <string_view>

namespace ray::api::cam_sketch {

namespace {
// An ellipse's frame: centre, unit major axis, radii. Its point at angle t is centre + ex ra cos t + ey rb sin t.
struct EllipseFrame {
    Vec2 c, ex, ey;
    double ra = 0, rb = 0;
    EllipseFrame(Vec2 centre, Vec2 majorEnd, double minorRadius) : c(centre), rb(minorRadius)
    {
        const double ux = majorEnd.x - centre.x, uy = majorEnd.y - centre.y;
        ra = std::sqrt(ux * ux + uy * uy);
        ex = ra > 0 ? Vec2{ux / ra, uy / ra} : Vec2{1, 0};
        ey = Vec2{-ex.y, ex.x};
    }
    bool ok() const { return ra > 1e-9 && rb > 1e-9; }
    Vec2 place(double x, double y) const
    {
        return Vec2{c.x + ex.x * ra * x + ey.x * rb * y, c.y + ex.y * ra * x + ey.y * rb * y};
    }
    double angleOf(Vec2 p) const
    {
        const double dx = p.x - c.x, dy = p.y - c.y;
        return std::atan2((dx * ey.x + dy * ey.y) / rb, (dx * ex.x + dy * ex.y) / ra);
    }
    // The ellipse from angle t0 through `sweep` (counter-clockwise positive) as cubic Bezier pieces of at most
    // 2 pi / kEllipsePieces each: the ellipse's affine image of a circle arc's Bezier (control points 4/3 tan(h / 4)
    // along the tangents), within 1e-7 of the major radius of the ellipse. The first piece starts at `first`, the last
    // ends at `last` (the sketch's own points), neighbours share their ends exactly.
    std::vector<kernel::ProfileCurve> pieces(double t0, double sweep, Vec2 first, Vec2 last) const
    {
        constexpr double kPi = 3.14159265358979323846;
        const double step = 2 * kPi / kEllipsePieces;
        const int n = std::max(1, static_cast<int>(std::ceil(std::abs(sweep) / step - 1e-9)));
        const double h = sweep / n, k = 4.0 / 3.0 * std::tan(h / 4);
        std::vector<kernel::ProfileCurve> out;
        Vec2 from = first;
        for (int i = 0; i < n; ++i) {
            const double ta = t0 + h * i, tb = t0 + h * (i + 1);
            const double ca = std::cos(ta), sa = std::sin(ta), cb = std::cos(tb), sb = std::sin(tb);
            const Vec2 to = i + 1 == n ? last : place(cb, sb);
            out.push_back(
                kernel::ProfileCurve{kernel::ProfileCurve::Kind::Bspline,
                                     {from, place(ca - k * sa, sa + k * ca), place(cb + k * sb, sb - k * cb), to}});
            from = to;
        }
        return out;
    }
};
} // namespace

std::map<Uuid, kernel::ProfileCurve> curvesOf(const sketch::Sketch& model)
{
    std::map<Uuid, Vec2> points;
    for (const sketch::Entity& e : model.entities) {
        if (const auto* p = std::get_if<sketch::Point>(&e.geom))
            points[e.id.value] = p->p;
    }
    const auto at = [&](const SketchEntId& id, bool* ok) {
        const auto it = points.find(id.value);
        if (it == points.end()) {
            *ok = false;
            return Vec2{};
        }
        return it->second;
    };
    std::map<Uuid, kernel::ProfileCurve> out;
    using Kind = kernel::ProfileCurve::Kind;
    for (const sketch::Entity& e : model.entities) {
        if (e.construction)
            continue;
        bool ok = true;
        kernel::ProfileCurve c{};
        if (const auto* l = std::get_if<sketch::Line>(&e.geom)) {
            c.kind = Kind::Line;
            c.pts = {at(l->a, &ok), at(l->b, &ok)};
        } else if (const auto* a = std::get_if<sketch::Arc>(&e.geom)) {
            c.kind = Kind::Arc;
            c.pts = {at(a->start, &ok), at(a->end, &ok), at(a->center, &ok)};
            c.ccw = a->ccw;
        } else if (const auto* r = std::get_if<sketch::Circle>(&e.geom)) {
            c.kind = Kind::Circle;
            c.pts = {at(r->center, &ok)};
            c.radius = r->radius;
        } else if (const auto* s = std::get_if<sketch::Spline>(&e.geom)) {
            c.kind = Kind::Bspline;
            for (const SketchEntId& p : s->controlPoints)
                c.pts.push_back(at(p, &ok));
        } else if (const auto* el = std::get_if<sketch::Ellipse>(&e.geom)) {
            // An ellipse: kEllipsePieces cubic Bezier pieces counter-clockwise from the end of its major axis, under
            // ids derived from the ellipse's (ellipseCurveId).
            const Vec2 centre = at(el->center, &ok), major = at(el->majorEnd, &ok);
            const EllipseFrame f(centre, major, el->minorRadius);
            if (!ok || !f.ok())
                continue;
            constexpr double kPi = 3.14159265358979323846;
            const Vec2 first = f.place(1, 0);
            const auto pieces = f.pieces(0, 2 * kPi, first, first);
            for (std::size_t i = 0; i < pieces.size(); ++i)
                out[ellipseCurveId(e.id.value, static_cast<int>(i))] = pieces[i];
            continue;
        } else if (const auto* ea = std::get_if<sketch::EllipseArc>(&e.geom)) {
            // A part of an ellipse: from its start to its end point, one piece per 2 pi / kEllipsePieces or less of
            // the ellipse's angle, under ids derived from the arc's (ellipseCurveId, k from its start).
            const Vec2 centre = at(ea->center, &ok), major = at(ea->majorEnd, &ok);
            const Vec2 from = at(ea->start, &ok), to = at(ea->end, &ok);
            const EllipseFrame f(centre, major, ea->minorRadius);
            if (!ok || !f.ok())
                continue;
            constexpr double kPi = 3.14159265358979323846;
            const double t0 = f.angleOf(from), t1 = f.angleOf(to);
            double sweep = ea->ccw ? t1 - t0 : t0 - t1;
            while (sweep <= 1e-12)
                sweep += 2 * kPi;
            while (sweep > 2 * kPi)
                sweep -= 2 * kPi;
            const auto pieces = f.pieces(t0, ea->ccw ? sweep : -sweep, from, to);
            for (std::size_t i = 0; i < pieces.size(); ++i)
                out[ellipseCurveId(e.id.value, static_cast<int>(i))] = pieces[i];
            continue;
        } else if (const auto* sl = std::get_if<sketch::Slot>(&e.geom)) {
            // A slot: its two sides and two end half circles, under ids derived from the slot's (slotCurveId).
            const Vec2 pa = at(sl->a, &ok), pb = at(sl->b, &ok);
            const double dx = pb.x - pa.x, dy = pb.y - pa.y, len = std::sqrt(dx * dx + dy * dy);
            if (!ok || !(len > 1e-9) || !(sl->width > 0))
                continue;
            const double half = sl->width / 2, nx = -dy / len * half, ny = dx / len * half;
            const Vec2 aR{pa.x - nx, pa.y - ny}, bR{pb.x - nx, pb.y - ny}, bL{pb.x + nx, pb.y + ny},
                aL{pa.x + nx, pa.y + ny};
            out[slotCurveId(e.id.value, 0)] = kernel::ProfileCurve{Kind::Line, {aR, bR}};
            out[slotCurveId(e.id.value, 1)] = kernel::ProfileCurve{Kind::Arc, {bR, bL, pb}, half, true};
            out[slotCurveId(e.id.value, 2)] = kernel::ProfileCurve{Kind::Line, {bL, aL}};
            out[slotCurveId(e.id.value, 3)] = kernel::ProfileCurve{Kind::Arc, {aL, aR, pa}, half, true};
            continue;
        } else {
            continue; // points (pointsOf)
        }
        if (ok)
            out[e.id.value] = std::move(c);
    }
    return out;
}

namespace {
// A curve id derived from an entity's: the hash of `salt`, its id and k, as a version 4 UUID.
Uuid derivedCurveId(std::string_view salt, const Uuid& from, int k)
{
    Hasher h;
    h.str(salt);
    h.bytes(std::as_bytes(std::span<const std::uint8_t>(from.bytes.data(), from.bytes.size())));
    h.i64(k);
    const Hash256 hash = h.finish();
    Uuid out;
    std::copy_n(hash.bytes.begin(), 16, out.bytes.begin());
    out.bytes[6] = static_cast<std::uint8_t>((out.bytes[6] & 0x0f) | 0x40);
    out.bytes[8] = static_cast<std::uint8_t>((out.bytes[8] & 0x3f) | 0x80);
    return out;
}
} // namespace

Uuid slotCurveId(const Uuid& slot, int k)
{
    return derivedCurveId("raycad.cam.sketch.slot", slot, k);
}

Uuid ellipseCurveId(const Uuid& ellipse, int k)
{
    return derivedCurveId("raycad.cam.sketch.ellipse", ellipse, k);
}

std::map<Uuid, PieceOwner> pieceOwners(const sketch::Sketch& model)
{
    std::map<Uuid, PieceOwner> out;
    for (const sketch::Entity& e : model.entities) {
        const bool arc = std::holds_alternative<sketch::EllipseArc>(e.geom);
        if (!arc && !std::holds_alternative<sketch::Ellipse>(e.geom))
            continue;
        for (int k = 0; k < kEllipsePieces; ++k)
            out[ellipseCurveId(e.id.value, k)] = PieceOwner{e.id.value, !arc};
    }
    return out;
}

std::map<Uuid, Vec2> pointsOf(const sketch::Sketch& model)
{
    std::set<Uuid> used;
    for (const sketch::Entity& e : model.entities) {
        if (const auto* l = std::get_if<sketch::Line>(&e.geom)) {
            used.insert(l->a.value);
            used.insert(l->b.value);
        } else if (const auto* a = std::get_if<sketch::Arc>(&e.geom)) {
            used.insert(a->center.value);
            used.insert(a->start.value);
            used.insert(a->end.value);
        } else if (const auto* c = std::get_if<sketch::Circle>(&e.geom)) {
            used.insert(c->center.value);
        } else if (const auto* s = std::get_if<sketch::Spline>(&e.geom)) {
            for (const SketchEntId& p : s->controlPoints)
                used.insert(p.value);
        } else if (const auto* sl = std::get_if<sketch::Slot>(&e.geom)) {
            used.insert(sl->a.value);
            used.insert(sl->b.value);
        } else if (const auto* el = std::get_if<sketch::Ellipse>(&e.geom)) {
            used.insert(el->center.value); // an ellipse's own points are not places to drill
            used.insert(el->majorEnd.value);
        } else if (const auto* ea = std::get_if<sketch::EllipseArc>(&e.geom)) {
            for (const SketchEntId& p : {ea->center, ea->majorEnd, ea->start, ea->end})
                used.insert(p.value);
        }
    }
    std::map<Uuid, Vec2> out;
    for (const sketch::Entity& e : model.entities) {
        const auto* p = std::get_if<sketch::Point>(&e.geom);
        if (p != nullptr && !e.construction && used.count(e.id.value) == 0)
            out[e.id.value] = p->p;
    }
    return out;
}

std::vector<SketchInfo> sketchesOf(const doc::DocState& state)
{
    std::vector<SketchInfo> out;
    for (const doc::Feature& f : state.features) {
        if (f.type != "sketch" || f.suppressed)
            continue;
        auto model = sketch_edit::modelOf(state, f.id);
        if (!model)
            continue;
        SketchInfo info;
        info.id = f.id;
        info.name = f.name;
        const auto curves = curvesOf(*model);
        const auto points = pointsOf(*model);
        for (const sketch::Entity& e : model->entities) {
            if (curves.count(e.id.value) != 0)
                info.curves.push_back(e.id.value);
            if (std::holds_alternative<sketch::Slot>(e.geom) && !e.construction) {
                for (int k = 0; k < 4; ++k) {
                    if (curves.count(slotCurveId(e.id.value, k)) != 0)
                        info.curves.push_back(slotCurveId(e.id.value, k));
                }
            }
            if ((std::holds_alternative<sketch::Ellipse>(e.geom) ||
                 std::holds_alternative<sketch::EllipseArc>(e.geom)) &&
                !e.construction) {
                for (int k = 0; k < kEllipsePieces; ++k) {
                    if (curves.count(ellipseCurveId(e.id.value, k)) != 0)
                        info.curves.push_back(ellipseCurveId(e.id.value, k));
                }
            }
            if (points.count(e.id.value) != 0)
                info.points.push_back(e.id.value);
        }
        if (!info.curves.empty() || !info.points.empty())
            out.push_back(std::move(info));
    }
    return out;
}

cam::CamSnapshot camSnapshot(const doc::DocStatePtr& state, const doc::BuildResultPtr& build)
{
    cam::CamSnapshot snap = doc::camSnapshot(state, build);
    if (!state || !state->cam)
        return snap;
    std::set<FeatureId> wanted;
    for (const auto& [id, op] : state->cam->operations) {
        for (const cam::SketchChainRef& r : op.sketchGeometry)
            wanted.insert(r.sketch);
    }
    for (const FeatureId& id : wanted) {
        auto model = sketch_edit::modelOf(*state, id);
        auto planeJson = sketch_edit::planeJsonOf(*state, id);
        if (!model || !planeJson)
            continue;
        JobContext ctx;
        auto plane = sketch_edit::resolvePlane(*state, build.get(), *planeJson, ctx);
        if (!plane)
            continue;
        snap.sketches[id] = cam::SketchCurves{*plane, curvesOf(*model), pointsOf(*model)};
    }
    return snap;
}

} // namespace ray::api::cam_sketch
