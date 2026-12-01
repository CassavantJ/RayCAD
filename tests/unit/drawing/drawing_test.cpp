// 2D drawings (feature-gaps.md 2.4): the model's frames and scales, storage in the document and the drawing.*
// commands with undo, the hidden-line projection of a part, the sheet, and the DXF golden.
#include "test_dispatcher.h"

#include <ray/document.h>
#include <ray/kernel.h>
#include <ray_api/drawing.h>
#include <ray_drawing/model.h>
#include <ray_drawing/output.h>
#include <ray_drawing/sheet.h>
#include <ray_kernel/hlr.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace ray;
using namespace ray::drawing;
using Catch::Approx;

namespace {

Uuid uuid(int n)
{
    Uuid u;
    u.bytes[15] = static_cast<std::uint8_t>(n);
    u.bytes[6] = 0x40;
    u.bytes[8] = 0x80;
    return u;
}

// A 40 x 30 x 20 block with a 10 mm hole through it along Z at (20, 15).
kernel::Shape blockWithHole()
{
    JobContext ctx;
    auto box = kernel::makeBox({0, 0, 0}, {40, 30, 20});
    REQUIRE(box);
    auto cyl = kernel::makeCylinder({20, 15, -1}, {0, 0, 1}, 5, 22);
    REQUIRE(cyl);
    auto cut = kernel::boolean(kernel::BoolOp::Cut, *box, *cyl, ctx);
    REQUIRE(cut);
    return cut->shape;
}

struct Part {
    doc::DocState state;
    doc::BuildResult build;
};
Part part()
{
    Part p;
    doc::Body body;
    body.id = BodyId{uuid(200)};
    body.name = "Bracket";
    body.role = doc::Body::Role::Part;
    body.color = {0.7f, 0.7f, 0.7f, 1};
    p.state.bodies.push_back(body);
    p.state.settings.units = UnitSystem::Metric;
    p.build.bodies[body.id] = doc::BuiltBody{blockWithHole(), naming::ElementMap{}};
    return p;
}

Drawing sampleDrawing()
{
    Part p = part();
    api::drawing::NewDrawingOptions o;
    o.name = "Bracket drawing";
    o.date = "2026-12-01";
    o.seed = uuid(1);
    auto d = api::drawing::newDrawing(p.state, p.build, o);
    REQUIRE(d);
    return *d;
}

bool near(Vec3 a, Vec3 b)
{
    return std::abs(a.x - b.x) < 1e-12 && std::abs(a.y - b.y) < 1e-12 && std::abs(a.z - b.z) < 1e-12;
}

std::string readFile(const std::filesystem::path& p)
{
    std::ifstream in(p, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

} // namespace

TEST_CASE("Projected views look from the side they show; first angle places them opposite", "[drawing][model]")
{
    View front;
    front.orient = Orient::Front;
    auto f = baseFrame(front);
    REQUIRE(f);
    CHECK(near(f->right(), {1, 0, 0}));
    // Third angle: the right view looks along -X with Z up, the top view down -Z with +Y up.
    const ViewFrame right = projectedFrame(*f, Side::Right);
    CHECK(near(right.dir, {-1, 0, 0}));
    CHECK(near(right.up, {0, 0, 1}));
    const ViewFrame top = projectedFrame(*f, Side::Top);
    CHECK(near(top.dir, {0, 0, -1}));
    CHECK(near(top.up, {0, 1, 0}));
    const ViewFrame bottom = projectedFrame(*f, Side::Bottom);
    CHECK(near(bottom.right(), {1, 0, 0}));
    CHECK(placementSide(Side::Right, ProjectionAngle::Third) == Side::Right);
    CHECK(placementSide(Side::Right, ProjectionAngle::First) == Side::Left);
    CHECK(placementSide(Side::Top, ProjectionAngle::First) == Side::Bottom);

    Sheet sheet;
    sheet.scale = {1, 2};
    View base;
    base.id = ViewId{uuid(1)};
    base.position = {100, 100};
    View proj;
    proj.id = ViewId{uuid(2)};
    proj.kind = ViewKind::Projected;
    proj.parent = base.id;
    proj.side = Side::Right;
    proj.position = {250, 40};
    View detail;
    detail.id = ViewId{uuid(3)};
    detail.kind = ViewKind::Detail;
    detail.parent = base.id;
    sheet.views = {base, proj, detail};
    CHECK(viewScale(sheet, proj) == Scale{1, 2});
    CHECK(viewScale(sheet, detail) == Scale{1, 1});
    // A projected view keeps its parent's y; first angle does not change that.
    CHECK(alignedPosition(sheet, proj).y == Approx(100));
    CHECK(alignedPosition(sheet, proj).x == Approx(250));
    sheet.views[0].scale = Scale{2, 1};
    CHECK(viewScale(sheet, sheet.views[1]) == Scale{2, 1});
    CHECK(sheetSizeMm(Sheet{}).x == Approx(420));
    Sheet portrait;
    portrait.size = SheetSize::AnsiB;
    portrait.orientation = Orientation::Portrait;
    CHECK(sheetSizeMm(portrait).x == Approx(279.4));

    // A view that is its own ancestor is refused.
    Sheet loop;
    View a;
    a.id = ViewId{uuid(10)};
    a.kind = ViewKind::Projected;
    a.parent = ViewId{uuid(11)};
    View b = a;
    b.id = ViewId{uuid(11)};
    b.parent = a.id;
    loop.views = {a, b};
    CHECK_FALSE(viewFrames(loop));
}

TEST_CASE("A drawing round-trips through its JSON form and the document's objects", "[drawing][storage]")
{
    Drawing d = sampleDrawing();
    d.extraJson = R"({"future":1})";
    const std::string text = doc::drawingToJson(d);
    auto back = doc::drawingFromJson(text);
    REQUIRE(back);
    CHECK(doc::drawingToJson(*back) == text);
    CHECK(text.find("\"future\":1") != std::string::npos);

    doc::DocState plain = part().state;
    const Hash256 plainHash = plain.stateHash();
    CHECK(doc::serializeState(plain).manifest.find("drawings") == std::string::npos);

    doc::DocState with = plain;
    auto set = std::make_shared<DrawingSet>();
    set->drawings.push_back(d);
    with.drawings = set;
    const doc::StateObjects objects = doc::serializeState(with);
    CHECK(objects.manifest.find("\"drawings\":[") != std::string::npos);
    auto read = doc::deserializeState(objects.manifest, [&](const Hash256& h) -> Result<std::string> {
        for (const auto& [hash, bytes] : objects.features) {
            if (hash == h) {
                return bytes;
            }
        }
        return tl::unexpected(Error{ErrorCode::NotFound, "missing", {}});
    });
    REQUIRE(read);
    REQUIRE(read->drawings);
    REQUIRE(read->drawings->drawings.size() == 1);
    CHECK(doc::drawingToJson(read->drawings->drawings[0]) == text);
    CHECK(read->stateHash() == with.stateHash());
    CHECK(with.stateHash() != plainHash);

    // Bad input is refused with a reason.
    CHECK_FALSE(doc::drawingFromJson(R"({"id":"x"})"));
}

TEST_CASE("The drawing commands edit the drawings as undoable steps", "[drawing][commands]")
{
    test::TestDispatcher dispatcher;
    auto document = doc::makeDocument(dispatcher, nullptr, std::make_shared<const doc::DocState>(part().state));
    REQUIRE(document);
    const Hash256 start = document->state()->stateHash();
    const Drawing d = sampleDrawing();

    REQUIRE(document->execute(api::drawing::addCommand(d, "New Drawing")));
    REQUIRE(document->state()->drawings);
    CHECK(document->state()->drawings->drawings.size() == 1);
    // The same id twice is refused.
    CHECK_FALSE(document->execute(api::drawing::addCommand(d, "New Drawing")));

    const ViewId front = d.sheets[0].views[0].id;
    const std::string move = R"({"drawing":")" + d.id.value.toString() + R"(","position":[50,60],"view":")" +
                             front.value.toString() + R"("})";
    REQUIRE(document->execute(doc::Command{"drawing.view.move", move, "Move View"}));
    CHECK(document->state()->drawings->drawings[0].sheets[0].views[0].position.x == Approx(50));

    // Removing the front view takes the views projected from it.
    const std::string remove =
        R"({"drawing":")" + d.id.value.toString() + R"(","view":")" + front.value.toString() + R"("})";
    REQUIRE(document->execute(doc::Command{"drawing.view.remove", remove, "Delete View"}));
    CHECK(document->state()->drawings->drawings[0].sheets[0].views.size() == 1); // the isometric view stays

    Drawing renamed = d;
    renamed.name = "Renamed";
    REQUIRE(document->execute(api::drawing::setCommand(renamed, "Edit Drawing")));
    CHECK(document->state()->drawings->drawings[0].name == "Renamed");
    CHECK(document->state()->drawings->drawings[0].sheets[0].views.size() == 4);

    REQUIRE(document->undo());
    REQUIRE(document->undo());
    CHECK(document->state()->drawings->drawings[0].sheets[0].views[0].position.x == Approx(50));
    REQUIRE(document->redo());
    REQUIRE(document->redo());
    CHECK(document->state()->drawings->drawings[0].name == "Renamed");

    REQUIRE(document->execute(
        doc::Command{"drawing.remove", R"({"id":")" + d.id.value.toString() + R"("})", "Delete Drawing"}));
    CHECK_FALSE(document->state()->drawings);
    CHECK(document->state()->stateHash() == start);
}

