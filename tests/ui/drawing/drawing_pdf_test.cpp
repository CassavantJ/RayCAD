// 2D drawings on paper (feature-gaps.md 2.4; src/ui/drawing/sheet_painter.h), with no window: the block with a hole's
// A3 sheet written as PDF by QPdfWriter, checked for its structure (one page, the sheet's size exactly) and against a
// golden.
//
// The golden (tests/golden/drawing/block_hole_a3.pdf.txt) is the page's content stream, decompressed, with each text
// object (BT ... ET) replaced by "BT ET" and the matrix placing it kept as its translation only. Why that form:
//   - the PDF file itself is not reproducible: Qt writes the creation date into it, and no setting turns that off;
//   - Qt always compresses its streams (Flate): the content stream is decompressed here (zlib, qUncompress);
//   - the lines, arcs, fills, pens and dash patterns are drawn by RayCAD alone (the sheet's prims through QPainter), so
//     the operators that draw them are the same on every machine that runs this Qt;
//   - the text's glyph codes, font objects and the text matrices depend on the font the machine has (the system's
//     general font; Qt embeds a subset) and its metrics (centred and right-aligned text): they are left out, and the
//     count of text objects stays in. A rasterised image is not used: it would differ between graphics drivers.
// RAYCAD_GOLDEN_PRODUCED writes the produced form; tools/update_golden.py --suite drawing --produced <dir> --write
// takes it into the goldens.
#include "drawing/sheet_painter.h"

#include <ray/document.h>
#include <ray/kernel.h>
#include <ray_api/drawing.h>

#include <QtCore/QByteArray>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QGuiApplication>
#include <QtGui/QImage>
#include <QtGui/QPainter>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace ray;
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

// The sheet of tests/unit/drawing/drawing_test.cpp: a 40 x 30 x 20 block with a 10 mm hole through it along Z at
// (20, 15), drawn by api::drawing::newDrawing on A3 at 2:1, every view made.
drawing::SheetGraphics blockHoleSheet()
{
    JobContext ctx;
    auto box = kernel::makeBox({0, 0, 0}, {40, 30, 20});
    REQUIRE(box);
    auto cyl = kernel::makeCylinder({20, 15, -1}, {0, 0, 1}, 5, 22);
    REQUIRE(cyl);
    auto cut = kernel::boolean(kernel::BoolOp::Cut, *box, *cyl, ctx);
    REQUIRE(cut);
    doc::DocState state;
    doc::BuildResult build;
    doc::Body body;
    body.id = BodyId{uuid(200)};
    body.name = "Bracket";
    body.role = doc::Body::Role::Part;
    body.color = {0.7f, 0.7f, 0.7f, 1};
    state.bodies.push_back(body);
    state.settings.units = UnitSystem::Metric;
    build.bodies[body.id] = doc::BuiltBody{cut->shape, naming::ElementMap{}};
    api::drawing::NewDrawingOptions o;
    o.name = "Bracket drawing";
    o.date = "2026-12-01";
    o.seed = uuid(1);
    auto d = api::drawing::newDrawing(state, build, o);
    REQUIRE(d);
    auto set = std::make_shared<drawing::DrawingSet>();
    set->drawings.push_back(*d);
    state.drawings = set;
    auto sheet = api::drawing::makeSheet(state, build, d->id, 0, ctx);
    REQUIRE(sheet);
    REQUIRE(sheet->views.size() == 4);
    return *sheet;
}

// The bytes of object `number`'s stream (between "stream" and "endstream").
QByteArray streamOf(const QByteArray& pdf, int number)
{
    const QRegularExpression head(QStringLiteral("(?:^|[\\r\\n])%1 0 obj").arg(number));
    const QRegularExpressionMatch m = head.match(QString::fromLatin1(pdf));
    if (!m.hasMatch())
        return {};
    qsizetype at = pdf.indexOf("stream", m.capturedEnd());
    if (at < 0)
        return {};
    at += 6;
    if (pdf.mid(at, 2) == "\r\n")
        at += 2;
    else if (pdf.mid(at, 1) == "\n")
        ++at;
    qsizetype end = pdf.indexOf("endstream", at);
    if (end < 0)
        return {};
    while (end > at && (pdf[end - 1] == '\n' || pdf[end - 1] == '\r'))
        --end;
    return pdf.mid(at, end - at);
}

