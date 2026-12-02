// One whole ASME inch drawing (feature-gaps.md 2.4), end to end on a document built by the real features: a 4 x 3 x 1
// inch block with two tapped 1/4-20 UNC holes and a counterbored through hole made by the hole feature; a new drawing
// of an inch document (RayCAD's ANSI style template and the ASME dimension style, ray_api/drawing.h newDrawing) with
// dimensions of several kinds (linear, a baseline set, ordinates, a diameter), tolerances (symmetric, limits), the hole
// callouts from the hole features, a note, datums A and B and a feature control frame; written to DXF and compared with
// the golden tests/golden/drawing/asme_inch_ansi_b.dxf (RAYCAD_GOLDEN_PRODUCED and tools/update_golden.py --suite
// drawing update it), and checked for ASME's conventions: inch values without a leading zero and with trailing zeros
// to the style's three decimals (".500", "1.000"), every dimension's text horizontal (unidirectional), and an
// upper-case "X" before a count ("2X"). The same sheet with DIMENSION entities is the golden
// asme_inch_ansi_b_dimension.dxf, read back with RayCAD's DXF reader (dxf_dimension_check.h).
#include "drawing_doc.h"
#include "dxf_dimension_check.h"

#include <ray_drawing/annotations.h>
#include <ray_drawing/output.h>
#include <ray_drawing/sheet.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <regex>

using namespace ray;
using namespace ray::drawing;
using namespace ray::drawtest;
using Catch::Approx;

namespace {

constexpr double kIn = 25.4;

// The TEXT entities of a DXF on a layer: their text and whether they have a rotation (group 50).
struct DxfText {
    std::string text;
    bool rotated = false;
};
std::vector<DxfText> dxfTexts(const std::string& dxf, const std::string& layer)
{
    std::vector<std::string> lines;
    std::size_t at = 0;
    while (at <= dxf.size()) {
        const std::size_t end = dxf.find('\n', at);
        std::string l = dxf.substr(at, end == std::string::npos ? std::string::npos : end - at);
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) {
            l.pop_back();
        }
        while (!l.empty() && l.front() == ' ') {
            l.erase(l.begin());
        }
        lines.push_back(l);
        if (end == std::string::npos) {
            break;
        }
        at = end + 1;
    }
    std::vector<DxfText> out;
    for (std::size_t i = 0; i + 1 < lines.size(); i += 2) {
        if (lines[i] != "0" || lines[i + 1] != "TEXT") {
            continue;
        }
        DxfText t;
        std::string onLayer;
        for (std::size_t j = i + 2; j + 1 < lines.size() && lines[j] != "0"; j += 2) {
            if (lines[j] == "8") {
                onLayer = lines[j + 1];
            } else if (lines[j] == "1") {
                t.text = lines[j + 1];
            } else if (lines[j] == "50") {
                t.rotated = true;
            }
        }
        if (onLayer == layer) {
            out.push_back(t);
        }
    }
    return out;
}

struct Part {
    Doc d;
    Drawing drawing;
    SheetGraphics plain; // the sheet without annotations

