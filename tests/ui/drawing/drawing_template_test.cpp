// The title block template editor and a metric drawing, in the window (drawing/drawing_template_edit.cpp,
// qml/drawing/TitleTemplateEditor.qml; DISPLAY1 only: RAY_TEST_SCREEN):
//   - the editor, opened from the title block panel's "Edit template..." by mouse: the block made taller in its panel;
//     a cell added, moved and resized on the canvas with the mouse (snapped to the 1 mm grid or another cell's edge),
//     set to show a field (the company) and to wrap, shrinking down to 2 mm; a second cell given a logo from a PNG
//     made here (the dialog's request answered as the dialog would); each one undo step named after what changed;
//     undo takes the logo away, redo brings it back; the template saved to a library folder and used in another
//     drawing (its logo and wrapping cell come along); the composed sheet holds the logo (an Image prim inside its
//     cell) and the company's lines inside theirs; the PDF has an image object, the DXF an IMAGE entity whose file is
//     written beside it;
//   - a metric document (units.newDocument "metric", as the settings set it) end to end: a new drawing gets RayCAD's
//     metric template with notes (raycad-metric-notes) and the ISO style; dimensions placed with the mouse read in
//     millimetres ("40", "10", "Ø8"); the notes say "DIMENSIONS IN MM"; the DXF is in millimetres.
// Screenshots: build/shots/drawing_template_*.png.
#include "drawing_window.h"

#include "drawing/template_canvas.h"
#include "settings.h"

#include <ray_sketch/dxf_reader.h>

#include <QtGui/QImage>
#include <QtGui/QPainter>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace ray;
using namespace ray::drawtest;
using Catch::Approx;
using ray::ui::DrawingModel;

namespace {

// A library folder RayCAD can write to, after the built-in library.
void addLibrary(const Window& w, const QString& dir)
{
    lib::LibraryStack* stack = w.host->app()->libraries();
    REQUIRE(stack != nullptr);
    std::vector<std::string> dirs;
    std::size_t readOnly = 0;
    for (const lib::LibraryStack::RootInfo& r : stack->roots()) {
        if (r.open && !r.writable && dirs.size() == readOnly) {
            dirs.push_back(r.dir);
            ++readOnly;
        }
    }
    dirs.push_back(QDir::toNativeSeparators(dir).toStdString());
    stack->setRoots(dirs, readOnly);
}

// A 64 x 32 logo drawn here: a dark bar and a red disc on white.
QString makeLogo(const QString& dir)
{
    QImage image(64, 32, QImage::Format_RGB32);
    image.fill(Qt::white);
    {
        QPainter p(&image);
        p.fillRect(QRect(0, 0, 12, 32), QColor(20, 20, 60));
        p.setBrush(QColor(200, 30, 30));
        p.setPen(Qt::NoPen);
        p.drawEllipse(QRect(30, 4, 24, 24));
    }
    const QString path = QDir(dir).filePath(QStringLiteral("logo.png"));
    REQUIRE(image.save(path, "PNG"));
    return path;
}

int imagePrims(const DrawingModel* m, drawing::Prim* found = nullptr)
{
    const auto g = m->graphics();
    int n = 0;
    if (g) {
        for (const drawing::Prim& p : g->prims) {
            if (p.kind == drawing::Prim::Kind::Image) {
                ++n;
                if (found != nullptr)
                    *found = p;
            }
        }
    }
    return n;
}

} // namespace

