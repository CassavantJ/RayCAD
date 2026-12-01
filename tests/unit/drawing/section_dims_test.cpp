// Dimensions on a section view's cut lines (ray_drawing/views.h sectionCut, ray_api/drawing.h pickGeometry,
// makeReference, resolveAnnotations), on documents built by the real features:
//   - a section across a block with a hole and a wall behind the plane: the cut's lines (the plane on the block's
//     faces, the hole's two walls) and the vertices where they meet are offered by a pick, referred to by the faces
//     they were cut from (GeomRef::section), and dimensioned: a cut width, the hole's wall distance, a vertex; the wall
//     beyond the plane, which the cut does not touch, is picked as in any other view (a model edge);
//   - the model edited (the hole moved and made larger): every value follows;
//   - the feature that made the hole removed: the dimensions on its walls are Broken (the face they were cut from is
//     gone), so is the one on the bottom line (the plane now crosses the bottom face once, not twice), never a value
//     measured from another line;
//   - a level section through the hole: its circle is a cut element, and its diameter follows the hole.
#include "drawing_doc.h"

#include <ray_drawing/annotations.h>
#include <ray_drawing/sheet.h>
#include <ray_drawing/views.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace ray;
using namespace ray::drawing;
using namespace ray::drawtest;
using api::drawing::PickCandidate;
using Catch::Approx;

namespace {

std::string sketchProps(const std::string& entities)
{
    return R"({"plane":{"principal":"xy"},"sketch":{"schema":1,"entities":[)" + entities + R"(],"constraints":[]}})";
}
std::string circleSketch(double x, double y, double r)
{
    return point(1, x, y) + R"(,{"id":")" + uuidText('e', 2) + R"(","type":"circle","center":")" + uuidText('e', 1) +
           R"(","radius":)" + num(r) + "}";
}

// A 40 x 30 x 20 block (sketch 1, extrude 2) with a hole through it (sketch 3, a circle; extrude 4, a cut) and a wall
// at its back 30 high (sketch 5, extrude 6, joined).
void part(Doc& d, double holeX, double holeR)
{
    d.addSketch(1, rectangle(1, 0, 0, 40, 30));
    d.addExtrude(2, 1, 20, "new");
    d.addSketch(3, circleSketch(holeX, 15, holeR));
    d.addExtrude(4, 3, 30, "cut");
    d.addSketch(5, rectangle(21, 0, 25, 40, 30));
    d.addExtrude(6, 5, 30, "join");
    d.build();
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

// Adds a section of view `parent` along the line a-b (parent view coordinates) to the document's drawing.
ViewId addSection(Doc& d, const std::string& parent, Vec2 a, Vec2 b, bool flip, Vec2 position, int n)
{
    Drawing dr = d.state->drawings->drawings[0];
    View s;
    s.id = ViewId{uuidOf('a', static_cast<std::uint64_t>(n))};
    s.name = "Section A-A";
    s.label = "A";
    s.kind = ViewKind::Section;
    s.parent = viewNamed(dr, parent).id;
    s.cutA = a;
    s.cutB = b;
    s.flip = flip;
    s.position = position;
    dr.sheets[0].views.push_back(s);
    d.run(api::drawing::setCommand(dr, "Add Section"));
    return s.id;
}

// The sheet as drawn, with its view geometry (for picking).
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

// The candidates at view point `p` (view coordinates, mm) of `view`.
std::vector<PickCandidate> pickAt(const Doc& d, const Drawn& drawn, const ViewId& view, Vec2 p)
{
    const PlacedView* pv = nullptr;
    for (const PlacedView& v : drawn.graphics.views) {
        pv = v.id == view ? &v : pv;
    }
    REQUIRE(pv != nullptr);
    const Vec2 at{pv->position.x + pv->scale * (p.x - pv->anchor.x), pv->position.y + pv->scale * (p.y - pv->anchor.y)};
    return api::drawing::pickGeometry(*d.state, *d.built, d.state->drawings->drawings[0], 0, drawn.graphics,
                                      drawn.state, at, 0.5, view);
}

// The nearest candidate of a shape at view point `p`, a cut element or a model element (`cut`), as a reference.
GeomRef refAt(const Doc& d, const Drawn& drawn, const ViewId& view, Vec2 p, PickCandidate::Shape shape, bool cut = true)
{
    INFO("pick at " << p.x << ", " << p.y);
    for (const PickCandidate& c : pickAt(d, drawn, view, p)) {
        if (c.shape == shape && c.cutFaces.empty() == !cut) {
            CHECK(c.distance < 1e-6);
            auto ref = api::drawing::makeReference(*d.built, c);
            REQUIRE(ref);
            CHECK(ref->section.has_value() == cut);
            CHECK(ref->topo.has_value() == !cut);
            return *ref;
        }
    }
    FAIL("nothing of that shape there");
    return {};
}

Annotation dimension(int n, const ViewId& view, AnnotationKind kind, LinearDir dir, std::vector<GeomRef> refs,
                     Vec2 textPos)
{
    Annotation a;
    a.id = AnnotationId{uuidOf('c', static_cast<std::uint64_t>(n))};
    a.view = view;
    a.kind = kind;
    a.dir = dir;
    a.refs = std::move(refs);
    a.textPos = textPos;
    return a;
}

ResolvedAnnotations resolve(const Doc& d)
{
    auto r = api::drawing::resolveAnnotations(*d.state, *d.built, d.state->drawings->drawings[0], 0);
    REQUIRE(r);
    return *r;
}
const ResolvedAnnotation& resolvedOf(const ResolvedAnnotations& r, int n)
{
    const auto it = r.find(AnnotationId{uuidOf('c', static_cast<std::uint64_t>(n))});
    REQUIRE(it != r.end());
    return it->second;
}
void checkValue(const ResolvedAnnotations& r, int n, double value)
{
    const ResolvedAnnotation& a = resolvedOf(r, n);
    INFO("annotation " << n << ": " << a.reason);
    REQUIRE(a.status == AnnotationStatus::Ok);
    REQUIRE(a.values.size() == 1);
    CHECK(a.values[0] == Approx(value).margin(1e-9));
}
void checkBroken(const ResolvedAnnotations& r, int n, const std::string& why)
{
    const ResolvedAnnotation& a = resolvedOf(r, n);
    INFO("annotation " << n << ": " << a.reason);
    CHECK(a.status == AnnotationStatus::Broken);
    CHECK(a.reason.find(why) != std::string::npos);
    CHECK(a.values.empty());
    REQUIRE(a.text.size() == 1);
    CHECK(a.text[0] == "?");
}

} // namespace

