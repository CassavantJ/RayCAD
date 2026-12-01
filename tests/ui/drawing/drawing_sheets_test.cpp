// Views, sheets, the title block's template and print in the window (feature-gaps.md 2.4; Drawings,
// src/ui/drawing/drawing_views.cpp, drawing_titleblock.cpp, drawing_model.cpp), driven with the mouse and keyboard on
// the part of drawing_view_test.cpp (a 40 x 25 x 10 mm block with an 8 mm hole; an inch document):
//   - Section View with its second end clicked with Ctrl held: the cutting line at an angle (not levelled), even when
//     the pointer moves on without Ctrl before the click's pick comes back; a detail view's centre grip dragged (one
//     step); a diameter on the detail; the front view moved with its panel's Sheet list to a new sheet, with the views
//     made from it (projected, section, detail) and the detail's diameter; undone.
//   - The sheet panel with the mouse: renamed, a custom size typed, turned portrait and back (its width and height
//     swap), its scale and projection chosen, a sheet added and moved left and right, deleted and undone; the DXF
//     button's menu with two sheets (the sheet shown, every sheet: the save dialog asked for with the right name and
//     kind); Print: the PDF it would open (a page per sheet) handed to the test's opener, no viewer opened; a viewer
//     that does not open says so.
//   - The title block panel: a template chosen in its list with the mouse (RayCAD's metric one with notes and zones),
//     then "For this sheet only" switched on a second sheet and the ANSI style one chosen for it alone; the switch
//     shows each sheet's own state.
// Windows go on RAY_TEST_SCREEN (tests/ui/screen). Screenshots: build/shots/drawing_sheets*.png.
#include "drawing_window.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace ray;
using namespace ray::drawtest;
using Catch::Approx;
using ray::ui::DrawingModel;

namespace {

struct Mouse {
    const Window& w;
    DrawingModel* drawings;
    ui::SheetItem* sheet = nullptr;

    Mouse(const Window& window, DrawingModel* d) : w(window), drawings(d)
    {
        sheet = qobject_cast<ui::SheetItem*>(w.find(QStringLiteral("drawingSheet")));
        REQUIRE(sheet != nullptr);
        REQUIRE(QTest::qWaitFor([&] { return sheet->width() > 100 && sheet->zoom() > 0.5; }, 5000));
        REQUIRE(ray::test::focusWindow(w.window()));
    }
    bool idle() const { return !drawings->toolBusy() && !drawings->busy(); }
    // The sheet laid out where it now is (the side panel shown or hidden changes its width and fit): its zoom the
    // same for a few frames.
    void settled() const
    {
        double was = -1;
        int same = 0;
        for (int i = 0; i < 100 && same < 3; ++i) {
            QTest::qWait(30);
            const double now = sheet->zoom() * 1e6 + sheet->width();
            same = now == was ? same + 1 : 0;
            was = now;
        }
    }
    void hover(Vec2 at) const
    {
        QTest::mouseMove(w.window(), screen(sheet, at));
        QTest::qWait(30);
    }
    void click(Vec2 at, Qt::KeyboardModifiers modifiers = Qt::NoModifier) const
    {
        QTest::mouseClick(w.window(), Qt::LeftButton, modifiers, screen(sheet, at));
        REQUIRE(QTest::qWaitFor([&] { return idle(); }, kTimeoutMs));
    }
    void drag(Vec2 from, Vec2 to) const
    {
        const QPoint a = screen(sheet, from), b = screen(sheet, to);
        QTest::mousePress(w.window(), Qt::LeftButton, Qt::NoModifier, a);
        for (int i = 1; i <= 10; ++i)
            QTest::mouseMove(w.window(), a + (b - a) * i / 10, 10);
        QTest::mouseRelease(w.window(), Qt::LeftButton, Qt::NoModifier, b, 10);
        REQUIRE(QTest::qWaitFor([&] { return idle(); }, kTimeoutMs));
    }
    bool snappedTo(Vec2 at) const
    {
        return QTest::qWaitFor(
            [&] {
                const auto& s = drawings->snap();
                return s && std::hypot(s->at.x - at.x, s->at.y - at.y) < 0.01;
            },
            10000);
    }
};

// The new drawing of the document's part, shown.
void newDrawing(const Window& w, DrawingModel* drawings)
{
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.new")));
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 4); }, kTimeoutMs));
}

