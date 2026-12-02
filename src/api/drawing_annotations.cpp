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
#include <variant>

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

// The hole feature that made one of `faces` (an edge's faces, or the faces a section's cut edge was cut from), if any.
const doc::Feature* holeFeatureOf(const doc::DocState& state, const doc::BuiltBody& built,
                                  const std::vector<kernel::SubId>& faces)
{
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

Result<HoleSpec> holeSpec(const doc::DocState& state, const doc::BuiltBody& built,
                          const std::vector<kernel::SubId>& faces)
{
    auto fail = [](const std::string& why) {
        return tl::unexpected(Error{ErrorCode::InvalidArgument, why, {}});
    };
    const doc::Feature* f = holeFeatureOf(state, built, faces);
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

// A resolver over every built body of the build.
std::unique_ptr<naming::IResolver> buildResolver(const doc::BuildResult& build)
{
    std::vector<naming::ResolverBody> bodies;
    for (const auto& [id, built] : build.bodies) {
        if (!built.shape.isNull()) {
            bodies.push_back(naming::ResolverBody{id, built.map, built.shape});
        }
    }
    return naming::makeResolver(std::move(bodies));
}

// An auxiliary view's reference edge found in the build and seen in its parent's frame `pf`: its ends, in the order
// that keeps the direction it had (`was`: the stored ends), so the view keeps looking from the same side; else why
// it cannot be found (the words after "Its edge").
struct EdgeSeen {
    std::optional<std::pair<Vec2, Vec2>> ends;
    std::string why;
};
Result<EdgeSeen> seeEdge(naming::IResolver& resolver, const doc::BuildResult& build, const naming::TopoRef& ref,
                         const ViewFrame& pf, Vec2 wasA, Vec2 wasB, const CancelToken* cancel)
{
    EdgeSeen out;
    naming::Resolved res;
    if (cancel != nullptr) {
        auto rr = resolver.resolve(ref, *cancel);
        if (!rr) {
            return tl::unexpected(rr.error());
        }
        res = std::move(*rr);
    } else {
        res = resolver.resolve(ref);
    }
    if (!res.postableWithoutReview() || res.elements.size() != 1) {
        out.why = std::string("resolves ") + stateName(res.state);
        if (res.state == naming::ResolveState::Exact) {
            out.why += " to " + std::to_string(res.elements.size()) + " elements";
        }
        if (!res.reason.empty()) {
            out.why += ": " + res.reason;
        }
        return out;
    }
    const auto body = build.bodies.find(ref.body);
    if (body == build.bodies.end() || body->second.shape.isNull()) {
        out.why = "is on a body that is not built";
        return out;
    }
    auto c = kernel::curveInfo(body->second.shape, res.elements[0]);
    if (!c) {
        out.why = "cannot be read: " + c.error().message;
        return out;
    }
    if (c->type != kernel::CurveType::Line) {
        out.why = "is no longer straight";
        return out;
    }
    const Projector P(pf);
    Vec2 a = P(c->start), b = P(c->end);
    if (len2({b.x - a.x, b.y - a.y}) < 1e-6) {
        out.why = "is seen end on in the parent view";
        return out;
    }
    if ((b.x - a.x) * (wasB.x - wasA.x) + (b.y - a.y) * (wasB.y - wasA.y) < 0) {
        std::swap(a, b);
    }
    out.ends = std::pair{a, b};
    return out;
}

// The auxiliary views of `sheet` with a reference edge, parents before children (an auxiliary view of an auxiliary
// view is seen in its parent's new frame).
std::vector<std::size_t> auxiliaryOrder(const Sheet& sheet)
{
    std::vector<std::size_t> out;
    std::set<ViewId> done;
    for (bool grew = true; grew;) {
        grew = false;
        for (std::size_t i = 0; i < sheet.views.size(); ++i) {
            const View& v = sheet.views[i];
            if (v.kind != ViewKind::Auxiliary || !v.edgeRef || done.count(v.id) != 0) {
                continue;
            }
            // Waits while an auxiliary ancestor with an edge to follow is still to do.
            bool ready = true;
            for (const View* p = v.parent ? findView(sheet, *v.parent) : nullptr; p != nullptr && ready;
                 p = p->parent ? findView(sheet, *p->parent) : nullptr) {
                ready = !(p->kind == ViewKind::Auxiliary && p->edgeRef && done.count(p->id) == 0);
                if (p->id == v.id) {
                    break; // a cycle (viewFrames refuses it)
                }
            }
            if (ready) {
                done.insert(v.id);
                out.push_back(i);
                grew = true;
            }
        }
    }
    return out;
}

// The auxiliary views of a sheet whose edges moved with the model: their new ends (the sheet is updated with them),
// and the views whose edge cannot be found, with why.
struct FollowedEdges {
    std::vector<std::pair<ViewId, std::pair<Vec2, Vec2>>> moved;
    std::map<ViewId, std::string> broken;
};
Result<FollowedEdges> followEdges(Sheet& sheet, const doc::BuildResult& build, naming::IResolver& resolver,
                                  const CancelToken* cancel)
{
    FollowedEdges out;
    for (const std::size_t i : auxiliaryOrder(sheet)) {
        View& v = sheet.views[i];
        auto frames = viewFrames(sheet);
        if (!frames || !v.parent || frames->count(*v.parent) == 0) {
            out.broken[v.id] = frames ? "Its parent view has no direction" : frames.error().message;
            continue;
        }
        auto seen = seeEdge(resolver, build, *v.edgeRef, frames->at(*v.parent), v.edgeA, v.edgeB, cancel);
        if (!seen) {
            return tl::unexpected(seen.error());
        }
        if (!seen->ends) {
            out.broken[v.id] = "Its edge " + seen->why + "; the view keeps the direction it had";
            continue;
        }
        const auto [a, b] = *seen->ends;
        if (len2({a.x - v.edgeA.x, a.y - v.edgeA.y}) > 1e-9 || len2({b.x - v.edgeB.x, b.y - v.edgeB.y}) > 1e-9) {
            v.edgeA = a;
            v.edgeB = b;
            out.moved.emplace_back(v.id, std::pair{a, b});
        }
    }
    return out;
}

} // namespace

std::map<ViewId, std::string> brokenViewReferences(const doc::BuildResult& build, const Drawing& d,
                                                   std::size_t sheetIndex)
{
    if (sheetIndex >= d.sheets.size()) {
        return {};
    }
    Sheet sheet = d.sheets[sheetIndex];
    if (auxiliaryOrder(sheet).empty()) {
        return {};
    }
    const std::unique_ptr<naming::IResolver> resolver = buildResolver(build);
    if (!resolver) {
        return {};
    }
    auto followed = followEdges(sheet, build, *resolver, nullptr);
    return followed ? followed->broken : std::map<ViewId, std::string>{};
}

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
    // The cut of each sectioned view (made once per view, shared with its lines through sectionCut's cache).
    std::map<ViewId, Result<SectionCutPtr>> cuts;
    JobContext jobContext;
    if (cancel != nullptr) {
        jobContext.cancel = *cancel;
    }
    // A reference's model element, resolved: one element of the body, else why not (the words after "the edge").
    const auto resolveOne = [&](const naming::TopoRef& ref) -> Result<std::variant<kernel::SubId, std::string>> {
        naming::Resolved res;
        if (cancel != nullptr) {
            auto rr = resolver->resolve(ref, *cancel);
            if (!rr) {
                return tl::unexpected(rr.error());
            }
            res = std::move(*rr);
        } else {
            res = resolver->resolve(ref);
        }
        if (!res.postableWithoutReview() || res.elements.size() != 1) {
            std::string why = std::string("resolves ") + stateName(res.state);
            if (res.state == naming::ResolveState::Exact) {
                why += " to " + std::to_string(res.elements.size()) + " elements";
            }
            if (!res.reason.empty()) {
                why += ": " + res.reason;
            }
            return why;
        }
        return res.elements[0];
    };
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
        // The view's cut, when it is sectioned (null otherwise), and its input.
        const auto input = inputs.inputs.find(a.view);
        SectionCutPtr cut;
        if (r.status != AnnotationStatus::Broken && input != inputs.inputs.end() && sectioned(input->second)) {
            auto it = cuts.find(a.view);
            if (it == cuts.end()) {
                it = cuts.emplace(a.view, sectionCut(input->second, jobContext)).first;
            }
            if (!it->second) {
                if (it->second.error().code == ErrorCode::Cancelled) {
                    return tl::unexpected(it->second.error());
                }
                broken("Its section could not be cut: " + it->second.error().message);
            } else {
                cut = *it->second;
            }
        }
        // The cut body of `body` in the view's section.
        const auto cutBodyOf = [&](const BodyId& body) -> const CutBody* {
            const std::vector<BodyId>& ids = input->second.bodies;
            const auto at = std::find(ids.begin(), ids.end(), body);
            return at == ids.end() ? nullptr : cut->body(static_cast<std::uint32_t>(at - ids.begin()));
        };
        if (r.status != AnnotationStatus::Broken) {
            const Projector P(frames->at(a.view));
            for (std::size_t i = 0; i < a.refs.size(); ++i) {
                const GeomRef& g = a.refs[i];
                RefGeom geo;
                if (g.isFree()) {
                    geo.kind = RefGeom::Kind::Free;
                    geo.p = g.free;
                    r.refs.push_back(geo);
                    continue;
                }
                const std::string which = "Reference " + std::to_string(i + 1) + ": ";
                const auto fails = [&](const std::string& why) {
                    broken(which + why);
                    r.refs.push_back(geo);
                };
                const BodyId bodyId = g.section ? g.section->faces.front().body : g.topo->body;
                const auto body = build.bodies.find(bodyId);
                if (body == build.bodies.end() || body->second.shape.isNull()) {
                    fails("the body it is on is not built");
                    continue;
                }
                // What is measured: the element of `shape` (the build's body, or the view's cut body).
                const kernel::Shape* shape = &body->second.shape;
                kernel::SubId element{};
                std::vector<kernel::SubId> holeFaces; // a hole callout: the faces of the hole's edge
                if (g.section) {
                    const SectionRef& s = *g.section;
                    std::vector<kernel::SubId> faces;
                    std::string why;
                    for (const naming::TopoRef& f : s.faces) {
                        auto one = resolveOne(f);
                        if (!one) {
                            return tl::unexpected(one.error());
                        }
                        if (const auto* w = std::get_if<std::string>(&*one)) {
                            why = "the face it was cut from " + *w;
                            break;
                        }
                        faces.push_back(std::get<kernel::SubId>(*one));
                    }
                    if (!why.empty()) {
                        fails(why);
                        continue;
                    }
                    if (!cut) {
                        fails("it is an edge of a section's cut, and the view is not a section");
                        continue;
                    }
                    const CutBody* cb = cutBodyOf(bodyId);
                    if (cb == nullptr) {
                        fails("the section does not show its body");
                        continue;
                    }
                    std::sort(faces.begin(), faces.end());
                    std::vector<const CutElement*> found;
                    for (const CutElement& e : cb->cuts) {
                        if (e.sub.kind == s.kind && e.faces == faces) {
                            found.push_back(&e);
                        }
                    }
                    const char* what = s.kind == kernel::SubKind::Vertex ? "faces" : "face";
                    if (found.empty()) {
                        fails(std::string("the cutting plane no longer crosses the ") + what + " it was cut from");
                        continue;
                    }
                    if (found.size() != s.siblings) {
                        const auto times = [](std::size_t n) {
                            return n == 1   ? std::string("once")
                                   : n == 2 ? std::string("twice")
                                            : std::to_string(n) + " times";
                        };
                        fails(std::string("the cutting plane now crosses the ") + what + " it was cut from " +
                              times(found.size()) + " (" + times(s.siblings) +
                              " when it was picked), so which crossing it is cannot be told");
                        continue;
                    }
                    const CutElement* chosen = nullptr;
                    for (const CutElement* e : found) {
                        chosen = e->ordinal == s.ordinal ? e : chosen;
                    }
                    if (chosen == nullptr) {
                        fails("its place among the cut's lines cannot be found");
                        continue;
                    }
                    shape = &cb->shape;
                    element = chosen->sub;
                    holeFaces = faces;
                } else {
                    auto one = resolveOne(*g.topo);
                    if (!one) {
                        return tl::unexpected(one.error());
                    }
                    const char* what = g.topo->kind == kernel::SubKind::Vertex ? "vertex" : "edge";
                    if (const auto* w = std::get_if<std::string>(&*one)) {
                        fails(std::string("the ") + what + " " + *w);
                        continue;
                    }
                    element = std::get<kernel::SubId>(*one);
                    holeFaces = kernel::adjacent(body->second.shape, element, kernel::SubKind::Face);
                    if (cut) {
                        // In a section: the piece of it the section shows.
                        const CutBody* cb = cutBodyOf(bodyId);
                        const std::vector<kernel::SubId> pieces =
                            cb != nullptr ? cb->piecesOf(element) : std::vector<kernel::SubId>{};
                        if (pieces.size() != 1) {
                            fails(std::string("the section cuts the ") + what +
                                  (pieces.empty() ? " away" : " in pieces"));
                            continue;
                        }
                        shape = &cb->shape;
                        element = pieces[0];
                    }
                }
                auto made = refGeom(*shape, element, g.point, P);
                if (!made) {
                    fails(made.error().message);
                    continue;
                }
                r.refs.push_back(std::move(*made));
                if (a.kind == AnnotationKind::HoleCallout && i == 0 && r.status != AnnotationStatus::Broken) {
                    auto h = holeSpec(state, body->second, holeFaces);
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
    std::map<std::tuple<ViewId, BodyId, bool, kernel::SubId, RefPoint>, std::size_t> seen;
    auto offer = [&](PickCandidate c) {
        if (c.distance > tol) {
            return;
        }
        const auto key = std::make_tuple(c.view, c.body, !c.cutFaces.empty(), c.sub, c.point);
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
        if (view == nullptr || geo == sheetState.geometry.end() || !geo->second || in == inputs.inputs.end() ||
            geo->second->key != in->second.key()) {
            continue;
        }
        // A sectioned view's lines are of its cut bodies.
        const SectionCutPtr& cut = geo->second->cut;
        if (sectioned(in->second) && !cut) {
            continue;
        }
        if (pv.box.min.x > pv.box.max.x || at.x < pv.box.min.x - tol || at.x > pv.box.max.x + tol ||
            at.y < pv.box.min.y - tol || at.y > pv.box.max.y + tol) {
            continue;
        }
        const Projector P(in->second.frame);
        // Through the view's mapping (a broken view's breaks taken out); what a break took out offers nothing.
        const ViewMap& map = pv.map;
        auto toSheet = [&](Vec2 v) {
            return map.map(v);
        };
        auto dist = [&](Vec2 p) {
            return len2({p.x - at.x, p.y - at.y});
        };
        for (const kernel::HlrCurve& c : geo->second->hlr.curves) {
            if (!c.edge) {
                continue;
            }
            // The shape the line is of (a sectioned view: the cut body) and the input body.
            const CutBody* cb = nullptr;
            std::uint32_t index = c.body;
            if (cut) {
                if (c.body >= cut->bodies.size()) {
                    continue;
                }
                cb = &cut->bodies[c.body];
                index = cb->input;
            }
            if (index >= in->second.shapes.size() || index >= in->second.bodies.size()) {
                continue;
            }
            if ((!c.visible && !view->showHidden) || (c.cls == kernel::HlrClass::Smooth && !view->showTangent)) {
                continue;
            }
            const kernel::Shape& shape = cb != nullptr ? cb->shape : in->second.shapes[index];
            const BodyId body = in->second.bodies[index];
            // What an element of `shape` is referred to as: itself (no section); in a section, a cut element by its
            // faces, or the model's element it is the one piece of. False when it cannot be referred to.
            const auto referable = [&](kernel::SubId sub, PickCandidate& p) {
                p.sub = sub;
                p.cutFaces.clear();
                p.cutOrdinal = 0;
                p.cutSiblings = 1;
                if (cb == nullptr) {
                    return true;
                }
                if (const CutElement* e = cb->cutOf(sub)) {
                    p.cutFaces = e->faces;
                    p.cutOrdinal = e->ordinal;
                    p.cutSiblings = e->siblings;
                    return true;
                }
                const std::optional<kernel::SubId> origin = cb->originOf(sub);
                if (!origin || cb->piecesOf(*origin).size() != 1) {
                    return false;
                }
                p.sub = *origin;
                return true;
            };
            auto whole = edgeGeom(shape, *c.edge, P);
            if (!whole) {
                continue;
            }
            PickCandidate base;
            base.view = pv.id;
            base.body = body;
            if (!referable(*c.edge, base)) {
                continue;
            }
            // The edge as drawn (a detail view's piece, a broken view's pieces), nearest point.
            std::vector<Vec2> along; // view coordinates
            if (c.kind == kernel::HlrCurve::Kind::Arc) {
                const double a0 = std::atan2(c.pts[0].y - c.centre.y, c.pts[0].x - c.centre.x);
                const double a1 = std::atan2(c.pts[1].y - c.centre.y, c.pts[1].x - c.centre.x);
                double sweep = c.ccw ? a1 - a0 : a0 - a1;
                while (sweep <= 1e-12) {
                    sweep += 2 * kPi;
                }
                for (int i = 0; i <= 64; ++i) {
                    const double t = a0 + (c.ccw ? 1 : -1) * sweep * i / 64;
                    along.push_back({c.centre.x + c.radius * std::cos(t), c.centre.y + c.radius * std::sin(t)});
                }
            } else {
                along = c.pts;
            }
            std::vector<std::pair<Vec2, Vec2>> drawn; // sheet
            for (std::size_t i = 0; i + 1 < along.size(); ++i) {
                for (const auto& [p, q] : map.clip(along[i], along[i + 1])) {
                    drawn.emplace_back(toSheet(p), toSheet(q));
                }
            }
            if (drawn.empty()) {
                continue; // wholly inside a break
            }
            Vec2 nearest = drawn[0].first;
            for (const auto& [a, b] : drawn) {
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
                if (!referable(v, x)) {
                    continue;
                }
                if (map.removed(P(*p))) {
                    continue;
                }
                x.point = RefPoint::Edge;
                x.shape = PickCandidate::Shape::Point;
                x.at = toSheet(P(*p));
                x.distance = dist(x.at);
                offer(x);
            }
            // Its midpoint (a line or an arc) and centre (a circle or an arc).
            if (whole->kind == RefGeom::Kind::Line || (whole->kind == RefGeom::Kind::Circle && !whole->whole)) {
                if (auto m = refGeom(shape, *c.edge, RefPoint::Mid, P); m && !map.removed(m->p)) {
                    PickCandidate x = base;
                    x.point = RefPoint::Mid;
                    x.shape = PickCandidate::Shape::Point;
                    x.at = toSheet(m->p);
                    x.distance = dist(x.at);
                    offer(x);
                }
            }
            if (whole->kind == RefGeom::Kind::Circle && !map.removed(whole->centre)) {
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
    if (!c.cutFaces.empty()) {
        // A cut element: the faces it was cut from, by their persistent names, and its own name from them.
        SectionRef s;
        s.kind = c.sub.kind;
        s.ordinal = c.cutOrdinal;
        s.siblings = c.cutSiblings;
        std::vector<Hash256> parents;
        for (const kernel::SubId& f : c.cutFaces) {
            if (f.kind != kernel::SubKind::Face) {
                return tl::unexpected(Error{ErrorCode::InvalidArgument, "A cut element is cut from faces", {}});
            }
            naming::TopoRef ref = resolver->makeRef(c.body, f);
            const std::span<const Hash256> names = body->second.map.namesOf(f);
            if (ref.names.empty() || names.empty()) {
                return tl::unexpected(Error{ErrorCode::InvalidArgument,
                                            "A face the cutting plane crosses there has no persistent name, so the "
                                            "line could not be found again",
                                            {}});
            }
            parents.push_back(names.front());
            s.faces.push_back(std::move(ref));
        }
        s.name = sectionCutName(c.view, s.kind, std::move(parents), s.ordinal, s.siblings).id;
        g.section = std::move(s);
        g.point = c.sub.kind == kernel::SubKind::Vertex ? RefPoint::Edge : c.point;
        return g;
    }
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
            return pv.map.sheetToOffset(sheetPoint);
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

namespace {

bool boxEmpty(const Box3& b)
{
    return b.min.x > b.max.x || b.min.y > b.max.y;
}

// The area of `b` grown by `gap` that overlaps the boxes, plus how far it is off the paper (squared, so it counts).
double overlap(const Box3& b, double gap, const std::vector<Box3>& boxes, Vec2 paper)
{
    double area = 0;
    for (const Box3& o : boxes) {
        const double w = std::min(b.max.x + gap, o.max.x) - std::max(b.min.x - gap, o.min.x);
        const double h = std::min(b.max.y + gap, o.max.y) - std::max(b.min.y - gap, o.min.y);
        if (w > 0 && h > 0) {
            area += w * h;
        }
    }
    const double margin = 5;
    const double off =
        std::max({0.0, margin - b.min.x, margin - b.min.y, b.max.x - (paper.x - margin), b.max.y - (paper.y - margin)});
    return area + off * off * 100;
}

} // namespace

Result<Vec2> placeText(const doc::DocState& state, const doc::BuildResult& build, const Drawing& d,
                       std::size_t sheetIndex, const SheetGraphics& graphics, const SheetState& sheetState,
                       const Annotation& a, const CancelToken* cancel)
{
    if (sheetIndex >= d.sheets.size()) {
        return tl::unexpected(Error{ErrorCode::NotFound, "The drawing has no such sheet", {}});
    }
    const PlacedView* pv = nullptr;
    for (const PlacedView& v : graphics.views) {
        if (v.id == a.view) {
            pv = &v;
        }
    }
    if (pv == nullptr || boxEmpty(pv->box) || !(pv->scale > 0)) {
        return tl::unexpected(Error{ErrorCode::NotFound, "The annotation's view is not on the sheet yet", {}});
    }
    Drawing one = d;
    one.sheets[sheetIndex].annotations = {a};
    auto resolved = resolveAnnotations(state, build, one, sheetIndex, cancel);
    if (!resolved) {
        return tl::unexpected(resolved.error());
    }
    const auto found = resolved->find(a.id);
    if (found == resolved->end() || found->second.status != AnnotationStatus::Ok) {
        return a.textPos;
    }
    const ResolvedAnnotation base = found->second;
    const auto toSheet = [&](Vec2 v) {
        return pv->map.map(v);
    };
    // The annotation alone, its text at sheet point T: measured there (an angle's sector, a line's nearer end) and
    // drawn on its view.
    SheetState only;
    if (auto g = sheetState.geometry.find(a.view); g != sheetState.geometry.end()) {
        only.geometry.emplace(g->first, g->second);
    }
    only.stale = sheetState.stale;
    const auto compose = [&](Vec2 T) -> std::optional<PlacedAnnotation> {
        Annotation x = a;
        x.textPos = pv->map.sheetToOffset(T);
        ResolvedAnnotation r = base;
        const Vec2 viewAt{pv->anchor.x + x.textPos.x / pv->scale, pv->anchor.y + x.textPos.y / pv->scale};
        auto values = measureAnnotation(x, r.refs, viewAt);
        if (!values) {
            return std::nullopt;
        }
        r.values = std::move(*values);
        r.text = annotationText(x, r, d.style, d.units);
        one.sheets[sheetIndex].annotations = {x};
        only.annotations = {{x.id, std::move(r)}};
        SheetGraphics g = composeSheet(one, sheetIndex, only);
        for (PlacedAnnotation& p : g.annotations) {
            if (p.id == x.id && !boxEmpty(p.box)) {
                return std::move(p);
            }
        }
        return std::nullopt;
    };
    const Vec2 click = pv->map.offsetToSheet(a.textPos);
    const std::optional<PlacedAnnotation> atClick = compose(click);
    if (!atClick) {
        return a.textPos;
    }
    // What is in the way.
    std::vector<Box3> obstacles;
    for (const PlacedView& v : graphics.views) {
        if (!boxEmpty(v.box)) {
            obstacles.push_back(v.box);
        }
    }
    for (const PlacedAnnotation& p : graphics.annotations) {
        if (p.id != a.id && !boxEmpty(p.box)) {
            obstacles.push_back(p.box);
        }
    }
    for (const PlacedTitleCell& c : graphics.titleCells) {
        if (!boxEmpty(c.box)) {
            obstacles.push_back(c.box);
        }
    }
    const Vec2 paper = graphics.size;
    const DimStyle& style = d.style;
    const double gap = 1;
    // The view box's corners, and what the annotation points at (sheet).
    const Box3& vb = pv->box;
    const Vec2 corners[] = {{vb.min.x, vb.min.y}, {vb.max.x, vb.min.y}, {vb.max.x, vb.max.y}, {vb.min.x, vb.max.y}};
    std::vector<Vec2> targets;
    for (const RefGeom& g : base.refs) {
        switch (g.kind) {
        case RefGeom::Kind::Point:
            targets.push_back(toSheet(g.p));
            break;
        case RefGeom::Kind::Free:
            targets.push_back(pv->map.offsetToSheet(g.p));
            break;
        case RefGeom::Kind::Circle:
            targets.push_back(toSheet(g.centre));
            break;
        case RefGeom::Kind::Line:
            targets.push_back(toSheet({(g.a.x + g.b.x) / 2, (g.a.y + g.b.y) / 2}));
            break;
        default:
            if (!g.pts.empty()) {
                targets.push_back(toSheet(g.pts[g.pts.size() / 2]));
            }
            break;
        }
    }
    // Two lists of places, nearest first: on the side picked, then on the other side.
    std::vector<Vec2> picked, other;
    // Square to `n`, on the side of the view's box the click is nearer: out from the box a step at a time; along `n`'s
    // perpendicular at `along` (nullopt: the click's).
    const auto outward = [&](Vec2 n, std::optional<double> along) {
        const Vec2 u{n.y, -n.x};
        double lo = 1e300, hi = -1e300;
        for (const Vec2& k : corners) {
            lo = std::min(lo, k.x * n.x + k.y * n.y);
            hi = std::max(hi, k.x * n.x + k.y * n.y);
        }
        const double c = click.x * n.x + click.y * n.y;
        const double side = c >= (lo + hi) / 2 ? 1 : -1;
        const double t = along ? *along : click.x * u.x + click.y * u.y;
        for (const double s : {side, -side}) {
            const double edge = s > 0 ? hi : lo;
            for (int k = 0; k < 12; ++k) {
                const double across = edge + s * (1.5 * style.baselineSpacing + k * style.baselineSpacing);
                (s == side ? picked : other).push_back({u.x * t + n.x * across, u.y * t + n.y * across});
            }
        }
    };
    if (a.kind == AnnotationKind::Linear && atClick->line) {
        // Centred between the extension lines (the grips: their origins).
        const Vec2 n = atClick->line->normal;
        const Vec2 u{n.y, -n.x};
        double lo = 1e300, hi = -1e300;
        for (const Vec2& p : atClick->grips) {
            lo = std::min(lo, p.x * u.x + p.y * u.y);
            hi = std::max(hi, p.x * u.x + p.y * u.y);
        }
        outward(n, atClick->grips.empty() ? std::nullopt : std::optional<double>((lo + hi) / 2));
    } else if (a.kind == AnnotationKind::Ordinate) {
        outward(a.dir == LinearDir::Vertical ? Vec2{1, 0} : Vec2{0, 1}, std::nullopt);
    } else {
        // From the click away from what it points at: an angle from its lines' crossing (the same sector), others
        // from the middle of their references (a circle: its centre), or the view's middle.
        Vec2 from{(vb.min.x + vb.max.x) / 2, (vb.min.y + vb.max.y) / 2};
        if (a.kind == AnnotationKind::Angular && base.refs.size() == 2 && base.refs[0].kind == RefGeom::Kind::Line &&
            base.refs[1].kind == RefGeom::Kind::Line) {
            const RefGeom &l1 = base.refs[0], &l2 = base.refs[1];
            const Vec2 d1{l1.b.x - l1.a.x, l1.b.y - l1.a.y}, d2{l2.b.x - l2.a.x, l2.b.y - l2.a.y};
            const double c = d1.x * d2.y - d1.y * d2.x;
            if (std::abs(c) > 1e-12) {
                const double t = ((l2.a.x - l1.a.x) * d2.y - (l2.a.y - l1.a.y) * d2.x) / c;
                from = toSheet({l1.a.x + t * d1.x, l1.a.y + t * d1.y});
            }
        } else if (!targets.empty()) {
            from = {0, 0};
            for (const Vec2& t : targets) {
                from = {from.x + t.x / static_cast<double>(targets.size()),
                        from.y + t.y / static_cast<double>(targets.size())};
            }
        }
        Vec2 dir{click.x - from.x, click.y - from.y};
        const double l = len2(dir);
        dir = l > 1e-9 ? Vec2{dir.x / l, dir.y / l} : Vec2{std::sqrt(0.5), std::sqrt(0.5)};
        // The other way: from the far side of what it points at.
        const Vec2 mirror{2 * from.x - click.x, 2 * from.y - click.y};
        for (int k = 0; k < 30; ++k) {
            picked.push_back({click.x + dir.x * k * style.textHeight, click.y + dir.y * k * style.textHeight});
            other.push_back({mirror.x - dir.x * k * style.textHeight, mirror.y - dir.y * k * style.textHeight});
        }
    }
    // Another view in the way ends a side: no jumping over it.
    const auto hitsOtherView = [&](const Box3& b) {
        for (const PlacedView& v : graphics.views) {
            if (v.id != a.view && !boxEmpty(v.box) && std::min(b.max.x, v.box.max.x) > std::max(b.min.x, v.box.min.x) &&
                std::min(b.max.y, v.box.max.y) > std::max(b.min.y, v.box.min.y)) {
                return true;
            }
        }
        return false;
    };
    std::optional<Vec2> best;
    double bestOverlap = 0;
    for (const std::vector<Vec2>* list : {&picked, &other}) {
        for (const Vec2& T : *list) {
            if (cancel != nullptr) {
                if (auto ok = cancel->check(); !ok) {
                    return tl::unexpected(ok.error());
                }
            }
            const std::optional<PlacedAnnotation> p = compose(T);
            if (!p) {
                continue;
            }
            const double o = overlap(p->box, gap, obstacles, paper);
            if (o <= 0) {
                return pv->map.sheetToOffset(T);
            }
            if (!best || o < bestOverlap) {
                best = T;
                bestOverlap = o;
            }
            if (hitsOtherView(p->box)) {
                break;
            }
        }
    }
    if (!best) {
        return a.textPos;
    }
    return pv->map.sheetToOffset(*best);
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

doc::Command annotationRememberCommand(const std::vector<std::pair<DrawingId, RememberedValues>>& drawings,
                                       const std::string& label)
{
    json::Value groups = json::Value::array();
    for (const auto& [drawing, values] : drawings) {
        json::Value list = json::Value::array();
        for (const auto& [id, text] : values) {
            json::Value lines = json::Value::array();
            for (const std::string& t : text) {
                lines.push(json::Value::string(t));
            }
            list.push(
                json::Value::object({{"id", json::Value::string(id.value.toString())}, {"text", std::move(lines)}}));
        }
        groups.push(json::Value::object(
            {{"drawing", json::Value::string(drawing.value.toString())}, {"values", std::move(list)}}));
    }
    return doc::Command{"drawing.annotation.remember",
                        json::canonical(json::Value::object({{"drawings", std::move(groups)}})), label};
}

doc::Command annotationRememberCommand(const DrawingId& drawing, const RememberedValues& values,
                                       const std::string& label)
{
    return annotationRememberCommand(std::vector<std::pair<DrawingId, RememberedValues>>{{drawing, values}}, label);
}

Result<std::optional<doc::Command>> lastGoodAmendment(const doc::DocState& before, const doc::BuildResult& beforeBuild,
                                                      const doc::DocState& after, const doc::BuildResult& afterBuild,
                                                      const CancelToken* cancel)
{
    std::vector<std::pair<DrawingId, RememberedValues>> changes;
    std::map<DrawingId, std::vector<std::pair<ViewId, std::pair<Vec2, Vec2>>>> edges;
    if (!after.drawings) {
        return std::optional<doc::Command>();
    }
    std::unique_ptr<naming::IResolver> resolver;
    for (const Drawing& stored : after.drawings->drawings) {
        // Auxiliary views' edges follow the model first, so the annotations on them are measured in their new frames.
        Drawing d = stored;
        for (Sheet& sheet : d.sheets) {
            if (auxiliaryOrder(sheet).empty()) {
                continue;
            }
            if (!resolver) {
                resolver = buildResolver(afterBuild);
                if (!resolver) {
                    return tl::unexpected(Error{ErrorCode::Internal, "Out of memory", {}});
                }
            }
            auto followed = followEdges(sheet, afterBuild, *resolver, cancel);
            if (!followed) {
                return tl::unexpected(followed.error());
            }
            auto& list = edges[d.id];
            list.insert(list.end(), followed->moved.begin(), followed->moved.end());
        }
        RememberedValues values;
        const Drawing* was = before.drawings ? before.drawings->find(d.id) : nullptr;
        // The sheets of the drawing as it was, resolved on the old build when first needed (by index).
        std::map<std::size_t, ResolvedAnnotations> old;
        const auto measuredBefore = [&](const AnnotationId& id) -> Result<const ResolvedAnnotation*> {
            if (was == nullptr) {
                return nullptr;
            }
            for (std::size_t s = 0; s < was->sheets.size(); ++s) {
                if (findAnnotation(was->sheets[s], id) == nullptr) {
                    continue;
                }
                auto it = old.find(s);
                if (it == old.end()) {
                    auto r = resolveAnnotations(before, beforeBuild, *was, s, cancel);
                    if (!r) {
                        return tl::unexpected(r.error());
                    }
                    it = old.emplace(s, std::move(*r)).first;
                }
                const auto found = it->second.find(id);
                return found != it->second.end() ? &found->second : nullptr;
            }
            return nullptr;
        };
        for (std::size_t s = 0; s < d.sheets.size(); ++s) {
            if (d.sheets[s].annotations.empty()) {
                continue;
            }
            auto now = resolveAnnotations(after, afterBuild, d, s, cancel);
            if (!now) {
                return tl::unexpected(now.error());
            }
            for (const Annotation& a : d.sheets[s].annotations) {
                const auto res = now->find(a.id);
                if (res == now->end()) {
                    continue;
                }
                if (res->second.status == AnnotationStatus::Ok) {
                    if (!a.lastGood.empty()) {
                        values.emplace_back(a.id, std::vector<std::string>{}); // it measures again: the old one goes
                    }
                } else if (res->second.status == AnnotationStatus::Broken) {
                    auto prior = measuredBefore(a.id);
                    if (!prior) {
                        return tl::unexpected(prior.error());
                    }
                    const ResolvedAnnotation* p = *prior;
                    if (p != nullptr && p->status == AnnotationStatus::Ok && !p->text.empty() &&
                        p->text != a.lastGood) {
                        values.emplace_back(a.id, p->text);
                    }
                }
            }
        }
        if (!values.empty() || !edges[d.id].empty()) {
            changes.emplace_back(d.id, std::move(values));
        }
    }
    if (changes.empty()) {
        return std::optional<doc::Command>();
    }
    std::size_t kept = 0, n = 0, moved = 0;
    for (const auto& [id, values] : changes) {
        for (const auto& [annotation, text] : values) {
            ++n;
            kept += text.empty() ? 0 : 1;
        }
        moved += edges[id].size();
    }
    const std::string label = n == 0     ? (moved == 1 ? "Follow Auxiliary View Edge" : "Follow Auxiliary View Edges")
                              : kept > 0 ? (n == 1 ? "Keep Last Value of Broken Dimension"
                                                   : "Keep Last Values of " + std::to_string(n) + " Dimensions")
                                         : (n == 1 ? "Clear Last Value of Dimension"
                                                   : "Clear Last Values of " + std::to_string(n) + " Dimensions");
    doc::Command c = annotationRememberCommand(changes, label);
    if (moved == 0) {
        return std::optional<doc::Command>(std::move(c));
    }
    // The edges moved, in each drawing's group ({"views": [{"id", "edge": [[x, y], [x, y]]}...]}); a group with no
    // values left has none.
    auto args = json::parse(c.argsJson);
    if (!args || !args->isObject()) {
        return tl::unexpected(Error{ErrorCode::Internal, "The amendment's arguments could not be made", {}});
    }
    json::Value groups = json::Value::array();
    for (const json::Value& g : args->find("drawings")->asArray()) {
        json::Value group = json::Value::object({{"drawing", *g.find("drawing")}});
        if (!g.find("values")->asArray().empty()) {
            group.set("values", *g.find("values"));
        }
        const auto& list = edges[DrawingId{Uuid::fromString(g.find("drawing")->asString())}];
        if (!list.empty()) {
            json::Value views = json::Value::array();
            const auto point = [](Vec2 p) {
                return json::Value::array({json::Value::number(p.x), json::Value::number(p.y)});
            };
            for (const auto& [view, ends] : list) {
                views.push(json::Value::object({{"edge", json::Value::array({point(ends.first), point(ends.second)})},
                                                {"id", json::Value::string(view.value.toString())}}));
            }
            group.set("views", std::move(views));
        }
        groups.push(std::move(group));
    }
    c.argsJson = json::canonical(json::Value::object({{"drawings", std::move(groups)}}));
    return std::optional<doc::Command>(std::move(c));
}

} // namespace ray::api::drawing
