// How an annotation's references resolve after model edits that split or merge the edge they name, and a repaired
// reference before and after the user confirms it (ray_api/drawing.h resolveAnnotations, naming.h ResolveState), on
// documents built by the real features:
//   - Split: a slot cut across the block's front splits the referenced top front edge in two. The edge is Split, so
//     the dimension is Broken, says so, and never measures one of the pieces.
//   - Merged: a block joined flush to the end of the first makes the referenced edge part of a longer one. Merged:
//     Broken, never the longer edge's length.
//   - Repaired: a reference whose names this build never issued, found again by its pick-time fingerprint and
//     neighbours. Unconfirmed it is Broken ("Repaired, not confirmed"); confirmed the way the reference review confirms
//     one (the stored reference's repairConfirmed set, through the owner's edit: here drawing.annotation.edit) it
//     measures the edge.
// And picking: every corner of the block snaps in every orthographic view, also where a face is seen edge on.
#include "drawing_doc.h"

#include <ray_drawing/annotations.h>
#include <ray_drawing/sheet.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace ray;
using namespace ray::drawing;
using namespace ray::drawtest;
using Catch::Approx;

namespace {

// A 40 x 30 x 20 block: sketch 1 (a rectangle) extruded by feature 2.
void block(Doc& d)
{
    d.addSketch(1, rectangle(1, 0, 0, 40, 30));
    d.addExtrude(2, 1, 20, "new");
    d.build();
}

// The front view of the drawing on the document (its first view).
ViewId frontOf(const Doc& d)
{
    return d.state->drawings->drawings[0].sheets[0].views[0].id;
}

// A length dimension of one edge (a single line edge: its length) on the front view, text below the part.
Annotation lengthOf(int n, const ViewId& view, GeomRef ref)
{
    Annotation a;
    a.id = AnnotationId{uuidOf('c', static_cast<std::uint64_t>(n))};
    a.view = view;
    a.kind = AnnotationKind::Linear;
    a.dir = LinearDir::Horizontal;
    a.refs = {std::move(ref)};
    a.textPos = {0, 30};
    return a;
}

const ResolvedAnnotation& resolvedOf(const ResolvedAnnotations& r, int n)
{
    const auto it = r.find(AnnotationId{uuidOf('c', static_cast<std::uint64_t>(n))});
    REQUIRE(it != r.end());
    return it->second;
}

ResolvedAnnotations resolve(const Doc& d)
{
    auto r = api::drawing::resolveAnnotations(*d.state, *d.built, d.state->drawings->drawings[0], 0);
    REQUIRE(r);
    return *r;
}

// The annotation as stored in the document.
const Annotation& stored(const Doc& d, int n)
{
    const Annotation* a = findAnnotation(d.state->drawings->drawings[0].sheets[0],
                                         AnnotationId{uuidOf('c', static_cast<std::uint64_t>(n))});
    REQUIRE(a != nullptr);
    return *a;
}

// Broken, with a reason naming the state, its values gone and its text a "?", never a number of another edge.
void checkBroken(const ResolvedAnnotation& r, const std::string& state)
{
    INFO("reason: " << r.reason);
    CHECK(r.status == AnnotationStatus::Broken);
    CHECK(r.reason.find("Reference 1: the edge resolves " + state) != std::string::npos);
    CHECK(r.values.empty());
    REQUIRE(r.text.size() == 1);
    CHECK(r.text[0] == "?");
}

} // namespace

TEST_CASE("A dimension on an edge that was split is Broken and says Split; the pieces are never measured",
          "[drawing][annotations][resolve]")
{
    Doc d;
    block(d);
    const GeomRef topFront = refTo(d, lineEdge(d.shape(), {0, 0, 20}, {40, 0, 20}));
    addDrawing(d, UnitSystem::Metric, "Split");
    d.run(api::drawing::annotationAddCommand(d.state->drawings->drawings[0].id,
                                             d.state->drawings->drawings[0].sheets[0].id,
                                             lengthOf(1, frontOf(d), topFront)));
    {
        const ResolvedAnnotations all = resolve(d);
        const ResolvedAnnotation& r = resolvedOf(all, 1);
        INFO(r.reason);
        REQUIRE(r.status == AnnotationStatus::Ok);
        REQUIRE(r.values.size() == 1);
        CHECK(r.values[0] == Approx(40).margin(1e-9));
    }
    // A 10 mm slot cut across the front, all the way down: the top front edge is now two edges (0..15 and 25..40).
    d.addSketch(3, rectangle(11, 15, -5, 25, 10));
    d.addExtrude(4, 3, 30, "cut");
    d.build();
    lineEdge(d.shape(), {0, 0, 20}, {15, 0, 20});
    lineEdge(d.shape(), {25, 0, 20}, {40, 0, 20});
    const naming::Resolved res = resolveNow(d, *topFront.topo);
    INFO("naming: " << static_cast<int>(res.state) << " " << res.reason);
    REQUIRE(res.state == naming::ResolveState::Split);
    CHECK(res.elements.size() == 2);
    CHECK(res.usable()); // a feature would take both pieces; a dimension may not
    checkBroken(resolvedOf(resolve(d), 1), "Split");

    // Drawn so: in Pen::Broken with its "?", the status on the sheet.
    JobContext ctx;
    auto sheet = api::drawing::makeSheet(*d.state, *d.built, d.state->drawings->drawings[0].id, 0, ctx);
    REQUIRE(sheet);
    REQUIRE(sheet->annotations.size() == 1);
    CHECK(sheet->annotations[0].status == AnnotationStatus::Broken);
    CHECK(sheet->annotations[0].reason.find("Split") != std::string::npos);
    for (const Prim& p : sheet->prims) {
        if (p.annotation) {
            CHECK(p.pen == Pen::Broken);
            if (p.kind == Prim::Kind::Text) {
                CHECK(p.text == "?");
            }
        }
    }
}