    Part()
    {
        const double w = 4 * kIn, depth = 3 * kIn, h = 1 * kIn;
        {
            auto inch = std::make_shared<doc::DocState>();
            inch->settings.units = UnitSystem::Inch; // an inch document, as File > New makes one for an inch user
            d.state = inch;
        }
        d.addSketch(1, rectangle(1, 0, 0, w, depth));
        d.addExtrude(2, 1, h, "new");
        d.addFeature("datum_plane", 3, R"({"base":{"principal":"xy"},"offset":)" + num(h) + "}");
        // Two tapped holes 1/4-20 UNC-2B, .750 deep (tap drill .201), the thread .500 deep.
        d.addSketch(4, point(1, 1 * kIn, 0.75 * kIn) + "," + point(2, 3 * kIn, 0.75 * kIn), 3);
        d.addFeature("hole", 5,
                     R"({"kind":"tapped","end":"blind","depth":)" + num(0.75 * kIn) +
                         R"(,"thread":{"designation":"1/4-20 UNC","standard":"unc","nominalDiameter":)" +
                         num(0.25 * kIn) + R"(,"tpi":20,"class":"2B","tapDrill":)" + num(0.201 * kIn) + R"(,"depth":)" +
                         num(0.5 * kIn) + R"(},"sketch":")" + uuidText('f', 4) + R"(","target":")" + uuidText('b', 1) +
                         R"("})");
        // A counterbored through hole: .266 drilled, counterbored .438 x .250 deep.
        d.addSketch(6, point(1, 2 * kIn, 2 * kIn), 3);
        d.addFeature("hole", 7,
                     R"({"kind":"counterbore","diameter":)" + num(0.266 * kIn) +
                         R"(,"end":"through","counterbore":{"diameter":)" + num(0.438 * kIn) + R"(,"depth":)" +
                         num(0.25 * kIn) + R"(},"sketch":")" + uuidText('f', 6) + R"(","target":")" + uuidText('b', 1) +
                         R"("})");
        d.build();
        api::drawing::NewDrawingOptions o;
        o.name = "Mounting plate";
        o.date = "2026-12-01";
        o.drawnBy = "J. Smith";
        o.units = d.state->settings.units;
        o.seed = uuidOf('d', 1);
        auto made = api::drawing::newDrawing(*d.state, *d.built, o);
        REQUIRE(made);
        drawing = *made;
        drawing.fields["company"] = "Example Works";
        drawing.fields["partNumber"] = "MP-100";
        d.run(api::drawing::addCommand(drawing, "New Drawing"));
        plain = sheetNow();
    }
    SheetGraphics sheetNow() const
    {
        JobContext ctx;
        auto s = api::drawing::makeSheet(*d.state, *d.built, drawing.id, 0, ctx);
        REQUIRE(s);
        return *s;
    }
    ViewId view(int i) const { return drawing.sheets[0].views[static_cast<std::size_t>(i)].id; }
    // A text position (sheet mm from the view's position) at a view point (model mm in the view's frame).
    Vec2 textAt(const ViewId& v, Vec2 p) const
    {
        for (const PlacedView& pv : plain.views) {
            if (pv.id == v) {
                return {pv.scale * (p.x - pv.anchor.x), pv.scale * (p.y - pv.anchor.y)};
            }
        }
        FAIL("no view");
        return {};
    }
    Annotation make(int n, AnnotationKind kind, const ViewId& v, std::vector<GeomRef> refs, Vec2 viewText) const
    {
        Annotation a;
        a.id = AnnotationId{uuidOf('c', static_cast<std::uint64_t>(n))};
        a.view = v;
        a.kind = kind;
        a.refs = std::move(refs);
        a.textPos = textAt(v, viewText);
        return a;
    }
    void add(const Annotation& a) { d.run(api::drawing::annotationAddCommand(drawing.id, drawing.sheets[0].id, a)); }
};

const ResolvedAnnotation& of(const ResolvedAnnotations& r, int n)
{
    const auto it = r.find(AnnotationId{uuidOf('c', static_cast<std::uint64_t>(n))});
    REQUIRE(it != r.end());
    return it->second;
}

} // namespace