TEST_CASE("The hidden-line projection of a block with a hole", "[drawing][hlr]")
{
    const kernel::Shape shape = blockWithHole();
    JobContext ctx;

    // Front: the 40 x 20 outline; the hole's walls hidden; its axis a centre line.
    auto front = kernel::projectHidden(std::span(&shape, 1), {{0, 1, 0}, {0, 0, 1}}, {}, ctx);
    REQUIRE(front);
    CHECK(front->bounds.min.x == Approx(0).margin(1e-6));
    CHECK(front->bounds.max.x == Approx(40).margin(1e-6));
    CHECK(front->bounds.min.y == Approx(0).margin(1e-6));
    CHECK(front->bounds.max.y == Approx(20).margin(1e-6));
    int hiddenVertical = 0;
    for (const kernel::HlrCurve& c : front->curves) {
        if (!c.visible && c.kind == kernel::HlrCurve::Kind::Line && std::abs(c.pts[0].x - c.pts[1].x) < 1e-6 &&
            (std::abs(c.pts[0].x - 15) < 1e-6 || std::abs(c.pts[0].x - 25) < 1e-6)) {
            ++hiddenVertical;
        }
        if (c.visible && c.cls == kernel::HlrClass::Sharp) {
            CHECK(c.edge.has_value());
        }
    }
    if (hiddenVertical != 2) {
        for (const kernel::HlrCurve& c : front->curves) {
            WARN("curve kind " << int(c.kind) << " cls " << int(c.cls) << " vis " << c.visible << " ("
                               << c.pts.front().x << "," << c.pts.front().y << ")-(" << c.pts.back().x << ","
                               << c.pts.back().y << ")");
        }
    }
    CHECK(hiddenVertical == 2);
    REQUIRE(front->axes.size() == 1);
    CHECK(front->axes[0].a.x == Approx(20));
    CHECK(std::abs(front->axes[0].b.y - front->axes[0].a.y) == Approx(20));
    CHECK(front->marks.empty());

    // Top: the hole is a whole circle, with a centre mark.
    auto top = kernel::projectHidden(std::span(&shape, 1), {{0, 0, -1}, {0, 1, 0}}, {}, ctx);
    if (!top) {
        FAIL(top.error().message);
    }
    bool circle = false;
    for (const kernel::HlrCurve& c : top->curves) {
        if (c.visible && c.kind == kernel::HlrCurve::Kind::Arc && c.radius == Approx(5)) {
            circle = circle || (c.centre.x == Approx(20) && c.centre.y == Approx(15));
        }
    }
    CHECK(circle);
    REQUIRE(top->marks.size() == 1);
    CHECK(top->marks[0].centre.x == Approx(20));
    CHECK(top->marks[0].centre.y == Approx(15));

    // Without hidden lines there are none.
    kernel::HlrOptions noHidden;
    noHidden.hidden = false;
    auto plain = kernel::projectHidden(std::span(&shape, 1), {{0, 1, 0}, {0, 0, 1}}, noHidden, ctx);
    REQUIRE(plain);
    for (const kernel::HlrCurve& c : plain->curves) {
        CHECK(c.visible);
    }
    CHECK_FALSE(kernel::projectHidden(std::span(&shape, 1), {{0, 0, 1}, {0, 0, 2}}, {}, ctx));
}

