// Dimensions as the drafter works them (feature-gaps.md 2.4), on documents built by the real features (a 40 x 30 x 20
// block with a 10 mm hole made by the hole feature):
//   - the last good value: a dimension broken by a model edit keeps the text it last measured (Annotation::lastGood,
//     drawing.annotation.remember), stored only when kept, drawn after its "?" in parentheses and struck through, all
//     in Pen::Broken (so PDF and DXF mark it alike), never as a value; cleared again by the same command.
//   - decimals per dimension (Annotation::decimals) and per tolerance (Tolerance::decimals) over the style's: lengths,
//     angles, tolerances, limits, a hole callout and a feature control frame, ISO and ASME inch; stored only when set.
//   - the dimension line apart from its text (Annotation::lineOffset): the line and extension lines where the offset
//     says, the text on the line where its position is along it, PlacedAnnotation::line for the grip.
#include "drawing_doc.h"

#include <ray_drawing/annotations.h>
#include <ray_drawing/output.h>
#include <ray_drawing/sheet.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <numbers>

using namespace ray;
using namespace ray::drawing;
using namespace ray::drawtest;
using Catch::Approx;

namespace {

// The block with the hole: sketch 1 extruded by 2 (body 'b' 1), datum plane 3 on its top, sketch 4 the hole's centre at
// (15, 12), hole feature 5 (10 mm, through).
void blockWithHole(Doc& d)
{
    d.addSketch(1, rectangle(1, 0, 0, 40, 30));
    d.addExtrude(2, 1, 20, "new");
    d.addFeature("datum_plane", 3, R"({"base":{"principal":"xy"},"offset":"20 mm"})");
    d.addSketch(4, point(20, 15, 12), 3);
    d.addFeature("hole", 5,
                 R"({"diameter":10,"end":"through","kind":"simple","sketch":")" + uuidText('f', 4) + R"(","target":")" +
                     uuidText('b', 1) + R"("})");
    d.build();
}

AnnotationId idOf(int n)
{
    return AnnotationId{uuidOf('c', static_cast<std::uint64_t>(n))};
}

Annotation annotation(int n, AnnotationKind kind, const ViewId& view, std::vector<GeomRef> refs, Vec2 textPos)
{
    Annotation a;
    a.id = idOf(n);
    a.view = view;
    a.kind = kind;
    a.refs = std::move(refs);
    a.textPos = textPos;
    return a;
}

const Drawing& drawingOf(const Doc& d)
{
    return d.state->drawings->drawings[0];
}

const Annotation& stored(const Doc& d, int n)
{
    const Annotation* a = findAnnotation(drawingOf(d).sheets[0], idOf(n));
    REQUIRE(a != nullptr);
    return *a;
}

ResolvedAnnotation resolvedOf(const Doc& d, int n)
{
    auto r = api::drawing::resolveAnnotations(*d.state, *d.built, drawingOf(d), 0);
    REQUIRE(r);
    const auto it = r->find(idOf(n));
    REQUIRE(it != r->end());
    return it->second;
}

SheetGraphics sheetOf(const Doc& d)
{
    JobContext ctx;
    auto s = api::drawing::makeSheet(*d.state, *d.built, drawingOf(d).id, 0, ctx);
    REQUIRE(s);
    return *s;
}

std::vector<const Prim*> primsOf(const SheetGraphics& g, int n)
{
    std::vector<const Prim*> out;
    for (const Prim& p : g.prims) {
        if (p.annotation == idOf(n)) {
            out.push_back(&p);
        }
    }
    return out;
}

} // namespace

