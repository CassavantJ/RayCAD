// Title block pictures and wrapping text (ray_drawing/titleblock.h TitleCell::image, wrap, minTextHeight; sheet.h
// wrapText; output.h's DXF images):
//   - the picture's bytes: PNG and JPEG sizes read from their headers; anything else, or one too large, refused;
//   - the JSON form: a picture as base64 and a wrapping cell written and read back (schema 2 then, 1 without them),
//     the strict reader's errors for each wrong use;
//   - wrapText: words, a word too long for a line, shrinking down to the least height, lines cut with "…", never wider
//     or taller than its box;
//   - composed: a wrapping cell's lines inside the cell, the picture inside its cell with its aspect kept and aligned,
//     the notes block's long lines wrapped to its width;
//   - DXF: the picture as an IMAGE entity with its IMAGEDEF, reactor, dictionaries and classes, read back with
//     RayCAD's own DXF reader (ray_sketch/dxf_reader.h); the file written beside the DXF; a sheet without pictures
//     writes no image records;
//   - the template command: an edit keeping the sheets' own templates (keepSheets), and one picture's bytes shared
//     between the template before and after an edit.
#include "test_dispatcher.h"
#include "test_png.h"

#include <ray/document.h>
#include <ray_api/drawing.h>
#include <ray_drawing/model.h>
#include <ray_drawing/output.h>
#include <ray_drawing/sheet.h>
#include <ray_drawing/titleblock.h>
#include <ray_sketch/dxf_reader.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>
#include <sstream>

using namespace ray;
using namespace ray::drawing;
using namespace ray::drawtest;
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

Drawing emptyDrawing()
{
    Drawing d;
    d.id = DrawingId{uuid(1)};
    d.name = "Bracket drawing";
    d.units = UnitSystem::Metric;
    Sheet s;
    s.id = SheetId{uuid(2)};
    s.name = "Sheet 1";
    s.size = SheetSize::A3;
    s.scale = {1, 1};
    d.sheets.push_back(s);
    return d;
}

RasterImage logo()
{
    auto image = rasterImageFromBytes(testLogoPng());
    REQUIRE(image);
    return *image;
}

// A template of one 100 x 30 block: a logo cell (0, 0, 40 x 30, "Logo") and a wrapping title cell (40, 0, 60 x 30).
TitleTemplate logoTemplate()
{
    TitleTemplate t;
    t.id = "shop-logo";
    t.name = "Shop with logo";
    t.width = 100;
    t.height = 30;
    TitleCell picture;
    picture.x = 0;
    picture.y = 0;
    picture.w = 40;
    picture.h = 30;
    picture.label = "Logo";
    picture.image = logo();
    picture.align = TextAlign::Centre;
    TitleCell title;
    title.x = 40;
    title.y = 0;
    title.w = 60;
    title.h = 30;
    title.label = "Title";
    title.field = "title";
    title.textHeight = 5;
    title.wrap = true;
    title.minTextHeight = 2.5;
    t.cells = {picture, title};
    return t;
}

std::string errorOf(std::string_view json)
{
    auto t = titleTemplateFromJson(json);
    REQUIRE_FALSE(t);
    return t.error().message;
}