TEST_CASE("A new drawing lays out its views and makes a sheet; DXF matches the golden", "[drawing][sheet][golden]")
{
    Part p = part();
    Drawing d = sampleDrawing();
    REQUIRE(d.sheets.size() == 1);
    REQUIRE(d.sheets[0].views.size() == 4);
    CHECK(d.sheets[0].scale == Scale{2, 1});
    CHECK(d.fields.at("title") == "Bracket");
    auto set = std::make_shared<DrawingSet>();
    set->drawings.push_back(d);
    p.state.drawings = set;

    JobContext ctx;
    api::drawing::ViewCache cache;
    auto sheet = api::drawing::makeSheet(p.state, p.build, d.id, 0, ctx, &cache);
    REQUIRE(sheet);
    CHECK(sheet->size.x == Approx(420));
    REQUIRE(sheet->views.size() == 4);
    for (const PlacedView& v : sheet->views) {
        INFO(v.name);
        CHECK_FALSE(v.missing);
        CHECK_FALSE(v.stale);
        CHECK(v.error.empty());
        // Every view is on the sheet, inside the border.
        CHECK(v.box.min.x >= 10);
        CHECK(v.box.max.x <= 410);
        CHECK(v.box.min.y >= 10);
        CHECK(v.box.max.y <= 287);
    }
    // Front (40 x 20 at 2:1 is 80 x 40) and right (30 x 20) line up: same height on the sheet.
    const PlacedView& fv = sheet->views[0];
    const PlacedView& rv = sheet->views[2];
    CHECK(fv.box.max.x - fv.box.min.x == Approx(80).margin(1e-6));
    CHECK(fv.box.min.y == Approx(rv.box.min.y).margin(1e-6));
    CHECK(fv.box.max.y == Approx(rv.box.max.y).margin(1e-6));
    // The top view sits above the front (third angle) with its x lined up.
    const PlacedView& tv = sheet->views[1];
    CHECK(tv.box.min.y > fv.box.max.y);
    CHECK(tv.box.min.x == Approx(fv.box.min.x).margin(1e-6));

    // After a model change the cache marks the views out of date and keeps showing the old lines.
    doc::BuildResult changed = p.build;
    JobContext c2;
    auto bigger = kernel::makeBox({0, 0, 0}, {50, 30, 20});
    REQUIRE(bigger);
    changed.bodies.begin()->second.shape = *bigger;
    const auto inputs = api::drawing::sheetInputs(p.state, changed, d, 0);
    const auto look = cache.lookup(inputs);
    CHECK(look.missing.size() == 4);
    CHECK(look.state.stale.size() == 4);
    CHECK(look.state.geometry.size() == 4);

    // DXF: layers for each kind of line, and the golden.
    const std::string dxf = sheetDxf(*sheet, UnitSystem::Metric);
    for (const char* layer : {"VISIBLE", "HIDDEN", "CENTER", "BORDER", "TEXT"}) {
        CHECK(dxf.find(std::string("\n") + layer + "\n") != std::string::npos);
    }
    CHECK(dxf.find("HIDDEN\n 70\n0\n  3\nHidden") != std::string::npos);
    CHECK(dxf.find("\nTEXT\n") != std::string::npos);
    CHECK(sheetDxf(*sheet, UnitSystem::Metric) == dxf); // deterministic
    if (const char* dir = std::getenv("RAYCAD_GOLDEN_PRODUCED")) {
        std::filesystem::create_directories(dir);
        std::ofstream(std::filesystem::path(dir) / "block_hole_a3.dxf", std::ios::binary) << dxf;
    }
    const std::string golden = readFile(std::filesystem::path(RAY_GOLDEN_DRAWING_DIR) / "block_hole_a3.dxf");
    INFO("golden tests/golden/drawing/block_hole_a3.dxf (tools/update_golden.py --suite drawing)");
    CHECK(golden == dxf);
}

