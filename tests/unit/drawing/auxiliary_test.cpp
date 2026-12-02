// Auxiliary views (ray_drawing/model.h ViewKind::Auxiliary, auxiliaryFrame; sheet.h alignment): on a document built
// by the real features, a block whose top view shows an inclined face edge on:
//   - the frame: it looks square to the edge within the parent's plane, its up the parent's view direction (or its
//     opposite), so the edge reads left to right at its true length; the inclined face shows at its true size;
//   - the alignment: the view stays on the line through its parent square to the edge, through the parent's sheet
//     point of the view's anchor's sight line (a model line common to both views); dragging it slides along that line
//     and moving the parent takes it along across it;
//   - the parent marks it with an arrow and its letter, and it is labelled "VIEW A";
//   - the model edited: its edge follows (lastGoodAmendment folds the new edge into the step); the edge gone: it keeps
//     its last edge and frame and says why (brokenViewReferences);
//   - stored and read back, and refused when its edge has no length.
#include "drawing_doc.h"

#include <ray_drawing/sheet.h>
#include <ray_drawing/views.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <numbers>

using namespace ray;
using namespace ray::drawing;
using namespace ray::drawtest;
using Catch::Approx;

namespace {

double dot3(Vec3 a, Vec3 b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// A closed polygon of points (ids first, first + 1, ...) and lines joining them (ids first + n, ...).
std::string polygon(int first, const std::vector<Vec2>& pts)
{
    const int n = static_cast<int>(pts.size());
    std::string out;
    for (int i = 0; i < n; ++i) {
        out += (out.empty() ? "" : ",") +
               point(first + i, pts[static_cast<std::size_t>(i)].x, pts[static_cast<std::size_t>(i)].y);
    }
    for (int i = 0; i < n; ++i) {
        out += "," + line(first + n + i, first + i, first + (i + 1) % n);
    }
    return out;
}

std::string sketchProps(const std::string& entities)
{
    return R"({"plane":{"principal":"xy"},"sketch":{"schema":1,"entities":[)" + entities + R"(],"constraints":[]}})";
}

// A 40 x 30 block 15 high with its corner cut off from (40, 10) to (cornerX, 30): the inclined face stands upright,
// so the top view sees it edge on.
std::string profile(double cornerX)
{
    return polygon(1, {{0, 0}, {40, 0}, {40, 10}, {cornerX, 30}, {0, 30}});
}

const View& viewNamed(const Drawing& dr, const std::string& name)
{
    for (const View& v : dr.sheets[0].views) {
        if (v.name == name) {
            return v;
        }
    }
    FAIL("no view " << name);
    return dr.sheets[0].views[0];
}

const PlacedView& placed(const SheetGraphics& g, const ViewId& id)
{
    for (const PlacedView& v : g.views) {
        if (v.id == id) {
            return v;
        }
    }
    FAIL("no placed view");
    return g.views[0];
}

struct Drawn {
    SheetGraphics graphics;
    SheetState state;
};
Drawn draw(Doc& d)
{
    auto cache = std::make_shared<api::drawing::ViewCache>();
    JobContext ctx;
    const Drawing& dr = d.state->drawings->drawings[0];
    auto sheet = api::drawing::makeSheet(*d.state, *d.built, dr.id, 0, ctx, cache.get());
    REQUIRE(sheet);
    const api::drawing::ViewCache::Lookup look = cache->lookup(api::drawing::sheetInputs(*d.state, *d.built, dr, 0));
    REQUIRE(look.missing.empty());
    return Drawn{*sheet, look.state};
}

// The visible straight lines of a view's geometry: their lengths and whether level.
struct Seen {
    double length;
    bool level, upright;
};
std::vector<Seen> visibleLines(const ViewGeometry& g)
{
    std::vector<Seen> out;
    for (const kernel::HlrCurve& c : g.hlr.curves) {
        if (c.kind == kernel::HlrCurve::Kind::Line && c.visible) {
            const double dx = c.pts[1].x - c.pts[0].x, dy = c.pts[1].y - c.pts[0].y;
            out.push_back({std::hypot(dx, dy), std::abs(dy) < 1e-6, std::abs(dx) < 1e-6});
        }
    }
    return out;
}
bool hasLine(const std::vector<Seen>& lines, double length, bool level)
{
    for (const Seen& s : lines) {
        if (std::abs(s.length - length) < 1e-6 && (level ? s.level : s.upright)) {
            return true;
        }
    }
    return false;
}

// Adds an auxiliary view of the top view on its edge from (40, 10) to (cornerX, 30), looking at the inclined face
// from outside the part, referring to the model edge on the block's top face.
ViewId addAuxiliary(Doc& d, double cornerX)
{
    Drawing dr = d.state->drawings->drawings[0];
    const View& top = viewNamed(dr, "Top");
    View v;
    v.id = ViewId{uuidOf('a', 1)};
    v.name = "Auxiliary View A";
    v.label = "A";
    v.kind = ViewKind::Auxiliary;
    v.parent = top.id;
    v.edgeA = {40, 10};
    v.edgeB = {cornerX, 30};
    v.flip = true; // the side a quarter turn clockwise from A->B: outside the part
    v.edgeRef = refTo(d, lineEdge(d.shape(), {40, 10, 15}, {cornerX, 30, 15})).topo;
    v.position = {top.position.x + 60, top.position.y + 60};
    dr.sheets[0].views.push_back(v);
    d.run(api::drawing::setCommand(dr, "Add View Auxiliary View A"));
    return v.id;
}

} // namespace

TEST_CASE("An auxiliary view's frame looks square to the edge, which reads left to right", "[drawing][auxiliary]")
{
    const ViewFrame front{{0, 1, 0}, {0, 0, 1}}; // right is +x
    const double s = std::sqrt(0.5);
    // An edge rising at 45 degrees on the front view, seen from its upper left (a quarter turn counter-clockwise).
    auto f = auxiliaryFrame(front, {0, 0}, {10, 10}, false);
    REQUIRE(f);
    CHECK(f->dir.x == Approx(s));
    CHECK(f->dir.y == Approx(0).margin(1e-12));
    CHECK(f->dir.z == Approx(-s));
    // Up: the front view's direction or its opposite; right along the edge, left to right (+x).
    CHECK(std::abs(dot3(f->up, front.dir)) == Approx(1));
    CHECK(f->right().x == Approx(s));
    CHECK(f->right().z == Approx(s));
    CHECK(dot3(f->dir, f->up) == Approx(0).margin(1e-12));
    // The same edge given the other way round looks from the same side when flipped, and reads the same way.
    auto g = auxiliaryFrame(front, {10, 10}, {0, 0}, true);
    REQUIRE(g);
    CHECK(dot3(g->dir, f->dir) == Approx(1));
    CHECK(dot3(g->up, f->up) == Approx(1));
    // From the other side: it looks the other way, and the edge still reads left to right.
    auto h = auxiliaryFrame(front, {0, 0}, {10, 10}, true);
    REQUIRE(h);
    CHECK(dot3(h->dir, f->dir) == Approx(-1));
    CHECK(h->right().x == Approx(s));
    // A level edge: a view from the top of the parent, as the projected one.
    auto level = auxiliaryFrame(front, {0, 0}, {10, 0}, false);
    REQUIRE(level);
    const ViewFrame fromTop = projectedFrame(front, Side::Top);
    CHECK(dot3(level->dir, fromTop.dir) == Approx(1));
    CHECK(dot3(level->up, fromTop.up) == Approx(1));
    CHECK(auxiliaryLook({0, 0}, {10, 0}, false).y == Approx(1));
    CHECK(auxiliaryLook({0, 0}, {10, 0}, true).y == Approx(-1));
    // No edge, no frame.
    CHECK_FALSE(auxiliaryFrame(front, {3, 4}, {3, 4}, false));
}

TEST_CASE("An auxiliary view shows the inclined face at its true size, lined up with its parent, and follows the model",
          "[drawing][auxiliary]")
{
    Doc d;
    d.addSketch(1, profile(20));
    d.addExtrude(2, 1, 15, "new");
    d.build();
    const Drawing made = addDrawing(d, UnitSystem::Metric, "Auxiliary");
    const ViewId aux = addAuxiliary(d, 20);
    const ViewId topId = viewNamed(d.state->drawings->drawings[0], "Top").id;

    // ---- the frame and the face at its true size ----
    const Drawing& dr = d.state->drawings->drawings[0];
    auto frames = viewFrames(dr.sheets[0]);
    REQUIRE(frames);
    const ViewFrame& af = frames->at(aux);
    const double s = std::sqrt(0.5);
    // Looking at the face from outside the part ((1, 1) on the top view), up the top view's direction (down).
    CHECK(af.dir.x == Approx(-s));
    CHECK(af.dir.y == Approx(-s));
    CHECK(af.up.z == Approx(-1));
    CHECK(viewScale(dr.sheets[0], *findView(dr.sheets[0], aux)) == dr.sheets[0].scale); // its parent's
    Drawn drawn = draw(d);
    const ViewGeometryPtr geo = drawn.state.geometry.at(aux);
    REQUIRE(geo);
    {
        const std::vector<Seen> lines = visibleLines(*geo);
        // The face's top and bottom edges level at their true length (sqrt(20^2 + 20^2)), its ends upright at 15.
        CHECK(hasLine(lines, std::sqrt(800.0), true));
        CHECK(hasLine(lines, 15, false));
    }

    // ---- the label, and the arrow and letter on the parent ----
    bool caption = false, letter = false, arrowFill = false;
    for (const Prim& p : drawn.graphics.prims) {
        caption = caption || (p.kind == Prim::Kind::Text && p.text == "VIEW A" && p.view == aux);
        letter = letter || (p.kind == Prim::Kind::Text && p.text == "A" && p.view == topId);
        arrowFill = arrowFill || (p.kind == Prim::Kind::Fill && p.view == topId && !p.annotation);
    }
    CHECK(caption);
    CHECK(letter);
    CHECK(arrowFill);

    // ---- the alignment ----
    const Vec2 n{s, s};  // its normal on the top view: the side it looks from
    const Vec2 t{-s, s}; // along the edge
    const auto checkOnLine = [&](const Drawn& at) {
        const PlacedView& pa = placed(at.graphics, aux);
        const PlacedView& pp = placed(at.graphics, topId);
        const Drawing& now = d.state->drawings->drawings[0];
        auto fr = viewFrames(now.sheets[0]);
        REQUIRE(fr);
        const ViewFrame a = fr->at(aux), p = fr->at(topId);
        const View& v = *findView(now.sheets[0], aux);
        const double l = std::hypot(v.edgeB.x - v.edgeA.x, v.edgeB.y - v.edgeA.y);
        const Vec2 e{(v.edgeB.x - v.edgeA.x) / l, (v.edgeB.y - v.edgeA.y) / l}; // along the edge as it now is
        // Model points on the auxiliary view's anchor's sight line, on the parent: on the line its position is on.
        for (const double depth : {-40.0, 0.0, 55.0}) {
            const Vec3 q{pa.anchor.x * a.right().x + pa.anchor.y * a.up.x + depth * a.dir.x,
                         pa.anchor.x * a.right().y + pa.anchor.y * a.up.y + depth * a.dir.y,
                         pa.anchor.x * a.right().z + pa.anchor.y * a.up.z + depth * a.dir.z};
            const Vec2 onParent{pp.position.x + pp.scale * (dot3(q, p.right()) - pp.anchor.x),
                                pp.position.y + pp.scale * (dot3(q, p.up) - pp.anchor.y)};
            CHECK((onParent.x - pa.position.x) * e.x + (onParent.y - pa.position.y) * e.y == Approx(0).margin(1e-9));
        }
        return pa.position;
    };
    const Vec2 first = checkOnLine(drawn);
    // Placed on the side it looks from (third angle).
    CHECK((first.x - placed(drawn.graphics, topId).position.x) * n.x +
              (first.y - placed(drawn.graphics, topId).position.y) * n.y >
          0);
    // The parent moved 30 mm up (the top view moves along y only): the auxiliary view goes with it across its line.
    const Vec2 topAt = findView(d.state->drawings->drawings[0].sheets[0], topId)->position;
    d.run("drawing.view.move", R"({"drawing":")" + made.id.value.toString() + R"(","view":")" + topId.value.toString() +
                                   R"(","position":[)" + num(topAt.x) + "," + num(topAt.y + 30) + "]}");
    drawn = draw(d);
    const Vec2 second = checkOnLine(drawn);
    CHECK(second.x - first.x == Approx(-15));
    CHECK(second.y - first.y == Approx(15));
    // Dragged: it slides along its normal only.
    const Vec2 auxAt = findView(d.state->drawings->drawings[0].sheets[0], aux)->position;
    d.run("drawing.view.move", R"({"drawing":")" + made.id.value.toString() + R"(","view":")" + aux.value.toString() +
                                   R"(","position":[)" + num(auxAt.x + 40) + "," + num(auxAt.y) + "]}");
    drawn = draw(d);
    const Vec2 third = checkOnLine(drawn);
    CHECK(third.x - second.x == Approx(20));
    CHECK(third.y - second.y == Approx(20));
    {
        const Sheet& sh = d.state->drawings->drawings[0].sheets[0];
        CHECK(alignment(sh, *findView(sh, aux)) == AlignAxis::Along);
        const auto dir = alignDirection(sh, *findView(sh, aux));
        REQUIRE(dir);
        CHECK(dir->x == Approx(s));
        CHECK(dir->y == Approx(s));
        // Before either view has lines, the line goes through the parent's position.
        const Vec2 bare = alignedPosition(sh, *findView(sh, aux));
        const Vec2 parentAt = alignedPosition(sh, *findView(sh, topId));
        CHECK((bare.x - parentAt.x) * t.x + (bare.y - parentAt.y) * t.y == Approx(0).margin(1e-9));
    }
    CHECK(api::drawing::brokenViewReferences(*d.built, d.state->drawings->drawings[0], 0).empty());

    // ---- stored and read back ----
    {
        const std::string json = doc::drawingToJson(d.state->drawings->drawings[0]);
        CHECK(json.find(R"("kind":"auxiliary")") != std::string::npos);
        CHECK(json.find(R"("edge":[[40,10],[20,30]])") != std::string::npos);
        CHECK(json.find(R"("edgeRef":)") != std::string::npos);
        auto back = doc::drawingFromJson(json);
        REQUIRE(back);
        CHECK(doc::drawingToJson(*back) == json);
        const View* v = findView(back->sheets[0], aux);
        REQUIRE(v != nullptr);
        REQUIRE(v->edgeRef);
        CHECK(naming::toJson(*v->edgeRef) ==
              naming::toJson(*findView(d.state->drawings->drawings[0].sheets[0], aux)->edgeRef));
        // An edge of no length is refused.
        std::string bad = json;
        const std::string edge = R"("edge":[[40,10],[20,30]])";
        bad.replace(bad.find(edge), edge.size(), R"("edge":[[40,10],[40,10]])");
        CHECK_FALSE(doc::drawingFromJson(bad));
    }

    // ---- the model edited: the edge follows ----
    const doc::DocStatePtr before = d.state;
    const doc::BuildResultPtr beforeBuild = d.built;
    d.run("feature.edit", R"({"id":")" + uuidText('f', 1) + R"(","props":)" + sketchProps(profile(25)) + "}");
    d.build();
    auto amendment = api::drawing::lastGoodAmendment(*before, *beforeBuild, *d.state, *d.built);
    REQUIRE(amendment);
    REQUIRE(amendment->has_value());
    CHECK((*amendment)->label == "Follow Auxiliary View Edge");
    d.run(**amendment);
    {
        const View* v = findView(d.state->drawings->drawings[0].sheets[0], aux);
        REQUIRE(v != nullptr);
        CHECK(v->edgeA.x == Approx(40));
        CHECK(v->edgeA.y == Approx(10));
        CHECK(v->edgeB.x == Approx(25));
        CHECK(v->edgeB.y == Approx(30));
        drawn = draw(d);
        // The face now 25 long (15 across, 20 up): still level and at its true length.
        CHECK(hasLine(visibleLines(*drawn.state.geometry.at(aux)), 25, true));
        checkOnLine(drawn);
        // Nothing more to follow.
        auto settled = api::drawing::lastGoodAmendment(*d.state, *d.built, *d.state, *d.built);
        REQUIRE(settled);
        CHECK_FALSE(settled->has_value());
    }

    // ---- the edge gone: the view keeps its last edge, and says why ----
    const Vec2 keptA = findView(d.state->drawings->drawings[0].sheets[0], aux)->edgeA;
    const Vec2 keptB = findView(d.state->drawings->drawings[0].sheets[0], aux)->edgeB;
    const doc::DocStatePtr withEdge = d.state;
    const doc::BuildResultPtr withEdgeBuild = d.built;
    d.run("feature.edit",
          R"({"id":")" + uuidText('f', 1) + R"(","props":)" + sketchProps(rectangle(21, 0, 0, 40, 30)) + "}");
    d.build();
    auto none = api::drawing::lastGoodAmendment(*withEdge, *withEdgeBuild, *d.state, *d.built);
    REQUIRE(none);
    CHECK_FALSE(none->has_value());
    const auto broken = api::drawing::brokenViewReferences(*d.built, d.state->drawings->drawings[0], 0);
    REQUIRE(broken.count(aux) == 1);
    CHECK(broken.at(aux).find("Its edge resolves") == 0);
    CHECK(broken.at(aux).find("keeps the direction it had") != std::string::npos);
    const View* kept = findView(d.state->drawings->drawings[0].sheets[0], aux);
    CHECK(kept->edgeA.x == keptA.x);
    CHECK(kept->edgeB.y == keptB.y);
    drawn = draw(d);
    CHECK(placed(drawn.graphics, aux).brokenRef == broken.at(aux));
    CHECK(placed(drawn.graphics, aux).error.empty());
    CHECK_FALSE(placed(drawn.graphics, aux).missing);
}