std::string readFile(const std::filesystem::path& p)
{
    std::ifstream in(p, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

std::vector<const Prim*> textsIn(const SheetGraphics& g, double x0, double y0, double x1, double y1)
{
    std::vector<const Prim*> out;
    for (const Prim& p : g.prims) {
        if (p.kind == Prim::Kind::Text && p.pts[0].x >= x0 && p.pts[0].x <= x1 && p.pts[0].y >= y0 &&
            p.pts[0].y <= y1) {
            out.push_back(&p);
        }
    }
    return out;
}

} // namespace

TEST_CASE("A title block picture is a PNG or JPEG file of at most 512 KB, its size read from its header",
          "[drawing][titleblock][logo]")
{
    const RasterImage png = logo();
    CHECK(png.format == RasterImage::Format::Png);
    CHECK(png.width == 40);
    CHECK(png.height == 20);
    CHECK(std::string(rasterImageExtension(png.format)) == "png");
    // Copies share the bytes; equal pictures compare equal whether or not they share them.
    const RasterImage copy = png;
    CHECK(copy.bytes == png.bytes);
    CHECK(*rasterImageFromBytes(testLogoPng()) == png);
    CHECK_FALSE(*rasterImageFromBytes(makePng(3, 2, [](int, int) { return std::array<std::uint8_t, 3>{0, 0, 0}; })) ==
                png);

    // A JPEG: its size from the first frame header (after an APP0 segment).
    std::string jpeg("\xFF\xD8\xFF\xE0\x00\x10JFIF\x00\x01\x01\x00\x00\x01\x00\x01\x00\x00", 20);
    jpeg += std::string("\xFF\xC0\x00\x11\x08\x00\x30\x00\x50\x03\x01\x22\x00\x02\x11\x01\x03\x11\x01", 19);
    jpeg += std::string("\xFF\xD9", 2);
    auto j = rasterImageFromBytes(jpeg);
    REQUIRE(j);
    CHECK(j->format == RasterImage::Format::Jpeg);
    CHECK(j->width == 0x50);
    CHECK(j->height == 0x30);
    CHECK(std::string(rasterImageExtension(j->format)) == "jpg");

    // Refused: not PNG or JPEG, a damaged header, too large.
    auto gif = rasterImageFromBytes("GIF89a\x01\x00\x01\x00");
    REQUIRE_FALSE(gif);
    CHECK(gif.error().message == "the picture must be a PNG or JPEG file");
    REQUIRE_FALSE(rasterImageFromBytes(std::string("\x89PNG\r\n\x1A\n", 8)));
    REQUIRE_FALSE(rasterImageFromBytes(std::string("\xFF\xD8\xFF\xD9", 4)));
    std::string big = testLogoPng();
    big.resize(kMaxRasterImageBytes + 1, '\0');
    auto tooBig = rasterImageFromBytes(big);
    REQUIRE_FALSE(tooBig);
    CHECK(tooBig.error().message.find("at most 512 KB") != std::string::npos);
    std::string justFits = testLogoPng();
    justFits.resize(kMaxRasterImageBytes, '\0');
    CHECK(rasterImageFromBytes(justFits));
}

TEST_CASE("A template with a picture and a wrapping cell round-trips through JSON; the reader checks them strictly",
          "[drawing][titleblock][logo]")
{
    const TitleTemplate t = logoTemplate();
    const std::string json = titleTemplateToJson(t);
    CHECK(json.find("\"schema\":2") != std::string::npos); // newer than a plain template
    CHECK(json.find("\"wrap\":true") != std::string::npos);
    CHECK(json.find("\"minTextHeight\":2.5") != std::string::npos);
    CHECK(json.find("\"image\":\"iVBORw0KGgo") != std::string::npos); // a PNG's signature in base64
    auto back = titleTemplateFromJson(json);
    REQUIRE(back);
    CHECK(*back == t);
    CHECK(*back->cells[0].image.bytes == testLogoPng());
    auto file = titleTemplateFromJson(titleTemplateFileJson(t));
    REQUIRE(file);
    CHECK(*file == t);
    CHECK(titleTemplateFileJson(*file) == titleTemplateFileJson(t));
    // Without them: schema 1, as every template before.
    TitleTemplate plain = t;
    plain.cells[0].image = {};
    plain.cells[1].wrap = false;
    plain.cells[1].minTextHeight = 0;
    CHECK(titleTemplateToJson(plain).find("\"schema\":1") != std::string::npos);
    // Wrapping with no least height: written without one, read back the same.
    TitleTemplate noLeast = t;
    noLeast.cells[1].minTextHeight = 0;
    CHECK(titleTemplateToJson(noLeast).find("minTextHeight") == std::string::npos);
    CHECK(*titleTemplateFromJson(titleTemplateToJson(noLeast)) == noLeast);
    // Every base64 length (padding of 0, 1 and 2) round-trips: pictures whose files differ in length by a byte.
    for (int extra = 0; extra < 3; ++extra) {
        std::string bytes = testLogoPng() + std::string(static_cast<std::size_t>(extra), 'x');
        TitleTemplate x = t;
        x.cells[0].image = *rasterImageFromBytes(bytes);
        auto r = titleTemplateFromJson(titleTemplateToJson(x));
        REQUIRE(r);
        CHECK(*r->cells[0].image.bytes == bytes);
    }

    const std::string head = R"({"schema":2,"id":"t","name":"T","block":{"width":100,"height":20,"cells":[)"
                             R"({"x":0,"y":0,"width":50,"height":10,)";
    const std::string tail = "}]}}";
    CHECK(errorOf(head + R"("image":"not base64!")" + tail)
              .find("cell 1: 'image' must be a PNG or JPEG file in base64") != std::string::npos);
    CHECK(errorOf(head + R"("image":"R0lGODlhAQABAA==")" + tail) // "GIF89a..."
              .find("cell 1: 'image' cannot be used: the picture must be a PNG or JPEG file") != std::string::npos);
    const std::string logoB64 = [&] {
        const auto at = json.find("\"image\":\"") + 9;
        return json.substr(at, json.find('"', at) - at);
    }();
    CHECK(errorOf(head + R"("field":"title","image":")" + logoB64 + "\"" + tail)
              .find("'image' is given, so the cell cannot also have a 'field'") != std::string::npos);
    CHECK(errorOf(head + R"("projectionSymbol":true,"image":")" + logoB64 + "\"" + tail).find("'image' is given") !=
          std::string::npos);
    CHECK(errorOf(head + R"("wrap":true,"image":")" + logoB64 + "\"" + tail)
              .find("'wrap' is only for a cell with text") != std::string::npos);
    CHECK(errorOf(head + R"("field":"title","minTextHeight":2)" + tail)
              .find("'minTextHeight' is only for a cell whose text wraps") != std::string::npos);
    CHECK(errorOf(head + R"("field":"title","wrap":true,"textHeight":3,"minTextHeight":4)" + tail)
              .find("'minTextHeight' must not be above 'textHeight' (3)") != std::string::npos);
    CHECK(errorOf(head + R"("field":"title","wrap":true,"minTextHeight":0.1)" + tail)
              .find("'minTextHeight' must be a number from 0.5 to 50") != std::string::npos);
    CHECK(errorOf(head + R"("field":"title","wrap":"yes")" + tail).find("'wrap' must be true or false") !=
          std::string::npos);
    // A picture over 512 KB in the file: refused saying so.
    TitleTemplate big = t;
    std::string bytes = testLogoPng();
    bytes.resize(kMaxRasterImageBytes + 10, '\0');
    big.cells[0].image.bytes = std::make_shared<const std::string>(bytes);
    const std::string bigError = errorOf(titleTemplateToJson(big));
    CHECK(bigError.find("cell 1: 'image'") != std::string::npos);
    CHECK((bigError.find("at most 512 KB") != std::string::npos || bigError.find("too long") != std::string::npos));
    // A file of a newer format still says so.
    auto tooNew = titleTemplateFromJson(R"({"schema":3,"id":"t","name":"T","block":{}})");
    REQUIRE_FALSE(tooNew);
    CHECK(tooNew.error().code == ErrorCode::FormatTooNew);
}

