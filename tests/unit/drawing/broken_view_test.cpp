// Broken views (ray_drawing/model.h View::breaks; sheet.h ViewMap, the one mapping from a view to the sheet): on a
// document built by the real features, a bar 200 mm long with a hole near its middle and one near its end, its front
// view broken from x = 50 to x = 150:
//   - the mapping: the stretch taken out closes up to the gap, the anchor's piece stays, every sheet point maps back,
//     segments and arcs are clipped at the break lines; without breaks it is exactly position + scale * (p - anchor);
//   - the sheet: nothing of the view is drawn between the break lines but the break lines themselves (zigzag or
//     straight), the hole taken out has no centre line, the one beyond moved with its part, the box shortened;
//   - a dimension across the break measures the model's 200 mm, its line drawn across the gap with a break symbol, its
//     DXF DIMENSION entity's length factor giving 200 from the points on the sheet;
//   - picking: a vertex beyond the break is found where the sheet shows it and refers to the model's vertex; nothing is
//     offered in the gap; text positions map through the break and back;
//   - DXF output (the golden tests/golden/drawing/broken_bar_a3.dxf; RAYCAD_GOLDEN_PRODUCED and tools/update_golden.py
//     --suite drawing update it);
//   - stored and read back, defaults not written, and refused where it makes no sense.
#include "drawing_doc.h"
#include "dxf_dimension_check.h"

#include <ray_drawing/output.h>
#include <ray_drawing/sheet.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <numbers>

using namespace ray;
using namespace ray::drawing;
using namespace ray::drawtest;
using Catch::Approx;

namespace {

std::string circle(int first, double x, double y, double r)
{
    return point(first, x, y) + R"(,{"id":")" + uuidText('e', static_cast<std::uint64_t>(first + 1)) +
           R"(","type":"circle","center":")" + uuidText('e', static_cast<std::uint64_t>(first)) + R"(","radius":)" +
           num(r) + "}";
}

// A bar 200 x 20 x 10 with holes of 6 mm through it at x = 100 (in the middle the break takes out) and x = 180.
void bar(Doc& d)
{
    d.addSketch(1, rectangle(1, 0, 0, 200, 20));
    d.addExtrude(2, 1, 10, "new");
    d.addSketch(3, circle(11, 100, 10, 3) + "," + circle(13, 180, 10, 3));
    d.addExtrude(4, 3, 30, "cut");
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
    Drawn out{*sheet, look.state};
    out.state.annotations = *api::drawing::resolveAnnotations(*d.state, *d.built, dr, 0);
    return out;
}

const PlacedView& placedOf(const SheetGraphics& g, const ViewId& id)
{
    for (const PlacedView& v : g.views) {
        if (v.id == id) {
            return v;
        }
    }
    FAIL("no placed view");
    return g.views[0];
}

// Breaks the front view with `breaks` (and the style).
void breakFront(Doc& d, std::vector<ViewBreak> breaks, BreakStyle style = BreakStyle::Zigzag)
{
    Drawing dr = d.state->drawings->drawings[0];
    for (View& v : dr.sheets[0].views) {
        if (v.name == "Front") {
            v.breaks = std::move(breaks);
            v.breakStyle = style;
        }
    }
    d.run(api::drawing::setCommand(dr, "Break Front"));
}

} // namespace