// The names of the views of sheet `index` of the open drawing.
QStringList viewNames(const DrawingModel* m, std::size_t index)
{
    QStringList out;
    const drawing::Drawing* d = m->drawing();
    if (d == nullptr || index >= d->sheets.size())
        return out;
    for (const drawing::View& v : d->sheets[index].views)
        out << QString::fromStdString(v.name);
    out.sort();
    return out;
}

} // namespace

TEST_CASE("a section's cutting line freed with Ctrl, a detail's centre grip, and a view moved to another sheet with "
          "its sections and details",
          "[drawing][sheets]")
{
    Window w;
    makePart(w);
    addHole(w);
    auto* drawings = w.singleton<DrawingModel>("Drawings");
    newDrawing(w, drawings);
    const Mouse m(w, drawings);
    REQUIRE(drawings->setSheetScale(QStringLiteral("2:1")));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::PlacedView* f = placed(drawings, "Front");
            return viewsReady(drawings, 4) && f != nullptr && std::abs(f->scale - 2) < 1e-9;
        },
        kTimeoutMs));
    QDir().mkpath(QStringLiteral(RAY_SHOTS_DIR));

    // ---- Section View: the first end snapped to the left edge's middle, the second clicked with Ctrl held off level
    // (the pointer moving on at once without Ctrl); the line keeps its angle ----
    const drawing::PlacedView front = *placed(drawings, "Front");
    clickItem(w, QStringLiteral("drawingTool.section"));
    REQUIRE(QTest::qWaitFor([&] { return drawings->tool() == QStringLiteral("section"); }, 5000));
    m.settled();
    m.click(onSheet(front, {20, 3}));
    REQUIRE(drawings->toolStage() == 1);
    const Vec2 leftMid = onSheet(front, {0, 5});
    const double px = 1.0 / m.sheet->zoom();
    m.hover({leftMid.x - px, leftMid.y + px});
    REQUIRE(m.snappedTo(leftMid));
    m.click({leftMid.x - px, leftMid.y + px});
    REQUIRE(drawings->toolStage() == 2);
    const Vec2 slanted = onSheet(front, {30, 7.5});
    m.hover(slanted);
    QTest::mouseClick(w.window(), Qt::LeftButton, Qt::ControlModifier, screen(m.sheet, slanted));
    const Vec2 sectionAt{front.box.max.x + 70, front.box.max.y + 45};
    QTest::mouseMove(w.window(), screen(m.sheet, sectionAt)); // Ctrl let go, the pointer moved on
    REQUIRE(QTest::qWaitFor([&] { return m.idle() && drawings->toolStage() == 3; }, kTimeoutMs));
    m.hover(sectionAt);
    m.click(sectionAt);
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 5) && drawings->tool().isEmpty(); }, kTimeoutMs));
    CHECK(undoIs(w, QStringLiteral("Add View Section A-A")));
    const drawing::View* section = drawing::findView(*drawings->sheet(), [&] {
        for (const drawing::View& v : drawings->sheet()->views) {
            if (v.name == "Section A-A")
                return v.id;
        }
        return drawing::ViewId{};
    }());
    REQUIRE(section != nullptr);
    const drawing::ViewId sectionId = section->id;
    INFO("cut " << section->cutA.x << ", " << section->cutA.y << " to " << section->cutB.x << ", " << section->cutB.y);
    CHECK(section->cutA.x == Approx(0).margin(1e-6));
    CHECK(section->cutA.y == Approx(5).margin(1e-6));
    CHECK(section->cutB.x == Approx(30).margin(1));
    CHECK(section->cutB.y > 6.5); // at an angle: not levelled to 5
    // Not lined up with its parent: it moves freely.
    REQUIRE(QTest::qWaitFor(
        [&] { return drawings->selectedView() == QString::fromStdString(sectionId.value.toString()); }, 10000));
    CHECK(drawings->selected().value(QStringLiteral("axis")).toString() == QStringLiteral("free"));

    // ---- Detail View on the top view, then its centre grip dragged: the circle moves, its radius kept ----
    drawings->clearSelection();
    const drawing::PlacedView top = *placed(drawings, "Top");
    clickItem(w, QStringLiteral("drawingTool.detail"));
    m.settled();
    m.click(onSheet(top, {5, 5}));
    REQUIRE(drawings->toolStage() == 1);
    const Vec2 holeCentre = onSheet(top, {20, 12.5});
    m.hover(holeCentre);
    REQUIRE(m.snappedTo(holeCentre));
    m.drag(holeCentre, onSheet(top, {27, 12.5}));
    REQUIRE(drawings->toolStage() == 3);
    const Vec2 detailAt{60, 70};
    m.hover(detailAt);
    m.click(detailAt);
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 6) && drawings->tool().isEmpty(); }, kTimeoutMs));
    const drawing::View* detail = nullptr;
    for (const drawing::View& v : drawings->sheet()->views) {
        if (v.kind == drawing::ViewKind::Detail)
            detail = &v;
    }
    REQUIRE(detail != nullptr);
    const drawing::ViewId detailId = detail->id;
    const double radius = detail->detailRadius;
    CHECK(radius == Approx(7).margin(0.3));
    REQUIRE(QTest::qWaitFor(
        [&] { return drawings->selectedView() == QString::fromStdString(detailId.value.toString()); }, 10000));
    std::vector<DrawingModel::Grip> grips = drawings->grips();
    REQUIRE(grips.size() == 2);
    REQUIRE(grips[0].kind == DrawingModel::Grip::Kind::DetailCentre);
    m.drag(grips[0].at, onSheet(top, {14, 9}));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::View* v = drawing::findView(*drawings->sheet(), detailId);
            const drawing::PlacedView* shown = placed(drawings, "Detail B");
            // The sheet shows it moved: a detail view is drawn about its circle's centre.
            return v != nullptr && std::abs(v->detailCentre.x - 14) < 0.3 && std::abs(v->detailCentre.y - 9) < 0.3 &&
                   viewsReady(drawings, 6) && shown != nullptr &&
                   std::abs(shown->anchor.x - v->detailCentre.x) < 1e-9 &&
                   std::abs(shown->anchor.y - v->detailCentre.y) < 1e-9;
        },
        kTimeoutMs));
    CHECK(drawing::findView(*drawings->sheet(), detailId)->detailRadius == Approx(radius).margin(1e-9));
    CHECK(undoIs(w, QStringLiteral("Move Detail Circle B")));

    // ---- A diameter on the detail view (the hole's rim, seen at twice the scale) ----
    drawings->clearSelection();
    const drawing::PlacedView detailPlaced = *placed(drawings, "Detail B");
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.tool.diameter")));
    m.settled();
    const Vec2 rim = onSheet(detailPlaced, {20 - 4 * 0.7071, 12.5 - 4 * 0.7071});
    m.hover(rim);
    REQUIRE(QTest::qWaitFor(
        [&] {
            const auto& s = drawings->snap();
            return s && s->shape == api::drawing::PickCandidate::Shape::Circle && s->view == detailId;
        },
        10000));
    {
        const auto& snap = drawings->snap();
        UNSCOPED_INFO("snap before the click: " << snap->at.x << ", " << snap->at.y << " sub "
                                                << static_cast<int>(snap->sub.kind) << ":" << snap->sub.index
                                                << " distance " << snap->distance << "; rim " << rim.x << ", " << rim.y
                                                << "; zoom " << m.sheet->zoom());
    }
    m.click(rim);
    UNSCOPED_INFO("after the first click: " << drawings->toolPrompt().toStdString() << "; zoom " << m.sheet->zoom());
    m.click({rim.x - 12, rim.y - 10});
    const bool dimensioned = QTest::qWaitFor(
        [&] {
            const auto all = sheetAnnotations(drawings);
            return all.size() == 1 && m.idle() && placedAnnotation(drawings, all[0].id) != nullptr &&
                   placedAnnotation(drawings, all[0].id)->status == drawing::AnnotationStatus::Ok;
        },
        kTimeoutMs / 4);
    if (!dimensioned) {
        const auto all = sheetAnnotations(drawings);
        UNSCOPED_INFO(all.size() << " annotations; tool " << drawings->tool().toStdString() << ", prompt "
                                 << drawings->toolPrompt().toStdString() << "; message "
                                 << w.host->context()->message().toStdString());
        for (const auto& a : all) {
            const drawing::PlacedAnnotation* p = placedAnnotation(drawings, a.id);
            UNSCOPED_INFO("annotation status " << (p ? static_cast<int>(p->status) : -1) << " "
                                               << (p ? p->reason : std::string()));
        }
        w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_sheets_detail_failed.png"));
    }
    REQUIRE(dimensioned);
    const drawing::AnnotationId diameter = sheetAnnotations(drawings)[0].id;
    QTest::keyClick(w.window(), Qt::Key_Escape);
    REQUIRE(QTest::qWaitFor([&] { return drawings->tool().isEmpty(); }, 5000));

    // ---- A second sheet; back on the first, the front view sent there with its panel's Sheet list ----
    clickItem(w, QStringLiteral("drawingAddSheet"));
    REQUIRE(QTest::qWaitFor([&] { return drawings->sheetCount() == 2 && drawings->sheetIndex() == 1 && m.idle(); },
                            kTimeoutMs));
    clickItem(w, QStringLiteral("drawingSheetTab.0"));
    REQUIRE(QTest::qWaitFor([&] { return drawings->sheetIndex() == 0 && viewsReady(drawings, 6); }, kTimeoutMs));
    const drawing::PlacedView frontNow = *placed(drawings, "Front");
    m.click({(frontNow.box.min.x + frontNow.box.max.x) / 2, (frontNow.box.min.y + frontNow.box.max.y) / 2});
    REQUIRE(QTest::qWaitFor(
        [&] { return drawings->selectedView() == QString::fromStdString(frontNow.id.value.toString()); }, 5000));
    chooseInCombo(w, QStringLiteral("drawingViewSheet"), 1);
    REQUIRE(QTest::qWaitFor([&] { return drawings->sheetIndex() == 1 && viewsReady(drawings, 5) && m.idle(); },
                            kTimeoutMs));
    CHECK(undoIs(w, QStringLiteral("Move View Front to Sheet 2")));
    CHECK(viewNames(drawings, 1) ==
          QStringList({QStringLiteral("Detail B"), QStringLiteral("Front"), QStringLiteral("Right"),
                       QStringLiteral("Section A-A"), QStringLiteral("Top")}));
    CHECK(viewNames(drawings, 0) == QStringList{QStringLiteral("Isometric")});
    // The detail's diameter went with it, and still measures the hole.
    REQUIRE(sheetAnnotations(drawings).size() == 1);
    CHECK(sheetAnnotations(drawings)[0].id == diameter);
    CHECK(drawings->drawing()->sheets[0].annotations.empty());
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::PlacedAnnotation* p = placedAnnotation(drawings, diameter);
            return p != nullptr && p->status == drawing::AnnotationStatus::Ok;
        },
        kTimeoutMs));
    CHECK(drawings->brokenCount() == 0);
    // The views made from it keep their parents and their own settings.
    {
        const drawing::View* s2 = drawing::findView(*drawings->sheet(), sectionId);
        REQUIRE(s2 != nullptr);
        CHECK(s2->parent == std::optional<drawing::ViewId>(frontNow.id));
        CHECK(s2->cutB.y > 6.5);
        const drawing::View* d2 = drawing::findView(*drawings->sheet(), detailId);
        REQUIRE(d2 != nullptr);
        CHECK(d2->detailCentre.x == Approx(14).margin(0.3));
    }
    QTest::qWait(200);
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_sheets_moved.png"));
    // Undo: all back on the first sheet.
    REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.undo")));
    REQUIRE(QTest::qWaitFor([&] { return viewNames(drawings, 0).size() == 6 && m.idle(); }, kTimeoutMs));
    CHECK(viewNames(drawings, 1).isEmpty());
    CHECK(drawings->drawing()->sheets[0].annotations.size() == 1);

    for (const QString& warning : w.host->warnings())
        UNSCOPED_INFO(warning.toStdString());
    CHECK(w.host->warnings().isEmpty());
}