TEST_CASE("Section and detail views", "[drawing][section]")
{
    Part p = part();
    Drawing d = sampleDrawing();
    Sheet& s = d.sheets[0];
    const ViewId front = s.views[0].id;
    // The top view cut along the hole's centre, looking from the front: the section shows the hole as two walls.
    View section;
    section.id = ViewId{uuid(50)};
    section.name = "Section A-A";
    section.label = "A";
    section.kind = ViewKind::Section;
    section.parent = s.views[1].id; // top
    section.cutA = {-5, 15};
    section.cutB = {45, 15};
    section.position = {120, 60};
    View detail;
    detail.id = ViewId{uuid(51)};
    detail.name = "Detail B";
    detail.label = "B";
    detail.kind = ViewKind::Detail;
    detail.parent = front;
    detail.detailCentre = {20, 10};
    detail.detailRadius = 8;
    detail.position = {300, 60};
    s.views.push_back(section);
    s.views.push_back(detail);
    auto set = std::make_shared<DrawingSet>();
    set->drawings.push_back(d);
    p.state.drawings = set;
    JobContext ctx;
    auto sheet = api::drawing::makeSheet(p.state, p.build, d.id, 0, ctx);
    REQUIRE(sheet);
    REQUIRE(sheet->views.size() == 6);
    CHECK(sheet->views[4].error.empty());
    CHECK(sheet->views[5].error.empty());
    int hatch = 0, cutting = 0;
    bool sectionLabel = false;
    for (const Prim& prim : sheet->prims) {
        hatch += prim.pen == Pen::Hatch ? 1 : 0;
        cutting += prim.pen == Pen::Cutting ? 1 : 0;
        sectionLabel = sectionLabel || prim.text == "SECTION A-A";
    }
    CHECK(hatch > 5);
    CHECK(cutting == 1);
    CHECK(sectionLabel);
    // The detail view (2:1 of a 2:1 parent: 4:1) stays inside its circle.
    const PlacedView& dv = sheet->views[5];
    CHECK(dv.scale == Approx(4));
    CHECK(dv.box.max.x - dv.box.min.x <= 2 * 8 * 4 + 1e-6);
}