TEST_CASE("A view's mapping to the sheet takes its breaks out and maps back", "[drawing][broken]")
{
    // Unbroken: the same arithmetic as ever.
    const ViewMap plain({100, 50}, {3, 4}, 2);
    CHECK_FALSE(plain.broken());
    CHECK(plain.map({10, 20}).x == 100 + 2 * (10 - 3));
    CHECK(plain.map({10, 20}).y == 50 + 2 * (20 - 4));
    CHECK(plain.offsetToSheet({7, -3}).x == 107);
    CHECK(plain.sheetToOffset({107, 47}).y == -3);
    CHECK(plain.clip({0, 0}, {10, 0}).size() == 1);
    CHECK(plain.gaps().empty());

    // The front of a 200 mm bar at 1:1, broken from 50 to 150 with a 5 mm gap; its anchor (100) is in the break.
    const ViewMap m({200, 100}, {100, 5}, 1, {{BreakAxis::X, 50, 150}}, 5);
    REQUIRE(m.broken());
    CHECK(m.map({50, 0}).x == Approx(197.5));
    CHECK(m.map({150, 0}).x == Approx(202.5));
    CHECK(m.map({0, 0}).x == Approx(147.5));
    CHECK(m.map({200, 0}).x == Approx(252.5));
    CHECK(m.map({200, 7}).y == Approx(102));
    CHECK(m.removed({100, 0}));
    CHECK_FALSE(m.removed({50, 0}));
    CHECK_FALSE(m.removed({160, 0}));
    // Every sheet point maps back, the gap's to the stretch taken out.
    for (const double x : {-10.0, 0.0, 49.0, 60.0, 100.0, 149.0, 151.0, 220.0}) {
        const Vec2 back = m.unmap(m.map({x, 3}));
        CHECK(back.x == Approx(x).margin(1e-9));
        CHECK(back.y == Approx(3).margin(1e-9));
    }
    // A text offset through the break and back.
    const Vec2 off{80, 12};
    CHECK(m.offsetToSheet(off).x == Approx(m.map({180, 17}).x));
    CHECK(m.sheetToOffset(m.offsetToSheet(off)).x == Approx(80).margin(1e-9));
    // Pieces: a segment across the break in two, an arc on its line cut at it.
    const auto pieces = m.clip({0, 0}, {200, 0});
    REQUIRE(pieces.size() == 2);
    CHECK(pieces[0].second.x == Approx(50));
    CHECK(pieces[1].first.x == Approx(150));
    const auto arcs = m.clipArc({50, 0}, 10, 0, 2 * std::numbers::pi);
    double kept = 0;
    for (const auto& [start, sweep] : arcs) {
        kept += sweep;
    }
    CHECK(kept == Approx(std::numbers::pi)); // the half left of x = 50
    // The far pieces move towards the anchor's (in the break): each by half the stretch taken out, less the gap.
    CHECK(m.shift({180, 0}).x == Approx(-47.5));
    CHECK(m.shift({10, 0}).x == Approx(47.5));
    const auto gaps = m.gaps();
    REQUIRE(gaps.size() == 1);
    CHECK(gaps[0].to - gaps[0].from == Approx(5));
    // Breaks that overlap act as one; a level one squeezes y; one narrower than the gap keeps its own width.
    const ViewMap two({0, 0}, {0, 0}, 1, {{BreakAxis::X, 10, 30}, {BreakAxis::X, 20, 40}, {BreakAxis::Y, 0, 2}}, 5);
    CHECK(two.gaps().size() == 2);
    CHECK(two.map({40, 0}).x - two.map({10, 0}).x == Approx(5));
    CHECK(two.map({0, 2}).y - two.map({0, 0}).y == Approx(2));
}