// Flate (zlib) data decompressed: qUncompress wants the size first, big-endian; it is grown until it fits.
QByteArray inflate(const QByteArray& z)
{
    for (quint32 size = static_cast<quint32>(z.size()) * 8 + 4096; size < (1u << 30); size *= 4) {
        QByteArray framed(4, '\0');
        framed[0] = static_cast<char>((size >> 24) & 0xFF);
        framed[1] = static_cast<char>((size >> 16) & 0xFF);
        framed[2] = static_cast<char>((size >> 8) & 0xFF);
        framed[3] = static_cast<char>(size & 0xFF);
        framed += z;
        const QByteArray out = qUncompress(framed);
        if (!out.isEmpty())
            return out;
    }
    return {};
}

// The page's content with the text objects replaced (see the top of the file), line endings \n.
std::string normalisedContent(const QByteArray& content)
{
    QString s = QString::fromLatin1(content);
    s.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    s.replace(QRegularExpression(QStringLiteral("(^|\\s)BT\\s.*?\\sET(?=\\s|$)"),
                                 QRegularExpression::DotMatchesEverythingOption),
              QStringLiteral("\\1BT ET"));
    // Qt places each text item with a matrix ("a b c d e f cm") before it: its scale (a to d) comes from the font's
    // cap height, so only its translation (e, f: the text's anchor on the page) is kept.
    QStringList lines = s.split(QLatin1Char('\n'));
    qsizetype lastCm = -1;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        if (lines[i].endsWith(QLatin1String(" cm")))
            lastCm = i;
        if (lines[i].contains(QLatin1String("BT ET")) && lastCm >= 0) {
            const QStringList m = lines[lastCm].split(QLatin1Char(' '), Qt::SkipEmptyParts);
            if (m.size() == 7 && !m[0].startsWith(QLatin1String("text")))
                lines[lastCm] = QStringLiteral("text %1 %2 cm").arg(m[4], m[5]);
        }
    }
    s = lines.join(QLatin1Char('\n'));
    if (!s.endsWith(QLatin1Char('\n')))
        s += QLatin1Char('\n');
    return s.toStdString();
}