TEST_CASE("the sheet panel with the mouse, a custom sheet turned, the DXF export menu, and print", "[drawing][sheets]")
{
    Window w;
    makePart(w);
    auto* drawings = w.singleton<DrawingModel>("Drawings");
    newDrawing(w, drawings);
    const Mouse m(w, drawings);
    const auto settled = [&] {
        return m.idle() && drawings->graphics() != nullptr && drawings->staleCount() == 0;
    };

    // ---- The sheet's settings, from the toolbar ----
    clickItem(w, QStringLiteral("drawingSheetSettings"));
    shownItem(w, QStringLiteral("drawingSheetPanel"));
    clickAndType(w, QStringLiteral("drawingSheetName"), QStringLiteral("Main"));
    REQUIRE(QTest::qWaitFor([&] { return drawings->sheetName() == QStringLiteral("Main"); }, kTimeoutMs));
    CHECK(undoIs(w, QStringLiteral("Rename Sheet 1 to Main")));

    // A custom size, typed in the drawing's units (inches).
    REQUIRE(drawings->unit() == QStringLiteral("in"));
    chooseInCombo(w, QStringLiteral("drawingSheetPanelSize"),
                  static_cast<int>(drawings->sheetSizeNames().indexOf(QStringLiteral("Custom"))));
    REQUIRE(QTest::qWaitFor([&] { return drawings->sheetSizeName() == QStringLiteral("Custom") && settled(); },
                            kTimeoutMs));
    CHECK(drawings->sheetWidth() == Approx(17)); // ANSI B, kept
    clickAndType(w, QStringLiteral("drawingSheetWidth"), QStringLiteral("20"));
    REQUIRE(QTest::qWaitFor([&] { return std::abs(drawings->sheetWidth() - 20) < 1e-9 && settled(); }, kTimeoutMs));
    clickAndType(w, QStringLiteral("drawingSheetHeight"), QStringLiteral("12"));
    REQUIRE(QTest::qWaitFor([&] { return std::abs(drawings->sheetHeight() - 12) < 1e-9 && settled(); }, kTimeoutMs));
    CHECK(drawings->sheetSize() == QSizeF(20 * 25.4, 12 * 25.4));
    CHECK(undoIs(w, QStringLiteral("Sheet Size 20 x 12 in")));
    // Turned portrait: its width and height swap; and back.
    chooseInCombo(w, QStringLiteral("drawingSheetOrientation"), 1);
    REQUIRE(QTest::qWaitFor([&] { return drawings->sheetOrientation() == QStringLiteral("portrait") && settled(); },
                            kTimeoutMs));
    CHECK(drawings->sheetSize() == QSizeF(12 * 25.4, 20 * 25.4));
    CHECK(drawings->sheetWidth() == Approx(12));
    CHECK(drawings->sheetHeight() == Approx(20));
    CHECK(drawings->sheetSizeName() == QStringLiteral("Custom"));
    CHECK(undoIs(w, QStringLiteral("Make Main Portrait")));
    REQUIRE(QTest::qWaitFor(
        [&] { return drawings->graphics() && std::abs(drawings->graphics()->size.y - 20 * 25.4) < 1e-9; }, kTimeoutMs));
    chooseInCombo(w, QStringLiteral("drawingSheetOrientation"), 0);
    REQUIRE(QTest::qWaitFor([&] { return drawings->sheetOrientation() == QStringLiteral("landscape") && settled(); },
                            kTimeoutMs));
    CHECK(drawings->sheetSize() == QSizeF(20 * 25.4, 12 * 25.4));
    CHECK(undoIs(w, QStringLiteral("Make Main Landscape")));
    // Its scale and projection.
    chooseInCombo(w, QStringLiteral("drawingSheetPanelScale"),
                  static_cast<int>(drawings->scaleChoices().indexOf(QStringLiteral("1:1"))));
    REQUIRE(QTest::qWaitFor([&] { return drawings->sheetScale() == QStringLiteral("1:1") && settled(); }, kTimeoutMs));
    CHECK(undoIs(w, QStringLiteral("Sheet Scale 1:1")));
    const double rightBefore = placed(drawings, "Right")->position.x - placed(drawings, "Front")->position.x;
    CHECK(rightBefore > 0); // third angle: the right side's view on the right
    chooseInCombo(w, QStringLiteral("drawingSheetPanelProjection"), 1);
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::PlacedView* r = placed(drawings, "Right");
            const drawing::PlacedView* f = placed(drawings, "Front");
            return drawings->projection() == QStringLiteral("first") && settled() && r != nullptr && f != nullptr &&
                   r->position.x < f->position.x;
        },
        kTimeoutMs));

    // ---- A second sheet, moved left and right with the panel's buttons ----
    clickItem(w, QStringLiteral("drawingAddSheet"));
    REQUIRE(QTest::qWaitFor([&] { return drawings->sheetCount() == 2 && drawings->sheetIndex() == 1 && settled(); },
                            kTimeoutMs));
    if (!w.find(QStringLiteral("drawingSheetPanel"))->isVisible())
        clickItem(w, QStringLiteral("drawingSheetSettings"));
    clickItem(w, QStringLiteral("drawingSheetLeft"));
    REQUIRE(QTest::qWaitFor(
        [&] { return drawings->sheetIndex() == 0 && drawings->sheetName() == QStringLiteral("Sheet 2") && settled(); },
        kTimeoutMs));
    CHECK(undoIs(w, QStringLiteral("Move Sheet 2 Left")));
    clickItem(w, QStringLiteral("drawingSheetRight"));
    REQUIRE(QTest::qWaitFor(
        [&] { return drawings->sheetIndex() == 1 && drawings->sheetName() == QStringLiteral("Sheet 2") && settled(); },
        kTimeoutMs));
    CHECK(undoIs(w, QStringLiteral("Move Sheet 2 Right")));

    // ---- The DXF button with two sheets: its menu; each choice asks for the save dialog with its kind and name ----
    QSignalSpy asked(drawings, &DrawingModel::exportDialogRequested);
    clickItem(w, QStringLiteral("drawingExportDxf"));
    clickItem(w, QStringLiteral("drawingDxf.sheet"));
    REQUIRE(QTest::qWaitFor([&] { return asked.count() == 1; }, 5000));
    CHECK(asked.at(0).at(0).toString() == QStringLiteral("dxf"));
    CHECK(asked.at(0).at(2).toString() == QStringLiteral("Drawing 1 sheet 2.dxf"));
    clickItem(w, QStringLiteral("drawingExportDxf"));
    clickItem(w, QStringLiteral("drawingDxf.all"));
    REQUIRE(QTest::qWaitFor([&] { return asked.count() == 2; }, 5000));
    CHECK(asked.at(1).at(0).toString() == QStringLiteral("dxfAll"));
    CHECK(asked.at(1).at(2).toString() == QStringLiteral("Drawing 1.dxf"));
    // The file chosen in it: every sheet to its own file.
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QSignalSpy finished(drawings, &DrawingModel::exportFinished);
    const QString all = dir.filePath(QStringLiteral("Drawing 1.dxf"));
    REQUIRE(drawings->exportDxf(QUrl::fromLocalFile(all), true));
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 1; }, kTimeoutMs));
    CHECK(finished.at(0).at(0).toBool());
    for (const QString& f : drawings->dxfSheetPaths(all))
        CHECK(readFile(f).contains("ENTITIES"));

    // ---- Print: the PDF it writes, every sheet a page, handed to the opener (no viewer opens in a test) ----
    QList<QUrl> opened;
    drawings->setPdfOpener([&](const QUrl& file) {
        opened << file;
        return true;
    });
    clickItem(w, QStringLiteral("drawingPrint"));
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 2; }, kTimeoutMs));
    CHECK(finished.at(1).at(0).toBool());
    REQUIRE(opened.size() == 1);
    const QString printed = opened[0].toLocalFile();
    CHECK(finished.at(1).at(1).toString() == printed);
    CHECK(QFileInfo(printed).absolutePath() ==
          QFileInfo(QStandardPaths::writableLocation(QStandardPaths::TempLocation) + QStringLiteral("/x"))
              .absolutePath());
    const QByteArray pdf = readFile(printed);
    CHECK(pdf.startsWith("%PDF-"));
    CHECK(pdfPages(pdf) == drawings->sheetCount());
    CHECK(pdfPages(pdf) == 2);
    CHECK(pdf.size() > 5000);
    CHECK(w.host->context()->message().contains(QStringLiteral("PDF viewer")));
    QFile::remove(printed);
    // A viewer that does not open: said, and the export reports it.
    drawings->setPdfOpener([&](const QUrl& file) {
        opened << file;
        return false;
    });
    REQUIRE(drawings->print());
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 3; }, kTimeoutMs));
    CHECK_FALSE(finished.at(2).at(0).toBool());
    CHECK(finished.at(2).at(2).toString().contains(QStringLiteral("No PDF viewer")));
    REQUIRE(opened.size() == 2);
    QFile::remove(opened[1].toLocalFile());
    drawings->setPdfOpener({});

    // ---- The sheet deleted from its panel; undone ----
    if (!w.find(QStringLiteral("drawingSheetPanel"))->isVisible())
        clickItem(w, QStringLiteral("drawingSheetSettings"));
    clickItem(w, QStringLiteral("drawingSheetDelete"));
    REQUIRE(QTest::qWaitFor([&] { return drawings->sheetCount() == 1 && settled(); }, kTimeoutMs));
    CHECK(undoIs(w, QStringLiteral("Delete Sheet 2")));
    CHECK_FALSE(shownItem(w, QStringLiteral("drawingSheetDelete"))->isEnabled()); // the last one stays
    REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.undo")));
    REQUIRE(QTest::qWaitFor([&] { return drawings->sheetCount() == 2 && settled(); }, kTimeoutMs));
    QTest::qWait(200);
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_sheets_panel.png"));

    for (const QString& warning : w.host->warnings())
        UNSCOPED_INFO(warning.toStdString());
    CHECK(w.host->warnings().isEmpty());
}