TEST_CASE("Dimensions on a section's cut lines measure the cut and follow the model", "[drawing][section][annotations]")
{
    Doc d;
    part(d, 20, 5);
    const Drawing dr = addDrawing(d, UnitSystem::Metric, "Section");
    // The top view cut along y = 15, looking along +y (as the front view): x is the model's x, y its z.
    const ViewId section = addSection(d, "Top", {-5, 15}, {45, 15}, false, {300, 230}, 1);
    const Drawn drawn = draw(d);
    using S = PickCandidate::Shape;

    // The cut lines: the left face's (x = 0), the hole's two walls (x = 15, 25), the bottom face's left piece; a
    // vertex where the bottom line meets the left wall of the hole (two faces) and one at the top of its right wall.
    const GeomRef left = refAt(d, drawn, section, {0, 10}, S::Line);
    const GeomRef wall1 = refAt(d, drawn, section, {15, 10}, S::Line);
    const GeomRef wall2 = refAt(d, drawn, section, {25, 10}, S::Line);
    const GeomRef bottom = refAt(d, drawn, section, {7, 0}, S::Line);
    const GeomRef corner = refAt(d, drawn, section, {0, 0}, S::Point);
    const GeomRef holeTop = refAt(d, drawn, section, {25, 20}, S::Point);
    REQUIRE(left.section);
    CHECK(left.section->kind == kernel::SubKind::Edge);
    CHECK(left.section->faces.size() == 1);
    CHECK(left.section->siblings == 1);
    CHECK(left.section->ordinal == 0);
    // The hole's walls: two lines of the plane on the same face (siblings), or of its two halves (one each).
    REQUIRE(wall1.section);
    REQUIRE(wall2.section);
    CHECK(wall1.section->name != wall2.section->name);
    // The bottom face is crossed twice (either side of the hole): siblings, the left one first.
    REQUIRE(bottom.section);
    CHECK(bottom.section->siblings == 2);
    CHECK(bottom.section->ordinal == 1);
    REQUIRE(corner.section);
    CHECK(corner.section->kind == kernel::SubKind::Vertex);
    CHECK(corner.section->faces.size() == 2);
    REQUIRE(holeTop.section);
    CHECK(holeTop.section->kind == kernel::SubKind::Vertex);
    // The name is the one sectionCutName gives for its faces' names.
    {
        const doc::BuiltBody& b = d.built->bodies.at(d.body());
        auto resolver = naming::makeResolver({naming::ResolverBody{d.body(), b.map, b.shape}});
        const naming::Resolved face = resolver->resolve(left.section->faces[0]);
        REQUIRE(face.state == naming::ResolveState::Exact);
        const naming::TopoName name =
            sectionCutName(section, kernel::SubKind::Edge, {b.map.namesOf(face.elements[0]).front()}, 0, 1);
        CHECK(name.id == left.section->name);
        CHECK(name.role == "section.cut");
        CHECK(name.origin == FeatureId{section.value});
    }
    // The wall beyond the plane is not cut: its top edge is the model's own edge, picked as in any other view.
    const GeomRef wallTop = refAt(d, drawn, section, {20, 30}, S::Line, false);
    CHECK(wallTop.topo->kind == kernel::SubKind::Edge);
    const GeomRef wallCorner = refAt(d, drawn, section, {0, 30}, S::Point, false);

    using AK = AnnotationKind;
    using LD = LinearDir;
    const std::vector<Annotation> dims = {
        dimension(1, section, AK::Linear, LD::Horizontal, {left, wall1}, {0, -20}),     // a cut width
        dimension(2, section, AK::Linear, LD::Horizontal, {wall1, wall2}, {0, 30}),     // the hole's walls
        dimension(3, section, AK::Linear, LD::Vertical, {bottom, wallTop}, {-30, 0}),   // cut line to model edge
        dimension(4, section, AK::Linear, LD::Horizontal, {corner, holeTop}, {0, -30}), // two cut vertices
        dimension(5, section, AK::Linear, LD::Vertical, {corner, wallCorner}, {40, 0}), // cut vertex to model vertex
    };
    for (const Annotation& a : dims) {
        d.run(api::drawing::annotationAddCommand(dr.id, dr.sheets[0].id, a));
    }
    {
        const ResolvedAnnotations r = resolve(d);
        checkValue(r, 1, 15);
        checkValue(r, 2, 10);
        checkValue(r, 3, 30);
        checkValue(r, 4, 25);
        checkValue(r, 5, 30);
    }
    // Stored and read back, the references are the same.
    {
        auto back = doc::drawingFromJson(doc::drawingToJson(d.state->drawings->drawings[0]));
        REQUIRE(back);
        const Annotation* a = findAnnotation(back->sheets[0], dims[3].id);
        REQUIRE(a != nullptr);
        REQUIRE(a->refs.size() == 2);
        REQUIRE(a->refs[0].section);
        CHECK(a->refs[0].section->kind == kernel::SubKind::Vertex);
        CHECK(a->refs[0].section->name == corner.section->name);
        CHECK(naming::toJson(a->refs[0].section->faces[1]) == naming::toJson(corner.section->faces[1]));
        CHECK(doc::drawingToJson(*back) == doc::drawingToJson(d.state->drawings->drawings[0]));
    }

    // The hole moved 2 mm right and made 12 mm across: walls at 16 and 28.
    d.run("feature.edit",
          R"({"id":")" + uuidText('f', 3) + R"(","props":)" + sketchProps(circleSketch(22, 15, 6)) + "}");
    d.build();
    {
        const ResolvedAnnotations r = resolve(d);
        checkValue(r, 1, 16);
        checkValue(r, 2, 12);
        checkValue(r, 3, 30);
        checkValue(r, 4, 28);
        checkValue(r, 5, 30);
    }
    // The block made 10 mm longer to the right: the cut lines on its top and bottom stretch; nothing measured moves.
    d.run("feature.edit",
          R"({"id":")" + uuidText('f', 1) + R"(","props":)" + sketchProps(rectangle(1, 0, 0, 50, 30)) + "}");
    d.build();
    {
        const ResolvedAnnotations r = resolve(d);
        checkValue(r, 1, 16);
        checkValue(r, 2, 12);
        checkValue(r, 3, 30);
        checkValue(r, 4, 28);
        checkValue(r, 5, 30);
    }

    // The hole's feature removed: the faces the walls were cut from are gone. Broken, never another line measured;
    // and the bottom face is crossed once now, not twice, so which piece it was cannot be told.
    d.run("feature.remove", R"({"id":")" + uuidText('f', 4) + R"("})");
    d.build();
    {
        const ResolvedAnnotations r = resolve(d);
        checkBroken(r, 1, "Reference 2: the face it was cut from resolves Broken");
        checkBroken(r, 2, "the face it was cut from resolves Broken");
        checkBroken(
            r, 3,
            "Reference 1: the cutting plane now crosses the face it was cut from once (twice when it was picked)");
        checkBroken(r, 4, "Reference 2: the face it was cut from resolves Broken");
        checkValue(r, 5, 30); // the block's corner and the wall's: neither on the hole
    }
}