TEST_CASE("wrapText breaks between words, then within a word, shrinks to the least height and never leaves its box",
          "[drawing][titleblock][wrap]")
{
    const double h = 3.5;
    // One line when it fits.
    WrappedText one = wrapText("MOUNTING BRACKET", 100, 10, h, h);
    REQUIRE(one.lines.size() == 1);
    CHECK(one.lines[0] == "MOUNTING BRACKET");
    CHECK(one.textHeight == h);
    // Between words, each line as wide as fits.
    const std::string words = "MOUNTING BRACKET FOR THE LEFT HAND SIDE";
    WrappedText w = wrapText(words, 40, std::numeric_limits<double>::infinity(), h, h);
    REQUIRE(w.lines.size() >= 2);
    std::string joined;
    for (const std::string& l : w.lines) {
        CHECK(textWidth(l, h) <= 40 + 1e-9);
        CHECK(l.front() != ' ');
        CHECK(l.back() != ' ');
        joined += (joined.empty() ? "" : " ") + l;
    }
    CHECK(joined == words);
    // Greedy: the next line's first word did not fit on the line before.
    for (std::size_t k = 0; k + 1 < w.lines.size(); ++k) {
        const std::string next = w.lines[k + 1].substr(0, w.lines[k + 1].find(' '));
        CHECK(textWidth(w.lines[k] + " " + next, h) > 40);
    }
    // A word longer than a line breaks between characters.
    WrappedText longWord = wrapText("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789", 20, 100, h, h);
    REQUIRE(longWord.lines.size() >= 2);
    std::string whole;
    for (const std::string& l : longWord.lines) {
        CHECK(textWidth(l, h) <= 20 + 1e-9);
        whole += l;
    }
    CHECK(whole == "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789");
    // A line break in the text starts a new line.
    CHECK(wrapText("ONE\nTWO", 100, 100, h, h).lines == std::vector<std::string>{"ONE", "TWO"});
    // Shrinks in 0.1 mm steps until the lines fit the height, never below the least.
    WrappedText shrunk = wrapText(words, 40, 9, 5, 2);
    CHECK(shrunk.textHeight < 5);
    CHECK(shrunk.textHeight >= 2);
    CHECK_FALSE(shrunk.cut);
    CHECK(shrunk.blockHeight() <= 9 + 1e-9);
    // The largest that fits: 0.1 mm more would not.
    {
        const WrappedText bigger = wrapText(words, 40, std::numeric_limits<double>::infinity(), shrunk.textHeight + 0.1,
                                            shrunk.textHeight + 0.1);
        CHECK(bigger.blockHeight() > 9);
    }
    for (const std::string& l : shrunk.lines) {
        CHECK(textWidth(l, shrunk.textHeight) <= 40 + 1e-9);
    }
    // At the least it still does not fit: the lines that do, the last ending in "…", inside the box.
    const std::string longer = words + " AND ITS MIRROR IMAGE FOR THE RIGHT HAND SIDE AS WELL";
    WrappedText cut = wrapText(longer, 30, 6, 3.5, 2.5);
    CHECK(cut.textHeight == Approx(2.5));
    CHECK(cut.cut);
    REQUIRE_FALSE(cut.lines.empty());
    CHECK(cut.blockHeight() <= 6 + 1e-9);
    CHECK(cut.lines.back().size() >= 3);
    CHECK(cut.lines.back().substr(cut.lines.back().size() - 3) == "\xE2\x80\xA6");
    for (const std::string& l : cut.lines) {
        CHECK(textWidth(l, cut.textHeight) <= 30 + 1e-9);
    }
    // A box lower than one line at the least height: its own height, one line.
    WrappedText low = wrapText("WIDE TEXT", 100, 1.5, 3.5, 2.5);
    REQUIRE(low.lines.size() == 1);
    CHECK(low.textHeight == Approx(1.5));
    CHECK(wrapText("X", 100, 0, 3.5, 2.5).lines.empty());
    CHECK(wrapText("", 100, 10, 3.5, 2.5).lines.empty());
    // Deterministic.
    CHECK(wrapText(longer, 30, 6, 3.5, 2.5).lines == cut.lines);
}