TEST_CASE("View labels: shown by kind, their own text, the scale note; stored only when set", "[drawing][labels]")
{
    Drawing d = sampleDrawing();
    Sheet& s = d.sheets[0];
    View& front = s.views[0];
    CHECK_FALSE(labelShown(front));
    CHECK(viewCaption(front) == "FRONT");
    View section;
    section.kind = ViewKind::Section;
    section.label = "C";
    CHECK(labelShown(section));
    CHECK(viewCaption(section) == "SECTION C-C");
    section.kind = ViewKind::Detail;
    CHECK(viewCaption(section) == "DETAIL C");
    section.caption = "ENLARGED";
    CHECK(viewCaption(section) == "ENLARGED");

    // The next letter skips I, O and Q, and those taken on any sheet.
    CHECK(nextViewLetter(d) == "A");
    for (const char* l : {"A", "B", "C", "D", "E", "F", "G", "H"}) {
        View v;
        v.id = ViewId{Uuid::generate()};
        v.kind = ViewKind::Detail;
        v.parent = front.id;
        v.label = l;
        s.views.push_back(v);
    }
    CHECK(nextViewLetter(d) == "J");
    s.views.resize(4);

    // Not stored while they are the defaults: the drawing keeps its bytes.
    const std::string before = doc::drawingToJson(d);
    CHECK(before.find("showLabel") == std::string::npos);
    CHECK(before.find("caption") == std::string::npos);
    CHECK(before.find("showScale") == std::string::npos);
    s.views[0].showLabel = true;
    s.views[0].caption = "MAIN VIEW";
    s.views[3].showScale = false; // the isometric view (its own scale)
    const std::string text = doc::drawingToJson(d);
    CHECK(text.find("\"showLabel\":true") != std::string::npos);
    CHECK(text.find("\"caption\":\"MAIN VIEW\"") != std::string::npos);
    CHECK(text.find("\"showScale\":false") != std::string::npos);
    auto back = doc::drawingFromJson(text);
    REQUIRE(back);
    CHECK(doc::drawingToJson(*back) == text);
    CHECK(back->sheets[0].views[0].showLabel == std::optional<bool>(true));
    CHECK(back->sheets[0].views[3].showScale == false);
    std::string bad = text;
    bad.replace(bad.find("\"showLabel\":true"), 16, "\"showLabel\":\"on\"");
    CHECK_FALSE(doc::drawingFromJson(bad));

    // On the sheet: the front's own label under it; the isometric view without its scale note.
    Part p = part();
    auto set = std::make_shared<DrawingSet>();
    set->drawings.push_back(d);
    p.state.drawings = set;
    JobContext ctx;
    auto sheet = api::drawing::makeSheet(p.state, p.build, d.id, 0, ctx);
    REQUIRE(sheet);
    bool mainLabel = false, scaleNote = false;
    for (const Prim& prim : sheet->prims) {
        if (prim.kind != Prim::Kind::Text || !prim.view)
            continue;
        mainLabel = mainLabel || (prim.text == "MAIN VIEW" && *prim.view == s.views[0].id &&
                                  prim.pts[0].y < sheet->views[0].box.min.y);
        scaleNote = scaleNote || prim.text.rfind("SCALE ", 0) == 0;
    }
    CHECK(mainLabel);
    CHECK_FALSE(scaleNote);
}

