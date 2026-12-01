// Dimensions and annotations of 2D drawings: resolving their references, picking projected geometry, making references
// and the annotation commands (ray_api/drawing.h).
#include <ray_api/drawing.h>

#include "json.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numbers>
#include <set>
#include <tuple>

namespace ray::api::drawing {
namespace {

using namespace ray::drawing;

constexpr double kPi = std::numbers::pi;

double dot3(Vec3 a, Vec3 b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 sub3(Vec3 a, Vec3 b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
Vec3 add3(Vec3 a, Vec3 b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
Vec3 mul3(Vec3 a, double k)
{
    return {a.x * k, a.y * k, a.z * k};
}
Vec3 cross3(Vec3 a, Vec3 b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double len3(Vec3 a)
{
    return std::sqrt(dot3(a, a));
}
Vec3 unit3(Vec3 a)
{
    const double n = len3(a);
    return n > 0 ? mul3(a, 1 / n) : a;
}
double len2(Vec2 a)
{
    return std::hypot(a.x, a.y);
}

// Model point -> view coordinates (x along dir x up, y along up), as the hidden-line projection does.
struct Projector {
    Vec3 right, up, dir;
    explicit Projector(const ViewFrame& f) : right(f.right()), up(f.up), dir(f.dir) {}
    Vec2 operator()(Vec3 p) const { return {dot3(p, right), dot3(p, up)}; }
};

// A circle or arc edge in 3D: its points from start to end, and its midpoint.
struct Arc3 {
    std::vector<Vec3> pts;
    Vec3 mid{};
};
Arc3 arcPoints(const kernel::CurveInfo& c)
{
    Arc3 out;
    const Vec3 axis = unit3(c.axis);
    Vec3 e1 = unit3(sub3(c.start, c.center));
    if (len3(e1) < 0.5) {
        e1 = unit3(cross3(axis, std::abs(axis.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0}));
    }
    Vec3 e2 = cross3(axis, e1);
    double sweep = 2 * kPi;
    if (!c.closed) {
        const Vec3 d = sub3(c.end, c.center);
        sweep = std::atan2(dot3(d, e2), dot3(d, e1));
        if (sweep <= 1e-12) {
            sweep += 2 * kPi;
        }
        // The edge runs the other way round the axis when its length says so.
        if (c.radius > 0 && std::abs(c.length - c.radius * sweep) > std::abs(c.length - c.radius * (2 * kPi - sweep))) {
            e2 = mul3(e2, -1);
            sweep = 2 * kPi - sweep;
        }
    }
    const int n = std::clamp(static_cast<int>(std::ceil(sweep / (2 * kPi) * 96)), 8, 96);
    for (int i = 0; i <= n; ++i) {
        const double a = sweep * i / n;
        out.pts.push_back(add3(c.center, add3(mul3(e1, c.radius * std::cos(a)), mul3(e2, c.radius * std::sin(a)))));
    }
    out.mid = add3(c.center, add3(mul3(e1, c.radius * std::cos(sweep / 2)), mul3(e2, c.radius * std::sin(sweep / 2))));
    return out;
}

// A whole edge as seen in the view.
Result<RefGeom> edgeGeom(const kernel::Shape& shape, kernel::SubId edge, const Projector& P)
{
    auto c = kernel::curveInfo(shape, edge);
    if (!c) {
        return tl::unexpected(c.error());
    }
    RefGeom g;
    if (c->type == kernel::CurveType::Line) {
        g.kind = RefGeom::Kind::Line;
        g.a = P(c->start);
        g.b = P(c->end);
        g.pts = {g.a, g.b};
        return g;
    }
    if (c->type == kernel::CurveType::Circle) {
        g.kind = RefGeom::Kind::Circle;
        g.centre = P(c->center);
        g.radius = c->radius;
        g.whole = c->closed;
        g.a = P(c->start);
        g.b = P(c->end);
        const Vec3 axis = unit3(c->axis);
        g.endOn = std::abs(std::abs(dot3(axis, P.dir)) - 1) < 1e-9;
        if (!g.endOn) {
            const Vec3 m = unit3(cross3(axis, P.dir));
            g.major = {dot3(m, P.right), dot3(m, P.up)};
        }
        for (const Vec3& q : arcPoints(*c).pts) {
            g.pts.push_back(P(q));
        }
        return g;
    }
    g.kind = RefGeom::Kind::Curve;
    g.pts = {P(c->start), P(c->end)};
    return g;
}

// One reference's point or edge in the view.
Result<RefGeom> refGeom(const kernel::Shape& shape, kernel::SubId sub, RefPoint point, const Projector& P)
{
    if (sub.kind == kernel::SubKind::Vertex) {
        auto v = kernel::vertexPoint(shape, sub);
        if (!v) {
            return tl::unexpected(v.error());
        }
        RefGeom g;
        g.kind = RefGeom::Kind::Point;
        g.p = P(*v);
        return g;
    }
    if (point == RefPoint::Edge) {
        return edgeGeom(shape, sub, P);
    }
    auto c = kernel::curveInfo(shape, sub);
    if (!c) {
        return tl::unexpected(c.error());
    }
    RefGeom g;
    g.kind = RefGeom::Kind::Point;
    switch (point) {
    case RefPoint::Start:
        g.p = P(c->start);
        return g;
    case RefPoint::End:
        g.p = P(c->end);
        return g;
    case RefPoint::Mid:
        if (c->type == kernel::CurveType::Line) {
            g.p = P(mul3(add3(c->start, c->end), 0.5));
            return g;
        }
        if (c->type == kernel::CurveType::Circle && !c->closed) {
            g.p = P(arcPoints(*c).mid);
            return g;
        }
        return tl::unexpected(Error{ErrorCode::InvalidArgument, "Only a line or an arc has a midpoint", {}});
    case RefPoint::Centre:
        if (c->type == kernel::CurveType::Circle) {
            g.p = P(c->center);
            return g;
        }
        return tl::unexpected(Error{ErrorCode::InvalidArgument, "Only a circle or an arc has a centre", {}});
    case RefPoint::Edge:
        break;
    }
    return edgeGeom(shape, sub, P);
}

const char* stateName(naming::ResolveState s)
{
    switch (s) {
    case naming::ResolveState::Exact:
        return "Exact";
    case naming::ResolveState::Split:
        return "Split";
    case naming::ResolveState::Merged:
        return "Merged";
    case naming::ResolveState::Repaired:
        return "Repaired, not confirmed";
    case naming::ResolveState::Broken:
        return "Broken";
    }
    return "Broken";
}

// ---------- Hole callouts ----------
// A length or angle of the hole's props: a number (mm, radians) or an expression over the parameters.
std::optional<double> valueOf(const json::Value* v, const std::map<std::string, double>& params,
                              doc::Parameter::Kind kind)
{
    if (v == nullptr) {
        return std::nullopt;
    }
    if (v->isNumber()) {
        return v->asNumber();
    }
    if (v->isString()) {
        auto r = doc::evaluate(v->asString(), params, kind);
        if (r) {
            return *r;
        }
    }
    return std::nullopt;
}

// The hole feature that made a face of `edge`, if any.
const doc::Feature* holeFeatureOf(const doc::DocState& state, const doc::BuiltBody& built, kernel::SubId edge)
{
    std::vector<kernel::SubId> faces = kernel::adjacent(built.shape, edge, kernel::SubKind::Face);
    for (const kernel::SubId& f : faces) {
        for (const Hash256& n : built.map.namesOf(f)) {
            const naming::TopoName* rec = built.map.record(n);
            if (rec == nullptr || rec->role.rfind("hole", 0) != 0) {
                continue;
            }
            for (const doc::Feature& feature : state.features) {
                if (feature.id == rec->origin && feature.type == "hole") {
                    return &feature;
                }
            }
        }
    }
    return nullptr;
}

// How many holes the feature made: the distinct axes of its cylindrical faces.
int holeCount(const doc::BuiltBody& built, const FeatureId& feature)
{
    std::set<std::array<long long, 6>> axes;
    for (std::uint32_t i = 0; i < built.shape.count(kernel::SubKind::Face); ++i) {
        const kernel::SubId f{kernel::SubKind::Face, i};
        bool mine = false;
        for (const Hash256& n : built.map.namesOf(f)) {
            const naming::TopoName* rec = built.map.record(n);
            mine = mine || (rec != nullptr && rec->origin == feature && rec->role.rfind("hole", 0) == 0);
        }
        if (!mine) {
            continue;
        }
        auto s = kernel::surfaceInfo(built.shape, f);
        if (!s || s->type != kernel::SurfaceType::Cylinder) {
            continue;
        }
        Vec3 a = unit3(s->axis);
        if (a.x < -1e-9 || (std::abs(a.x) <= 1e-9 && (a.y < -1e-9 || (std::abs(a.y) <= 1e-9 && a.z < 0)))) {
            a = mul3(a, -1);
        }
        const Vec3 o = sub3(s->origin, mul3(a, dot3(s->origin, a))); // the axis's point nearest the origin
        auto q = [](double x) {
            return static_cast<long long>(std::llround(x * 1e3));
        };
        axes.insert({q(o.x), q(o.y), q(o.z), q(a.x * 1e3), q(a.y * 1e3), q(a.z * 1e3)});
    }
    return std::max(1, static_cast<int>(axes.size()));
}

Result<HoleSpec> holeSpec(const doc::DocState& state, const doc::BuiltBody& built, kernel::SubId edge)
{
    auto fail = [](const std::string& why) {
        return tl::unexpected(Error{ErrorCode::InvalidArgument, why, {}});
    };
    const doc::Feature* f = holeFeatureOf(state, built, edge);
    if (f == nullptr) {
        return fail("The edge is not an edge of a hole made by a hole feature");
    }
    auto props = json::parse(f->propsJson);
    if (!props || !props->isObject()) {
        return fail("The hole feature's properties cannot be read");
    }
    std::map<std::string, double> params;
    if (auto p = doc::evaluateParameters(state.parameters)) {
        params = std::move(*p);
    }
    const auto L = doc::Parameter::Kind::Length;
    HoleSpec h;
    const std::string kind = props->stringOr("kind", "simple");
    const std::pair<const char*, HoleSpec::Kind> kinds[] = {{"simple", HoleSpec::Kind::Simple},
                                                            {"tapped", HoleSpec::Kind::Tapped},
                                                            {"counterbore", HoleSpec::Kind::Counterbore},
                                                            {"countersink", HoleSpec::Kind::Countersink},
                                                            {"counterbore_tapped", HoleSpec::Kind::CounterboreTapped},
                                                            {"countersink_tapped", HoleSpec::Kind::CountersinkTapped}};
    bool known = false;
    for (const auto& [n, k] : kinds) {
        if (kind == n) {
            h.kind = k;
            known = true;
        }
    }
    if (!known) {
        return fail("The hole feature's kind '" + kind + "' is not known");
    }
    h.through = props->stringOr("end", "blind") == "through";
    if (!h.through) {
        auto depth = valueOf(props->find("depth"), params, L);
        if (!depth) {
            return fail("The hole's depth cannot be evaluated");
        }
        h.depth = *depth;
    }
    const bool tapped = h.kind == HoleSpec::Kind::Tapped || h.kind == HoleSpec::Kind::CounterboreTapped ||
                        h.kind == HoleSpec::Kind::CountersinkTapped;
    if (tapped) {
        const json::Value* t = props->find("thread");
        if (t == nullptr || !t->isObject()) {
            return fail("The tapped hole has no thread");
        }
        h.thread = t->stringOr("designation", "");
        h.threadClass = t->stringOr("class", "");
        h.inchThread = t->find("tpi") != nullptr;
        auto drill = valueOf(t->find("tapDrill"), params, L);
        if (!drill) {
            return fail("The thread's tap drill cannot be evaluated");
        }
        h.diameter = *drill;
        if (const json::Value* d = t->find("depth")) {
            h.threadDepth = valueOf(d, params, L);
        }
    } else {
        auto d = valueOf(props->find("diameter"), params, L);
        if (!d) {
            return fail("The hole's diameter cannot be evaluated");
        }
        h.diameter = *d;
    }
    if (h.kind == HoleSpec::Kind::Counterbore || h.kind == HoleSpec::Kind::CounterboreTapped) {
        const json::Value* c = props->find("counterbore");
        auto d = c != nullptr ? valueOf(c->find("diameter"), params, L) : std::nullopt;
        auto depth = c != nullptr ? valueOf(c->find("depth"), params, L) : std::nullopt;
        if (!d || !depth) {
            return fail("The counterbore's size cannot be evaluated");
        }
        h.counterboreDiameter = *d;
        h.counterboreDepth = *depth;
    }
    if (h.kind == HoleSpec::Kind::Countersink || h.kind == HoleSpec::Kind::CountersinkTapped) {
        const json::Value* c = props->find("countersink");
        auto d = c != nullptr ? valueOf(c->find("diameter"), params, L) : std::nullopt;
        if (!d) {
            return fail("The countersink's size cannot be evaluated");
        }
        h.countersinkDiameter = *d;
        const json::Value* angle = c->find("angle");
        h.countersinkAngle =
            angle != nullptr ? valueOf(angle, params, doc::Parameter::Kind::Angle).value_or(kPi / 2) : kPi / 2;
    }
    h.count = holeCount(built, f->id);
    return h;
}

// ---------- Commands ----------
// The stored JSON of one annotation (src/doc's form, through a drawing holding only it).
std::string annotationJson(const Annotation& a)
{
    Drawing d;
    d.id = DrawingId{a.id.value};
    d.name = "a";
    Sheet s;
    s.id = SheetId{a.id.value};
    s.annotations.push_back(a);
    d.sheets.push_back(std::move(s));
    auto v = json::parse(doc::drawingToJson(d));
    if (v) {
        if (const json::Value* sheets = v->find("sheets"); sheets != nullptr && sheets->isArray()) {
            if (const json::Value* list = sheets->asArray()[0].find("annotations");
                list != nullptr && list->isArray()) {
                return json::write(list->asArray()[0]);
            }
        }
    }
    return "{}";
}

std::string quoted(const Uuid& u)
{
    return "\"" + u.toString() + "\"";
}

} // namespace

Result<ResolvedAnnotations> resolveAnnotations(const doc::DocState& state, const doc::BuildResult& build,
                                               const Drawing& d, std::size_t sheetIndex, const CancelToken* cancel)
{
    if (sheetIndex >= d.sheets.size()) {
        return tl::unexpected(Error{ErrorCode::NotFound, "The drawing has no such sheet", {}});
    }
    const Sheet& sheet = d.sheets[sheetIndex];
    ResolvedAnnotations out;
    if (sheet.annotations.empty()) {
        return out;
    }
    const auto frames = viewFrames(sheet);
    const SheetInputs inputs = sheetInputs(state, build, d, sheetIndex);
    std::vector<naming::ResolverBody> bodies;
    for (const auto& [id, built] : build.bodies) {
        if (!built.shape.isNull()) {
            bodies.push_back(naming::ResolverBody{id, built.map, built.shape});
        }
    }
    const std::unique_ptr<naming::IResolver> resolver = naming::makeResolver(std::move(bodies));
    if (!resolver) {
        return tl::unexpected(Error{ErrorCode::Internal, "Out of memory", {}});
    }
    std::map<ViewId, Vec2> anchors;
    for (const Annotation& a : sheet.annotations) {
        ResolvedAnnotation r;
        auto broken = [&](std::string why) {
            r.status = AnnotationStatus::Broken;
            r.reason = std::move(why);
        };
        const View* view = findView(sheet, a.view);
        if (view == nullptr) {
            broken("Its view is gone");
        } else if (!frames || frames->count(a.view) == 0) {
            broken(frames ? "Its view has no direction" : frames.error().message);
        }
        if (r.status != AnnotationStatus::Broken) {
            const Projector P(frames->at(a.view));
            for (std::size_t i = 0; i < a.refs.size(); ++i) {
                const GeomRef& g = a.refs[i];
                RefGeom geo;
                if (!g.topo) {
                    geo.kind = RefGeom::Kind::Free;
                    geo.p = g.free;
                    r.refs.push_back(geo);
                    continue;
                }
                const std::string which = "Reference " + std::to_string(i + 1) + ": ";
                const auto body = build.bodies.find(g.topo->body);
                if (body == build.bodies.end() || body->second.shape.isNull()) {
                    broken(which + "the body it is on is not built");
                    r.refs.push_back(geo);
                    continue;
                }
                naming::Resolved res;
                if (cancel != nullptr) {
                    auto rr = resolver->resolve(*g.topo, *cancel);
                    if (!rr) {
                        return tl::unexpected(rr.error());
                    }
                    res = std::move(*rr);
                } else {
                    res = resolver->resolve(*g.topo);
                }
                if (!res.postableWithoutReview() || res.elements.size() != 1) {
                    std::string why = which + "the " + (g.topo->kind == kernel::SubKind::Vertex ? "vertex" : "edge") +
                                      " resolves " + stateName(res.state);
                    if (res.state == naming::ResolveState::Exact) {
                        why += " to " + std::to_string(res.elements.size()) + " elements";
                    }
                    if (!res.reason.empty()) {
                        why += ": " + res.reason;
                    }
                    broken(why);
                    r.refs.push_back(geo);
                    continue;
                }
                auto made = refGeom(body->second.shape, res.elements[0], g.point, P);
                if (!made) {
                    broken(which + made.error().message);
                    r.refs.push_back(geo);
                    continue;
                }
                r.refs.push_back(std::move(*made));
                if (a.kind == AnnotationKind::HoleCallout && i == 0 && r.status != AnnotationStatus::Broken) {
                    auto h = holeSpec(state, body->second, res.elements[0]);
                    if (!h) {
                        broken(which + h.error().message);
                    } else {
                        r.hole = *h;
                    }
                }
            }
        }
        if (r.status != AnnotationStatus::Broken) {
            // The text position in view coordinates: the view's anchor for the current model, as its lines will have.
            Vec2 anchor{};
            if (auto it = anchors.find(a.view); it != anchors.end()) {
                anchor = it->second;
            } else if (auto in = inputs.inputs.find(a.view); in != inputs.inputs.end()) {
                if (auto an = viewAnchor(in->second)) {
                    anchor = *an;
                }
                anchors[a.view] = anchor;
            }
            const double scale = viewScale(sheet, *view).value();
            const Vec2 textAt{anchor.x + a.textPos.x / scale, anchor.y + a.textPos.y / scale};
            auto values = measureAnnotation(a, r.refs, textAt);
            if (!values) {
                broken(values.error().message);
            } else {
                r.values = std::move(*values);
                r.status = AnnotationStatus::Ok;
            }
        }
        r.text = annotationText(a, r, d.style, d.units);
        out.emplace(a.id, std::move(r));
    }
    return out;
}

std::vector<PickCandidate> pickGeometry(const doc::DocState& state, const doc::BuildResult& build, const Drawing& d,
                                        std::size_t sheetIndex, const SheetGraphics& graphics,
                                        const ray::drawing::SheetState& sheetState, Vec2 at, double tol,
                                        std::optional<ViewId> only)
{
    std::vector<PickCandidate> out;
    if (sheetIndex >= d.sheets.size() || !(tol >= 0)) {
        return out;
    }
    const Sheet& sheet = d.sheets[sheetIndex];
    const SheetInputs inputs = sheetInputs(state, build, d, sheetIndex);
    std::map<std::tuple<ViewId, BodyId, kernel::SubId, RefPoint>, std::size_t> seen;
    auto offer = [&](PickCandidate c) {
        if (c.distance > tol) {
            return;
        }
        const auto key = std::make_tuple(c.view, c.body, c.sub, c.point);
        if (auto it = seen.find(key); it != seen.end()) {
            if (out[it->second].distance > c.distance) {
                out[it->second] = c;
            }
            return;
        }
        seen.emplace(key, out.size());
        out.push_back(std::move(c));
    };
    for (const PlacedView& pv : graphics.views) {
        if (only && pv.id != *only) {
            continue;
        }
        const View* view = findView(sheet, pv.id);
        const auto geo = sheetState.geometry.find(pv.id);
        const auto in = inputs.inputs.find(pv.id);
        if (view == nullptr || view->kind == ViewKind::Section || geo == sheetState.geometry.end() || !geo->second ||
            in == inputs.inputs.end() || geo->second->key != in->second.key()) {
            continue;
        }
        if (pv.box.min.x > pv.box.max.x || at.x < pv.box.min.x - tol || at.x > pv.box.max.x + tol ||
            at.y < pv.box.min.y - tol || at.y > pv.box.max.y + tol) {
            continue;
        }
        const Projector P(in->second.frame);
        auto toSheet = [&](Vec2 v) {
            return Vec2{pv.position.x + pv.scale * (v.x - pv.anchor.x), pv.position.y + pv.scale * (v.y - pv.anchor.y)};
        };
        auto dist = [&](Vec2 p) {
            return len2({p.x - at.x, p.y - at.y});
        };
        for (const kernel::HlrCurve& c : geo->second->hlr.curves) {
            if (!c.edge || c.body >= in->second.shapes.size() || c.body >= in->second.bodies.size()) {
                continue;
            }
            if ((!c.visible && !view->showHidden) || (c.cls == kernel::HlrClass::Smooth && !view->showTangent)) {
                continue;
            }
            const kernel::Shape& shape = in->second.shapes[c.body];
            const BodyId body = in->second.bodies[c.body];
            auto whole = edgeGeom(shape, *c.edge, P);
            if (!whole) {
                continue;
            }
            PickCandidate base;
            base.view = pv.id;
            base.body = body;
            base.sub = *c.edge;
            // The edge as drawn (a detail view's piece), nearest point.
            std::vector<Vec2> drawn;
            if (c.kind == kernel::HlrCurve::Kind::Arc) {
                const double a0 = std::atan2(c.pts[0].y - c.centre.y, c.pts[0].x - c.centre.x);
                const double a1 = std::atan2(c.pts[1].y - c.centre.y, c.pts[1].x - c.centre.x);
                double sweep = c.ccw ? a1 - a0 : a0 - a1;
                while (sweep <= 1e-12) {
                    sweep += 2 * kPi;
                }
                for (int i = 0; i <= 64; ++i) {
                    const double t = a0 + (c.ccw ? 1 : -1) * sweep * i / 64;
                    drawn.push_back(
                        toSheet({c.centre.x + c.radius * std::cos(t), c.centre.y + c.radius * std::sin(t)}));
                }
            } else {
                for (const Vec2& q : c.pts) {
                    drawn.push_back(toSheet(q));
                }
            }
            Vec2 nearest = drawn.empty() ? at : drawn[0];
            for (std::size_t i = 0; i + 1 < drawn.size(); ++i) {
                const Vec2 a = drawn[i], b = drawn[i + 1];
                const Vec2 ab{b.x - a.x, b.y - a.y};
                const double l2 = ab.x * ab.x + ab.y * ab.y;
                const double t = l2 > 0 ? std::clamp(((at.x - a.x) * ab.x + (at.y - a.y) * ab.y) / l2, 0.0, 1.0) : 0;
                const Vec2 q{a.x + t * ab.x, a.y + t * ab.y};
                if (dist(q) < dist(nearest)) {
                    nearest = q;
                }
            }
            PickCandidate e = base;
            e.point = RefPoint::Edge;
            e.at = nearest;
            e.distance = dist(nearest);
            switch (whole->kind) {
            case RefGeom::Kind::Line:
                e.shape = PickCandidate::Shape::Line;
                e.a = toSheet(whole->a);
                e.b = toSheet(whole->b);
                break;
            case RefGeom::Kind::Circle:
                e.shape = whole->whole ? PickCandidate::Shape::Circle : PickCandidate::Shape::Arc;
                e.centre = toSheet(whole->centre);
                e.radius = whole->radius * pv.scale;
                break;
            default:
                e.shape = PickCandidate::Shape::Curve;
                break;
            }
            offer(e);
            // The edge's vertices.
            for (const kernel::SubId& v : kernel::adjacent(shape, *c.edge, kernel::SubKind::Vertex)) {
                auto p = kernel::vertexPoint(shape, v);
                if (!p) {
                    continue;
                }
                PickCandidate x = base;
                x.sub = v;
                x.point = RefPoint::Edge;
                x.shape = PickCandidate::Shape::Point;
                x.at = toSheet(P(*p));
                x.distance = dist(x.at);
                offer(x);
            }
            // Its midpoint (a line or an arc) and centre (a circle or an arc).
            if (whole->kind == RefGeom::Kind::Line || (whole->kind == RefGeom::Kind::Circle && !whole->whole)) {
                if (auto m = refGeom(shape, *c.edge, RefPoint::Mid, P)) {
                    PickCandidate x = base;
                    x.point = RefPoint::Mid;
                    x.shape = PickCandidate::Shape::Point;
                    x.at = toSheet(m->p);
                    x.distance = dist(x.at);
                    offer(x);
                }
            }
            if (whole->kind == RefGeom::Kind::Circle) {
                PickCandidate x = base;
                x.point = RefPoint::Centre;
                x.shape = PickCandidate::Shape::Point;
                x.at = toSheet(whole->centre);
                x.centre = x.at;
                x.radius = whole->radius * pv.scale;
                x.distance = dist(x.at);
                offer(x);
            }
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const PickCandidate& a, const PickCandidate& b) {
        const bool pa = a.shape == PickCandidate::Shape::Point, pb = b.shape == PickCandidate::Shape::Point;
        if (pa != pb) {
            return pa;
        }
        return a.distance < b.distance;
    });
    return out;
}

Result<GeomRef> makeReference(const doc::BuildResult& build, const PickCandidate& c)
{
    const auto body = build.bodies.find(c.body);
    if (body == build.bodies.end() || body->second.shape.isNull()) {
        return tl::unexpected(Error{ErrorCode::NotFound, "The body is not built", {}});
    }
    if (c.sub.kind != kernel::SubKind::Edge && c.sub.kind != kernel::SubKind::Vertex) {
        return tl::unexpected(Error{ErrorCode::InvalidArgument, "Only an edge or a vertex can be referenced", {}});
    }
    auto resolver = naming::makeResolver({naming::ResolverBody{c.body, body->second.map, body->second.shape}});
    if (!resolver) {
        return tl::unexpected(Error{ErrorCode::Internal, "Out of memory", {}});
    }
    GeomRef g;
    g.topo = resolver->makeRef(c.body, c.sub);
    if (g.topo->names.empty()) {
        return tl::unexpected(Error{
            ErrorCode::InvalidArgument, "That element has no persistent name, so it could not be found again", {}});
    }
    g.point = c.sub.kind == kernel::SubKind::Vertex ? RefPoint::Edge : c.point;
    return g;
}

Result<Vec2> textPosition(const SheetGraphics& graphics, const ViewId& view, Vec2 sheetPoint)
{
    for (const PlacedView& pv : graphics.views) {
        if (pv.id == view) {
            return Vec2{sheetPoint.x - pv.position.x, sheetPoint.y - pv.position.y};
        }
    }
    return tl::unexpected(Error{ErrorCode::NotFound, "The sheet has no such view", {}});
}

Result<GeomRef> freeReference(const SheetGraphics& graphics, const ViewId& view, Vec2 sheetPoint)
{
    auto p = textPosition(graphics, view, sheetPoint);
    if (!p) {
        return tl::unexpected(p.error());
    }
    GeomRef g;
    g.free = *p;
    return g;
}

std::optional<DimensionSuggestion> suggestDimension(const std::vector<PickCandidate>& picks, Vec2 textAt)
{
    using Shape = PickCandidate::Shape;
    auto lineDir = [](Vec2 a, Vec2 b) {
        const double dx = std::abs(b.x - a.x), dy = std::abs(b.y - a.y);
        const double l = std::max(std::hypot(dx, dy), 1e-12);
        if (dy <= 1e-6 * l) {
            return LinearDir::Horizontal;
        }
        if (dx <= 1e-6 * l) {
            return LinearDir::Vertical;
        }
        return LinearDir::Aligned;
    };
    if (picks.size() == 1) {
        const PickCandidate& p = picks[0];
        switch (p.shape) {
        case Shape::Circle:
            return DimensionSuggestion{AnnotationKind::Diameter, LinearDir::Horizontal};
        case Shape::Arc:
            return DimensionSuggestion{AnnotationKind::Radius, LinearDir::Horizontal};
        case Shape::Line:
            return DimensionSuggestion{AnnotationKind::Linear, lineDir(p.a, p.b)};
        default:
            return std::nullopt;
        }
    }
    if (picks.size() != 2) {
        return std::nullopt;
    }
    const PickCandidate &p = picks[0], &q = picks[1];
    if (p.shape == Shape::Line && q.shape == Shape::Line) {
        const Vec2 d1{p.b.x - p.a.x, p.b.y - p.a.y}, d2{q.b.x - q.a.x, q.b.y - q.a.y};
        const double c = d1.x * d2.y - d1.y * d2.x;
        if (std::abs(c) > 1e-6 * len2(d1) * len2(d2)) {
            return DimensionSuggestion{AnnotationKind::Angular, LinearDir::Horizontal};
        }
    }
    if (p.shape == Shape::Curve || q.shape == Shape::Curve) {
        return std::nullopt;
    }
    auto pointOf = [&](const PickCandidate& c) {
        return c.shape == Shape::Circle || c.shape == Shape::Arc ? c.centre : c.at;
    };
    const Vec2 a = pointOf(p), b = pointOf(q);
    if (p.shape == Shape::Line && q.shape == Shape::Line) {
        // Parallel lines: square to them when they lie square to an axis, else aligned.
        const LinearDir d = lineDir(p.a, p.b);
        if (d == LinearDir::Vertical) {
            return DimensionSuggestion{AnnotationKind::Linear, LinearDir::Horizontal};
        }
        if (d == LinearDir::Horizontal) {
            return DimensionSuggestion{AnnotationKind::Linear, LinearDir::Vertical};
        }
        return DimensionSuggestion{AnnotationKind::Linear, LinearDir::Aligned};
    }
    const bool overX = textAt.x >= std::min(a.x, b.x) && textAt.x <= std::max(a.x, b.x);
    const bool besideY = textAt.y >= std::min(a.y, b.y) && textAt.y <= std::max(a.y, b.y);
    if (overX && !besideY) {
        return DimensionSuggestion{AnnotationKind::Linear, LinearDir::Horizontal};
    }
    if (besideY && !overX) {
        return DimensionSuggestion{AnnotationKind::Linear, LinearDir::Vertical};
    }
    if (overX && besideY) {
        // Between them: across the larger spread.
        return DimensionSuggestion{AnnotationKind::Linear, std::abs(b.x - a.x) >= std::abs(b.y - a.y)
                                                               ? LinearDir::Horizontal
                                                               : LinearDir::Vertical};
    }
    return DimensionSuggestion{AnnotationKind::Linear, LinearDir::Aligned};
}

doc::Command annotationAddCommand(const DrawingId& drawing, const SheetId& sheet, const Annotation& a,
                                  const std::string& label)
{
    return doc::Command{"drawing.annotation.add",
                        R"({"annotation":)" + annotationJson(a) + R"(,"drawing":)" + quoted(drawing.value) +
                            R"(,"sheet":)" + quoted(sheet.value) + "}",
                        label};
}

doc::Command annotationEditCommand(const DrawingId& drawing, const Annotation& a, const std::string& label)
{
    return doc::Command{"drawing.annotation.edit",
                        R"({"annotation":)" + annotationJson(a) + R"(,"drawing":)" + quoted(drawing.value) + "}",
                        label};
}

doc::Command annotationRemoveCommand(const DrawingId& drawing, const std::vector<AnnotationId>& ids,
                                     const std::string& label)
{
    std::string list;
    for (const AnnotationId& id : ids) {
        list += (list.empty() ? "" : ",") + quoted(id.value);
    }
    return doc::Command{"drawing.annotation.remove",
                        R"({"drawing":)" + quoted(drawing.value) + R"(,"ids":[)" + list + "]}", label};
}

doc::Command annotationMoveCommand(const DrawingId& drawing, const AnnotationId& id, Vec2 textPos,
                                   const std::string& label)
{
    json::Value pos = json::Value::array({json::Value::number(textPos.x), json::Value::number(textPos.y)});
    return doc::Command{"drawing.annotation.move",
                        R"({"drawing":)" + quoted(drawing.value) + R"(,"id":)" + quoted(id.value) + R"(,"position":)" +
                            json::write(pos) + "}",
                        label};
}

doc::Command annotationRememberCommand(const DrawingId& drawing,
                                       const std::vector<std::pair<AnnotationId, std::vector<std::string>>>& values,
                                       const std::string& label)
{
    json::Value list = json::Value::array();
    for (const auto& [id, text] : values) {
        json::Value lines = json::Value::array();
        for (const std::string& t : text) {
            lines.push(json::Value::string(t));
        }
        list.push(json::Value::object({{"id", json::Value::string(id.value.toString())}, {"text", std::move(lines)}}));
    }
    return doc::Command{"drawing.annotation.remember",
                        R"({"drawing":)" + quoted(drawing.value) + R"(,"values":)" + json::write(list) + "}", label};
}

} // namespace ray::api::drawing