TEST_CASE("drawing.annotation.remember moves an auxiliary view's edge, and refuses what is not one",
          "[drawing][auxiliary]")
{
    Doc d;
    d.addSketch(1, profile(20));
    d.addExtrude(2, 1, 15, "new");
    d.build();
    const Drawing made = addDrawing(d, UnitSystem::Metric, "Remember");
    const ViewId aux = addAuxiliary(d, 20);
    const std::string group = R"({"drawings":[{"drawing":")" + made.id.value.toString() + R"(","views":[{"edge":)";
    d.run("drawing.annotation.remember", group + R"([[40,10],[22,31]],"id":")" + aux.value.toString() + R"("}]}]})");
    const View* v = findView(d.state->drawings->drawings[0].sheets[0], aux);
    CHECK(v->edgeB.x == 22);
    CHECK(v->edgeB.y == 31);
    const doc::ICommandHandler* h = doc::builtinCommandRegistry()->find("drawing.annotation.remember");
    REQUIRE(h != nullptr);
    // A view that is not an auxiliary view, an edge of no length.
    const ViewId front = viewNamed(d.state->drawings->drawings[0], "Front").id;
    CHECK_FALSE(h->apply(d.state, group + R"([[0,0],[1,1]],"id":")" + front.value.toString() + R"("}]}]})"));
    CHECK_FALSE(h->apply(d.state, group + R"([[1,1],[1,1]],"id":")" + aux.value.toString() + R"("}]}]})"));
    CHECK_FALSE(h->apply(d.state, R"({"drawings":[{"drawing":")" + made.id.value.toString() + R"("}]})"));
}