TEST_CASE("the title block template editor: cells added, moved and resized by mouse, a field that wraps, a logo; "
          "undo; saved to a library and used in another drawing; PDF and DXF",
          "[drawing][titleblock][template]")
{
    Window w;
    QTemporaryDir libraryDir, dir;
    REQUIRE(libraryDir.isValid());
    REQUIRE(dir.isValid());
    addLibrary(w, libraryDir.path());
    makePart(w);
    auto* drawings = w.singleton<DrawingModel>("Drawings");
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.new")));
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 4); }, kTimeoutMs));
    const auto idle = [&] {
        return viewsReady(drawings, 4) && w.settled();
    };
    QDir().mkpath(QStringLiteral(RAY_SHOTS_DIR));
    REQUIRE(drawings->drawing()->titleBlock);
    CHECK(drawings->drawing()->titleBlock->id == "raycad-ansi"); // an inch document's

    // ---- Opened by mouse: the title block panel, then "Edit template..." ----
    clickItem(w, QStringLiteral("drawingTitleBlock"));
    clickItem(w, QStringLiteral("drawingTitleEditTemplate"));
    QQuickItem* editor = shownItem(w, QStringLiteral("drawingTemplateEditor"));
    auto* canvas = qobject_cast<ui::TemplateCanvas*>(w.find(QStringLiteral("drawingTemplateCanvas")));
    REQUIRE(canvas != nullptr);
    REQUIRE(QTest::qWaitFor([&] { return canvas->isVisible() && canvas->pxPerMm() > 1; }, 5000));
    const auto te = [&] {
        return drawings->templateEdit();
    };
    const auto cells = [&] {
        return te().value(QStringLiteral("cells")).toList();
    };
    const auto cellAt = [&](int i) {
        return cells().value(i).toMap();
    };
    const auto selected = [&] {
        return editor->property("selected").toInt();
    };
    const std::size_t startCells = drawings->drawing()->titleBlock->cells.size();
    REQUIRE(static_cast<std::size_t>(cells().size()) == startCells);

    // ---- The block made 12 mm taller in the panel: room above the cells ----
    clickAndType(w, QStringLiteral("drawingTemplateBlockHeight"), QStringLiteral("60"));
    REQUIRE(undoIs(w, QStringLiteral("Edit Template: Block Height")));
    REQUIRE(QTest::qWaitFor([&] { return te().value(QStringLiteral("height")).toDouble() == 60; }, 5000));

    // ---- A cell added: where there is room (above the old cells), selected ----
    clickItem(w, QStringLiteral("drawingTemplateAddCell"));
    REQUIRE(undoIs(w, QStringLiteral("Add Template Cell")));
    REQUIRE(QTest::qWaitFor([&] { return static_cast<std::size_t>(cells().size()) == startCells + 1; }, 5000));
    const int added = static_cast<int>(startCells);
    CHECK(selected() == added);
    {
        const QVariantMap c = cellAt(added);
        CHECK(c.value(QStringLiteral("y")).toDouble() >= 48); // above the 48 mm the cells took
        CHECK(c.value(QStringLiteral("width")).toDouble() == 30);
        CHECK(c.value(QStringLiteral("height")).toDouble() == 10);
    }
    const double ox = te().value(QStringLiteral("origin")).toMap().value(QStringLiteral("x")).toDouble();
    const double oy = te().value(QStringLiteral("origin")).toMap().value(QStringLiteral("y")).toDouble();
    // A block point (mm from its lower-left corner) on the window.
    const auto at = [&](double x, double y) {
        return canvas->mapToScene(canvas->toItem(ox + x, oy + y)).toPoint();
    };
    const auto drag = [&](QPoint a, QPoint b) {
        REQUIRE(ray::test::focusWindow(w.window()));
        QTest::mousePress(w.window(), Qt::LeftButton, Qt::NoModifier, a);
        for (int i = 1; i <= 10; ++i)
            QTest::mouseMove(w.window(), a + (b - a) * i / 10, 10);
        QTest::mouseRelease(w.window(), Qt::LeftButton, Qt::NoModifier, b, 10);
    };
    const double k = canvas->pxPerMm();
    INFO("canvas " << canvas->width() << " x " << canvas->height() << ", " << k << " px/mm");

    // ---- Moved by mouse 40.3 mm right: on the 1 mm grid (or another cell's edge within the snap) ----
    {
        const QVariantMap c = cellAt(added);
        const double x0 = c.value(QStringLiteral("x")).toDouble(), y0 = c.value(QStringLiteral("y")).toDouble();
        drag(at(x0 + 15, y0 + 5), at(x0 + 15 + 40.3, y0 + 5));
        REQUIRE(undoIs(w, QStringLiteral("Move Template Cell Label")));
        REQUIRE(QTest::qWaitFor([&] { return cellAt(added).value(QStringLiteral("x")).toDouble() != x0; }, 5000));
        const double x = cellAt(added).value(QStringLiteral("x")).toDouble();
        CHECK(x == Approx(x0 + 40.3).margin(2.5));
        CHECK(x == std::round(x)); // the grid, or a cell's edge (they are whole mm here)
        CHECK(cellAt(added).value(QStringLiteral("y")).toDouble() == Approx(y0));
        CHECK(cellAt(added).value(QStringLiteral("width")).toDouble() == 30);
    }
    // ---- Resized by its right-top grip: 15 mm wider ----
    {
        const QVariantMap c = cellAt(added);
        const double w0 = c.value(QStringLiteral("width")).toDouble();
        QQuickItem* grip = shownItem(w, QStringLiteral("drawingTemplateGrip.rt"));
        const QPoint from = centreOf(grip);
        drag(from, from + QPoint(static_cast<int>(std::lround(15 * k)), 0));
        REQUIRE(undoIs(w, QStringLiteral("Resize Template Cell Label")));
        REQUIRE(QTest::qWaitFor([&] { return cellAt(added).value(QStringLiteral("width")).toDouble() != w0; }, 5000));
        const QVariantMap r = cellAt(added);
        // Its right edge: on the 1 mm grid where the drag left it, or on another cell's edge near there (the snap).
        const double right = r.value(QStringLiteral("x")).toDouble() + r.value(QStringLiteral("width")).toDouble();
        const double wanted = c.value(QStringLiteral("x")).toDouble() + w0 + 15;
        bool onEdge = false;
        for (const drawing::TitleCell& o : drawings->drawing()->titleBlock->cells)
            onEdge = onEdge || std::abs(o.x - right) < 1e-9 || std::abs(o.x + o.w - right) < 1e-9;
        INFO("right edge " << right << ", dragged to " << wanted);
        CHECK(std::abs(right - wanted) <= (onEdge ? 8.0 : 1.0));
        CHECK(right == std::round(right));
        CHECK(r.value(QStringLiteral("x")).toDouble() == c.value(QStringLiteral("x")).toDouble()); // its left stays
        CHECK(r.value(QStringLiteral("height")).toDouble() == c.value(QStringLiteral("height")).toDouble());
    }
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_template_editor.png"));

    // ---- A field, the company, that wraps and shrinks ----
    const std::string company = "Example Precision Machining Works of the North";
    REQUIRE(drawings->setTitleField(QStringLiteral("company"), QString::fromStdString(company)));
    REQUIRE(undoIs(w, QStringLiteral("Edit Title Block Company")));
    REQUIRE(selected() == added);
    REQUIRE(cellAt(added).value(QStringLiteral("content")).toString() == QStringLiteral("text"));
    chooseInCombo(w, QStringLiteral("drawingTemplateCellContent"), 0); // a field
    if (!undoIs(w, QStringLiteral("Edit Template Cell Label: Content"))) {
        w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_template_failed.png"));
        UNSCOPED_INFO(
            "error: " << drawings->templateError().toStdString() << "; combo index "
                      << w.find(QStringLiteral("drawingTemplateCellContent"))->property("currentIndex").toInt()
                      << "; selected " << selected());
    }
    REQUIRE(undoIs(w, QStringLiteral("Edit Template Cell Label: Content")));
    REQUIRE(QTest::qWaitFor(
        [&] { return cellAt(added).value(QStringLiteral("content")).toString() == QStringLiteral("field"); }, 5000));
    QTest::qWait(200);                                               // the field's list shown and laid out in the panel
    chooseInCombo(w, QStringLiteral("drawingTemplateCellField"), 2); // the company (title, part number, company, ...)
    REQUIRE(undoIs(w, QStringLiteral("Edit Template Cell Label: Field")));
    REQUIRE(QTest::qWaitFor(
        [&] { return cellAt(added).value(QStringLiteral("field")).toString() == QStringLiteral("company"); }, 5000));
    clickItem(w, QStringLiteral("drawingTemplateCellWrap"));
    REQUIRE(undoIs(w, QStringLiteral("Edit Template Cell Label: Wrap")));
    clickAndType(w, QStringLiteral("drawingTemplateCellMinHeight"), QStringLiteral("2"));
    REQUIRE(undoIs(w, QStringLiteral("Edit Template Cell Label: Least Text Height")));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::TitleTemplate& t = *drawings->drawing()->titleBlock;
            return t.cells.size() == startCells + 1 && t.cells.back().wrap && t.cells.back().minTextHeight == 2 &&
                   t.cells.back().field == "company";
        },
        5000));
    // On the sheet: the company in several lines, all inside the cell.
    REQUIRE(QTest::qWaitFor(idle, kTimeoutMs));
    {
        const drawing::TitleCell c = drawings->drawing()->titleBlock->cells.back();
        const auto g = drawings->graphics();
        REQUIRE(g);
        const double bx = g->size.x - drawings->drawing()->titleBlock->margins.right - 180;
        const double by = drawings->drawing()->titleBlock->margins.bottom;
        int lines = 0;
        std::string joined;
        for (const drawing::Prim& p : g->prims) {
            if (p.kind != drawing::Prim::Kind::Text || p.pts.empty())
                continue;
            const Vec2 a = p.pts[0];
            if (a.x >= bx + c.x && a.x <= bx + c.x + c.w && a.y >= by + c.y && a.y <= by + c.y + c.h - c.labelHeight) {
                ++lines;
                joined += (joined.empty() ? "" : " ") + p.text;
                CHECK(a.x + drawing::textWidth(p.text, p.height) <= bx + c.x + c.w + 1e-6);
                CHECK(p.height >= 2 - 1e-9);
            }
        }
        INFO(joined);
        CHECK(lines >= 2);
        CHECK(joined.rfind(company.substr(0, 7), 0) == 0);
    }

    // ---- A second cell with a logo (the dialog's request answered with a PNG made here) ----
    const QString logo = makeLogo(dir.path());
    clickItem(w, QStringLiteral("drawingTemplateAddCell"));
    REQUIRE(undoIs(w, QStringLiteral("Add Template Cell")));
    REQUIRE(QTest::qWaitFor([&] { return static_cast<std::size_t>(cells().size()) == startCells + 2; }, 5000));
    const int logoCell = added + 1;
    CHECK(selected() == logoCell);
    QSignalSpy asked(drawings, &DrawingModel::templateImageRequested);
    chooseInCombo(w, QStringLiteral("drawingTemplateCellContent"), 3); // a logo picture
    REQUIRE(QTest::qWaitFor([&] { return asked.count() == 1; }, 5000));
    CHECK(asked.at(0).at(0).toInt() == logoCell);
    // A file that is not a picture is refused, saying why, and nothing changes.
    {
        const QString notPicture = QDir(dir.path()).filePath(QStringLiteral("notes.png"));
        QFile f(notPicture);
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write("not a picture");
        f.close();
        CHECK_FALSE(drawings->setTemplateCellImage(logoCell, QUrl::fromLocalFile(notPicture)));
        CHECK(drawings->templateError().contains(QStringLiteral("cannot be used")));
        QQuickItem* error = shownItem(w, QStringLiteral("drawingTemplateError"));
        CHECK(error->property("text").toString() == drawings->templateError());
    }
    REQUIRE(drawings->setTemplateCellImage(logoCell, QUrl::fromLocalFile(logo)));
    CHECK(drawings->templateError().isEmpty());
    REQUIRE(undoIs(w, QStringLiteral("Edit Template Cell Label: Logo")));
    REQUIRE(QTest::qWaitFor([&] { return idle() && imagePrims(drawings) == 1; }, kTimeoutMs));
    {
        drawing::Prim picture;
        REQUIRE(imagePrims(drawings, &picture) == 1);
        const drawing::TitleCell& c = drawings->drawing()->titleBlock->cells.back();
        CHECK(c.image.width == 64);
        CHECK(c.image.height == 32);
        const auto g = drawings->graphics();
        const double bx = g->size.x - drawings->drawing()->titleBlock->margins.right - 180;
        const double by = drawings->drawing()->titleBlock->margins.bottom;
        CHECK(picture.pts[0].x >= bx + c.x);
        CHECK(picture.pts[1].x <= bx + c.x + c.w);
        CHECK(picture.pts[0].y >= by + c.y);
        CHECK(picture.pts[1].y <= by + c.y + c.h);
        CHECK((picture.pts[1].x - picture.pts[0].x) / (picture.pts[1].y - picture.pts[0].y) == Approx(2.0));
    }
    CHECK(cellAt(logoCell).value(QStringLiteral("image")).toString().startsWith(QStringLiteral("64 x 32 px")));
    QTest::qWait(200);
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_template_logo.png"));

    // ---- Undo: the logo goes; redo: it comes back ----
    REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.undo")));
    REQUIRE(QTest::qWaitFor([&] { return idle() && imagePrims(drawings) == 0; }, kTimeoutMs));
    CHECK(cellAt(logoCell).value(QStringLiteral("content")).toString() != QStringLiteral("image"));
    REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.redo")));
    REQUIRE(QTest::qWaitFor([&] { return idle() && imagePrims(drawings) == 1; }, kTimeoutMs));

    // ---- Exports: an image object in the PDF; an IMAGE in the DXF, its PNG beside it ----
    QSignalSpy finished(drawings, &DrawingModel::exportFinished);
    const QString pdf = dir.filePath(QStringLiteral("logo.pdf"));
    const QString dxf = dir.filePath(QStringLiteral("logo.dxf"));
    REQUIRE(drawings->exportPdf(pdf));
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 1; }, kTimeoutMs));
    REQUIRE(drawings->exportDxf(dxf));
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 2; }, kTimeoutMs));
    CHECK(finished.at(1).at(2).toString().contains(QStringLiteral("logo-image1.png")));
    const QByteArray pdfBytes = readFile(pdf);
    CHECK(pdfBytes.startsWith("%PDF-"));
    CHECK(QString::fromLatin1(pdfBytes).contains(QRegularExpression(QStringLiteral("/Subtype\\s*/Image"))));
    {
        const QByteArray bytes = readFile(dxf);
        auto read =
            sketch::readDxfContents(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
        REQUIRE(read);
        REQUIRE(read->images.size() == 1);
        REQUIRE(read->imageDefs.size() == 1);
        CHECK(read->imageDefs[0].file == "logo-image1.png");
        CHECK(read->images[0].imageDef == read->imageDefs[0].handle);
        REQUIRE(read->images[0].pixels);
        CHECK(read->images[0].pixels->x == 64);
        // In inches (the drawing's units): one pixel's width times 64 is the logo's width on the sheet / 25.4.
        drawing::Prim picture;
        imagePrims(drawings, &picture);
        REQUIRE(read->images[0].u);
        CHECK(read->images[0].u->x * 64 == Approx((picture.pts[1].x - picture.pts[0].x) / 25.4));
        const QByteArray png = readFile(dir.filePath(QStringLiteral("logo-image1.png")));
        CHECK(png == readFile(logo));
    }

    // ---- Saved to the library folder (by mouse), then used in another drawing ----
    // The name typed (the panel scrolls to the field as it takes the focus), Tab to the next, the button clicked.
    typeInto(w, QStringLiteral("drawingTemplateSaveName"), QStringLiteral("Shop Logo"), Qt::Key_Tab);
    QTest::keyClick(w.window(), Qt::Key_Tab); // past the library folder, to the button
    QTest::qWait(100);
    {
        QQuickItem* save = shownItem(w, QStringLiteral("drawingTemplateSave"));
        QQuickItem* panel = shownItem(w, QStringLiteral("drawingTemplatePanel"));
        const QRectF inPanel = save->mapRectToItem(panel, QRectF(0, 0, save->width(), save->height()));
        CHECK(inPanel.top() >= 0);
        CHECK(inPanel.bottom() <= panel->height());
    }
    clickItem(w, QStringLiteral("drawingTemplateSave"));
    const QString saved = QDir(libraryDir.path()).filePath(QStringLiteral("titleblocks/shop-logo.titleblock.json"));
    REQUIRE(QTest::qWaitFor([&] { return QFileInfo::exists(saved); }, 5000));
    {
        const QByteArray bytes = readFile(saved);
        CHECK(bytes.contains("\"schema\": 2"));
        auto t = drawing::titleTemplateFromJson(std::string_view(bytes.constData(), bytes.size()));
        REQUIRE(t);
        CHECK(t->id == "shop-logo");
        REQUIRE(t->cells.size() == startCells + 2);
        CHECK(t->cells[startCells].wrap);
        CHECK(t->cells[startCells].field == "company");
        CHECK(*t->cells.back().image.bytes == readFile(logo).toStdString());
        CHECK(t->height == 60);
    }
    clickItem(w, QStringLiteral("drawingTemplateDone"));
    REQUIRE(QTest::qWaitFor([&] { return !editor->isVisible(); }, 5000));
    // The title block panel says the drawing's template is its own now (edited), not the ANSI one listed.
    CHECK(drawings->titleTemplate().value(QStringLiteral("modified")).toBool());

    // Another drawing of the part: RayCAD's ANSI template, then the saved one chosen in the panel's list by mouse.
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.new")));
    REQUIRE(QTest::qWaitFor(
        [&] { return drawings->drawings().size() == 2 && drawings->drawing()->name != "" && viewsReady(drawings, 4); },
        kTimeoutMs));
    const QString first = drawings->drawings().value(0).toMap().value(QStringLiteral("id")).toString();
    REQUIRE(drawings->drawingId() != first);
    CHECK(drawings->drawing()->titleBlock->id == "raycad-ansi");
    CHECK(imagePrims(drawings) == 0);
    if (!w.find(QStringLiteral("drawingTitlePanel")) || !w.find(QStringLiteral("drawingTitlePanel"))->isVisible())
        clickItem(w, QStringLiteral("drawingTitleBlock"));
    REQUIRE(QTest::qWaitFor(
        [&] {
            return !drawings->titleTemplatesLoading() && !templateKey(drawings, QStringLiteral("shop-logo")).isEmpty();
        },
        kTimeoutMs));
    int entry = -1;
    for (int i = 0; i < drawings->titleTemplates().size(); ++i) {
        if (drawings->titleTemplates()[i].toMap().value(QStringLiteral("id")).toString() == QStringLiteral("shop-logo"))
            entry = i;
    }
    REQUIRE(entry >= 0);
    chooseInCombo(w, QStringLiteral("drawingTitleTemplate"), entry);
    REQUIRE(undoIs(w, QStringLiteral("Title Block Shop Logo")));
    REQUIRE(QTest::qWaitFor([&] { return idle() && imagePrims(drawings) == 1; }, kTimeoutMs));
    REQUIRE(drawings->drawing()->titleBlock);
    CHECK(drawings->drawing()->titleBlock->id == "shop-logo");
    CHECK(drawings->drawing()->titleBlock->cells[startCells].wrap);
    CHECK_FALSE(drawings->titleTemplate().value(QStringLiteral("modified")).toBool());
    QTest::qWait(200);
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_template_used.png"));

    for (const QString& warning : w.host->warnings())
        UNSCOPED_INFO(warning.toStdString());
    CHECK(w.host->warnings().isEmpty());
}

