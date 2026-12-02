// Title block templates (ray_drawing/titleblock.h): the JSON form and its strict checks, RayCAD's shipped templates
// (the files in resources/library/titleblocks are the compiled-in ones), each composed on a sheet with fields and
// revision rows (a DXF golden per template), the revision table's growth and row limit, the notes block's automatic
// text for ISO and ASME in millimetres and inches, the automatic fields, and the stored form: a drawing without a
// template or revisions keeps its bytes and hash, one with them round-trips.
#include "test_dispatcher.h"

#include <ray/document.h>
#include <ray/kernel.h>
#include <ray_api/drawing.h>
#include <ray_drawing/model.h>
#include <ray_drawing/output.h>
#include <ray_drawing/sheet.h>
#include <ray_drawing/titleblock.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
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

std::string readFile(const std::filesystem::path& p)
{
    std::ifstream in(p, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

// A drawing with one sheet and no views: only the border and the title block are drawn.
Drawing emptyDrawing(UnitSystem units, SheetSize size)
{
    Drawing d;
    d.id = DrawingId{uuid(1)};
    d.name = "Bracket drawing";
    d.units = units;
    Sheet s;
    s.id = SheetId{uuid(2)};
    s.name = "Sheet 1";
    s.size = size;
    s.scale = {1, 2};
    d.sheets.push_back(s);
    return d;
}

std::vector<std::string> texts(const SheetGraphics& g)
{
    std::vector<std::string> out;
    for (const Prim& p : g.prims) {
        if (p.kind == Prim::Kind::Text) {
            out.push_back(p.text);
        }
    }
    return out;
}
bool hasText(const SheetGraphics& g, const std::string& s)
{
    const auto t = texts(g);
    return std::find(t.begin(), t.end(), s) != t.end();
}
const Prim* findText(const SheetGraphics& g, const std::string& s)
{
    for (const Prim& p : g.prims) {
        if (p.kind == Prim::Kind::Text && p.text == s) {
            return &p;
        }
    }
    return nullptr;
}

Revision rev(std::string r, std::string what)
{
    Revision x;
    x.rev = std::move(r);
    x.description = std::move(what);
    x.date = "2026-12-01";
    x.approved = "JS";
    return x;
}

std::string errorOf(std::string_view json)
{
    auto t = titleTemplateFromJson(json);
    REQUIRE_FALSE(t);
    return t.error().message;
}

} // namespace

TEST_CASE("Title block templates round-trip through JSON; the shipped files are the built-in templates",
          "[drawing][titleblock]")
{
    const auto builtins = builtinTitleTemplates();
    REQUIRE(builtins.size() == 3);
    CHECK(builtins[0] == defaultTitleTemplate());
    CHECK(builtins[0].id == "raycad-metric");
    CHECK(builtins[1] == metricNotesTitleTemplate());
    CHECK(builtins[1].id == "raycad-metric-notes");
    CHECK(builtins[2].id == "raycad-ansi");
    CHECK(newDrawingTitleTemplate(UnitSystem::Metric) == metricNotesTitleTemplate());
    CHECK(newDrawingTitleTemplate(UnitSystem::Inch) == ansiTitleTemplate());
    for (const TitleTemplate& t : builtins) {
        INFO(t.id);
        auto back = titleTemplateFromJson(titleTemplateToJson(t));
        REQUIRE(back);
        CHECK(*back == t);
        auto file = titleTemplateFromJson(titleTemplateFileJson(t));
        REQUIRE(file);
        CHECK(*file == t);
        // The file form: two-space indents, sorted keys, a final newline.
        const std::string text = titleTemplateFileJson(t);
        CHECK(text.rfind("{\n  \"block\": {\n", 0) == 0);
        CHECK(text.back() == '\n');
        // The shipped file is the same.
        const auto path = std::filesystem::path(RAY_LIBRARY_DIR) / "titleblocks" / (t.id + ".titleblock.json");
        // RAYCAD_TITLEBLOCKS_PRODUCED: the folder to write them to, to copy into resources/library/titleblocks after a
        // reviewed change of a built-in template.
        if (const char* dir = std::getenv("RAYCAD_TITLEBLOCKS_PRODUCED")) {
            std::filesystem::create_directories(dir);
            std::ofstream(std::filesystem::path(dir) / (t.id + ".titleblock.json"), std::ios::binary) << text;
        }
        INFO("shipped file " << path.string() << " (RAYCAD_TITLEBLOCKS_PRODUCED writes it from titleTemplateFileJson)");
        CHECK(readFile(path) == text);
    }

    // Every option written and read back.
    TitleTemplate t = ansiTitleTemplate();
    t.id = "shop.a3_1";
    t.name = "Shop A3 é";
    t.margins = Margins{20, 10, 10, 10};
    t.cells[0].text = "ACME";
    t.cells[0].field.clear();
    t.cells[0].align = TextAlign::Right;
    t.cells[1].labelHeight = 2.5;
    t.cells[1].comment = "the part's name";
    t.notes->frame = false;
    t.notes->lineSpacing = 2;
    t.notes->lines.push_back(NoteLine{"MATERIAL: ", "material", ""});
    t.revisions->anchor = RevisionTable::Anchor::AboveTitle;
    t.revisions->maxRows = 3;
    t.zones->from = ZoneMarkers::From::TopLeft;
    t.zones->textHeight = 2;
    auto back = titleTemplateFromJson(titleTemplateFileJson(t));
    REQUIRE(back);
    CHECK(*back == t);

    CHECK(titleTemplateId("Shop A3 (2026)") == "shop-a3-2026");
    CHECK(titleTemplateId("  ") == "template");
    CHECK(titleTemplateFields(defaultTitleTemplate()).front() == "company");
    const auto ansiFields = titleTemplateFields(ansiTitleTemplate());
    CHECK(std::find(ansiFields.begin(), ansiFields.end(), "toleranceNote") != ansiFields.end());
}

TEST_CASE("The example template in docs/user/drawings.md is a valid template", "[drawing][titleblock]")
{
    const std::string doc =
        readFile(std::filesystem::path(RAY_LIBRARY_DIR) / ".." / ".." / "docs" / "user" / "drawings.md");
    const auto section = doc.find("### Make your own template");
    REQUIRE(section != std::string::npos);
    const auto start = doc.find("```json\n", section);
    REQUIRE(start != std::string::npos);
    const auto end = doc.find("```\n", start + 8);
    REQUIRE(end != std::string::npos);
    auto t = titleTemplateFromJson(doc.substr(start + 8, end - start - 8));
    if (!t) {
        FAIL(t.error().message);
    }
    CHECK(t->id == "shop-a3");
    CHECK(t->margins.left == 20);
    CHECK(t->cells.size() == 5);
    CHECK(t->notes->lines.size() == 3);
    const SheetGraphics g = composeSheet(emptyDrawing(UnitSystem::Metric, SheetSize::A3), 0, SheetState{}, &*t);
    CHECK(hasText(g, "SHOP COPY"));
    CHECK(hasText(g, "TOLERANCES: LINEAR ±0.1, ANGULAR ±0.5°"));
}

TEST_CASE("A template file is checked strictly and the error says what is wrong", "[drawing][titleblock]")
{
    const std::string ok = R"({"schema":1,"id":"t","name":"T","block":{"width":100,"height":20,"cells":[)"
                           R"({"x":0,"y":0,"width":50,"height":10,"label":"Title","field":"title"}]}})";
    REQUIRE(titleTemplateFromJson(ok));

    CHECK(errorOf("{").find("not valid JSON: line 1") != std::string::npos);
    CHECK(errorOf(R"({"schema":1,"id":"t","name":"T","block":{"width":100,"height":20,"cells":[{"x":0,"y":0,)"
                  R"("width":50,"height":10,"lable":"Title"}]}})")
              .find("cell 1: 'lable' is not a key") != std::string::npos);
    CHECK(errorOf(R"({"schema":1,"id":"t","name":"T","block":{"width":100,"height":20,"cells":[{"x":0,"y":0,)"
                  R"("width":-5,"height":10}]}})")
              .find("cell 1: 'width' must be a number above 0") != std::string::npos);
    CHECK(errorOf(R"({"schema":1,"id":"t","name":"T","block":{"width":100,"height":20,"cells":[{"x":80,"y":0,)"
                  R"("width":50,"height":10}]}})")
              .find("cell 1: lies outside the title block") != std::string::npos);
    CHECK(errorOf(R"({"schema":1,"id":"t","name":"T","block":{"width":100,"height":20,"cells":[{"x":0,"y":0,)"
                  R"("width":50,"height":10,"field":"part number"}]}})")
              .find("'field' must be a field name") != std::string::npos);
    CHECK(errorOf(R"({"schema":1,"id":"t","name":"T","block":{"width":100,"height":20,"cells":[{"x":0,"y":0,)"
                  R"("width":50,"height":10,"field":"title","text":"X"}]}})")
              .find("cannot both be given") != std::string::npos);
    CHECK(errorOf(R"({"schema":1,"id":"t","name":"T"})").find("'block' is missing") != std::string::npos);
    CHECK(errorOf(R"({"schema":1,"id":"bad id","name":"T","block":{"width":1,"height":1,"cells":[]}})")
              .find("'id' must be") != std::string::npos);
    CHECK(errorOf(R"({"id":"t","name":"T","block":{"width":1,"height":1,"cells":[]}})").find("'schema' is missing") !=
          std::string::npos);
    CHECK(errorOf(R"({"schema":1,"id":"t","name":"T","block":{"width":1,"height":1,"cells":[]},)"
                  R"("revisions":{"anchor":"left","columns":[],"rowHeight":6}})")
              .find("revisions: 'anchor' must be one of \"aboveTitle\", \"topRight\"") != std::string::npos);
    CHECK(errorOf(R"({"schema":1,"id":"t","name":"T","block":{"width":1,"height":1,"cells":[]},)"
                  R"("revisions":{"anchor":"topRight","rowHeight":6,"columns":[{"key":"rev","title":"R","width":5},)"
                  R"({"key":"rev","title":"R","width":5}]}})")
              .find("revisions column 2: 'key' \"rev\" is given twice") != std::string::npos);
    CHECK(errorOf(R"({"schema":1,"id":"t","name":"T","block":{"width":1,"height":1,"cells":[]},)"
                  R"("notes":{"x":0,"y":0,"width":50,"lines":[{}]}})")
              .find("notes line 1: needs a 'text' or a 'field'") != std::string::npos);
    CHECK(errorOf(R"({"schema":1,"id":"t","name":"T","block":{"width":1,"height":1,"cells":[]},"zones":{"size":2}})")
              .find("zones: 'size' must be a number from 10 to 1000") != std::string::npos);
    CHECK(errorOf(R"({"schema":1,"id":"t","name":"T","name":"U","block":{"width":1,"height":1,"cells":[]}})")
              .find("given twice") != std::string::npos);
    auto tooNew = titleTemplateFromJson(R"({"schema":3,"id":"t","name":"T","block":{}})");
    REQUIRE_FALSE(tooNew);
    CHECK(tooNew.error().code == ErrorCode::FormatTooNew);
}

TEST_CASE("Each shipped template on a sheet: fields, revisions, notes and zones; DXF goldens", "[drawing][titleblock]")
{
    struct Case {
        const char* golden;
        TitleTemplate t;
        UnitSystem units;
        SheetSize size;
        DimStandard standard;
    };
    const Case cases[] = {
        {"titleblock_metric_a3.dxf", defaultTitleTemplate(), UnitSystem::Metric, SheetSize::A3, DimStandard::Iso},
        {"titleblock_metric_notes_a3.dxf", metricNotesTitleTemplate(), UnitSystem::Metric, SheetSize::A3,
         DimStandard::Iso},
        {"titleblock_ansi_b.dxf", ansiTitleTemplate(), UnitSystem::Inch, SheetSize::AnsiB, DimStandard::Asme},
    };
    for (const Case& c : cases) {
        INFO(c.golden);
        Drawing d = emptyDrawing(c.units, c.size);
        d.style = defaultDimStyle(c.standard, c.units);
        if (!(c.t == defaultTitleTemplate())) {
            d.titleBlock = c.t;
        }
        d.fields["company"] = "Example Works";
        d.fields["partNumber"] = "BR-100";
        d.fields["drawnBy"] = "J. Smith";
        d.fields["checkedBy"] = "A. Jones";
        d.fields["date"] = "2026-12-01";
        d.revisions = {rev("A", "First issue"), rev("B", "Hole moved")};
        SheetState state;
        state.fromDocument["material"] = "6061-T6";
        const SheetGraphics g = composeSheet(d, 0, state);
        CHECK(hasText(g, "Example Works"));
        CHECK(hasText(g, "BR-100"));
        CHECK(hasText(g, "6061-T6"));         // from the document
        CHECK(hasText(g, "Bracket drawing")); // the title: the drawing's name
        CHECK(hasText(g, "1 of 1"));
        CHECK(hasText(g, "1:2"));
        CHECK(hasText(g, "Hole moved"));
        // The revision field is the newest row's, and the row is drawn in the table.
        const Prim* revCell = nullptr;
        int bs = 0;
        for (const Prim& p : g.prims) {
            if (p.kind == Prim::Kind::Text && p.text == "B") {
                ++bs;
                revCell = &p;
            }
        }
        CHECK(bs >= 2); // the revision cell and the table's row (and a zone letter on the ANSI sheet)
        CHECK(revCell != nullptr);
        // Every title cell with a field and every revision row can be found for a double-click.
        int rows = 0;
        for (const PlacedTitleCell& pc : g.titleCells) {
            rows += pc.revision >= 0 ? 1 : 0;
            CHECK(pc.box.min.x < pc.box.max.x);
        }
        CHECK(rows == 2);
        // The layers stay those of the sheet: cells THIN, text TEXT, border BORDER.
        const std::string dxf = sheetDxf(g, c.units);
        CHECK(sheetDxf(composeSheet(d, 0, state), c.units) == dxf); // deterministic
        if (const char* dir = std::getenv("RAYCAD_GOLDEN_PRODUCED")) {
            std::filesystem::create_directories(dir);
            std::ofstream(std::filesystem::path(dir) / c.golden, std::ios::binary) << dxf;
        }
        const std::string golden = readFile(std::filesystem::path(RAY_GOLDEN_DRAWING_DIR) / c.golden);
        INFO("golden tests/golden/drawing/" << c.golden << " (tools/update_golden.py --suite drawing)");
        CHECK(golden == dxf);
    }

    // The ANSI template: zone numbers and letters in the margin, the notes block from the standard and units.
    Drawing d = emptyDrawing(UnitSystem::Inch, SheetSize::AnsiB);
    d.style = defaultDimStyle(DimStandard::Asme, UnitSystem::Inch);
    d.titleBlock = ansiTitleTemplate();
    const SheetGraphics g = composeSheet(d, 0, SheetState{});
    CHECK(hasText(g, "UNLESS OTHERWISE SPECIFIED:"));
    CHECK(hasText(g, "DIMENSIONS IN INCHES"));
    CHECK(hasText(g, "TOLERANCES: .XX ±.01, .XXX ±.005, ANGULAR ±0.5°"));
    CHECK(hasText(g, "REVISIONS")); // shown with no revisions
    CHECK(hasText(g, "DESCRIPTION"));
    CHECK(hasText(g, "1"));
    CHECK(hasText(g, "8")); // 411.8 mm wide: 8 zones of about 50
    CHECK(hasText(g, "A"));
    CHECK(hasText(g, "E")); // 259.4 mm high: 5 zones
    CHECK_FALSE(hasText(g, "I"));
    // Counted from the bottom right: zone 1 is at the right, A at the bottom.
    const Prim* one = findText(g, "1");
    const Prim* a = findText(g, "A");
    REQUIRE(one != nullptr);
    REQUIRE(a != nullptr);
    CHECK(one->pts[0].x > g.size.x / 2);
    CHECK(a->pts[0].y < g.size.y / 2);
    // A sheet of its own template overrides the drawing's.
    d.sheets[0].titleBlock = defaultTitleTemplate();
    const SheetGraphics own = composeSheet(d, 0, SheetState{});
    CHECK_FALSE(hasText(own, "REVISIONS"));
    CHECK(hasText(own, "Part number"));

    // The metric template with notes and zones: a 20 mm filing margin, zones counted from the top left, the general
    // notes above the block from the ISO standard in millimetres, no revision table until there are revisions.
    Drawing m = emptyDrawing(UnitSystem::Metric, SheetSize::A3);
    m.titleBlock = metricNotesTitleTemplate();
    const SheetGraphics mg = composeSheet(m, 0, SheetState{});
    CHECK(hasText(mg, "GENERAL NOTES:"));
    CHECK(hasText(mg, "DIMENSIONS IN MM"));
    CHECK(hasText(mg, "TOLERANCES: LINEAR ±0.1, ANGULAR ±0.5°"));
    CHECK(hasText(mg, "TOLERANCING PER ISO 8015"));
    CHECK(hasText(mg, "Drawing number"));
    CHECK_FALSE(hasText(mg, "Revisions"));
    CHECK(hasText(mg, "8"));       // 390 mm between the border's sides: 8 zones of about 50
    CHECK(hasText(mg, "F"));       // 277 mm high: 6 zones
    CHECK_FALSE(hasText(mg, "9")); // ... and no more
    const Prim* zoneOne = findText(mg, "1");
    const Prim* zoneA = findText(mg, "A");
    REQUIRE(zoneOne != nullptr);
    REQUIRE(zoneA != nullptr);
    CHECK(zoneOne->pts[0].x < mg.size.x / 2); // counted from the top left
    CHECK(zoneA->pts[0].y > mg.size.y / 2);
    CHECK(zoneA->pts[0].x == Approx(10)); // in the middle of the 20 mm margin
    // The notes sit above the block (its top at 10 + 44), every line inside the border's width.
    const Prim* general = findText(mg, "GENERAL NOTES:");
    REQUIRE(general != nullptr);
    CHECK(general->pts[0].y > 10 + 44);
    CHECK(general->pts[0].x > 420 - 10 - 180);
    m.revisions = {rev("A", "First issue")};
    const SheetGraphics withRev = composeSheet(m, 0, SheetState{});
    const Prim* revTitle = findText(withRev, "Revisions");
    REQUIRE(revTitle != nullptr);
    CHECK(revTitle->pts[0].y > 297 - 10 - 6); // the top-right corner
}

TEST_CASE("The revision table grows from its anchor and keeps the newest rows", "[drawing][titleblock]")
{
    Drawing d = emptyDrawing(UnitSystem::Metric, SheetSize::A3);
    // The default template: no table without revisions, so an older drawing looks as it did.
    const SheetGraphics none = composeSheet(d, 0, SheetState{});
    CHECK_FALSE(hasText(none, "Rev"));
    TitleTemplate t = defaultTitleTemplate();
    t.revisions->maxRows = 3;
    d.titleBlock = t;
    for (const char* r : {"A", "B", "C", "D", "E"}) {
        d.revisions.push_back(rev(r, std::string("Change ") + r));
    }
    SheetGraphics g = composeSheet(d, 0, SheetState{});
    CHECK_FALSE(hasText(g, "Change A"));
    CHECK_FALSE(hasText(g, "Change B"));
    const Prim* c = findText(g, "Change C");
    const Prim* e = findText(g, "Change E");
    const Prim* header = findText(g, "Description");
    REQUIRE(c != nullptr);
    REQUIRE(e != nullptr);
    REQUIRE(header != nullptr);
    // Above the title block (40 mm high on a 10 mm margin): the header first, the newest at the top.
    CHECK(header->pts[0].y == Approx(10 + 40 + 3));
    CHECK(c->pts[0].y == Approx(10 + 40 + 9));
    CHECK(e->pts[0].y > c->pts[0].y);
    CHECK(c->pts[0].x == Approx(420 - 10 - 180 + 15 + 1.5)); // the description column, left aligned
    int indices = 0;
    for (const PlacedTitleCell& pc : g.titleCells) {
        if (pc.revision >= 0) {
            CHECK(pc.revision >= 2);
            ++indices;
        }
    }
    CHECK(indices == 3);
    CHECK(fieldText(d, 0, "revision") == "E");

    // In the top-right corner: the title, the header, then the rows going down.
    t.revisions->anchor = RevisionTable::Anchor::TopRight;
    t.revisions->title = "REVISIONS";
    d.titleBlock = t;
    g = composeSheet(d, 0, SheetState{});
    const Prim* title = findText(g, "REVISIONS");
    header = findText(g, "Description");
    c = findText(g, "Change C");
    e = findText(g, "Change E");
    REQUIRE(title != nullptr);
    REQUIRE(header != nullptr);
    REQUIRE(c != nullptr);
    REQUIRE(e != nullptr);
    CHECK(title->pts[0].y == Approx(297 - 10 - 3));
    CHECK(header->pts[0].y == Approx(297 - 10 - 9));
    CHECK(c->pts[0].y > e->pts[0].y);
}

TEST_CASE("The notes block's automatic text follows the standard and the units; fields stay automatic until set",
          "[drawing][titleblock]")
{
    CHECK(noteText("unitsNote", DimStandard::Iso, UnitSystem::Metric) == "DIMENSIONS IN MM");
    CHECK(noteText("unitsNote", DimStandard::Asme, UnitSystem::Inch) == "DIMENSIONS IN INCHES");
    CHECK(noteText("toleranceNote", DimStandard::Iso, UnitSystem::Metric) == "TOLERANCES: LINEAR ±0.1, ANGULAR ±0.5°");
    CHECK(noteText("toleranceNote", DimStandard::Iso, UnitSystem::Inch) == "TOLERANCES: LINEAR ±0.005, ANGULAR ±0.5°");
    CHECK(noteText("toleranceNote", DimStandard::Asme, UnitSystem::Metric) ==
          "TOLERANCES: X.X ±0.2, X.XX ±0.1, ANGULAR ±0.5°");
    CHECK(noteText("toleranceNote", DimStandard::Asme, UnitSystem::Inch) ==
          "TOLERANCES: .XX ±.01, .XXX ±.005, ANGULAR ±0.5°");
    CHECK(noteText("finishNote", DimStandard::Iso, UnitSystem::Metric) == "SURFACE FINISH Ra 3.2");
    CHECK(noteText("finishNote", DimStandard::Asme, UnitSystem::Inch) == "SURFACE FINISH Ra 125 µin");
    CHECK(noteText("standardNote", DimStandard::Iso, UnitSystem::Metric) == "TOLERANCING PER ISO 8015");
    CHECK(noteText("standardNote", DimStandard::Asme, UnitSystem::Metric) ==
          "DIMENSIONING AND TOLERANCING PER ASME Y14.5");
    CHECK(noteText("edgeNote", DimStandard::Iso, UnitSystem::Metric) == "BREAK SHARP EDGES");
    CHECK(noteText("company", DimStandard::Iso, UnitSystem::Metric).empty());

    // ISO in millimetres with the ANSI-style template: the notes say so; a field given text replaces its line; a field
    // line with no text is left out.
    Drawing d = emptyDrawing(UnitSystem::Metric, SheetSize::A3);
    TitleTemplate t = ansiTitleTemplate();
    t.notes->lines.push_back(NoteLine{"MATERIAL: ", "material", ""});
    d.titleBlock = t;
    SheetGraphics g = composeSheet(d, 0, SheetState{});
    CHECK(hasText(g, "DIMENSIONS IN MM"));
    CHECK(hasText(g, "TOLERANCES: LINEAR ±0.1, ANGULAR ±0.5°"));
    for (const std::string& s : texts(g)) {
        CHECK(s.rfind("MATERIAL: ", 0) != 0);
    }
    d.fields["toleranceNote"] = "GENERAL TOLERANCES ISO 2768-m";
    SheetState withMaterial;
    withMaterial.fromDocument["material"] = "1.4301";
    g = composeSheet(d, 0, withMaterial);
    CHECK(hasText(g, "GENERAL TOLERANCES ISO 2768-m"));
    CHECK_FALSE(hasText(g, "TOLERANCES: LINEAR ±0.1, ANGULAR ±0.5°"));
    CHECK(hasText(g, "MATERIAL: 1.4301"));
    bool notesCell = false;
    for (const PlacedTitleCell& pc : g.titleCells) {
        notesCell = notesCell || pc.field == "toleranceNote";
    }
    CHECK(notesCell);

    // Automatic fields: the document's material until the drawing has its own; the sheet's own values.
    CHECK(fieldText(d, 0, "material", withMaterial.fromDocument) == "1.4301");
    d.fields["material"] = "AISI 304";
    CHECK(fieldText(d, 0, "material", withMaterial.fromDocument) == "AISI 304");
    d.fields["material"] = "";
    CHECK(fieldText(d, 0, "material", withMaterial.fromDocument) == "1.4301");
    CHECK(fieldText(d, 0, "sheet") == "1 of 1");
    CHECK(fieldText(d, 0, "title") == "Bracket drawing");
    CHECK(fieldText(d, 0, "revision").empty());
}

TEST_CASE("The title block commands change the drawing as it is when they run; each is one undo step",
          "[drawing][titleblock][commands]")
{
    test::TestDispatcher dispatcher;
    auto document = doc::makeDocument(dispatcher, nullptr, std::make_shared<const doc::DocState>());
    REQUIRE(document);
    const Drawing d = emptyDrawing(UnitSystem::Metric, SheetSize::A3);
    REQUIRE(document->execute(api::drawing::addCommand(d, "New Drawing")));
    auto current = [&]() -> const Drawing& {
        return document->state()->drawings->drawings[0];
    };

    // Two field edits made from the same starting state both land (each changes only its own field).
    REQUIRE(
        document->execute(api::drawing::titleFieldCommand(d.id, "material", "6061-T6", "Edit Title Block Material")));
    REQUIRE(document->execute(
        api::drawing::titleFieldCommand(d.id, "company", "Example \"Works\"", "Edit Title Block Company")));
    CHECK(current().fields.at("material") == "6061-T6");
    CHECK(current().fields.at("company") == "Example \"Works\"");
    REQUIRE(document->execute(api::drawing::titleFieldCommand(d.id, "material", "", "Edit Title Block Material")));
    CHECK(current().fields.count("material") == 0); // automatic again
    CHECK_FALSE(document->execute(api::drawing::titleFieldCommand(d.id, "part number", "x", "Bad")));

    // Revisions: add, edit, remove.
    REQUIRE(document->execute(api::drawing::revisionAddCommand(d.id, rev("A", "First"), "Add Revision A")));
    REQUIRE(document->execute(api::drawing::revisionAddCommand(d.id, rev("B", "Second"), "Add Revision B")));
    Revision edited = rev("B", "Hole moved");
    REQUIRE(document->execute(api::drawing::revisionEditCommand(d.id, 1, edited, "Edit Revision B")));
    CHECK(current().revisions.size() == 2);
    CHECK(current().revisions[1].description == "Hole moved");
    // One member only: the others stay as they are.
    REQUIRE(document->execute(api::drawing::revisionFieldCommand(d.id, 1, "date", "2026-12-24", "Edit Revision B")));
    REQUIRE(document->execute(api::drawing::revisionFieldCommand(d.id, 1, "approved", "AJ", "Edit Revision B")));
    CHECK(current().revisions[1].date == "2026-12-24");
    CHECK(current().revisions[1].approved == "AJ");
    CHECK(current().revisions[1].description == "Hole moved");
    CHECK_FALSE(document->execute(api::drawing::revisionEditCommand(d.id, 5, edited, "Edit Revision B")));
    REQUIRE(document->execute(api::drawing::revisionRemoveCommand(d.id, 0, "Delete Revision A")));
    CHECK(current().revisions.size() == 1);
    CHECK(current().revisions[0].rev == "B");

    // Templates: the drawing's (the default is not stored), a sheet's own, and back.
    REQUIRE(document->execute(
        api::drawing::titleTemplateCommand(d.id, ansiTitleTemplate(), std::nullopt, "Title Block ANSI")));
    REQUIRE(current().titleBlock);
    CHECK(current().titleBlock->id == "raycad-ansi");
    REQUIRE(document->execute(
        api::drawing::titleTemplateCommand(d.id, defaultTitleTemplate(), d.sheets[0].id, "Sheet Title Block")));
    CHECK(current().sheets[0].titleBlock == defaultTitleTemplate());
    REQUIRE(document->execute(
        api::drawing::titleTemplateCommand(d.id, defaultTitleTemplate(), std::nullopt, "Title Block")));
    CHECK_FALSE(current().titleBlock);
    CHECK_FALSE(current().sheets[0].titleBlock); // the sheets' own are dropped
    // A bad template is refused with the reason, and nothing changes.
    TitleTemplate bad = ansiTitleTemplate();
    bad.cells[0].w = 500;
    auto refused = document->execute(api::drawing::titleTemplateCommand(d.id, bad, std::nullopt, "Title Block"));
    REQUIRE_FALSE(refused);
    CHECK(refused.error().message.find("lies outside the title block") != std::string::npos);

    // Undo walks back through them, named as they were.
    REQUIRE(document->undoCommand());
    CHECK(document->undoCommand()->label == "Title Block");
    REQUIRE(document->undo());
    CHECK(current().sheets[0].titleBlock == defaultTitleTemplate());
    REQUIRE(document->undo());
    REQUIRE(document->undo());
    CHECK_FALSE(current().titleBlock);
    REQUIRE(document->undo());
    CHECK(current().revisions.size() == 2);
}

TEST_CASE("Stored form: no new keys for a drawing without them; the template, a sheet's own and revisions round-trip",
          "[drawing][titleblock][storage]")
{
    // An older drawing (written before title block templates): its bytes and its document's hash are unchanged.
    const std::string older =
        R"({"fields":{"date":"2026-12-01","title":"Bracket"},"id":"00000000-0000-4000-8000-000000000001",)"
        R"("name":"Drawing 1","schema":1,"sheets":[{"id":"00000000-0000-4000-8000-000000000002","name":"Sheet 1",)"
        R"("orientation":"landscape","projection":"third","scale":[1,2],"size":"A3","views":[]}],"units":"metric"})";
    auto d = doc::drawingFromJson(older);
    REQUIRE(d);
    CHECK_FALSE(d->titleBlock);
    CHECK(d->revisions.empty());
    CHECK(doc::drawingToJson(*d) == older);
    doc::DocState state;
    auto set = std::make_shared<DrawingSet>();
    set->drawings.push_back(*d);
    state.drawings = set;
    const Hash256 before = state.stateHash();
    const doc::StateObjects objects = doc::serializeState(state);
    bool found = false;
    for (const auto& [hash, bytes] : objects.features) {
        found = found || bytes == older;
    }
    CHECK(found); // the stored object is the same bytes
    auto read = doc::deserializeState(objects.manifest, [&](const Hash256& h) -> Result<std::string> {
        for (const auto& [hash, bytes] : objects.features) {
            if (hash == h) {
                return bytes;
            }
        }
        return tl::unexpected(Error{ErrorCode::NotFound, "missing", {}});
    });
    REQUIRE(read);
    CHECK(read->stateHash() == before);

    // A new metric drawing stores the metric template with notes and zones and no dimension style (ISO, the default);
    // an inch one the ANSI style template and the ASME style. Given RayCAD's default template, none is stored.
    {
        doc::DocState part;
        doc::Body body;
        body.id = BodyId{uuid(200)};
        body.name = "Bracket";
        body.role = doc::Body::Role::Part;
        part.bodies.push_back(body);
        doc::BuildResult build;
        auto box = kernel::makeBox({0, 0, 0}, {40, 30, 20});
        REQUIRE(box);
        build.bodies[body.id] = doc::BuiltBody{*box, naming::ElementMap{}};
        api::drawing::NewDrawingOptions o;
        o.seed = uuid(3);
        auto metric = api::drawing::newDrawing(part, build, o);
        REQUIRE(metric);
        REQUIRE(metric->titleBlock);
        CHECK(metric->titleBlock->id == "raycad-metric-notes");
        CHECK(metric->style == DimStyle{});
        CHECK(metric->fields.count("material") == 0); // automatic: from the document
        CHECK(doc::drawingToJson(*metric).find("dimStyle") == std::string::npos);
        // Its views clear the notes above the title block.
        for (const View& v : metric->sheets[0].views) {
            CHECK(v.position.y > 10 + 46 + 25);
        }
        api::drawing::NewDrawingOptions plainOptions = o;
        plainOptions.titleBlock = defaultTitleTemplate();
        auto plain = api::drawing::newDrawing(part, build, plainOptions);
        REQUIRE(plain);
        CHECK_FALSE(plain->titleBlock);
        CHECK(doc::drawingToJson(*plain).find("titleBlock") == std::string::npos);
        o.units = UnitSystem::Inch;
        auto inch = api::drawing::newDrawing(part, build, o);
        REQUIRE(inch);
        REQUIRE(inch->titleBlock);
        CHECK(inch->titleBlock->id == "raycad-ansi");
        CHECK(inch->style == defaultDimStyle(DimStandard::Asme, UnitSystem::Inch));
        CHECK(fieldText(*inch, 0, "toleranceNote") == "TOLERANCES: .XX ±.01, .XXX ±.005, ANGULAR ±0.5°");
        CHECK(fieldText(*inch, 0, "standardNote") == "DIMENSIONING AND TOLERANCING PER ASME Y14.5");
        // Read back from its stored form it keeps the style; a stored drawing without one reads as ISO.
        auto inchBack = doc::drawingFromJson(doc::drawingToJson(*inch));
        REQUIRE(inchBack);
        CHECK(inchBack->style == inch->style);
        // Its views clear the notes block (left of the title block) and the revision table's header.
        for (const View& v : inch->sheets[0].views) {
            CHECK(v.position.y > 10 + 48);
        }
    }
    CHECK(d->style == DimStyle{}); // the older drawing: ISO, as it always was
    CHECK(fieldText(*d, 0, "standardNote") == "TOLERANCING PER ISO 8015");

    // With a template, a sheet's own and revision rows: written, read back the same.
    Drawing with = *d;
    with.titleBlock = ansiTitleTemplate();
    with.sheets[0].titleBlock = defaultTitleTemplate();
    with.revisions = {rev("A", "First issue")};
    with.revisions[0].extraJson = R"({"future":1})";
    const std::string text = doc::drawingToJson(with);
    CHECK(text.find("\"titleBlock\":{\"block\":") != std::string::npos);
    CHECK(text.find("\"revisions\":[{\"approved\":\"JS\",\"date\":\"2026-12-01\",\"description\":\"First issue\","
                    "\"future\":1,\"rev\":\"A\"}]") != std::string::npos);
    auto back = doc::drawingFromJson(text);
    REQUIRE(back);
    CHECK(back->titleBlock == with.titleBlock);
    CHECK(back->sheets[0].titleBlock == with.sheets[0].titleBlock);
    CHECK(back->revisions == with.revisions);
    CHECK(doc::drawingToJson(*back) == text);

    // A bad embedded template is refused with the reason.
    std::string bad = text;
    const auto at = bad.find("\"block\":{");
    REQUIRE(at != std::string::npos);
    bad.insert(at, "\"colour\":\"red\",");
    auto refused = doc::drawingFromJson(bad);
    REQUIRE_FALSE(refused);
    CHECK(refused.error().message.find("title block: 'colour' is not a key") != std::string::npos);
}