TEST_CASE("the title block's template list with the mouse, and a template for one sheet only", "[drawing][sheets]")
{
    Window w;
    makePart(w);
    auto* drawings = w.singleton<DrawingModel>("Drawings");
    newDrawing(w, drawings);
    const Mouse m(w, drawings);
    REQUIRE(drawings->drawing()->titleBlock);
    CHECK(drawings->drawing()->titleBlock->id == "raycad-ansi");
    const auto entry = [&](const QString& id) {
        const QVariantList list = drawings->titleTemplates();
        for (int i = 0; i < list.size(); ++i) {
            const QVariantMap e = list[i].toMap();
            if (e.value(QStringLiteral("id")).toString() == id && e.value(QStringLiteral("error")).toString().isEmpty())
                return i;
        }
        return -1;
    };
    const auto settled = [&] {
        return m.idle() && viewsReady(drawings, drawings->sheetIndex() == 0 ? 4 : 0);
    };

    // ---- The panel from the toolbar; RayCAD's metric template with notes and zones chosen in its list ----
    clickItem(w, QStringLiteral("drawingTitleBlock"));
    shownItem(w, QStringLiteral("drawingTitlePanel"));
    REQUIRE(QTest::qWaitFor(
        [&] { return !drawings->titleTemplatesLoading() && entry(QStringLiteral("raycad-metric-notes")) >= 0; },
        kTimeoutMs));
    QQuickItem* sheetOnly = shownItem(w, QStringLiteral("drawingTitleSheetOnly"));
    CHECK_FALSE(sheetOnly->property("checked").toBool());
    chooseInCombo(w, QStringLiteral("drawingTitleTemplate"), entry(QStringLiteral("raycad-metric-notes")));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::Drawing* d = drawings->drawing();
            return d->titleBlock && d->titleBlock->id == "raycad-metric-notes" &&
                   sheetShows(drawings, "GENERAL NOTES:") && settled();
        },
        kTimeoutMs));
    CHECK(undoIs(w, QStringLiteral("Title Block RayCAD metric with notes and zones (ISO style)")));
    CHECK(sheetShows(drawings, "Drawing number"));
    CHECK(sheetShows(drawings, "DIMENSIONS IN INCHES")); // the notes follow the drawing's units and standard
    CHECK(sheetShows(drawings, "DIMENSIONING AND TOLERANCING PER ASME Y14.5"));
    CHECK(drawings->titleTemplate().value(QStringLiteral("id")).toString() == QStringLiteral("raycad-metric-notes"));
    QDir().mkpath(QStringLiteral(RAY_SHOTS_DIR));
    QTest::qWait(200);
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_sheets_metric_notes.png"));

    // ---- A second sheet: "For this sheet only" switched on, the ANSI style template chosen for it alone ----
    clickItem(w, QStringLiteral("drawingAddSheet"));
    REQUIRE(QTest::qWaitFor([&] { return drawings->sheetCount() == 2 && drawings->sheetIndex() == 1 && m.idle(); },
                            kTimeoutMs));
    if (!w.find(QStringLiteral("drawingTitlePanel"))->isVisible())
        clickItem(w, QStringLiteral("drawingTitleBlock"));
    sheetOnly = shownItem(w, QStringLiteral("drawingTitleSheetOnly"));
    CHECK_FALSE(sheetOnly->property("checked").toBool());
    clickItem(w, sheetOnly);
    REQUIRE(QTest::qWaitFor([&] { return sheetOnly->property("checked").toBool(); }, 5000));
    chooseInCombo(w, QStringLiteral("drawingTitleTemplate"), entry(QStringLiteral("raycad-ansi")));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::Drawing* d = drawings->drawing();
            return d->sheets.size() == 2 && d->sheets[1].titleBlock && d->sheets[1].titleBlock->id == "raycad-ansi" &&
                   sheetShows(drawings, "REVISIONS") && m.idle();
        },
        kTimeoutMs));
    CHECK(undoIs(w, QStringLiteral("Sheet Title Block RayCAD inch (ANSI style)")));
    CHECK(drawings->drawing()->titleBlock->id == "raycad-metric-notes"); // the drawing's is kept
    CHECK_FALSE(drawings->drawing()->sheets[0].titleBlock);
    CHECK(drawings->titleTemplate().value(QStringLiteral("sheetOwn")).toBool());
    CHECK(sheetOnly->property("checked").toBool());

    // ---- The first sheet shown: its template is the drawing's, and the switch says so ----
    clickItem(w, QStringLiteral("drawingSheetTab.0"));
    REQUIRE(QTest::qWaitFor([&] { return drawings->sheetIndex() == 0 && settled(); }, kTimeoutMs));
    CHECK(sheetShows(drawings, "GENERAL NOTES:"));
    CHECK_FALSE(sheetShows(drawings, "REVISIONS"));
    CHECK_FALSE(drawings->titleTemplate().value(QStringLiteral("sheetOwn")).toBool());
    if (!w.find(QStringLiteral("drawingTitlePanel"))->isVisible())
        clickItem(w, QStringLiteral("drawingTitleBlock"));
    sheetOnly = shownItem(w, QStringLiteral("drawingTitleSheetOnly"));
    CHECK_FALSE(sheetOnly->property("checked").toBool());
    // A template chosen there now goes to the whole drawing (the sheets' own are dropped).
    chooseInCombo(w, QStringLiteral("drawingTitleTemplate"), entry(QStringLiteral("raycad-ansi")));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::Drawing* d = drawings->drawing();
            return d->titleBlock && d->titleBlock->id == "raycad-ansi" && !d->sheets[1].titleBlock && m.idle();
        },
        kTimeoutMs));
    CHECK(undoIs(w, QStringLiteral("Title Block RayCAD inch (ANSI style)")));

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