TEST_CASE("A broken dimension shows the value it last measured, struck through, never as a value",
          "[drawing][annotations][lastgood]")
{
    Doc d;
    blockWithHole(d);
    const Drawing dr = addDrawing(d, UnitSystem::Metric, "Hole");
    const ViewId top = dr.sheets[0].views[1].id;
    const GeomRef hole = refTo(d, circleEdge(d.shape(), {15, 12, 20}, 5));
    d.run(api::drawing::annotationAddCommand(dr.id, dr.sheets[0].id,
                                             annotation(1, AnnotationKind::Diameter, top, {hole}, {40, 30})));
    // Nothing kept: nothing stored (an older document keeps its bytes and hash).
    CHECK(stored(d, 1).lastGood.empty());
    CHECK(doc::drawingToJson(drawingOf(d)).find("lastGood") == std::string::npos);
    const ResolvedAnnotation ok = resolvedOf(d, 1);
    REQUIRE(ok.status == AnnotationStatus::Ok);
    REQUIRE(ok.text == std::vector<std::string>{"Ø10"});

    // The hole deleted: Broken. The drawing view keeps what it showed (the command it runs).
    d.run("feature.remove", R"({"id":")" + uuidText('f', 5) + R"("})");
    d.build();
    REQUIRE(resolvedOf(d, 1).status == AnnotationStatus::Broken);
    d.run(api::drawing::annotationRememberCommand(dr.id, {{idOf(1), ok.text}}));
    CHECK(stored(d, 1).lastGood == std::vector<std::string>{"Ø10"});
    // Stored with the annotation: it comes back from the stored form (a save and an open read the same).
    const std::string json = doc::drawingToJson(drawingOf(d));
    CHECK(json.find(R"("lastGood":["Ø10"])") != std::string::npos);
    auto back = doc::drawingFromJson(json);
    REQUIRE(back);
    REQUIRE(findAnnotation(back->sheets[0], idOf(1)) != nullptr);
    CHECK(findAnnotation(back->sheets[0], idOf(1))->lastGood == std::vector<std::string>{"Ø10"});
    // Still Broken, and its resolved text has no value.
    const ResolvedAnnotation broken = resolvedOf(d, 1);
    CHECK(broken.status == AnnotationStatus::Broken);
    CHECK(broken.values.empty());
    CHECK(broken.text == std::vector<std::string>{"Ø?"});

    // Drawn: "Ø?" then "(Ø10)" struck through, every prim in Pen::Broken; never a bare "Ø10".
    const SheetGraphics g = sheetOf(d);
    const auto prims = primsOf(g, 1);
    REQUIRE_FALSE(prims.empty());
    const Prim* question = nullptr;
    const Prim* stale = nullptr;
    for (const Prim* p : prims) {
        CHECK(p->pen == Pen::Broken);
        if (p->kind == Prim::Kind::Text) {
            CHECK(p->text != "Ø10");
            if (p->text == "Ø?") {
                question = p;
            } else if (p->text == "(Ø10)") {
                stale = p;
            }
        }
    }
    REQUIRE(question != nullptr);
    REQUIRE(stale != nullptr);
    CHECK(stale->pts[0].y < question->pts[0].y); // under the "?"
    // A line through the stale text: level with its middle, across its width.
    const double w = textWidth("(Ø10)", stale->height);
    bool struck = false;
    for (const Prim* p : prims) {
        if (p->kind == Prim::Kind::Line && p->pts.size() == 2) {
            const double y = stale->pts[0].y + 0.4 * stale->height;
            struck = struck || (std::abs(p->pts[0].y - y) < 1e-9 && std::abs(p->pts[1].y - y) < 1e-9 &&
                                std::abs(p->pts[0].x - stale->pts[0].x) < 1e-9 &&
                                std::abs(p->pts[1].x - (stale->pts[0].x + w)) < 1e-9);
        }
    }
    CHECK(struck);
    // Its box holds both lines; it is still Broken on the sheet.
    for (const PlacedAnnotation& p : g.annotations) {
        if (p.id == idOf(1)) {
            CHECK(p.status == AnnotationStatus::Broken);
            CHECK(p.box.min.y < stale->pts[0].y);
        }
    }
    // DXF: the stale text on the BROKEN layer, as on the screen and the PDF (the same prims).
    const std::string dxf = sheetDxf(g, UnitSystem::Metric);
    const std::size_t at = dxf.find("(%%c10)");
    REQUIRE(at != std::string::npos);
    const std::size_t entity = dxf.rfind("0\nTEXT\n", at);
    REQUIRE(entity != std::string::npos);
    CHECK(dxf.substr(entity, at - entity).find("\nBROKEN\n") != std::string::npos);

    // Cleared by the same command (an empty text): "?" alone again, and nothing stored.
    d.run(api::drawing::annotationRememberCommand(dr.id, {{idOf(1), {}}}));
    CHECK(stored(d, 1).lastGood.empty());
    CHECK(doc::drawingToJson(drawingOf(d)).find("lastGood") == std::string::npos);
    const SheetGraphics cleared = sheetOf(d);
    for (const Prim* p : primsOf(cleared, 1)) {
        if (p->kind == Prim::Kind::Text) {
            CHECK(p->text == "Ø?");
        }
    }
}