TEST_CASE("An ASME inch drawing of a part with tapped and counterbored holes: DXF golden and ASME's conventions",
          "[drawing][annotations][asme][golden]")
{
    Part p;
    // The new inch drawing: ANSI B, RayCAD's ANSI style template, the ASME style (three decimals, text in line and
    // horizontal) and the notes from it.
    REQUIRE(p.drawing.titleBlock);
    CHECK(p.drawing.titleBlock->id == "raycad-ansi");
    CHECK(p.drawing.sheets[0].size == SheetSize::AnsiB);
    CHECK(p.drawing.style == defaultDimStyle(DimStandard::Asme, UnitSystem::Inch));
    CHECK(p.drawing.units == UnitSystem::Inch);

    const kernel::Shape& s = p.d.shape();
    const double w = 4 * kIn, depth = 3 * kIn, h = 1 * kIn;
    const ViewId front = p.view(0), top = p.view(1);
    // Front: x along model x, y along z. Top: x along x, y along y.
    p.add(p.make(1, AnnotationKind::Linear, front,
                 {refTo(p.d, vertexAt(s, {0, 0, 0})), refTo(p.d, vertexAt(s, {w, 0, 0}))}, {w / 2, -0.6 * kIn}));
    Annotation height =
        p.make(2, AnnotationKind::Linear, front, {refTo(p.d, lineEdge(s, {0, 0, 0}, {0, 0, h}))}, {-0.7 * kIn, h / 2});
    height.dir = LinearDir::Vertical;
    height.tolerance = {Tolerance::Kind::Symmetric, 0.005 * kIn, 0, {}};
    p.add(height);
    const kernel::SubId tapped = circleEdge(s, {1 * kIn, 0.75 * kIn, h}, 0.201 * kIn / 2);
    const kernel::SubId cbore = circleEdge(s, {2 * kIn, 2 * kIn, h}, 0.438 * kIn / 2);
    const kernel::SubId drilled = circleEdge(s, {2 * kIn, 2 * kIn, h - 0.25 * kIn}, 0.266 * kIn / 2);
    p.add(p.make(3, AnnotationKind::HoleCallout, top, {refTo(p.d, tapped)}, {-0.2 * kIn, -0.5 * kIn}));
    p.add(p.make(4, AnnotationKind::HoleCallout, top, {refTo(p.d, cbore)}, {2.9 * kIn, 2.8 * kIn}));
    Annotation dia = p.make(5, AnnotationKind::Diameter, top, {refTo(p.d, drilled)}, {1.2 * kIn, 2.6 * kIn});
    dia.tolerance = {Tolerance::Kind::Limits, 0.001 * kIn, -0.001 * kIn, {}};
    p.add(dia);
    Annotation base = p.make(6, AnnotationKind::Linear, top,
                             {refTo(p.d, lineEdge(s, {0, 0, h}, {0, depth, h})), refTo(p.d, tapped, RefPoint::Centre),
                              refTo(p.d, cbore, RefPoint::Centre),
                              refTo(p.d, circleEdge(s, {3 * kIn, 0.75 * kIn, h}, 0.201 * kIn / 2), RefPoint::Centre),
                              refTo(p.d, lineEdge(s, {w, 0, h}, {w, depth, h}))},
                             {w / 2, depth + 0.4 * kIn});
    base.arrangement = Arrangement::Baseline;
    p.add(base);
    Annotation ordinate = p.make(
        7, AnnotationKind::Ordinate, top,
        {refTo(p.d, vertexAt(s, {0, 0, h})), refTo(p.d, tapped, RefPoint::Centre), refTo(p.d, cbore, RefPoint::Centre)},
        {-0.6 * kIn, 0});
    ordinate.dir = LinearDir::Vertical;
    p.add(ordinate);
    Annotation note = p.make(8, AnnotationKind::Note, top, {refTo(p.d, vertexAt(s, {w, depth, h}))},
                             {w + 0.3 * kIn, depth + 0.3 * kIn});
    note.text = "BREAK SHARP EDGES\n.015 MAX";
    p.add(note);
    Annotation datumA = p.make(9, AnnotationKind::Datum, front, {refTo(p.d, lineEdge(s, {0, 0, 0}, {w, 0, 0}))},
                               {0.5 * kIn, -0.4 * kIn});
    datumA.label = "A";
    p.add(datumA);
    Annotation datumB = p.make(10, AnnotationKind::Datum, top, {refTo(p.d, lineEdge(s, {0, 0, h}, {0, depth, h}))},
                               {-0.4 * kIn, 2.5 * kIn});
    datumB.label = "B";
    p.add(datumB);
    Annotation fcf = p.make(11, AnnotationKind::FeatureControl, top, {refTo(p.d, tapped)}, {1.3 * kIn, -0.9 * kIn});
    fcf.characteristic = Gdt::Position;
    fcf.tolValue = 0.010 * kIn;
    fcf.diameterZone = true;
    fcf.modifier = MaterialModifier::Mmc;
    fcf.datums = {"A", "B"};
    p.add(fcf);

    // Every one resolves; the values as ASME writes inches.
    auto resolved = api::drawing::resolveAnnotations(*p.d.state, *p.d.built, p.d.state->drawings->drawings[0], 0);
    REQUIRE(resolved);
    const ResolvedAnnotations& r = *resolved;
    for (int n = 1; n <= 11; ++n) {
        INFO("annotation " << n << ": " << of(r, n).reason);
        CHECK(of(r, n).status == AnnotationStatus::Ok);
    }
    CHECK(of(r, 1).text == std::vector<std::string>{"4.000"});
    CHECK(of(r, 2).text == std::vector<std::string>{"1.000 ±.005"});
    REQUIRE(of(r, 3).hole);
    CHECK(of(r, 3).hole->count == 2);
    CHECK(of(r, 3).text == std::vector<std::string>{"2X 1/4-20 UNC-2B ↧.500", "Ø.201 ↧.750"});
    CHECK(of(r, 4).text == std::vector<std::string>{"Ø.266 THRU", "⌴ Ø.438 ↧.250"});
    CHECK(of(r, 6).text == std::vector<std::string>{"1.000", "2.000", "3.000", "4.000"});
    INFO("diameter: " << of(r, 5).text.front() << "; ordinate: " << of(r, 7).text.size());
    REQUIRE(of(r, 5).values.size() == 1);
    CHECK(of(r, 5).values[0] == Approx(0.266 * kIn).margin(1e-9));
    CHECK(of(r, 7).values.size() == 3);
    CHECK(of(r, 7).text[1] == ".750");
    CHECK(of(r, 7).text[2] == "2.000");

    const SheetGraphics g = p.sheetNow();
    REQUIRE(g.annotations.size() == 11);
    for (const PlacedAnnotation& pa : g.annotations) {
        INFO(pa.reason);
        CHECK(pa.status == AnnotationStatus::Ok);
    }
    // ASME: every annotation's text horizontal (unidirectional), whatever the dimension's direction.
    int annotationTexts = 0;
    for (const Prim& pr : g.prims) {
        if (pr.annotation && pr.kind == Prim::Kind::Text) {
            ++annotationTexts;
            INFO(pr.text);
            CHECK(pr.angle == 0);
        }
    }
    CHECK(annotationTexts > 20);

    // Exploded, the default.
    const std::string dxf = sheetDxf(g, UnitSystem::Inch);
    CHECK(sheetDxf(p.sheetNow(), UnitSystem::Inch) == dxf); // deterministic
    CHECK(sheetDxf(g, UnitSystem::Inch, DxfOptions{DxfDimensionForm::Exploded}) == dxf);
    const std::vector<DxfText> dims = dxfTexts(dxf, "DIMENSION");
    REQUIRE(dims.size() == static_cast<std::size_t>(annotationTexts));
    // The zero rules on every number written: no leading zero before the point, three decimals (the style's) kept.
    const std::regex decimalNumber(R"((^|[^0-9.])([0-9]*)\.([0-9]+))");
    int numbers = 0;
    bool countX = false, thread = false, limits = false;
    for (const DxfText& t : dims) {
        INFO("DIMENSION text \"" << t.text << "\"");
        CHECK_FALSE(t.rotated);
        CHECK(t.text.find("2x") == std::string::npos);
        countX = countX || t.text.rfind("2X ", 0) == 0;
        thread = thread || t.text.find("1/4-20 UNC-2B") != std::string::npos;
        limits = limits || t.text.find(".267") != std::string::npos;
        for (auto it = std::sregex_iterator(t.text.begin(), t.text.end(), decimalNumber); it != std::sregex_iterator();
             ++it) {
            ++numbers;
            const std::string whole = (*it)[2].str();
            CHECK((whole.empty() || whole[0] != '0')); // ".500", never "0.500"
            CHECK((*it)[3].str().size() == 3);         // "1.000", never "1"
        }
    }
    CHECK(numbers > 15);
    CHECK(countX);
    CHECK(thread);
    CHECK(limits);
    // The title block's notes follow ASME in inches.
    const std::vector<DxfText> title = dxfTexts(dxf, "TEXT");
    const auto hasTitle = [&](const std::string& s) {
        return std::any_of(title.begin(), title.end(), [&](const DxfText& t) { return t.text == s; });
    };
    CHECK(hasTitle("DIMENSIONS IN INCHES"));
    CHECK(hasTitle("TOLERANCES: .XX %%p.01, .XXX %%p.005, ANGULAR %%p0.5%%d"));
    CHECK(hasTitle("DIMENSIONING AND TOLERANCING PER ASME Y14.5"));
    CHECK(hasTitle("MP-100"));

    if (const char* dir = std::getenv("RAYCAD_GOLDEN_PRODUCED")) {
        std::filesystem::create_directories(dir);
        std::ofstream(std::filesystem::path(dir) / "asme_inch_ansi_b.dxf", std::ios::binary) << dxf;
    }
    const std::string golden = readFile(std::filesystem::path(RAY_GOLDEN_DRAWING_DIR) / "asme_inch_ansi_b.dxf");
    INFO("golden tests/golden/drawing/asme_inch_ansi_b.dxf (tools/update_golden.py --suite drawing)");
    CHECK(golden == dxf);

    // With DIMENSION entities (the option): inches, ASME's zero rule (DIMZIN 4), the limits and symmetric tolerances
    // as style overrides; read back with RayCAD's DXF reader. Hole callouts, the note, datums and the frame stay plain.
    const DxfOptions entities{DxfDimensionForm::Entities};
    const std::string withDims = sheetDxf(g, UnitSystem::Inch, entities);
    CHECK(sheetDxf(p.sheetNow(), UnitSystem::Inch, entities) == withDims); // deterministic
    // 1 and 2: linear; 5: diameter; 6: four (baseline); 7: three ordinates.
    CHECK(checkDimensionDxf(withDims, g, UnitSystem::Inch) == 1 + 1 + 1 + 4 + 3);
    auto read = sketch::readDxfContents(withDims);
    REQUIRE(read);
    CHECK(read->header.at("$INSUNITS") == "1");
    if (const char* dir = std::getenv("RAYCAD_GOLDEN_PRODUCED")) {
        std::filesystem::create_directories(dir);
        std::ofstream(std::filesystem::path(dir) / "asme_inch_ansi_b_dimension.dxf", std::ios::binary) << withDims;
    }
    const std::string goldenDims =
        readFile(std::filesystem::path(RAY_GOLDEN_DRAWING_DIR) / "asme_inch_ansi_b_dimension.dxf");
    INFO("golden tests/golden/drawing/asme_inch_ansi_b_dimension.dxf (tools/update_golden.py --suite drawing)");
    CHECK(goldenDims == withDims);
}
