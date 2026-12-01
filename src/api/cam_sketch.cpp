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

namespace ray::api::cam_sketch {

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

Uuid slotCurveId(const Uuid& slot, int k)
{
    Hasher h;
    h.str("raycad.cam.sketch.slot");
    h.bytes(std::as_bytes(std::span<const std::uint8_t>(slot.bytes.data(), slot.bytes.size())));
    h.i64(k);
    const Hash256 hash = h.finish();
    Uuid out;
    std::copy_n(hash.bytes.begin(), 16, out.bytes.begin());
    out.bytes[6] = static_cast<std::uint8_t>((out.bytes[6] & 0x0f) | 0x40);
    out.bytes[8] = static_cast<std::uint8_t>((out.bytes[8] & 0x3f) | 0x80);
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