TEST_CASE("Composed: a wrapping cell's lines and a picture stay inside their cells; long notes lines wrap",
          "[drawing][titleblock][logo][wrap]")
{
    Drawing d = emptyDrawing();
    d.name = "MOUNTING BRACKET FOR THE LEFT HAND SIDE OF THE MACHINE FRAME";
    TitleTemplate t = logoTemplate();
    d.titleBlock = t;
    const SheetGraphics g = composeSheet(d, 0, SheetState{});
    // The block's lower-left corner: 420 - 10 - 100, 10.
    const double tx = 310, ty = 10;
    // The title cell (40, 0, 60 x 30; its body below the label 30 - 1.8 - 1): several lines, inside it.
    const auto lines = textsIn(g, tx + 40, ty, tx + 100, ty + 30 - 2.8);
    REQUIRE(lines.size() >= 2);
    double top = -1e9, bottom = 1e9;
    for (const Prim* p : lines) {
        CHECK(p->height <= 5);
        CHECK(p->height >= 2.5);
        CHECK(p->pts[0].x == Approx(tx + 40 + 2)); // left aligned, 2 mm in
        CHECK(p->pts[0].x + textWidth(p->text, p->height) <= tx + 100 - 2 + 1e-9);
        top = std::max(top, p->pts[0].y + p->height / 2);
        bottom = std::min(bottom, p->pts[0].y - p->height / 2);
    }
    CHECK(top <= ty + 30 - 2.8 + 1e-9);
    CHECK(bottom >= ty - 1e-9);
    // The picture: below its label, 1 mm in, its aspect (2:1) kept, centred.
    const Prim* picture = nullptr;
    for (const Prim& p : g.prims) {
        if (p.kind == Prim::Kind::Image) {
            CHECK(picture == nullptr);
            picture = &p;
        }
    }
    REQUIRE(picture != nullptr);
    REQUIRE(picture->pts.size() == 2);
    REQUIRE_FALSE(picture->image.empty());
    CHECK(picture->image == t.cells[0].image);
    const double w = picture->pts[1].x - picture->pts[0].x, h = picture->pts[1].y - picture->pts[0].y;
    CHECK(w / h == Approx(2.0));
    CHECK(w == Approx(38)); // the cell's width less 1 mm each side limits it (38 x 19 fits the 26.2 mm body)
    CHECK(picture->pts[0].x == Approx(tx + 1));
    CHECK(picture->pts[0].y >= ty + 1 - 1e-9);
    CHECK(picture->pts[1].y <= ty + 30 - 2.8 - 1 + 1e-9);
    CHECK((picture->pts[0].y + picture->pts[1].y) / 2 == Approx(ty + 1 + (30 - 2.8 - 2) / 2));
    // A tall cell: the height limits it, aligned left or right as the cell says.
    for (const TextAlign align : {TextAlign::Left, TextAlign::Right}) {
        TitleTemplate tall = t;
        tall.cells[0].w = 40;
        tall.cells[0].h = 12;
        tall.cells[0].label.clear();
        tall.cells[0].align = align;
        d.titleBlock = tall;
        const SheetGraphics tg = composeSheet(d, 0, SheetState{});
        const auto it =
            std::find_if(tg.prims.begin(), tg.prims.end(), [](const Prim& p) { return p.kind == Prim::Kind::Image; });
        REQUIRE(it != tg.prims.end());
        CHECK(it->pts[1].y - it->pts[0].y == Approx(10));
        CHECK(it->pts[1].x - it->pts[0].x == Approx(20));
        if (align == TextAlign::Left) {
            CHECK(it->pts[0].x == Approx(tx + 1));
        } else {
            CHECK(it->pts[1].x == Approx(tx + 40 - 1));
        }
    }
    // A cell without wrapping draws its text on one line, as before.
    TitleTemplate noWrap = t;
    noWrap.cells[1].wrap = false;
    noWrap.cells[1].minTextHeight = 0;
    d.titleBlock = noWrap;
    const SheetGraphics ng = composeSheet(d, 0, SheetState{});
    const auto one = textsIn(ng, tx + 40, ty, tx + 100, ty + 30 - 2.8);
    REQUIRE(one.size() == 1);
    CHECK(one[0]->text == d.name);

    // The notes block: a long field's text wraps to the block's width (less its padding), its lines one pitch apart,
    // and the field's box takes them all.
    Drawing n = emptyDrawing();
    n.titleBlock = metricNotesTitleTemplate();
    n.fields["finishNote"] = "SURFACE FINISH Ra 1.6 ON ALL MACHINED FACES, Ra 3.2 ELSEWHERE, NO TOOL MARKS ON THE "
                             "VISIBLE FACES AFTER ASSEMBLY";
    const SheetGraphics ngs = composeSheet(n, 0, SheetState{});
    const NotesBlock& notes = *n.titleBlock->notes;
    const double pad = notes.textHeight * 0.6;
    std::vector<const Prim*> noteLines;
    for (const Prim& p : ngs.prims) {
        if (p.kind == Prim::Kind::Text && p.valign == VAlign::Top && p.pts[0].x == Approx(420 - 10 - 180 + pad)) {
            noteLines.push_back(&p);
            CHECK(textWidth(p.text, p.height) <= notes.width - 2 * pad + 1e-9);
        }
    }
    CHECK(noteLines.size() > 6); // the six lines, one of them on two or more
    const auto first = std::find_if(noteLines.begin(), noteLines.end(),
                                    [](const Prim* p) { return p->text.rfind("SURFACE FINISH Ra 1.6", 0) == 0; });
    REQUIRE(first != noteLines.end());
    REQUIRE(first + 1 != noteLines.end());
    CHECK((*first)->pts[0].y - (*(first + 1))->pts[0].y == Approx(notes.textHeight * notes.lineSpacing));
    const auto box = std::find_if(ngs.titleCells.begin(), ngs.titleCells.end(),
                                  [](const PlacedTitleCell& c) { return c.field == "finishNote"; });
    REQUIRE(box != ngs.titleCells.end());
    CHECK(box->box.max.y >= (*first)->pts[0].y);
    CHECK(box->box.min.y <= (*(first + 1))->pts[0].y - notes.textHeight);
}

