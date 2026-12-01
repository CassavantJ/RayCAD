// Machining sketch curves directly (ray_api/cam_sketch.h, gap B7).
#include <ray_api/cam_sketch.h>
#include <ray_api/sketch_edit.h>

#include <ray/cam.h>
#include <ray/document.h>
#include <ray/sketch.h>

#include <map>
#include <set>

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
        } else {
            continue; // points, and slots (their curves exist only in a solve)
        }
        if (ok)
            out[e.id.value] = std::move(c);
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
        for (const sketch::Entity& e : model->entities) {
            if (curves.count(e.id.value) != 0)
                info.curves.push_back(e.id.value);
        }
        if (!info.curves.empty())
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
        snap.sketches[id] = cam::SketchCurves{*plane, curvesOf(*model)};
    }
    return snap;
}

} // namespace ray::api::cam_sketch