TEST_CASE("A dimension on an edge that was merged into a longer one is Broken and says Merged",
          "[drawing][annotations][resolve]")
{
    Doc d;
    block(d);
    const GeomRef topFront = refTo(d, lineEdge(d.shape(), {0, 0, 20}, {40, 0, 20}));
    addDrawing(d, UnitSystem::Metric, "Merged");
    d.run(api::drawing::annotationAddCommand(d.state->drawings->drawings[0].id,
                                             d.state->drawings->drawings[0].sheets[0].id,
                                             lengthOf(1, frontOf(d), topFront)));
    REQUIRE(resolvedOf(resolve(d), 1).status == AnnotationStatus::Ok);
    // A second block joined flush to the first's right end: the front, top and back faces run on unbroken, and the top
    // front edge is one edge from 0 to 60.
    d.addSketch(3, rectangle(11, 40, 0, 60, 30));
    d.addExtrude(4, 3, 20, "join");
    d.build();
    const kernel::SubId whole = lineEdge(d.shape(), {0, 0, 20}, {60, 0, 20});
    const naming::Resolved res = resolveNow(d, *topFront.topo);
    INFO("naming: " << static_cast<int>(res.state) << " " << res.reason);
    REQUIRE(res.state == naming::ResolveState::Merged);
    CHECK(res.elements == std::vector<kernel::SubId>{whole});
    const ResolvedAnnotations merged = resolve(d);
    checkBroken(resolvedOf(merged, 1), "Merged");
    // Never the merged edge's 60 written.
    for (const std::string& t : resolvedOf(merged, 1).text) {
        CHECK(t.find("60") == std::string::npos);
    }

    // Undone (the join removed): the edge is whole again as it was picked, and the dimension measures it.
    d.run("feature.remove", R"({"id":")" + uuidText('f', 4) + R"("})");
    d.build();
    const ResolvedAnnotations again = resolve(d);
    const ResolvedAnnotation& back = resolvedOf(again, 1);
    INFO(back.reason);
    CHECK(back.status == AnnotationStatus::Ok);
    REQUIRE(back.values.size() == 1);
    CHECK(back.values[0] == Approx(40).margin(1e-9));
}