TEST_CASE("DXF: the picture is an IMAGE with its IMAGEDEF, reactor, dictionaries and classes; its file beside the DXF",
          "[drawing][titleblock][logo][dxf]")
{
    Drawing d = emptyDrawing();
    d.titleBlock = logoTemplate();
    const SheetGraphics g = composeSheet(d, 0, SheetState{});
    DxfOptions options;
    options.imageStem = "bracket";
    const auto files = sheetDxfImages(g, options);
    REQUIRE(files.size() == 1);
    CHECK(files[0].name == "bracket-image1.png");
    CHECK(*files[0].bytes == testLogoPng());
    const std::string dxf = sheetDxf(g, UnitSystem::Metric, options);
    CHECK(sheetDxf(g, UnitSystem::Metric, options) == dxf); // deterministic
    auto read = sketch::readDxfContents(dxf);
    REQUIRE(read);
    const sketch::DxfContents& c = *read;

    // The classes the records need.
    std::set<std::string> classes;
    for (const sketch::DxfClass& k : c.classes) {
        classes.insert(k.record);
        if (k.record == "IMAGE") {
            CHECK(k.cppClass == "AcDbRasterImage");
            CHECK(k.isEntity);
        } else {
            CHECK_FALSE(k.isEntity);
        }
    }
    CHECK(classes == std::set<std::string>{"IMAGE", "IMAGEDEF", "IMAGEDEF_REACTOR", "RASTERVARIABLES"});

    // The IMAGE: on THIN in model space, filling the picture's rectangle, pointing at its IMAGEDEF and reactor.
    const Prim* picture = nullptr;
    for (const Prim& p : g.prims) {
        if (p.kind == Prim::Kind::Image) {
            picture = &p;
        }
    }
    REQUIRE(picture != nullptr);
    REQUIRE(c.images.size() == 1);
    const sketch::DxfImageEntity& im = c.images[0];
    CHECK(im.layer == "THIN");
    REQUIRE(im.insert);
    REQUIRE(im.u);
    REQUIRE(im.v);
    REQUIRE(im.pixels);
    CHECK(im.insert->x == Approx(picture->pts[0].x));
    CHECK(im.insert->y == Approx(picture->pts[0].y));
    CHECK(im.pixels->x == 40);
    CHECK(im.pixels->y == 20);
    CHECK(im.u->x * 40 == Approx(picture->pts[1].x - picture->pts[0].x));
    CHECK(im.u->y == 0);
    CHECK(im.v->x == 0);
    CHECK(im.v->y * 20 == Approx(picture->pts[1].y - picture->pts[0].y));
    CHECK(im.flags == 7);
    CHECK(im.clipType == 1);
    REQUIRE(im.clip.size() == 2);
    CHECK(im.clip[0].x == -0.5);
    CHECK(im.clip[1].x == 39.5);
    CHECK(im.clip[1].y == 19.5);
    const auto record = [&](const std::string& handle) -> const sketch::DxfHandleRecord* {
        for (const sketch::DxfHandleRecord& r : c.handles) {
            if (r.handle == handle) {
                return &r;
            }
        }
        return nullptr;
    };
    const sketch::DxfHandleRecord* imageRec = record(im.handle);
    REQUIRE(imageRec != nullptr);
    CHECK(imageRec->section == "ENTITIES");
    const sketch::DxfHandleRecord* modelSpace = record(im.owner);
    REQUIRE(modelSpace != nullptr);
    CHECK(modelSpace->type == "BLOCK_RECORD");

    // Its IMAGEDEF: the file beside the DXF, its pixels, owned by the image dictionary, the reactor among its reactors.
    REQUIRE(c.imageDefs.size() == 1);
    const sketch::DxfImageDef& def = c.imageDefs[0];
    CHECK(def.handle == im.imageDef);
    CHECK(def.file == "bracket-image1.png");
    REQUIRE(def.pixels);
    CHECK(def.pixels->x == 40);
    CHECK(def.pixels->y == 20);
    CHECK(std::find(def.reactors.begin(), def.reactors.end(), im.reactor) != def.reactors.end());
    CHECK(std::find(def.reactors.begin(), def.reactors.end(), def.owner) != def.reactors.end());
    const auto object = [&](const std::string& handle) -> const sketch::DxfObject* {
        for (const sketch::DxfObject& o : c.objects) {
            if (o.handle == handle) {
                return &o;
            }
        }
        return nullptr;
    };
    const auto entry = [](const sketch::DxfObject& dict, const std::string& name) -> std::string {
        for (std::size_t i = 0; i + 1 < dict.values.size(); ++i) {
            if (dict.values[i].first == 3 && dict.values[i].second == name && dict.values[i + 1].first == 350) {
                return dict.values[i + 1].second;
            }
        }
        return {};
    };
    const sketch::DxfObject* imageDict = object(def.owner);
    REQUIRE(imageDict != nullptr);
    CHECK(imageDict->type == "DICTIONARY");
    CHECK(entry(*imageDict, "bracket-image1") == def.handle);
    // The named object dictionary (the first object, owned by nothing) holds the image dictionary and the variables.
    REQUIRE_FALSE(c.objects.empty());
    const sketch::DxfObject& root = c.objects.front();
    CHECK(root.type == "DICTIONARY");
    CHECK(root.owner == "0");
    CHECK(entry(root, "ACAD_IMAGE_DICT") == imageDict->handle);
    CHECK(imageDict->owner == root.handle);
    const sketch::DxfObject* vars = object(entry(root, "ACAD_IMAGE_VARS"));
    REQUIRE(vars != nullptr);
    CHECK(vars->type == "RASTERVARIABLES");
    CHECK(vars->owner == root.handle);
    // The reactor: owned by the IMAGE, naming it.
    const sketch::DxfObject* reactor = object(im.reactor);
    REQUIRE(reactor != nullptr);
    CHECK(reactor->type == "IMAGEDEF_REACTOR");
    CHECK(reactor->owner == im.handle);
    // Every handle once, all below the header's handle seed.
    std::set<std::string> seen;
    const unsigned long seed = std::stoul(c.header.at("$HANDSEED"), nullptr, 16);
    for (const sketch::DxfHandleRecord& r : c.handles) {
        CHECK(seen.insert(r.handle).second);
        CHECK(std::stoul(r.handle, nullptr, 16) < seed);
    }

    // Two cells with the same picture: one file, one IMAGEDEF, two IMAGEs.
    TitleTemplate twice = logoTemplate();
    TitleCell second = twice.cells[0];
    second.y = 0;
    twice.width = 140;
    second.x = 100;
    twice.cells.push_back(second);
    d.titleBlock = twice;
    const SheetGraphics g2 = composeSheet(d, 0, SheetState{});
    CHECK(sheetDxfImages(g2, options).size() == 1);
    auto read2 = sketch::readDxfContents(sheetDxf(g2, UnitSystem::Metric, options));
    REQUIRE(read2);
    CHECK(read2->images.size() == 2);
    CHECK(read2->imageDefs.size() == 1);
    CHECK(read2->imageDefs[0].reactors.size() == 3); // the dictionary and both images' reactors

    // Written to a folder: the picture beside the DXF, named after it.
    const auto dir = std::filesystem::temp_directory_path() / "raycad_titleblock_logo_test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::string path = (dir / "Bracket-Sheet1.DXF").string();
    std::vector<std::string> written;
    REQUIRE(exportSheetDxf(path, g, UnitSystem::Metric, {}, &written));
    CHECK(written == std::vector<std::string>{"Bracket-Sheet1-image1.png"});
    CHECK(readFile(dir / "Bracket-Sheet1-image1.png") == testLogoPng());
    CHECK(readFile(dir / "Bracket-Sheet1.DXF").find("\nBracket-Sheet1-image1.png\n") != std::string::npos);
    std::filesystem::remove_all(dir);

    // A sheet without pictures: no image records, no classes.
    d.titleBlock = metricNotesTitleTemplate();
    const std::string plain = sheetDxf(composeSheet(d, 0, SheetState{}), UnitSystem::Metric);
    CHECK(plain.find("IMAGE") == std::string::npos);
    CHECK(plain.find("SECTION\n  2\nCLASSES\n  0\nENDSEC\n") != std::string::npos);
}