TEST_CASE("A level section through a hole shows its circle; its diameter follows the hole",
          "[drawing][section][annotations]")
{
    Doc d;
    part(d, 20, 5);
    const Drawing dr = addDrawing(d, UnitSystem::Metric, "Level");
    // The front view cut at z = 10, looking down: x is the model's x, y its y.
    const ViewId section = addSection(d, "Front", {-5, 10}, {45, 10}, true, {300, 230}, 2);
    const Drawn drawn = draw(d);
    const GeomRef circle = refAt(d, drawn, section, {25, 15}, PickCandidate::Shape::Circle);
    REQUIRE(circle.section);
    CHECK(circle.section->kind == kernel::SubKind::Edge);
    // Its centre too (a whole circle's centre point of the same cut edge).
    bool centre = false;
    for (const PickCandidate& c : pickAt(d, drawn, section, {20, 15})) {
        centre = centre || (c.point == RefPoint::Centre && !c.cutFaces.empty());
    }
    CHECK(centre);
    d.run(api::drawing::annotationAddCommand(
        dr.id, dr.sheets[0].id,
        dimension(1, section, AnnotationKind::Diameter, LinearDir::Horizontal, {circle}, {30, 30})));
    checkValue(resolve(d), 1, 10);
    d.run("feature.edit",
          R"({"id":")" + uuidText('f', 3) + R"(","props":)" + sketchProps(circleSketch(20, 15, 4)) + "}");
    d.build();
    checkValue(resolve(d), 1, 8);
    // Drawn: the sheet shows the dimension with its value.
    JobContext ctx;
    auto sheet = api::drawing::makeSheet(*d.state, *d.built, dr.id, 0, ctx);
    REQUIRE(sheet);
    bool written = false;
    for (const Prim& p : sheet->prims) {
        written = written || (p.annotation && p.kind == Prim::Kind::Text && p.text.find('8') != std::string::npos);
    }
    CHECK(written);
}