TEST_CASE("A section through a level cut lines up with its parent and looks the way its arrows point",
          "[drawing][section]")
{
    Part p = part();
    Drawing d = sampleDrawing();
    Sheet& s = d.sheets[0];
    const View front = s.views[0];
    // The front view cut level through the middle of the block's height, looking down (flip: a->b left to right
    // looks up unflipped), placed above the front view.
    View section;
    section.id = ViewId{uuid(60)};
    section.name = "Section A-A";
    section.label = "A";
    section.kind = ViewKind::Section;
    section.parent = front.id;
    section.cutA = {-5, 10};
    section.cutB = {45, 10};
    section.flip = true;
    section.position = {12, front.position.y + 120}; // its x is the front view's whatever is stored
    s.views.push_back(section);
    CHECK(alignment(s, s.views.back()) == AlignAxis::Y);
    CHECK(alignedPosition(s, s.views.back()).x == Approx(front.position.x));
    View slanted = section;
    slanted.cutB = {45, 30};
    CHECK(alignment(s, slanted) == AlignAxis::Free);
    View upright = section;
    upright.cutA = {20, -5};
    upright.cutB = {20, 30};
    CHECK(alignment(s, upright) == AlignAxis::X);
    auto frames = viewFrames(s);
    REQUIRE(frames);
    // Looking down, with the front view's x across.
    CHECK(near(frames->at(section.id).dir, {0, 0, -1}));
    CHECK(near(frames->at(section.id).right(), {1, 0, 0}));

    auto set = std::make_shared<DrawingSet>();
    set->drawings.push_back(d);
    p.state.drawings = set;
    JobContext ctx;
    auto sheet = api::drawing::makeSheet(p.state, p.build, d.id, 0, ctx);
    REQUIRE(sheet);
    const PlacedView& fv = sheet->views[0];
    const PlacedView& sv = sheet->views[4];
    REQUIRE(sv.error.empty());
    // Lined up: the section's box spans the front's x.
    CHECK(sv.box.min.x == Approx(fv.box.min.x).margin(1e-6));
    CHECK(sv.box.max.x == Approx(fv.box.max.x).margin(1e-6));
    int hatch = 0;
    double arrowY = 0;
    int arrows = 0;
    const double cutY = fv.position.y + fv.scale * (10 - fv.anchor.y);
    for (const Prim& prim : sheet->prims) {
        hatch += prim.pen == Pen::Hatch && prim.view == std::optional<ViewId>(section.id) ? 1 : 0;
        if (prim.kind == Prim::Kind::Fill && prim.view == std::optional<ViewId>(front.id) && !prim.annotation) {
            arrowY += prim.pts[0].y - cutY; // the tips
            ++arrows;
        }
    }
    CHECK(hatch > 5);
    // The arrows point down (the way it looks), from the ends of the cutting line.
    REQUIRE(arrows == 2);
    CHECK(arrowY / arrows < -5);
}