TEST_CASE("A broken view: nothing in the gap, a dimension across it measures the model, picks map back",
          "[drawing][broken]")
{
    Doc d;
    bar(d);
    const Drawing made = addDrawing(d, UnitSystem::Metric, "Bar");
    const ViewId front = viewNamed(made, "Front").id;
    // A dimension of the bar's length, from its top left corner to its top right one (front view: x, z).
    const GeomRef left = refTo(d, vertexAt(d.shape(), {0, 0, 10}));
    const GeomRef right = refTo(d, vertexAt(d.shape(), {200, 0, 10}));
    Annotation length;
    length.id = AnnotationId{uuidOf('c', 1)};
    length.view = front;
    length.kind = AnnotationKind::Linear;
    length.dir = LinearDir::Horizontal;
    length.refs = {left, right};
    length.textPos = {0, 20};
    d.run(api::drawing::annotationAddCommand(made.id, made.sheets[0].id, length));
    const Drawn whole = draw(d);
    const double scale = placedOf(whole.graphics, front).scale;

    breakFront(d, {{BreakAxis::X, 50, 150}});
    const Drawn drawn = draw(d);
    const PlacedView& pv = placedOf(drawn.graphics, front);
    REQUIRE(pv.map.broken());
    const auto gaps = pv.map.gaps();
    REQUIRE(gaps.size() == 1);
    CHECK(gaps[0].to - gaps[0].from == Approx(5));

    // ---- nothing of the view in the gap but the two break lines ----
    int breakLines = 0, centres = 0;
    for (const Prim& p : drawn.graphics.prims) {
        if (p.view != std::optional<ViewId>(front) || p.annotation) {
            continue;
        }
        if (p.pen == Pen::Thin && p.kind == Prim::Kind::Polyline) {
            ++breakLines;
            continue;
        }
        if (p.pen == Pen::Centre) {
            ++centres;
        }
        for (const Vec2& q : p.pts) {
            INFO("pen " << static_cast<int>(p.pen) << " at x " << q.x);
            CHECK_FALSE((q.x > gaps[0].from + 1e-9 && q.x < gaps[0].to - 1e-9));
        }
        if (p.kind == Prim::Kind::Arc) {
            CHECK_FALSE((p.centre.x > gaps[0].from && p.centre.x < gaps[0].to));
        }
    }
    CHECK(breakLines == 2);
    // The hole beyond the break keeps its centre line, moved with its part; the one the break took out has none.
    int centresWhole = 0;
    for (const Prim& p : whole.graphics.prims) {
        centresWhole += p.view == std::optional<ViewId>(front) && p.pen == Pen::Centre && !p.annotation ? 1 : 0;
    }
    CHECK(centresWhole == 2);
    CHECK(centres == 1);
    // The box: 100 mm shorter but the gap.
    const PlacedView& before = placedOf(whole.graphics, front);
    CHECK((before.box.max.x - before.box.min.x) - (pv.box.max.x - pv.box.min.x) ==
          Approx(100 * scale - 5).margin(1e-6));

    // ---- the dimension across it: the model's length, its line across the gap, a break symbol ----
    const auto r = drawn.state.annotations.find(length.id);
    REQUIRE(r != drawn.state.annotations.end());
    REQUIRE(r->second.status == AnnotationStatus::Ok);
    CHECK(r->second.values.at(0) == Approx(200));
    const PlacedAnnotation* pa = nullptr;
    for (const PlacedAnnotation& a : drawn.graphics.annotations) {
        pa = a.id == length.id ? &a : pa;
    }
    REQUIRE(pa != nullptr);
    REQUIRE(pa->grips.size() == 2);
    CHECK(pa->grips[1].x - pa->grips[0].x == Approx(100 * scale + 5).margin(1e-6));
    CHECK(pa->grips[0].x == Approx(pv.map.map({0, 10}).x).margin(1e-9));
    CHECK(pa->grips[1].x == Approx(pv.map.map({200, 10}).x).margin(1e-9));
    REQUIRE(pa->dimensions.size() == 1);
    const DimEntity& e = pa->dimensions[0];
    CHECK(std::abs(e.p14.x - e.p13.x) * e.lengthFactor == Approx(200));
    bool symbol = false, text = false;
    for (const Prim& p : drawn.graphics.prims) {
        if (p.annotation != std::optional<AnnotationId>(length.id)) {
            continue;
        }
        if (p.kind == Prim::Kind::Polyline && p.pts.size() == 4 && p.pts[0].x < (gaps[0].from + gaps[0].to) / 2 &&
            p.pts[3].x > (gaps[0].from + gaps[0].to) / 2) {
            symbol = true;
        }
        text = text || (p.kind == Prim::Kind::Text && p.text == "200");
    }
    CHECK(symbol);
    CHECK(text);
    // Its text stays where it was put (sheet mm from the view's position, through the break).
    CHECK(pa->textAt.x == Approx(pv.map.offsetToSheet(length.textPos).x));

    // ---- picking: a vertex beyond the break where the sheet shows it; nothing in the gap ----
    const Drawing& dr = d.state->drawings->drawings[0];
    const Vec2 corner = pv.map.map({200, 10});
    const auto picked =
        api::drawing::pickGeometry(*d.state, *d.built, dr, 0, drawn.graphics, drawn.state, corner, 0.5, front);
    REQUIRE_FALSE(picked.empty());
    CHECK(picked[0].shape == api::drawing::PickCandidate::Shape::Point);
    CHECK(picked[0].distance < 1e-6);
    auto ref = api::drawing::makeReference(*d.built, picked[0]);
    REQUIRE(ref);
    REQUIRE(ref->topo);
    {
        const naming::Resolved found = resolveNow(d, *ref->topo);
        REQUIRE(found.elements.size() == 1);
        auto p = kernel::vertexPoint(d.shape(), found.elements[0]);
        REQUIRE(p);
        CHECK(p->x == Approx(200)); // the bar's right end, top corner
        CHECK(p->z == Approx(10));
    }
    const Vec2 inGap{(gaps[0].from + gaps[0].to) / 2, pv.map.map({0, 10}).y};
    const auto none =
        api::drawing::pickGeometry(*d.state, *d.built, dr, 0, drawn.graphics, drawn.state, inGap, 1, front);
    CHECK(none.empty());
    // A text position picked beyond the break is the offset of the model point under it.
    auto at = api::drawing::textPosition(drawn.graphics, front, pv.map.map({180, 30}));
    REQUIRE(at);
    CHECK(pv.map.anchor.x + at->x / scale == Approx(180).margin(1e-9));

    // ---- DXF: the break lines on THIN, the dimension's length factor; the golden ----
    const std::string dxf = sheetDxf(drawn.graphics, UnitSystem::Metric);
    CHECK(dxf.find("THIN") != std::string::npos);
    const std::string withDims = sheetDxf(drawn.graphics, UnitSystem::Metric, DxfOptions{DxfDimensionForm::Entities});
    CHECK(checkDimensionDxf(withDims, drawn.graphics, UnitSystem::Metric) == 1);
    if (const char* dir = std::getenv("RAYCAD_GOLDEN_PRODUCED")) {
        std::filesystem::create_directories(dir);
        std::ofstream(std::filesystem::path(dir) / "broken_bar_a3.dxf", std::ios::binary) << dxf;
    }
    const std::string golden = readFile(std::filesystem::path(RAY_GOLDEN_DRAWING_DIR) / "broken_bar_a3.dxf");
    INFO("golden tests/golden/drawing/broken_bar_a3.dxf (tools/update_golden.py --suite drawing)");
    CHECK(golden == dxf);

    // ---- straight break lines: plain lines ----
    breakFront(d, {{BreakAxis::X, 50, 150}}, BreakStyle::Straight);
    {
        const Drawn straight = draw(d);
        int lines = 0;
        for (const Prim& p : straight.graphics.prims) {
            if (p.view == std::optional<ViewId>(front) && !p.annotation && p.pen == Pen::Thin) {
                CHECK(p.kind == Prim::Kind::Line);
                ++lines;
            }
        }
        CHECK(lines == 2);
    }
}