TEST_CASE("A section's cut names its lines from the faces it crossed, siblings in view order", "[drawing][section]")
{
    Doc d;
    part(d, 20, 5);
    const Drawing dr = addDrawing(d, UnitSystem::Metric, "Cut");
    const ViewId id = addSection(d, "Top", {-5, 15}, {45, 15}, false, {300, 230}, 3);
    const SheetInputs inputs = api::drawing::sheetInputs(*d.state, *d.built, d.state->drawings->drawings[0], 0);
    const ViewInput& in = inputs.inputs.at(id);
    REQUIRE(sectioned(in));
    JobContext ctx;
    auto cut = sectionCut(in, ctx);
    REQUIRE(cut);
    REQUIRE((*cut)->bodies.size() == 1);
    const CutBody& b = (*cut)->bodies[0];
    CHECK_FALSE(b.whole);
    // The same cut again is the one kept.
    auto again = sectionCut(in, ctx);
    REQUIRE(again);
    CHECK(again->get() == cut->get());
    // Every cut element lies on the plane (y = 15) and every sibling group is numbered 1..n in view order.
    std::map<std::pair<kernel::SubKind, std::vector<kernel::SubId>>, std::vector<const CutElement*>> groups;
    for (const CutElement& e : b.cuts) {
        if (e.sub.kind == kernel::SubKind::Vertex) {
            auto p = kernel::vertexPoint(b.shape, e.sub);
            REQUIRE(p);
            CHECK(p->y == Approx(15).margin(1e-9));
        } else {
            auto c = kernel::curveInfo(b.shape, e.sub);
            REQUIRE(c);
            CHECK(c->start.y == Approx(15).margin(1e-9));
            CHECK(c->end.y == Approx(15).margin(1e-9));
        }
        groups[{e.sub.kind, e.faces}].push_back(&e);
    }
    for (const auto& [key, list] : groups) {
        std::vector<std::uint32_t> ordinals;
        for (const CutElement* e : list) {
            CHECK(e->siblings == list.size());
            ordinals.push_back(e->ordinal);
        }
        std::sort(ordinals.begin(), ordinals.end());
        for (std::size_t i = 0; i < ordinals.size(); ++i) {
            CHECK(ordinals[i] == (list.size() == 1 ? 0 : i + 1));
        }
    }
    // The bottom face's two pieces: the left one is 1.
    int bottoms = 0;
    for (const CutElement& e : b.cuts) {
        if (e.sub.kind != kernel::SubKind::Edge || e.siblings != 2) {
            continue;
        }
        auto c = kernel::curveInfo(b.shape, e.sub);
        REQUIRE(c);
        if (std::abs(c->start.z) < 1e-9 && std::abs(c->end.z) < 1e-9) {
            ++bottoms;
            CHECK(e.ordinal == ((c->start.x + c->end.x) / 2 < 20 ? 1u : 2u));
        }
    }
    CHECK(bottoms == 2);
    // A model edge beyond the plane is one piece of itself; one on the removed side has none.
    const kernel::SubId wallTop = lineEdge(d.shape(), {0, 25, 30}, {40, 25, 30});
    CHECK(b.piecesOf(wallTop).size() == 1);
    const kernel::SubId frontBottom = lineEdge(d.shape(), {0, 0, 0}, {40, 0, 0});
    CHECK(b.piecesOf(frontBottom).empty());
    (void)dr;
}