std::string readFile(const std::filesystem::path& p)
{
    std::ifstream in(p, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

} // namespace

TEST_CASE("The block's A3 sheet as PDF: one page of the sheet's size, and the golden", "[drawing][pdf][golden]")
{
    const drawing::SheetGraphics sheet = blockHoleSheet();
    QString error;
    const QByteArray pdf = ui::pdfBytes({sheet}, QStringLiteral("Bracket drawing"), &error);
    INFO(error.toStdString());
    REQUIRE(pdf.startsWith("%PDF-"));
    const QString text = QString::fromLatin1(pdf);

    // One page, exactly A3 landscape in points (420 x 297 mm = 1190.55 x 841.89 pt).
    CHECK(text.count(QRegularExpression(QStringLiteral("/Type\\s*/Page(?![s\\w])"))) == 1);
    const QRegularExpressionMatch box =
        QRegularExpression(
            QStringLiteral("/MediaBox\\s*\\[\\s*([-\\d.]+)\\s+([-\\d.]+)\\s+([-\\d.]+)\\s+([-\\d.]+)\\s*\\]"))
            .match(text);
    REQUIRE(box.hasMatch());
    CHECK(box.captured(1).toDouble() == Approx(0).margin(0.01));
    CHECK(box.captured(2).toDouble() == Approx(0).margin(0.01));
    CHECK(box.captured(3).toDouble() == Approx(420 / 25.4 * 72).margin(0.5));
    CHECK(box.captured(4).toDouble() == Approx(297 / 25.4 * 72).margin(0.5));
    CHECK(text.contains(QStringLiteral("RayCAD")));

    // The page's content stream, decompressed.
    const QRegularExpressionMatch contents =
        QRegularExpression(QStringLiteral("/Contents\\s+(\\d+)\\s+0\\s+R")).match(text);
    REQUIRE(contents.hasMatch());
    const QByteArray raw = streamOf(pdf, contents.captured(1).toInt());
    REQUIRE(!raw.isEmpty());
    const QByteArray content = inflate(raw);
    REQUIRE(!content.isEmpty());
    const std::string produced = normalisedContent(content);
    // Lines were drawn (stroke operators) at the visible and thin widths in mm, the centre lines with their chain
    // pattern in mm (drawing::dashPatternMm), and text objects.
    CHECK(produced.find("\nS\n") != std::string::npos);
    CHECK(produced.find("0.500000000 w 1 J 1 j") != std::string::npos);
    CHECK(produced.find("[12 3 2 3 ]") != std::string::npos);
    CHECK(produced.find("BT ET") != std::string::npos);
    // The same sheet writes the same content.
    const QByteArray again = ui::pdfBytes({sheet}, QStringLiteral("Bracket drawing"), &error);
    const QRegularExpressionMatch c2 =
        QRegularExpression(QStringLiteral("/Contents\\s+(\\d+)\\s+0\\s+R")).match(QString::fromLatin1(again));
    REQUIRE(c2.hasMatch());
    CHECK(normalisedContent(inflate(streamOf(again, c2.captured(1).toInt()))) == produced);

    if (const char* dir = std::getenv("RAYCAD_GOLDEN_PRODUCED")) {
        std::filesystem::create_directories(dir);
        std::ofstream(std::filesystem::path(dir) / "block_hole_a3.pdf.txt", std::ios::binary) << produced;
    }
    const std::string golden = readFile(std::filesystem::path(RAY_GOLDEN_DRAWING_DIR) / "block_hole_a3.pdf.txt");
    INFO("golden tests/golden/drawing/block_hole_a3.pdf.txt (tools/update_golden.py --suite drawing)");
    CHECK(golden == produced);

    // A file: written whole, and two sheets give two pages.
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("two.pdf"));
    REQUIRE(ui::writePdf({sheet, sheet}, path, QStringLiteral("Two sheets"), &error));
    QFile f(path);
    REQUIRE(f.open(QIODevice::ReadOnly));
    const QString two = QString::fromLatin1(f.readAll());
    CHECK(two.count(QRegularExpression(QStringLiteral("/Type\\s*/Page(?![s\\w])"))) == 2);
    CHECK_FALSE(ui::writePdf({sheet}, dir.filePath(QStringLiteral("no/such/folder/x.pdf")), QString(), &error));
    CHECK_FALSE(error.isEmpty());
}

TEST_CASE("The sheet on screen: ink where the views are, paper elsewhere, at any zoom", "[drawing][paint]")
{
    const drawing::SheetGraphics sheet = blockHoleSheet();
    // 1 px per mm: the thin lines are drawn at least one pixel wide.
    QImage image(420, 297, QImage::Format_RGB32);
    QPainter p(&image);
    ui::SheetStyle style = ui::paperStyle();
    style.minimumPixel = true;
    ui::paintSheet(p, sheet, ui::sheetToDevice(297, 1.0, QPointF(0, 0)), style);
    p.end();
    // Dark pixels inside the front view's box (its edges), none far outside the border.
    const drawing::PlacedView& front = sheet.views[0];
    int ink = 0;
    for (int x = static_cast<int>(front.box.min.x); x <= static_cast<int>(front.box.max.x); ++x) {
        for (int y = static_cast<int>(297 - front.box.max.y); y <= static_cast<int>(297 - front.box.min.y); ++y) {
            if (x >= 0 && y >= 0 && x < image.width() && y < image.height() && qGray(image.pixel(x, y)) < 128)
                ++ink;
        }
    }
    CHECK(ink > 100);
    CHECK(qGray(image.pixel(3, 3)) > 250); // the paper outside the border is untouched
}

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv); // fonts for the text; no window is shown
    return Catch::Session().run(argc, argv);
}