TEST_CASE("The template command: keepSheets keeps the sheets' own; an edit shares the picture's bytes",
          "[drawing][titleblock][logo][commands]")
{
    test::TestDispatcher dispatcher;
    auto document = doc::makeDocument(dispatcher, nullptr, std::make_shared<const doc::DocState>());
    REQUIRE(document);
    Drawing d = emptyDrawing();
    Sheet second = d.sheets[0];
    second.id = SheetId{uuid(3)};
    second.name = "Sheet 2";
    d.sheets.push_back(second);
    REQUIRE(document->execute(api::drawing::addCommand(d, "New Drawing")));
    auto current = [&]() -> const Drawing& {
        return document->state()->drawings->drawings[0];
    };
    REQUIRE(document->execute(
        api::drawing::titleTemplateCommand(d.id, ansiTitleTemplate(), d.sheets[1].id, "Sheet Title Block")));
    REQUIRE(current().sheets[1].titleBlock);
    // The drawing's template edited (as the template editor does): the second sheet keeps its own.
    REQUIRE(document->execute(
        api::drawing::titleTemplateCommand(d.id, logoTemplate(), std::nullopt, "Add Template Cell", true)));
    REQUIRE(current().titleBlock);
    CHECK(*current().titleBlock == logoTemplate());
    REQUIRE(current().sheets[1].titleBlock);
    CHECK(current().sheets[1].titleBlock->id == "raycad-ansi");
    // keepSheets only goes with the drawing's template.
    CHECK_FALSE(
        document->execute(doc::Command{"drawing.titleblock.template",
                                       R"({"drawing":")" + d.id.value.toString() + R"(","sheet":")" +
                                           d.sheets[0].id.value.toString() + R"(","template":null,"keepSheets":true})",
                                       "x"}));
    // Another edit with the same picture: the bytes are the ones the drawing held.
    const std::shared_ptr<const std::string> before = current().titleBlock->cells[0].image.bytes;
    TitleTemplate moved = logoTemplate();
    moved.cells[1].textHeight = 4;
    REQUIRE(document->execute(api::drawing::titleTemplateCommand(d.id, moved, std::nullopt, "Edit Template", true)));
    CHECK(current().titleBlock->cells[0].image.bytes == before);
    CHECK(current().titleBlock->cells[1].textHeight == 4);
    // Without keepSheets: the sheets' own are dropped, as before.
    REQUIRE(document->execute(api::drawing::titleTemplateCommand(d.id, moved, std::nullopt, "Title Block")));
    CHECK_FALSE(current().sheets[1].titleBlock);
    // Stored and read back with its picture.
    auto back = doc::drawingFromJson(doc::drawingToJson(current()));
    REQUIRE(back);
    CHECK(back->titleBlock == current().titleBlock);
    // Undo: back to the picture before.
    REQUIRE(document->undo());
    REQUIRE(document->undo());
    CHECK(current().titleBlock->cells[1].textHeight == 5);
    CHECK(current().sheets[1].titleBlock);
}