TEST_CASE("a metric document end to end: the metric template with notes and the ISO style, dimensions in mm, exports",
          "[drawing][metric]")
{
    Window w;
    // New documents in millimetres, as the settings set it (the test profile's default is inch).
    REQUIRE(w.host->settings()->set(QStringLiteral("units.newDocument"), QStringLiteral("metric")));
    makePart(w);
    addHole(w);
    REQUIRE(w.host->app()->active()->document->state()->settings.units == UnitSystem::Metric);
    auto* drawings = w.singleton<DrawingModel>("Drawings");
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.new")));
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 4); }, kTimeoutMs));
    const drawing::Drawing* d = drawings->drawing();
    REQUIRE(d != nullptr);
    CHECK(d->units == UnitSystem::Metric);
    REQUIRE(d->titleBlock);
    CHECK(d->titleBlock->id == "raycad-metric-notes");
    CHECK(d->style == drawing::DimStyle{}); // ISO
    CHECK(d->style.standard == drawing::DimStandard::Iso);
    CHECK(drawings->unit() == QStringLiteral("mm"));
    CHECK(sheetShows(drawings, "DIMENSIONS IN MM"));
    CHECK(sheetShows(drawings, "TOLERANCING PER ISO 8015"));
    CHECK(sheetShows(drawings, "mm")); // the units cell
    CHECK(sheetShows(drawings, "GENERAL NOTES:"));

    auto* sheet = qobject_cast<ui::SheetItem*>(w.find(QStringLiteral("drawingSheet")));
    REQUIRE(sheet != nullptr);
    REQUIRE(QTest::qWaitFor([&] { return sheet->width() > 100 && sheet->zoom() > 0.5; }, 5000));
    REQUIRE(ray::test::focusWindow(w.window()));
    const auto idle = [&] {
        return !drawings->toolBusy() && !drawings->busy();
    };
    const auto hover = [&](Vec2 p) {
        QTest::mouseMove(w.window(), screen(sheet, p));
        QTest::qWait(30);
    };
    const auto snappedTo = [&](Vec2 p) {
        return QTest::qWaitFor(
            [&] {
                const auto& s = drawings->snap();
                return s && std::hypot(s->at.x - p.x, s->at.y - p.y) < 0.01;
            },
            10000);
    };
    const auto click = [&](Vec2 p) {
        QTest::mouseClick(w.window(), Qt::LeftButton, Qt::NoModifier, screen(sheet, p));
        REQUIRE(QTest::qWaitFor(idle, kTimeoutMs));
    };
    const auto added = [&](std::size_t count) {
        return QTest::qWaitFor(
            [&] {
                const auto all = sheetAnnotations(drawings);
                if (all.size() != count || !idle())
                    return false;
                const drawing::PlacedAnnotation* p = placedAnnotation(drawings, all.back().id);
                return p != nullptr && p->status == drawing::AnnotationStatus::Ok;
            },
            kTimeoutMs);
    };
    const double px = 1.0 / sheet->zoom();

    // ---- Horizontal: the front view's top corners: 40 ----
    const drawing::PlacedView* front = placed(drawings, "Front");
    REQUIRE(front != nullptr);
    const Vec2 topLeft = onSheet(*front, {0, 10}), topRight = onSheet(*front, {40, 10});
    const Vec2 bottomLeft = onSheet(*front, {0, 0});
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.tool.horizontal")));
    hover({topLeft.x + px, topLeft.y - px});
    REQUIRE(snappedTo(topLeft));
    click({topLeft.x + px, topLeft.y - px});
    hover({topRight.x - px, topRight.y - px});
    REQUIRE(snappedTo(topRight));
    click({topRight.x - px, topRight.y - px});
    click({(topLeft.x + topRight.x) / 2, topLeft.y + 12});
    REQUIRE(added(1));
    const drawing::Annotation width = sheetAnnotations(drawings).back();
    CHECK(texts(drawings, width.id).contains(QStringLiteral("40")));
    CHECK(undoIs(w, QStringLiteral("Add Dimension 40")));

    // ---- Vertical: the left corners: 10 ----
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.tool.vertical")));
    hover({bottomLeft.x - px, bottomLeft.y + px});
    REQUIRE(snappedTo(bottomLeft));
    click({bottomLeft.x - px, bottomLeft.y + px});
    hover({topLeft.x - px, topLeft.y - px});
    REQUIRE(snappedTo(topLeft));
    click({topLeft.x - px, topLeft.y - px});
    click({topLeft.x - 12, (topLeft.y + bottomLeft.y) / 2});
    REQUIRE(added(2));
    const drawing::Annotation height = sheetAnnotations(drawings).back();
    CHECK(texts(drawings, height.id).contains(QStringLiteral("10")));

    // ---- Diameter: the 8 mm hole seen from the top: Ø8 ----
    const drawing::PlacedView* top = placed(drawings, "Top");
    REQUIRE(top != nullptr);
    const Vec2 holeCentre = onSheet(*top, {20, 12.5});
    const double rim = 4 * top->scale;
    const Vec2 onRim{holeCentre.x + rim * 0.7071, holeCentre.y + rim * 0.7071};
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.tool.diameter")));
    hover(onRim);
    REQUIRE(QTest::qWaitFor(
        [&] {
            const auto& s = drawings->snap();
            return s && s->shape == api::drawing::PickCandidate::Shape::Circle;
        },
        10000));
    click(onRim);
    click({holeCentre.x + rim + 15, holeCentre.y + rim + 10});
    REQUIRE(added(3));
    const drawing::Annotation diameter = sheetAnnotations(drawings).back();
    const QString diameterText = texts(drawings, diameter.id).join(QLatin1Char(' '));
    INFO(diameterText.toStdString());
    CHECK(diameterText.contains(QChar(0xD8) + QStringLiteral("8")));
    CHECK_FALSE(diameterText.contains(QStringLiteral("in")));
    CHECK_FALSE(diameterText.contains(QStringLiteral(".")));
    drawings->cancelTool();
    drawings->cancelTool();
    // Formatted as the drawing does in millimetres (ISO: no trailing zeros, no unit).
    CHECK(drawing::formatLength(40, d->style, UnitSystem::Metric) == "40");
    CHECK(drawing::formatLength(12.5, d->style, UnitSystem::Metric) == "12.5");
    QTest::qWait(200);
    QDir().mkpath(QStringLiteral(RAY_SHOTS_DIR));
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_template_metric.png"));

    // ---- Exports: PDF; DXF in millimetres (the sheet's size, A3 at 420 x 297), the dimensions' text ----
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QSignalSpy finished(drawings, &DrawingModel::exportFinished);
    const QString pdf = dir.filePath(QStringLiteral("metric.pdf"));
    const QString dxf = dir.filePath(QStringLiteral("metric.dxf"));
    REQUIRE(drawings->exportPdf(pdf));
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 1; }, kTimeoutMs));
    CHECK(finished.at(0).at(0).toBool());
    REQUIRE(drawings->exportDxf(dxf));
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 2; }, kTimeoutMs));
    CHECK(finished.at(1).at(0).toBool());
    CHECK(pdfPages(readFile(pdf)) == 1);
    const QByteArray dxfBytes = readFile(dxf);
    auto read =
        sketch::readDxfContents(std::string_view(dxfBytes.constData(), static_cast<std::size_t>(dxfBytes.size())));
    REQUIRE(read);
    CHECK(read->header.at("$INSUNITS") == "4");    // millimetres
    CHECK(read->header.at("$MEASUREMENT") == "1"); // metric
    const QStringList dims = dxfTexts(dxfBytes, QStringLiteral("DIMENSION"));
    INFO(dims.join(QStringLiteral(" | ")).toStdString());
    CHECK(dims.contains(QStringLiteral("40")));
    CHECK(dims.contains(QStringLiteral("10")));
    const QStringList notes = dxfTexts(dxfBytes, QStringLiteral("TEXT"));
    CHECK(notes.contains(QStringLiteral("DIMENSIONS IN MM")));
    // The border on BORDER: the A3 sheet's 420 mm less its margins (20 left, 10 right).
    CHECK(read->header.count("$EXTMAX") == 1);

    for (const QString& warning : w.host->warnings())
        UNSCOPED_INFO(warning.toStdString());
    CHECK(w.host->warnings().isEmpty());
}

int main(int argc, char** argv)
{
    // The real user profile is never touched.
    QTemporaryDir profile;
    qputenv("RAYCAD_USER_DATA_DIR", QDir::toNativeSeparators(profile.path()).toUtf8());
    QGuiApplication app(argc, argv);
    QGuiApplication::setQuitOnLastWindowClosed(false);
    return Catch::Session().run(argc, argv);
}