TEST_CASE("Breaks are stored when there are some, and refused where they make no sense", "[drawing][broken]")
{
    Doc d;
    bar(d);
    const Drawing made = addDrawing(d, UnitSystem::Metric, "Bar");
    const std::string plain = doc::drawingToJson(d.state->drawings->drawings[0]);
    CHECK(plain.find("break") == std::string::npos); // nothing written for a view with none
    breakFront(d, {{BreakAxis::X, 50, 150}, {BreakAxis::Y, 2, 4}}, BreakStyle::Straight);
    const std::string json = doc::drawingToJson(d.state->drawings->drawings[0]);
    CHECK(json.find(R"("breaks":[{"axis":"x","from":50,"to":150},{"axis":"y","from":2,"to":4}])") != std::string::npos);
    CHECK(json.find(R"("breakStyle":"straight")") != std::string::npos);
    CHECK(json.find("breakGap") == std::string::npos);
    auto back = doc::drawingFromJson(json);
    REQUIRE(back);
    CHECK(doc::drawingToJson(*back) == json);
    CHECK(findView(back->sheets[0], viewNamed(made, "Front").id)->breaks.size() == 2);
    const auto refused = [&](const std::string& from, const std::string& to) {
        std::string bad = json;
        REQUIRE(bad.find(from) != std::string::npos);
        bad.replace(bad.find(from), from.size(), to);
        return !doc::drawingFromJson(bad);
    };
    CHECK(refused(R"("from":50,"to":150)", R"("from":150,"to":50)"));
    CHECK(refused(R"("axis":"x")", R"("axis":"z")"));
    CHECK(refused(R"("breakStyle":"straight")", R"("breakStyle":"wavy")"));
    CHECK(refused(R"("breakStyle":"straight")", R"("breakStyle":"straight","breakGap":-1)"));
    CHECK(refused(R"("from":50,"to":150})", R"("from":50,"to":150,"at":3})"));
}