TEST_CASE("A dimension's own decimals, and its tolerance's, over the style's", "[drawing][annotations][decimals]")
{
    const DimStyle iso = defaultDimStyle(DimStandard::Iso, UnitSystem::Metric);
    const DimStyle asme = defaultDimStyle(DimStandard::Asme, UnitSystem::Inch);
    Annotation a;
    a.kind = AnnotationKind::Linear;
    // ISO, the style's 2 places; its own 3, 0; trailing zeros still removed.
    CHECK(valueText(a, 12.3456, false, iso, UnitSystem::Metric).plain() == "12.35");
    a.decimals = 3;
    CHECK(valueText(a, 12.3456, false, iso, UnitSystem::Metric).plain() == "12.346");
    CHECK(valueText(a, 12.5, false, iso, UnitSystem::Metric).plain() == "12.5");
    a.decimals = 0;
    CHECK(valueText(a, 12.3456, false, iso, UnitSystem::Metric).plain() == "12");
    // The tolerance follows the value's places, or has its own.
    a.decimals = 1;
    a.tolerance.kind = Tolerance::Kind::Symmetric;
    a.tolerance.upper = 0.0123;
    CHECK(valueText(a, 12.3456, false, iso, UnitSystem::Metric).plain() == "12.3 ±0");
    a.tolerance.decimals = 3;
    CHECK(valueText(a, 12.3456, false, iso, UnitSystem::Metric).plain() == "12.3 ±0.012");
    a.tolerance.kind = Tolerance::Kind::Deviation;
    a.tolerance.lower = -0.0234;
    const ValueText dev = valueText(a, 12.3456, false, iso, UnitSystem::Metric);
    CHECK(dev.text == "12.3");
    CHECK(dev.upper == "+0.012");
    CHECK(dev.lower == "-0.023");
    // Limits are values: the value's places.
    a.tolerance.kind = Tolerance::Kind::Limits;
    a.tolerance.upper = 0.1;
    a.tolerance.lower = -0.1;
    const ValueText lim = valueText(a, 12.3456, false, iso, UnitSystem::Metric);
    CHECK(lim.upper == "12.4");
    CHECK(lim.lower == "12.2");
    // ASME inches keep trailing zeros to the dimension's own places.
    Annotation b;
    b.kind = AnnotationKind::Linear;
    CHECK(valueText(b, 12.7, false, asme, UnitSystem::Inch).plain() == ".500");
    b.decimals = 4;
    CHECK(valueText(b, 12.7, false, asme, UnitSystem::Inch).plain() == ".5000");
    b.tolerance.kind = Tolerance::Kind::Symmetric;
    b.tolerance.upper = 0.127;
    CHECK(valueText(b, 12.7, false, asme, UnitSystem::Inch).plain() == ".5000 ±.0050");
    b.tolerance.decimals = 3;
    CHECK(valueText(b, 12.7, false, asme, UnitSystem::Inch).plain() == ".5000 ±.005");
    // An angle: degrees to its own places.
    Annotation c;
    c.kind = AnnotationKind::Angular;
    CHECK(valueText(c, 30.123 * std::numbers::pi / 180, true, iso, UnitSystem::Metric).plain() == "30.1°");
    c.decimals = 2;
    CHECK(valueText(c, 30.123 * std::numbers::pi / 180, true, iso, UnitSystem::Metric).plain() == "30.12°");
    // A hole callout's sizes and a feature control frame's tolerance.
    Annotation callout;
    callout.kind = AnnotationKind::HoleCallout;
    ResolvedAnnotation r;
    r.status = AnnotationStatus::Ok;
    r.hole = HoleSpec{};
    r.hole->diameter = 6.35;
    r.hole->through = true;
    CHECK(annotationText(callout, r, asme, UnitSystem::Inch) == std::vector<std::string>{"Ø.250 THRU"});
    callout.decimals = 2;
    CHECK(annotationText(callout, r, asme, UnitSystem::Inch) == std::vector<std::string>{"Ø.25 THRU"});
    Annotation fcf;
    fcf.kind = AnnotationKind::FeatureControl;
    fcf.tolValue = 0.0254;
    CHECK(annotationText(fcf, r, asme, UnitSystem::Inch) == std::vector<std::string>{"position|.001"});
    fcf.decimals = 4;
    CHECK(annotationText(fcf, r, asme, UnitSystem::Inch) == std::vector<std::string>{"position|.0010"});
}