TEST_CASE("A repaired reference is Broken until it is confirmed; confirmed, the dimension measures its edge",
          "[drawing][annotations][resolve]")
{
    Doc d;
    block(d);
    GeomRef ref = refTo(d, lineEdge(d.shape(), {0, 0, 20}, {40, 0, 20}));
    // Names and families this build never issued (as a reference from before a rename would hold): only the
    // fingerprint and the neighbouring faces find the edge.
    for (Hash256& n : ref.topo->names) {
        n.bytes[0] ^= 0x5a;
    }
    for (Hash256& f : ref.topo->families) {
        f.bytes[0] ^= 0x5a;
    }
    const naming::Resolved res = resolveNow(d, *ref.topo);
    INFO("naming: " << static_cast<int>(res.state) << " " << res.reason);
    REQUIRE(res.state == naming::ResolveState::Repaired);
    REQUIRE(res.elements.size() == 1);
    CHECK_FALSE(res.usable());

    const Drawing dr = addDrawing(d, UnitSystem::Metric, "Repaired");
    d.run(api::drawing::annotationAddCommand(dr.id, dr.sheets[0].id, lengthOf(1, frontOf(d), ref)));
    // A second one on a vertex that is Exact, to show only the repaired one is held back.
    Annotation exact = lengthOf(2, frontOf(d), refTo(d, vertexAt(d.shape(), {0, 0, 0})));
    exact.refs.push_back(refTo(d, vertexAt(d.shape(), {40, 0, 0})));
    exact.textPos = {0, -30};
    d.run(api::drawing::annotationAddCommand(dr.id, dr.sheets[0].id, exact));
    {
        const ResolvedAnnotations r = resolve(d);
        checkBroken(resolvedOf(r, 1), "Repaired, not confirmed");
        CHECK(resolvedOf(r, 2).status == AnnotationStatus::Ok);
    }

    // Confirmed as the reference review confirms a repair: the stored reference's repairConfirmed set through its
    // owner's edit, one undo step; nothing else of it changes.
    Annotation confirmed = stored(d, 1);
    REQUIRE(confirmed.refs[0].topo);
    CHECK_FALSE(confirmed.refs[0].topo->repairConfirmed);
    confirmed.refs[0].topo->repairConfirmed = true;
    const doc::Command edit = api::drawing::annotationEditCommand(dr.id, confirmed, "Confirm Reference");
    CHECK(edit.argsJson.find("\"repairConfirmed\":true") != std::string::npos);
    d.run(edit);
    CHECK(stored(d, 1).refs[0].topo->repairConfirmed);
    CHECK(stored(d, 1).refs[0].topo->names == ref.topo->names); // the same reference, confirmed
    const ResolvedAnnotations confirmedNow = resolve(d);
    const ResolvedAnnotation& now = resolvedOf(confirmedNow, 1);
    INFO(now.reason);
    CHECK(now.status == AnnotationStatus::Ok);
    REQUIRE(now.values.size() == 1);
    CHECK(now.values[0] == Approx(40).margin(1e-9));
    CHECK(now.text == std::vector<std::string>{"40"});

    // The confirmation is stored: written and read back, it still resolves.
    auto back = doc::drawingFromJson(doc::drawingToJson(d.state->drawings->drawings[0]));
    REQUIRE(back);
    CHECK(findAnnotation(back->sheets[0], confirmed.id)->refs[0].topo->repairConfirmed);
}

TEST_CASE("Every corner of a block can be picked in every orthographic view, also where a face is seen edge on",
          "[drawing][annotations][pick]")
{
    // A model edge that bounds a face seen edge on (the front face in the top view) is still that edge in the view's
    // lines: its ends snap and it can be dimensioned (the hidden-line projection drew it as an outline with no edge).
    Doc d;
    block(d);
    const Drawing dr = addDrawing(d, UnitSystem::Metric, "Corners");
    auto cache = std::make_shared<api::drawing::ViewCache>();
    JobContext ctx;
    auto sheet = api::drawing::makeSheet(*d.state, *d.built, dr.id, 0, ctx, cache.get());
    REQUIRE(sheet);
    const Drawing& current = d.state->drawings->drawings[0];
    const api::drawing::ViewCache::Lookup look =
        cache->lookup(api::drawing::sheetInputs(*d.state, *d.built, current, 0));
    REQUIRE(look.missing.empty());
    // The views' corners in their own coordinates: front (x, z), top (x, y), right (y, z).
    const std::vector<std::pair<std::string, std::vector<Vec2>>> corners = {
        {"Front", {{0, 0}, {40, 0}, {40, 20}, {0, 20}}},
        {"Top", {{0, 0}, {40, 0}, {40, 30}, {0, 30}}},
        {"Right", {{0, 0}, {30, 0}, {30, 20}, {0, 20}}},
    };
    for (const auto& [name, points] : corners) {
        const PlacedView* pv = nullptr;
        for (const PlacedView& v : sheet->views) {
            pv = v.name == name ? &v : pv;
        }
        REQUIRE(pv != nullptr);
        for (const Vec2 p : points) {
            const Vec2 at{pv->position.x + pv->scale * (p.x - pv->anchor.x),
                          pv->position.y + pv->scale * (p.y - pv->anchor.y)};
            INFO(name << " view corner " << p.x << ", " << p.y);
            const auto picks =
                api::drawing::pickGeometry(*d.state, *d.built, current, 0, *sheet, look.state, at, 0.5, pv->id);
            REQUIRE_FALSE(picks.empty());
            CHECK(picks[0].shape == api::drawing::PickCandidate::Shape::Point);
            CHECK(picks[0].distance < 1e-9);
            CHECK(api::drawing::makeReference(*d.built, picks[0]));
            int lines = 0;
            for (const auto& c : picks) {
                lines += c.shape == api::drawing::PickCandidate::Shape::Line ? 1 : 0;
            }
            CHECK(lines >= 2); // both edges that meet there
        }
    }
}