TEST_CASE("A section shows the bodies beyond the cut whole and leaves out those in front of it", "[drawing][section]")
{
    JobContext ctx;
    auto behind = kernel::makeBox({60, 40, 0}, {70, 50, 20});
    auto inFront = kernel::makeBox({-50, -20, 0}, {-40, -10, 20});
    REQUIRE(behind);
    REQUIRE(inFront);
    ViewInput in;
    in.shapes = {blockWithHole(), *behind, *inFront};
    in.bodies = {BodyId{uuid(1)}, BodyId{uuid(2)}, BodyId{uuid(3)}};
    in.frame = {{0, 1, 0}, {0, 0, 1}}; // looking along +Y
    in.kind = ViewKind::Section;
    in.hidden = false;
    in.planePoint = {0, 15, 0};
    in.planeNormal = {0, -1, 0}; // the material between the eye and the plane goes
    auto g = makeViewGeometry(in, ctx);
    REQUIRE(g);
    const Box3 b = (*g)->hlr.bounds;
    CHECK(b.max.x == Approx(70).margin(1e-6)); // the body behind the plane, whole
    CHECK(b.min.x == Approx(0).margin(1e-6));  // not the one in front of it
    CHECK_FALSE((*g)->hatch.empty());
}

TEST_CASE("A detail of a section shows the cut, its hatching inside its circle", "[drawing][section]")
{
    Part p = part();
    Drawing d = sampleDrawing();
    Sheet& s = d.sheets[0];
    View section;
    section.id = ViewId{uuid(70)};
    section.name = "Section A-A";
    section.label = "A";
    section.kind = ViewKind::Section;
    section.parent = s.views[0].id;
    section.cutA = {-5, 10};
    section.cutB = {45, 10};
    section.flip = true;
    section.position = {150, 250};
    View detail;
    detail.id = ViewId{uuid(71)};
    detail.name = "Detail B";
    detail.label = "B";
    detail.kind = ViewKind::Detail;
    detail.parent = section.id;
    detail.detailCentre = {15, 15}; // the hole's wall in the section, seen from above
    detail.detailRadius = 4;
    detail.position = {330, 230};
    s.views.push_back(section);
    s.views.push_back(detail);
    auto set = std::make_shared<DrawingSet>();
    set->drawings.push_back(d);
    p.state.drawings = set;
    JobContext ctx;
    auto sheet = api::drawing::makeSheet(p.state, p.build, d.id, 0, ctx);
    REQUIRE(sheet);
    const PlacedView& dv = sheet->views[5];
    REQUIRE(dv.error.empty());
    int hatch = 0;
    for (const Prim& prim : sheet->prims) {
        if (prim.pen != Pen::Hatch || prim.view != std::optional<ViewId>(detail.id))
            continue;
        ++hatch;
        for (const Vec2& q : prim.pts)
            CHECK(std::hypot(q.x - dv.position.x, q.y - dv.position.y) <= 4 * dv.scale + 1e-6);
    }
    CHECK(hatch > 0);
}