TEST_CASE("Decimals are stored only when set, and checked", "[drawing][annotations][decimals]")
{
    Doc d;
    blockWithHole(d);
    const Drawing dr = addDrawing(d, UnitSystem::Metric, "Hole");
    const ViewId front = dr.sheets[0].views[0].id;
    Annotation a =
        annotation(1, AnnotationKind::Linear, front, {refTo(d, lineEdge(d.shape(), {0, 0, 0}, {40, 0, 0}))}, {0, -15});
    d.run(api::drawing::annotationAddCommand(dr.id, dr.sheets[0].id, a));
    // Not set: no key (the ISO style is the default, not stored either).
    CHECK(doc::drawingToJson(drawingOf(d)).find(R"("decimals")") == std::string::npos);
    // Set: written on the annotation and in its tolerance; read back the same.
    a.decimals = 3;
    a.tolerance.kind = Tolerance::Kind::Symmetric;
    a.tolerance.upper = 0.05;
    a.tolerance.decimals = 4;
    d.run(api::drawing::annotationEditCommand(dr.id, a));
    CHECK(stored(d, 1).decimals == 3);
    CHECK(stored(d, 1).tolerance.decimals == 4);
    const std::string json = doc::drawingToJson(drawingOf(d));
    CHECK(json.find(R"("decimals":3)") != std::string::npos);
    CHECK(json.find(R"("decimals":4)") != std::string::npos);
    auto back = doc::drawingFromJson(json);
    REQUIRE(back);
    CHECK(findAnnotation(back->sheets[0], idOf(1))->decimals == 3);
    CHECK(findAnnotation(back->sheets[0], idOf(1))->tolerance.decimals == 4);
    // Measured and written with them.
    CHECK(resolvedOf(d, 1).text == std::vector<std::string>{"40 ±0.05"});
    // Out of range: refused.
    std::string bad = api::drawing::annotationEditCommand(dr.id, a).argsJson;
    const std::size_t at = bad.find(R"("decimals":3)");
    REQUIRE(at != std::string::npos);
    bad.replace(at, 12, R"("decimals":9)");
    CHECK_FALSE(doc::builtinCommandRegistry()->find("drawing.annotation.edit")->apply(d.state, bad));
    // Unset again: no key.
    a.decimals.reset();
    a.tolerance = {};
    d.run(api::drawing::annotationEditCommand(dr.id, a));
    const std::string plain = api::drawing::annotationEditCommand(dr.id, stored(d, 1)).argsJson;
    CHECK(plain.find("decimals") == std::string::npos);
}

TEST_CASE("A dimension line apart from its text: its offset stored, the text on it, the extension lines to it",
          "[drawing][annotations][lineoffset]")
{
    Doc d;
    blockWithHole(d);
    const Drawing dr = addDrawing(d, UnitSystem::Metric, "Hole");
    const ViewId front = dr.sheets[0].views[0].id;
    const SheetGraphics plain = sheetOf(d);
    const PlacedView* pv = nullptr;
    for (const PlacedView& p : plain.views) {
        if (p.id == front) {
            pv = &p;
        }
    }
    REQUIRE(pv != nullptr);
    const auto onSheet = [&](Vec2 v) {
        return Vec2{pv->position.x + pv->scale * (v.x - pv->anchor.x),
                    pv->position.y + pv->scale * (v.y - pv->anchor.y)};
    };
    // The top edge's width (front view: x right, z up), the text 8 view mm above it.
    const Vec2 P1 = onSheet({0, 20}), P2 = onSheet({40, 20});
    const Vec2 textSheet = onSheet({20, 28});
    Annotation a = annotation(1, AnnotationKind::Linear, front,
                              {refTo(d, vertexAt(d.shape(), {0, 0, 20})), refTo(d, vertexAt(d.shape(), {40, 0, 20}))},
                              {textSheet.x - pv->position.x, textSheet.y - pv->position.y});
    d.run(api::drawing::annotationAddCommand(dr.id, dr.sheets[0].id, a));
    const auto placedOf = [&](const SheetGraphics& g) {
        for (const PlacedAnnotation& p : g.annotations) {
            if (p.id == idOf(1)) {
                return p;
            }
        }
        FAIL("not placed");
        return g.annotations.front();
    };
    // The line through the text: its offset is the text's height over the edge; no key stored.
    {
        const SheetGraphics g = sheetOf(d);
        const PlacedAnnotation p = placedOf(g);
        REQUIRE(p.line);
        CHECK(p.line->normal.x == Approx(0).margin(1e-12));
        CHECK(p.line->normal.y == Approx(1));
        CHECK(p.line->offset == Approx(textSheet.y - P1.y));
        CHECK(p.line->a.x == Approx(P1.x));
        CHECK(p.line->b.x == Approx(P2.x));
        CHECK(doc::drawingToJson(drawingOf(d)).find("lineOffset") == std::string::npos);
    }
    // The line 20 mm above the edge, the text left where it was: the line and its text move, the text keeps its
    // place along it, the extension lines reach past it.
    a.lineOffset = 20;
    d.run(api::drawing::annotationEditCommand(dr.id, a));
    CHECK(doc::drawingToJson(drawingOf(d)).find(R"("lineOffset":20)") != std::string::npos);
    auto back = doc::drawingFromJson(doc::drawingToJson(drawingOf(d)));
    REQUIRE(back);
    CHECK(findAnnotation(back->sheets[0], idOf(1))->lineOffset == 20);
    const DimStyle style = drawingOf(d).style;
    const auto check = [&](double alongX) {
        const SheetGraphics g = sheetOf(d);
        const PlacedAnnotation p = placedOf(g);
        REQUIRE(p.line);
        CHECK(p.line->offset == Approx(20));
        CHECK(p.line->a.y == Approx(P1.y + 20));
        bool dimLine = false, ext1 = false, ext2 = false;
        const Prim* text = nullptr;
        for (const Prim* x : primsOf(g, 1)) {
            if (x->kind == Prim::Kind::Text) {
                text = x;
            }
            if (x->kind != Prim::Kind::Line) {
                continue;
            }
            const Vec2 s = x->pts[0], e = x->pts[1];
            dimLine = dimLine || (std::abs(s.y - (P1.y + 20)) < 1e-9 && std::abs(e.y - (P1.y + 20)) < 1e-9);
            for (const auto& [P, hit] : {std::pair{P1, &ext1}, std::pair{P2, &ext2}}) {
                *hit = *hit || (std::abs(s.x - P.x) < 1e-9 && std::abs(e.x - P.x) < 1e-9 &&
                                std::abs(s.y - (P.y + style.extensionGap)) < 1e-9 &&
                                std::abs(e.y - (P.y + 20 + style.extensionOvershoot)) < 1e-9);
            }
        }
        CHECK(dimLine);
        CHECK(ext1);
        CHECK(ext2);
        REQUIRE(text != nullptr);
        CHECK(text->text == "40");
        CHECK(text->pts[0].x == Approx(alongX)); // where the text is along the line
        CHECK(text->pts[0].y > P1.y + 20);       // on the line (above it, ISO)
        CHECK(text->pts[0].y < P1.y + 20 + style.textHeight * 2);
        CHECK(p.textAt.y == Approx(textSheet.y)); // its own position is as it was
    };
    check(textSheet.x);
    // The text moved along: the line stays.
    a.textPos.x += 5;
    d.run(api::drawing::annotationEditCommand(dr.id, a));
    check(textSheet.x + 5);
    // The value is the same whatever the line's place.
    CHECK(resolvedOf(d, 1).text == std::vector<std::string>{"40"});
}

TEST_CASE("drawing.annotation.remember refuses what is not an annotation's value", "[drawing][annotations][lastgood]")
{
    Doc d;
    blockWithHole(d);
    const Drawing dr = addDrawing(d, UnitSystem::Metric, "Hole");
    const ViewId top = dr.sheets[0].views[1].id;
    const GeomRef hole = refTo(d, circleEdge(d.shape(), {15, 12, 20}, 5));
    d.run(api::drawing::annotationAddCommand(dr.id, dr.sheets[0].id,
                                             annotation(1, AnnotationKind::Diameter, top, {hole}, {40, 30})));
    const doc::ICommandHandler* h = doc::builtinCommandRegistry()->find("drawing.annotation.remember");
    REQUIRE(h != nullptr);
    CHECK_FALSE(h->changesToolpathsOrGcode());
    const std::string drawing = R"({"drawing":")" + dr.id.value.toString() + R"(",)";
    // No such annotation; a text that is not lines of text; nothing given.
    CHECK_FALSE(h->apply(d.state, drawing + R"("values":[{"id":")" + uuidText('c', 9) + R"(","text":["1"]}]})"));
    CHECK_FALSE(h->apply(d.state, drawing + R"("values":[{"id":")" + uuidText('c', 1) + R"(","text":[1]}]})"));
    CHECK_FALSE(h->apply(d.state, drawing + R"("values":[]})"));
    // Several at once, one step.
    auto next = h->apply(d.state, drawing + R"("values":[{"id":")" + uuidText('c', 1) + R"(","text":["A","B"]}]})");
    REQUIRE(next);
    CHECK(findAnnotation((*next)->drawings->drawings[0].sheets[0], idOf(1))->lastGood ==
          std::vector<std::string>{"A", "B"});
}
