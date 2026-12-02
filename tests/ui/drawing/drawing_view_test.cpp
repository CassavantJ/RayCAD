// 2D drawings in the window (feature-gaps.md 2.4; Drawings, src/ui/drawing/drawing_model.h; drawing/DrawingView.qml)
// on the real Qt Quick window with the real application session:
//   - a part (a 40 x 25 x 10 mm extruded rectangle), then File > New Drawing from Part (drawings.new): the drawing is
//     in the document, the view opens, its four views are made on the job system and none is left out of date
//   - a view dragged on the sheet with the mouse moves by the drag (one drawing.view.move), the projected view above
//     it follows; Undo puts it back
//   - the model changed (the extrude made 20 mm): the views are made again from it (associative)
//   - Export PDF and DXF write their files; Undo of the drawing's creation closes the view; undo steps name the view
//   - dimensions and annotations with the mouse (the part with an 8 mm hole): Smart Dimension on two snapped vertices
//     (the value is the model's 40 mm), Vertical, Diameter and Hole Callout on the hole, a Note with a leader typed in
//     its field; a dimension's text dragged and undone; its dimension line dragged by its grip apart from the text
//     (one step, the text riding on it) and undone; one re-attached; the model changed (the height follows); PDF
//     (more text than without) and DXF (the values on the DIMENSION layer); the hole deleted (its dimensions broken,
//     drawn in Pen::Broken, counted in the status line, their reason in the panel; the value each last measured kept
//     with it in one undo step and drawn struck through in parentheses, on the BROKEN layer in a DXF, and named in
//     the panel as out of date); undo steps named after them
//   - the title block: a double-click on a cell opens its panel at that field; fields and a revision row typed in the
//     panel, on the sheet and in the PDF (more text) and DXF (TEXT layer), undone and redone; RayCAD's ANSI style
//     template chosen; the template saved to a library folder in a temporary directory, edited there by hand and used;
//     a bad template file refused with what is wrong while the drawing keeps its copy; undo steps named after them
// Windows go on RAY_TEST_SCREEN (tests/ui/screen); run with it set to keep the primary screen free. Screenshots:
// build/shots/drawing_view*.png, drawing_annotate*.png.
#include "drawing_window.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>

using namespace ray;
using namespace ray::drawtest;
using Catch::Approx;
using ray::ui::DrawingModel;

TEST_CASE("a drawing of the part: made, moved, undone, made again after a model change, exported, closed", "[drawing]")
{
    Window w;
    makePart(w);
    auto* drawings = w.singleton<DrawingModel>("Drawings");
    CHECK_FALSE(drawings->isOpen());
    CHECK(drawings->commandReason(QStringLiteral("drawings.new")).isEmpty());
    CHECK_FALSE(drawings->commandReason(QStringLiteral("drawings.exportPdf")).isEmpty()); // nothing open yet

    // File > New Drawing from Part.
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.new")));
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 4); }, kTimeoutMs));
    CHECK(drawings->drawings().size() == 1);
    CHECK(drawings->name() == QStringLiteral("Drawing 1"));
    CHECK(drawings->views().size() == 4);
    CHECK(drawings->statusText().isEmpty());
    QQuickItem* view = w.find(QStringLiteral("drawingView"));
    REQUIRE(view != nullptr);
    CHECK(view->isVisible());
    auto* sheet = qobject_cast<ui::SheetItem*>(w.find(QStringLiteral("drawingSheet")));
    REQUIRE(sheet != nullptr);
    REQUIRE(QTest::qWaitFor([&] { return sheet->width() > 100 && sheet->zoom() > 0.5; }, 5000));
    QTest::qWait(200);
    QDir().mkpath(QStringLiteral(RAY_SHOTS_DIR));
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_view.png"));

    // Drag the front view 20 mm to the right with the mouse: one move; the top view (projected from it) follows.
    const drawing::PlacedView* front = placed(drawings, "Front");
    const drawing::PlacedView* top = placed(drawings, "Top");
    REQUIRE(front != nullptr);
    REQUIRE(top != nullptr);
    const Vec2 frontAt = front->position;
    const double topX = top->position.x;
    const QPointF centre((front->box.min.x + front->box.max.x) / 2, (front->box.min.y + front->box.max.y) / 2);
    const QPoint from = sheet->mapToScene(sheet->toItem(centre)).toPoint();
    const double px = 20 * sheet->zoom();
    REQUIRE(ray::test::focusWindow(w.window()));
    QTest::mousePress(w.window(), Qt::LeftButton, Qt::NoModifier, from);
    CHECK(drawings->selectedView() == QString::fromStdString(front->id.value.toString()));
    for (int i = 1; i <= 10; ++i)
        QTest::mouseMove(w.window(), from + QPoint(static_cast<int>(std::lround(px * i / 10.0)), 0), 10);
    QTest::mouseRelease(w.window(), Qt::LeftButton, Qt::NoModifier, from + QPoint(static_cast<int>(std::lround(px)), 0),
                        10);
    const double dragged = std::lround(px) / sheet->zoom();
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::PlacedView* f = placed(drawings, "Front");
            return f != nullptr && std::abs(f->position.x - (frontAt.x + dragged)) < 0.05 && viewsReady(drawings, 4);
        },
        kTimeoutMs));
    CHECK(placed(drawings, "Front")->position.y == Approx(frontAt.y).margin(1e-6));
    CHECK(placed(drawings, "Top")->position.x == Approx(topX + dragged).margin(0.05)); // aligned with the front
    // The undo step is named after the view moved.
    REQUIRE(QTest::qWaitFor([&] { return w.host->session()->undoText() == QStringLiteral("Move View Front"); }, 5000));
    // Undo: back where it was.
    REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.undo")));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::PlacedView* f = placed(drawings, "Front");
            return f != nullptr && std::abs(f->position.x - frontAt.x) < 1e-6 && viewsReady(drawings, 4);
        },
        kTimeoutMs));

    // An edit through the model: hidden lines on the right view.
    const QString rightId = QString::fromStdString(placed(drawings, "Right")->id.value.toString());
    REQUIRE(drawings->setViewOption(rightId, QStringLiteral("hidden"), true));
    REQUIRE(QTest::qWaitFor(
        [&] {
            drawings->setSelectedView(rightId);
            return drawings->selected().value(QStringLiteral("showHidden")).toBool() && viewsReady(drawings, 4);
        },
        kTimeoutMs));
    CHECK(QTest::qWaitFor([&] { return w.host->session()->undoText() == QStringLiteral("Show Hidden Lines in Right"); },
                          5000));
    QQuickItem* panel = w.find(QStringLiteral("drawingViewPanel"));
    REQUIRE(panel != nullptr);
    CHECK(panel->isVisible());
    QTest::qWait(200);
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_view_selected.png"));

    // The model changes (the extrude made 20 mm): the views are made again from it, the front twice as tall.
    const double frontHeight = placed(drawings, "Front")->box.max.y - placed(drawings, "Front")->box.min.y;
    w.invoke("feature.extrude.edit", R"({"id":")" + kExtrude + R"(","props":{"distance":"20 mm"}})");
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::PlacedView* f = placed(drawings, "Front");
            return w.settled() && f != nullptr && viewsReady(drawings, 4) &&
                   std::abs((f->box.max.y - f->box.min.y) - 2 * frontHeight) < 1e-3;
        },
        kTimeoutMs));

    // Exports: PDF (every sheet) and DXF (the sheet shown).
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString pdf = dir.filePath(QStringLiteral("part.pdf"));
    const QString dxf = dir.filePath(QStringLiteral("part.dxf"));
    QSignalSpy finished(drawings, &DrawingModel::exportFinished);
    REQUIRE(drawings->exportPdf(pdf));
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 1; }, kTimeoutMs));
    CHECK(finished.at(0).at(0).toBool());
    REQUIRE(drawings->exportDxf(QUrl::fromLocalFile(dxf)));
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 2; }, kTimeoutMs));
    CHECK(finished.at(1).at(0).toBool());
    const QByteArray pdfBytes = readFile(pdf);
    CHECK(pdfBytes.startsWith("%PDF-"));
    CHECK(pdfBytes.size() > 5000);
    const QByteArray dxfBytes = readFile(dxf);
    CHECK(dxfBytes.size() > 5000);
    CHECK(dxfBytes.contains("HIDDEN"));
    CHECK(dxfBytes.contains("ENTITIES"));

    // Close and open again (File > Open Drawing... with one drawing opens it).
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.close")));
    CHECK_FALSE(drawings->isOpen());
    REQUIRE(QTest::qWaitFor([&] { return !view->isVisible(); }, 5000));
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.open")));
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 4); }, kTimeoutMs));

    // Undo back to before the drawing was made: the view closes.
    for (int i = 0; i < 4 && drawings->isOpen(); ++i) {
        REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.undo")));
        QTest::qWait(300);
    }
    REQUIRE(QTest::qWaitFor([&] { return !drawings->isOpen(); }, kTimeoutMs));
    CHECK(drawings->drawings().isEmpty());
    CHECK_FALSE(drawings->commandReason(QStringLiteral("drawings.open")).isEmpty());

    // The drawing view's QML ran without a warning.
    for (const QString& warning : w.host->warnings())
        UNSCOPED_INFO(warning.toStdString());
    CHECK(w.host->warnings().isEmpty());
}

TEST_CASE("dimensions and annotations placed with the mouse: snapped, previewed, moved, undone, following the model, "
          "broken, exported",
          "[drawing][annotate]")
{
    Window w;
    makePart(w);
    addHole(w);
    auto* drawings = w.singleton<DrawingModel>("Drawings");
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.new")));
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 4); }, kTimeoutMs));
    auto* sheet = qobject_cast<ui::SheetItem*>(w.find(QStringLiteral("drawingSheet")));
    REQUIRE(sheet != nullptr);
    REQUIRE(QTest::qWaitFor([&] { return sheet->width() > 100 && sheet->zoom() > 0.5; }, 5000));
    REQUIRE(ray::test::focusWindow(w.window()));
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    // A PDF before any annotation, to count its text against.
    QSignalSpy finished(drawings, &DrawingModel::exportFinished);
    const QString bare = dir.filePath(QStringLiteral("bare.pdf"));
    REQUIRE(drawings->exportPdf(bare));
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 1; }, kTimeoutMs));
    const int bareTexts = pdfTextObjects(bare);
    CHECK(bareTexts > 0);
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 4); }, kTimeoutMs));

    auto* session = w.host->session();
    const auto idle = [&] {
        return !drawings->toolBusy() && !drawings->busy();
    };
    // The pointer moved there (a hover), and the snap the tool offers there once it is picked.
    const auto hover = [&](Vec2 at) {
        QTest::mouseMove(w.window(), screen(sheet, at));
        QTest::qWait(30);
    };
    const auto snappedTo = [&](Vec2 at, double tolMm) {
        return QTest::qWaitFor(
            [&] {
                const auto& s = drawings->snap();
                return s && std::hypot(s->at.x - at.x, s->at.y - at.y) < tolMm;
            },
            10000);
    };
    const auto click = [&](Vec2 at) {
        QTest::mouseClick(w.window(), Qt::LeftButton, Qt::NoModifier, screen(sheet, at));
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
    const double px = 1.0 / sheet->zoom(); // one pixel in sheet mm
    // A length as the drawing writes it (in its units, with its style's decimals).
    const auto len = [&](double mm) {
        const drawing::Drawing* d = drawings->drawing();
        return QString::fromStdString(drawing::formatLength(mm, d->style, d->units));
    };

    // ---- Smart Dimension: the front view's top corners (snapped from a couple of pixels away), the text above ----
    const drawing::PlacedView* front = placed(drawings, "Front");
    REQUIRE(front != nullptr);
    const Vec2 topLeft = onSheet(*front, {0, 10}), topRight = onSheet(*front, {40, 10});
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.tool.smart")));
    CHECK(drawings->tool() == QStringLiteral("smart"));
    CHECK_FALSE(drawings->toolPrompt().isEmpty());
    hover({topLeft.x + 2 * px, topLeft.y - 2 * px});
    REQUIRE(snappedTo(topLeft, 0.01));
    CHECK(drawings->snap()->shape == api::drawing::PickCandidate::Shape::Point);
    click({topLeft.x + 2 * px, topLeft.y - 2 * px});
    hover({topRight.x - 2 * px, topRight.y + 2 * px});
    REQUIRE(snappedTo(topRight, 0.01));
    click({topRight.x - 2 * px, topRight.y + 2 * px});
    // The text goes above: a live preview first, then the click adds it (horizontal: above the two points).
    const Vec2 textAbove{(topLeft.x + topRight.x) / 2, topLeft.y + 12};
    hover(textAbove);
    REQUIRE(QTest::qWaitFor([&] { return drawings->preview() && !drawings->preview()->prims.empty(); }, 10000));
    QDir().mkpath(QStringLiteral(RAY_SHOTS_DIR));
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_annotate_preview.png"));
    click(textAbove);
    REQUIRE(added(1));
    const drawing::Annotation width = sheetAnnotations(drawings).back();
    CHECK(width.kind == drawing::AnnotationKind::Linear);
    CHECK(width.dir == drawing::LinearDir::Horizontal);
    CHECK(width.refs.size() == 2);
    INFO("texts: " << texts(drawings, width.id).join(QStringLiteral(" | ")).toStdString()
                   << "; undo: " << session->undoText().toStdString());
    CHECK(texts(drawings, width.id).contains(len(40))); // the model's 40 mm
    REQUIRE(QTest::qWaitFor([&] { return session->undoText() == QStringLiteral("Add Dimension ") + len(40); }, 5000));
    CHECK(drawings->tool() == QStringLiteral("smart")); // the tool stays for the next one

    // ---- Vertical: the front view's left corners, the text to their left: 10 ----
    const Vec2 bottomLeft = onSheet(*placed(drawings, "Front"), {0, 0});
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.tool.vertical")));
    hover({bottomLeft.x - px, bottomLeft.y + px});
    REQUIRE(snappedTo(bottomLeft, 0.01));
    click({bottomLeft.x - px, bottomLeft.y + px});
    hover({topLeft.x - px, topLeft.y - px});
    REQUIRE(snappedTo(topLeft, 0.01));
    click({topLeft.x - px, topLeft.y - px});
    click({topLeft.x - 12, (topLeft.y + bottomLeft.y) / 2});
    REQUIRE(added(2));
    const drawing::Annotation height = sheetAnnotations(drawings).back();
    CHECK(height.dir == drawing::LinearDir::Vertical);
    CHECK(texts(drawings, height.id).contains(len(10)));

    // ---- Diameter: the hole seen from the top (a circle), picked on its rim ----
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
    CHECK(diameter.kind == drawing::AnnotationKind::Diameter);
    const QStringList diameterTexts = texts(drawings, diameter.id);
    INFO(diameterTexts.join(QStringLiteral(" | ")).toStdString());
    CHECK(diameterTexts.join(QLatin1Char(' ')).contains(len(8)));
    REQUIRE(QTest::qWaitFor([&] { return session->undoText().startsWith(QStringLiteral("Add Dimension")); }, 5000));

    // ---- Hole callout: the same hole, its callout from its hole feature ----
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.tool.holeCallout")));
    const Vec2 onRim2{holeCentre.x - rim * 0.7071, holeCentre.y + rim * 0.7071};
    hover(onRim2);
    REQUIRE(QTest::qWaitFor([&] { return drawings->snap().has_value(); }, 10000));
    click(onRim2);
    click({holeCentre.x - rim - 25, holeCentre.y + rim + 18});
    REQUIRE(added(4));
    const drawing::Annotation callout = sheetAnnotations(drawings).back();
    CHECK(callout.kind == drawing::AnnotationKind::HoleCallout);
    const QString calloutText = texts(drawings, callout.id).join(QLatin1Char(' '));
    INFO(calloutText.toStdString());
    CHECK(calloutText.contains(len(8)));
    CHECK(calloutText.contains(QStringLiteral("THRU")));
    CHECK(QTest::qWaitFor(
        [&] { return session->undoText() == QStringLiteral("Add Hole Callout %1 THRU").arg(QChar(0xD8) + len(8)); },
        5000));

    // ---- Note: a leader to the right view's top corner, Enter, the text placed, typed, Enter ----
    const drawing::PlacedView* right = placed(drawings, "Right");
    REQUIRE(right != nullptr);
    const Vec2 rightCorner = onSheet(*right, {25, 10});
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.tool.note")));
    hover(rightCorner);
    REQUIRE(snappedTo(rightCorner, 0.01));
    click(rightCorner);
    CHECK(drawings->toolCanFinish());
    QTest::keyClick(w.window(), Qt::Key_Return); // the leaders are done
    REQUIRE(QTest::qWaitFor(idle, kTimeoutMs));
    click({rightCorner.x + 15, rightCorner.y + 15});
    REQUIRE(QTest::qWaitFor([&] { return drawings->toolTyping(); }, 5000));
    QQuickItem* noteField = w.find(QStringLiteral("drawingNoteText"));
    REQUIRE(noteField != nullptr);
    REQUIRE(QTest::qWaitFor([&] { return noteField->hasActiveFocus(); }, 5000));
    for (const char c : std::string("DEBURR"))
        QTest::keyClick(w.window(), c, Qt::ShiftModifier);
    QTest::keyClick(w.window(), Qt::Key_Return);
    REQUIRE(added(5));
    const drawing::Annotation note = sheetAnnotations(drawings).back();
    CHECK(note.kind == drawing::AnnotationKind::Note);
    CHECK(note.text == "DEBURR");
    CHECK(note.refs.size() == 1);
    CHECK(texts(drawings, note.id).contains(QStringLiteral("DEBURR")));
    CHECK(QTest::qWaitFor([&] { return session->undoText() == QStringLiteral("Add Note"); }, 5000));
    // Esc steps back, then ends the tool.
    QTest::keyClick(w.window(), Qt::Key_Escape);
    if (!drawings->tool().isEmpty())
        QTest::keyClick(w.window(), Qt::Key_Escape);
    REQUIRE(QTest::qWaitFor([&] { return drawings->tool().isEmpty(); }, 5000));
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_annotate.png"));

    // ---- Drag the width's text 10 mm up: one move, named after it; Undo puts it back ----
    const drawing::PlacedAnnotation* pw = placedAnnotation(drawings, width.id);
    REQUIRE(pw != nullptr);
    const Vec2 grip = pw->textAt;
    const QPoint from = screen(sheet, {(pw->box.min.x + pw->box.max.x) / 2, (pw->box.min.y + pw->box.max.y) / 2});
    const int dy = static_cast<int>(std::lround(10 * sheet->zoom()));
    QTest::mousePress(w.window(), Qt::LeftButton, Qt::NoModifier, from);
    CHECK(drawings->selectedAnnotations() == QStringList{QString::fromStdString(width.id.value.toString())});
    for (int i = 1; i <= 10; ++i)
        QTest::mouseMove(w.window(), from - QPoint(0, dy * i / 10), 10);
    QTest::mouseRelease(w.window(), Qt::LeftButton, Qt::NoModifier, from - QPoint(0, dy), 10);
    const double movedMm = dy / sheet->zoom();
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::PlacedAnnotation* p = placedAnnotation(drawings, width.id);
            return p != nullptr && std::abs(p->textAt.y - (grip.y + movedMm)) < 0.05 && idle();
        },
        kTimeoutMs));
    REQUIRE(QTest::qWaitFor([&] { return session->undoText() == QStringLiteral("Move Dimension ") + len(40); }, 5000));
    REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.undo")));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::PlacedAnnotation* p = placedAnnotation(drawings, width.id);
            return p != nullptr && std::abs(p->textAt.y - grip.y) < 1e-6 && idle();
        },
        kTimeoutMs));

    // ---- The width's dimension line dragged 10 mm up by its grip, apart from its text: one step; undone ----
    {
        const drawing::PlacedAnnotation* before = placedAnnotation(drawings, width.id);
        REQUIRE(before != nullptr);
        REQUIRE(before->line.has_value());
        const drawing::PlacedAnnotation was = *before;
        QTest::mouseClick(w.window(), Qt::LeftButton, Qt::NoModifier,
                          screen(sheet, {(was.box.min.x + was.box.max.x) / 2, (was.box.min.y + was.box.max.y) / 2}));
        std::optional<DrawingModel::Grip> lineGrip;
        REQUIRE(QTest::qWaitFor(
            [&] {
                for (const DrawingModel::Grip& g : drawings->grips()) {
                    if (g.kind == DrawingModel::Grip::Kind::DimLine && g.annotation == width.id)
                        lineGrip = g;
                }
                return lineGrip.has_value();
            },
            5000));
        // On the line, clear of the text.
        CHECK(std::abs(lineGrip->at.y - was.line->a.y) < 1e-6);
        CHECK((lineGrip->at.x < was.box.min.x || lineGrip->at.x > was.box.max.x));
        const QPoint at = screen(sheet, lineGrip->at);
        const int up = static_cast<int>(std::lround(10 * sheet->zoom()));
        QTest::mousePress(w.window(), Qt::LeftButton, Qt::NoModifier, at);
        for (int i = 1; i <= 10; ++i)
            QTest::mouseMove(w.window(), at - QPoint(0, up * i / 10), 10);
        QTest::mouseRelease(w.window(), Qt::LeftButton, Qt::NoModifier, at - QPoint(0, up), 10);
        const double lifted = up / sheet->zoom();
        REQUIRE(QTest::qWaitFor(
            [&] {
                const drawing::Annotation* a = drawing::findAnnotation(*drawings->sheet(), width.id);
                const drawing::PlacedAnnotation* p = placedAnnotation(drawings, width.id);
                return a != nullptr && a->lineOffset && std::abs(*a->lineOffset - (was.line->offset + lifted)) < 0.05 &&
                       p != nullptr && p->line && std::abs(p->line->offset - *a->lineOffset) < 1e-6 && idle();
            },
            kTimeoutMs));
        CHECK(undoIs(w, QStringLiteral("Move Line of Dimension ") + len(40)));
        const drawing::PlacedAnnotation* now = placedAnnotation(drawings, width.id);
        // The text rode up with the line, where it was along it; its own position is as it was; the value the same.
        CHECK(now->textAt.y == Approx(was.textAt.y).margin(1e-9));
        CHECK(now->box.min.y == Approx(was.box.min.y + lifted).margin(0.05));
        CHECK((now->box.min.x + now->box.max.x) / 2 == Approx((was.box.min.x + was.box.max.x) / 2).margin(0.05));
        CHECK(texts(drawings, width.id).contains(len(40)));
        QTest::qWait(200);
        w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_annotate_line.png"));
        // Undo: the line through the text again.
        REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.undo")));
        REQUIRE(QTest::qWaitFor(
            [&] {
                const drawing::Annotation* a = drawing::findAnnotation(*drawings->sheet(), width.id);
                const drawing::PlacedAnnotation* p = placedAnnotation(drawings, width.id);
                return a != nullptr && !a->lineOffset && p != nullptr &&
                       std::abs(p->box.min.y - was.box.min.y) < 1e-6 && idle();
            },
            kTimeoutMs));
    }

    // ---- Re-attach: the width's references picked again (the bottom corners); the rest of it kept ----
    REQUIRE(drawings->reattach(QString::fromStdString(width.id.value.toString())));
    CHECK(drawings->tool() == QStringLiteral("horizontal"));
    const Vec2 bottomRight = onSheet(*placed(drawings, "Front"), {40, 0});
    hover({bottomLeft.x + px, bottomLeft.y + px});
    REQUIRE(snappedTo(bottomLeft, 0.01));
    click({bottomLeft.x + px, bottomLeft.y + px});
    hover({bottomRight.x - px, bottomRight.y + px});
    REQUIRE(snappedTo(bottomRight, 0.01));
    click({bottomRight.x - px, bottomRight.y + px});
    REQUIRE(QTest::qWaitFor(
        [&] {
            return drawings->tool().isEmpty() && idle() &&
                   session->undoText() == QStringLiteral("Re-attach Dimension ") + len(40);
        },
        kTimeoutMs));
    {
        const drawing::Annotation* again = drawing::findAnnotation(*drawings->sheet(), width.id);
        REQUIRE(again != nullptr);
        CHECK(again->textPos.y == Approx(width.textPos.y).margin(1e-9)); // kept
        CHECK(texts(drawings, width.id).contains(len(40)));
    }

    // ---- The model changes (the extrude made 20 mm): the height follows, the width stays ----
    w.invoke("feature.extrude.edit", R"({"id":")" + kExtrude + R"(","props":{"distance":"20 mm"}})");
    REQUIRE(QTest::qWaitFor(
        [&] { return w.settled() && viewsReady(drawings, 4) && texts(drawings, height.id).contains(len(20)); },
        kTimeoutMs));
    CHECK(texts(drawings, width.id).contains(len(40)));
    CHECK(drawings->brokenCount() == 0);

    // ---- Exports: the dimensions' text in the DXF's DIMENSION layer, and more text in the PDF ----
    const QString pdf = dir.filePath(QStringLiteral("annotated.pdf"));
    const QString dxf = dir.filePath(QStringLiteral("annotated.dxf"));
    REQUIRE(drawings->exportPdf(pdf));
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 2; }, kTimeoutMs));
    REQUIRE(drawings->exportDxf(dxf));
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 3; }, kTimeoutMs));
    CHECK(pdfTextObjects(pdf) > bareTexts);
    const QStringList dimensionTexts = dxfTexts(readFile(dxf), QStringLiteral("DIMENSION"));
    INFO(dimensionTexts.join(QStringLiteral(" | ")).toStdString());
    CHECK(dimensionTexts.contains(len(40)));
    CHECK(dimensionTexts.contains(len(20)));
    CHECK(dimensionTexts.contains(QStringLiteral("DEBURR")));

    // ---- The hole deleted: its diameter and callout are broken, shown so, counted, and say why ----
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 4); }, kTimeoutMs));
    api::OpenDocument* od = w.host->app()->active();
    REQUIRE(od != nullptr);
    const std::size_t stepsBeforeRemove = od->document->undoCount();
    const std::string withHole = od->document->state()->stateHash().hex();
    w.invoke("feature.remove", R"({"id":")" + kHole + R"("})");
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::PlacedAnnotation* p = placedAnnotation(drawings, diameter.id);
            return w.settled() && viewsReady(drawings, 4) && p != nullptr &&
                   p->status == drawing::AnnotationStatus::Broken;
        },
        kTimeoutMs));
    CHECK(drawings->brokenCount() >= 1);
    CHECK_FALSE(drawings->brokenText().isEmpty());
    drawing::Pen pen = drawing::Pen::Visible;
    const QStringList brokenTexts = texts(drawings, diameter.id, &pen);
    CHECK(pen == drawing::Pen::Broken);
    // Never a number as its value: the only text with one is the value it last measured, in parentheses (stale).
    const QString live = QChar(0xD8) + len(8);
    for (const QString& t : brokenTexts)
        CHECK((!t.contains(len(8)) || t == QLatin1Char('(') + live + QLatin1Char(')')));
    // What it showed is kept with it, folded into the step that deleted the hole (no step of its own), drawn under its
    // "?" in parentheses and struck through, in Pen::Broken.
    const auto keptShown = [&] {
        const drawing::Annotation* a = drawing::findAnnotation(*drawings->sheet(), diameter.id);
        return a != nullptr && a->lastGood == std::vector<std::string>{live.toStdString()} && idle() &&
               texts(drawings, diameter.id).contains(QLatin1Char('(') + live + QLatin1Char(')'));
    };
    REQUIRE(QTest::qWaitFor(keptShown, kTimeoutMs));
    CHECK(od->document->undoCount() == stepsBeforeRemove + 1);
    CHECK_FALSE(session->undoText().startsWith(QStringLiteral("Keep Last")));
    // One undo press brings the hole back with nothing kept; redo, the broken diameter with its kept value again.
    REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.undo")));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::PlacedAnnotation* p = placedAnnotation(drawings, diameter.id);
            return w.settled() && viewsReady(drawings, 4) && p != nullptr && p->status == drawing::AnnotationStatus::Ok;
        },
        kTimeoutMs));
    CHECK(od->document->state()->stateHash().hex() == withHole);
    CHECK(drawing::findAnnotation(*drawings->sheet(), diameter.id)->lastGood.empty());
    CHECK(texts(drawings, diameter.id).contains(live));
    REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.redo")));
    REQUIRE(QTest::qWaitFor([&] { return w.settled() && viewsReady(drawings, 4) && keptShown(); }, kTimeoutMs));
    CHECK(od->document->undoCount() == stepsBeforeRemove + 1);
    CHECK(od->document->redoCount() == 0);
    {
        drawing::Pen stalePen = drawing::Pen::Visible;
        const QStringList shown = texts(drawings, diameter.id, &stalePen);
        INFO(shown.join(QStringLiteral(" | ")).toStdString());
        CHECK(stalePen == drawing::Pen::Broken);
        CHECK(shown.contains(QChar(0xD8) + QStringLiteral("?")));
        CHECK_FALSE(shown.contains(live));
        int lines = 0;
        for (const drawing::Prim& p : drawings->graphics()->prims) {
            if (p.annotation == diameter.id) {
                CHECK(p.pen == drawing::Pen::Broken);
                lines += p.kind == drawing::Prim::Kind::Line ? 1 : 0;
            }
        }
        CHECK(lines >= 1); // the line through the stale value
        // A DXF marks it so too: the stale text on the BROKEN layer, never on DIMENSION.
        const QString brokenDxf = dir.filePath(QStringLiteral("broken.dxf"));
        const int before = static_cast<int>(finished.count());
        REQUIRE(drawings->exportDxf(brokenDxf));
        REQUIRE(QTest::qWaitFor([&] { return finished.count() == before + 1; }, kTimeoutMs));
        const QByteArray bytes = readFile(brokenDxf);
        CHECK(dxfTexts(bytes, QStringLiteral("BROKEN")).contains(QStringLiteral("(%%c") + len(8) + QLatin1Char(')')));
        for (const QString& t : dxfTexts(bytes, QStringLiteral("DIMENSION")))
            CHECK_FALSE(t.contains(QStringLiteral("%%c") + len(8)));
    }
    QQuickItem* brokenLabel = w.find(QStringLiteral("drawingBroken"));
    REQUIRE(brokenLabel != nullptr);
    CHECK(brokenLabel->isVisible());
    // Show selects it; its panel says why.
    REQUIRE(drawings->selectNextBroken());
    REQUIRE(QTest::qWaitFor([&] { return w.find(QStringLiteral("drawingAnnotationReason")) != nullptr; }, 5000));
    QQuickItem* reason = w.find(QStringLiteral("drawingAnnotationReason"));
    CHECK(reason->isVisible());
    CHECK_FALSE(reason->property("text").toString().isEmpty());
    // ... and what it last measured, said to be out of date.
    QQuickItem* lastGood = shownItem(w, QStringLiteral("drawingAnnotationLastGood"));
    CHECK(lastGood->property("text").toString().contains(live));
    QTest::qWait(200);
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_annotate_broken.png"));
    // Delete removes the selected one (the sheet has the keys), in one step named after it.
    sheet->forceActiveFocus();
    const std::size_t before = sheetAnnotations(drawings).size();
    QTest::keyClick(w.window(), Qt::Key_Delete);
    REQUIRE(QTest::qWaitFor([&] { return sheetAnnotations(drawings).size() == before - 1 && idle(); }, kTimeoutMs));
    CHECK(QTest::qWaitFor([&] { return session->undoText() == QStringLiteral("Delete Dimension"); }, 5000));

    // The drawing view's QML ran without a warning.
    for (const QString& warning : w.host->warnings())
        UNSCOPED_INFO(warning.toStdString());
    CHECK(w.host->warnings().isEmpty());
}

TEST_CASE("section and detail views with the tools and their grips; sheets, a custom size, multi-sheet exports",
          "[drawing][views]")
{
    Window w;
    makePart(w);
    addHole(w);
    auto* drawings = w.singleton<DrawingModel>("Drawings");
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.new")));
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 4); }, kTimeoutMs));
    auto* sheet = qobject_cast<ui::SheetItem*>(w.find(QStringLiteral("drawingSheet")));
    REQUIRE(sheet != nullptr);
    REQUIRE(QTest::qWaitFor([&] { return sheet->width() > 100 && sheet->zoom() > 0.5; }, 5000));
    REQUIRE(ray::test::focusWindow(w.window()));
    auto* session = w.host->session();
    const auto idle = [&] {
        return !drawings->toolBusy() && !drawings->busy();
    };
    const auto hover = [&](Vec2 at) {
        QTest::mouseMove(w.window(), screen(sheet, at));
        QTest::qWait(30);
    };
    const auto click = [&](Vec2 at) {
        QTest::mouseClick(w.window(), Qt::LeftButton, Qt::NoModifier, screen(sheet, at));
        REQUIRE(QTest::qWaitFor(idle, kTimeoutMs));
    };
    const auto drag = [&](Vec2 from, Vec2 to) {
        const QPoint a = screen(sheet, from), b = screen(sheet, to);
        QTest::mousePress(w.window(), Qt::LeftButton, Qt::NoModifier, a);
        for (int i = 1; i <= 10; ++i)
            QTest::mouseMove(w.window(), a + (b - a) * i / 10, 10);
        QTest::mouseRelease(w.window(), Qt::LeftButton, Qt::NoModifier, b, 10);
        REQUIRE(QTest::qWaitFor(idle, kTimeoutMs));
    };
    const auto undoIs = [&](const QString& text) {
        const bool ok = QTest::qWaitFor([&] { return session->undoText() == text; }, 10000);
        if (!ok)
            UNSCOPED_INFO("undo text: " << session->undoText().toStdString());
        return ok;
    };
    QDir().mkpath(QStringLiteral(RAY_SHOTS_DIR));
    // A smaller scale than the one laid out, for room between the views.
    REQUIRE(drawings->setSheetScale(QStringLiteral("2:1")));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::PlacedView* f = placed(drawings, "Front");
            return viewsReady(drawings, 4) && f != nullptr && std::abs(f->scale - 2) < 1e-9;
        },
        kTimeoutMs));

    // ---- Section View: the front view, a level cutting line through its middle, the section above it ----
    const drawing::PlacedView* front = placed(drawings, "Front");
    REQUIRE(front != nullptr);
    const drawing::PlacedView frontAt = *front;
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.tool.section")));
    CHECK(drawings->tool() == QStringLiteral("section"));
    CHECK(drawings->toolStage() == 0);
    click(onSheet(frontAt, {20, 3}));
    REQUIRE(drawings->toolStage() == 1);
    // The first end snaps to the left edge's midpoint (0, 5); the second, clicked off level, stays level with it.
    const Vec2 leftMid = onSheet(frontAt, {0, 5});
    hover({leftMid.x - 1.0 / sheet->zoom(), leftMid.y + 1.0 / sheet->zoom()});
    REQUIRE(QTest::qWaitFor(
        [&] {
            const auto& s = drawings->snap();
            return s && std::hypot(s->at.x - leftMid.x, s->at.y - leftMid.y) < 0.01;
        },
        10000));
    click({leftMid.x - 1.0 / sheet->zoom(), leftMid.y + 1.0 / sheet->zoom()});
    REQUIRE(drawings->toolStage() == 2);
    hover(onSheet(frontAt, {30, 4}));
    REQUIRE(QTest::qWaitFor([&] { return drawings->preview() && !drawings->preview()->prims.empty(); }, 10000));
    click(onSheet(frontAt, {30, 4}));
    REQUIRE(drawings->toolStage() == 3);
    // Placed above the front view: third angle, it looks down (its arrows point down).
    const Vec2 sectionAt{frontAt.position.x + 7, frontAt.box.max.y + 40};
    hover(sectionAt);
    REQUIRE(QTest::qWaitFor([&] { return drawings->preview() && !drawings->preview()->prims.empty(); }, 10000));
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_section_placing.png"));
    click(sectionAt);
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 5) && drawings->tool().isEmpty(); }, kTimeoutMs));
    CHECK(undoIs(QStringLiteral("Add View Section A-A")));
    const drawing::View* section = viewNamed(drawings, "Section A-A");
    REQUIRE(section != nullptr);
    const drawing::ViewId sectionId = section->id;
    CHECK(section->kind == drawing::ViewKind::Section);
    CHECK(section->label == "A");
    CHECK(section->parent == frontAt.id);
    CHECK(section->cutA.x == Approx(0).margin(1e-6));
    CHECK(section->cutA.y == Approx(5).margin(1e-6));
    CHECK(section->cutB.y == section->cutA.y); // kept level
    CHECK(section->cutB.x == Approx(30).margin(0.5));
    CHECK(section->flip);
    // Lined up with the front view, hatched, the cutting line drawn on the front view; selected once added.
    {
        const drawing::PlacedView* sv = placed(drawings, "Section A-A");
        REQUIRE(sv != nullptr);
        CHECK(sv->box.min.x == Approx(placed(drawings, "Front")->box.min.x).margin(1e-6));
        CHECK(sv->box.min.y > frontAt.box.max.y);
        int hatch = 0, cutting = 0;
        bool label = false;
        for (const drawing::Prim& p : drawings->graphics()->prims) {
            hatch += p.pen == drawing::Pen::Hatch && p.view == std::optional<drawing::ViewId>(sectionId) ? 1 : 0;
            cutting += p.pen == drawing::Pen::Cutting && p.view == std::optional<drawing::ViewId>(frontAt.id) ? 1 : 0;
            label = label || p.text == "SECTION A-A";
        }
        CHECK(hatch > 5);
        CHECK(cutting == 1);
        CHECK(label);
    }
    REQUIRE(QTest::qWaitFor(
        [&] { return drawings->selectedView() == QString::fromStdString(sectionId.value.toString()); }, 10000));
    QTest::qWait(200);
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_section.png"));

    // ---- Its cutting line's end dragged by its grip (kept level), one step; Shift+F turns it round ----
    std::vector<DrawingModel::Grip> grips = drawings->grips();
    REQUIRE(grips.size() == 2);
    CHECK(grips[1].kind == DrawingModel::Grip::Kind::CutB);
    drag(grips[1].at, onSheet(frontAt, {36, 6}));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::View* v = drawing::findView(*drawings->sheet(), sectionId);
            return v != nullptr && std::abs(v->cutB.x - 36) < 0.5 && viewsReady(drawings, 5);
        },
        kTimeoutMs));
    CHECK(drawing::findView(*drawings->sheet(), sectionId)->cutB.y == Approx(5).margin(1e-9));
    CHECK(undoIs(QStringLiteral("Move Cutting Line A-A")));
    sheet->forceActiveFocus();
    QTest::keyClick(w.window(), Qt::Key_F, Qt::ShiftModifier);
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::View* v = drawing::findView(*drawings->sheet(), sectionId);
            return v != nullptr && !v->flip && viewsReady(drawings, 5);
        },
        kTimeoutMs));
    CHECK(undoIs(QStringLiteral("Flip Section A-A")));
    // Its label and name from the panel's model calls.
    REQUIRE(
        drawings->setViewOption(QString::fromStdString(sectionId.value.toString()), QStringLiteral("label"), false));
    CHECK(undoIs(QStringLiteral("Hide Label of Section A-A")));
    REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.undo")));
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 5) && idle(); }, kTimeoutMs));
    CHECK(drawing::labelShown(*drawing::findView(*drawings->sheet(), sectionId)));

    // ---- Detail View: the top view, its circle on the hole (the centre snapped, the radius dragged out) ----
    drawings->clearSelection();
    const drawing::PlacedView topAt = *placed(drawings, "Top");
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.tool.detail")));
    click(onSheet(topAt, {5, 5}));
    REQUIRE(drawings->toolStage() == 1);
    const Vec2 holeCentre = onSheet(topAt, {20, 12.5});
    hover(holeCentre);
    REQUIRE(QTest::qWaitFor(
        [&] {
            const auto& s = drawings->snap();
            return s && std::hypot(s->at.x - holeCentre.x, s->at.y - holeCentre.y) < 0.01;
        },
        10000));
    drag(holeCentre, onSheet(topAt, {26, 12.5}));
    REQUIRE(drawings->toolStage() == 3);
    const Vec2 detailAt{60, 70};
    hover(detailAt);
    REQUIRE(QTest::qWaitFor([&] { return drawings->preview() && !drawings->preview()->prims.empty(); }, 10000));
    click(detailAt);
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 6) && drawings->tool().isEmpty(); }, kTimeoutMs));
    CHECK(undoIs(QStringLiteral("Add View Detail B")));
    const drawing::View* detail = viewNamed(drawings, "Detail B");
    REQUIRE(detail != nullptr);
    const drawing::ViewId detailId = detail->id;
    CHECK(detail->kind == drawing::ViewKind::Detail);
    CHECK(detail->label == "B");
    CHECK(detail->detailCentre.x == Approx(20).margin(1e-6));
    CHECK(detail->detailCentre.y == Approx(12.5).margin(1e-6));
    CHECK(detail->detailRadius == Approx(6).margin(0.3));
    CHECK_FALSE(detail->scale.has_value());
    CHECK(placed(drawings, "Detail B")->scale == Approx(2 * topAt.scale)); // twice its parent's
    // Its rim grip dragged out: the circle grows, one step.
    REQUIRE(QTest::qWaitFor(
        [&] { return drawings->selectedView() == QString::fromStdString(detailId.value.toString()); }, 10000));
    grips = drawings->grips();
    REQUIRE(grips.size() == 2);
    CHECK(grips[1].kind == DrawingModel::Grip::Kind::DetailRim);
    drag(grips[1].at, onSheet(topAt, {32, 12.5}));
    const bool resized = QTest::qWaitFor(
        [&] {
            const drawing::View* v = drawing::findView(*drawings->sheet(), detailId);
            return v != nullptr && std::abs(v->detailRadius - 12) < 0.3 && viewsReady(drawings, 6);
        },
        kTimeoutMs / 4);
    INFO("radius " << drawing::findView(*drawings->sheet(), detailId)->detailRadius << ", grip at " << grips[1].at.x
                   << ", " << grips[1].at.y << ", to " << onSheet(topAt, {32, 12.5}).x << "; undo "
                   << session->undoText().toStdString() << "; selected " << drawings->selectedView().toStdString());
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_detail_grip.png"));
    REQUIRE(resized);
    CHECK(undoIs(QStringLiteral("Resize Detail Circle B")));
    QTest::qWait(200);
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_detail.png"));

    // ---- A second sheet: added (and shown), a view put on it, a custom size; a tab clicked ----
    drawings->clearSelection();
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.sheet.add")));
    REQUIRE(QTest::qWaitFor([&] { return drawings->sheetCount() == 2 && drawings->sheetIndex() == 1 && idle(); },
                            kTimeoutMs));
    CHECK(undoIs(QStringLiteral("Add Sheet 2")));
    CHECK(drawings->views().isEmpty());
    REQUIRE(drawings->addIsoView());
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 1); }, kTimeoutMs));
    const QSizeF landscape = drawings->sheetSize(); // the first sheet's (A3 or ANSI B by the document's units)
    CHECK(landscape.width() > landscape.height());
    REQUIRE(drawings->setSheetOrientation(QStringLiteral("portrait")));
    const bool portrait =
        QTest::qWaitFor([&] { return drawings->sheetSize() == landscape.transposed() && idle(); }, kTimeoutMs / 4);
    INFO("sheet " << drawings->sheetIndex() << " " << drawings->sheetSize().width() << " x "
                  << drawings->sheetSize().height() << " " << drawings->sheetOrientation().toStdString() << "; "
                  << w.host->context()->message().toStdString());
    REQUIRE(portrait);
    CHECK(undoIs(QStringLiteral("Make Sheet 2 Portrait")));
    REQUIRE(drawings->setSheetSize(QStringLiteral("Custom")));
    REQUIRE(
        QTest::qWaitFor([&] { return drawings->sheetSizeName() == QStringLiteral("Custom") && idle(); }, kTimeoutMs));
    // In the drawing's units: 500 x 300 mm, or 20 x 12 in.
    const bool inch = drawings->unit() == QStringLiteral("in");
    const double customW = inch ? 20 : 500, customH = inch ? 12 : 300, perUnit = inch ? 25.4 : 1;
    REQUIRE(drawings->setSheetCustomSize(customW, customH));
    REQUIRE(QTest::qWaitFor(
        [&] { return drawings->sheetSize() == QSizeF(customW * perUnit, customH * perUnit) && idle(); }, kTimeoutMs));
    CHECK(undoIs(QStringLiteral("Sheet Size %1 x %2 %3").arg(customW).arg(customH).arg(drawings->unit())));
    CHECK(drawings->sheetWidth() == Approx(customW));
    REQUIRE(QTest::qWaitFor(
        [&] { return drawings->graphics() && std::abs(drawings->graphics()->size.x - customW * perUnit) < 1e-9; },
        kTimeoutMs));
    CHECK_FALSE(drawings->setSheetCustomSize(customW, 0.01)); // too small: refused
    REQUIRE(drawings->renameSheet(1, QStringLiteral("Details")));
    REQUIRE(QTest::qWaitFor([&] { return drawings->sheetName() == QStringLiteral("Details"); }, kTimeoutMs));
    CHECK(undoIs(QStringLiteral("Rename Sheet 2 to Details")));
    // Moved before the first; the sheet shown stays the same sheet, through the move and its undo.
    REQUIRE(drawings->moveSheet(1, 0));
    REQUIRE(QTest::qWaitFor(
        [&] { return drawings->sheetIndex() == 0 && drawings->sheetName() == QStringLiteral("Details") && idle(); },
        kTimeoutMs));
    CHECK(undoIs(QStringLiteral("Move Details Left")));
    REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.undo")));
    REQUIRE(QTest::qWaitFor(
        [&] { return drawings->sheetIndex() == 1 && drawings->sheetName() == QStringLiteral("Details") && idle(); },
        kTimeoutMs));
    QTest::qWait(200);
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_sheets.png"));
    // The first sheet's tab, clicked.
    QQuickItem* tab = w.find(QStringLiteral("drawingSheetTab.0"));
    REQUIRE(tab != nullptr);
    QTest::mouseClick(w.window(), Qt::LeftButton, Qt::NoModifier,
                      tab->mapToScene(QPointF(tab->width() / 2, tab->height() / 2)).toPoint());
    REQUIRE(QTest::qWaitFor([&] { return drawings->sheetIndex() == 0 && viewsReady(drawings, 6); }, kTimeoutMs));
    // The isometric view of the first sheet moved to the second (it shows the second, the view selected).
    const QString isoId = QString::fromStdString(placed(drawings, "Isometric")->id.value.toString());
    REQUIRE(drawings->moveViewToSheet(isoId, 1));
    REQUIRE(QTest::qWaitFor([&] { return drawings->sheetIndex() == 1 && viewsReady(drawings, 2); }, kTimeoutMs));
    CHECK(undoIs(QStringLiteral("Move View Isometric to Details")));

    // ---- Exports: the PDF has a page per sheet; DXF the sheet shown, or every sheet to its own file ----
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QSignalSpy finished(drawings, &DrawingModel::exportFinished);
    const QString pdf = dir.filePath(QStringLiteral("two.pdf"));
    REQUIRE(drawings->exportPdf(pdf));
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 1; }, kTimeoutMs));
    CHECK(finished.at(0).at(0).toBool());
    CHECK(pdfPages(readFile(pdf)) == 2);
    const QString one = dir.filePath(QStringLiteral("shown.dxf"));
    REQUIRE(drawings->exportDxf(one, false));
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 2; }, kTimeoutMs));
    CHECK(readFile(one).contains("ENTITIES"));
    const QString all = dir.filePath(QStringLiteral("all.dxf"));
    const QStringList files = drawings->dxfSheetPaths(all);
    REQUIRE(files.size() == 2);
    CHECK(files[0].endsWith(QStringLiteral("all-Sheet1.dxf")));
    REQUIRE(drawings->exportDxf(all, true));
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 3; }, kTimeoutMs));
    CHECK(finished.at(2).at(0).toBool());
    CHECK_FALSE(QFile::exists(all));
    const QByteArray first = readFile(files[0]), second = readFile(files[1]);
    CHECK(first.contains("ENTITIES"));
    CHECK(second.contains("ENTITIES"));
    CHECK(first.contains("SECTION A-A")); // the first sheet's section label
    CHECK_FALSE(second.contains("SECTION A-A"));
    CHECK(second == readFile(one)); // the sheet shown is the second

    // ---- The second sheet deleted with its views; Undo brings it back ----
    REQUIRE(drawings->removeSheet(1));
    REQUIRE(QTest::qWaitFor([&] { return drawings->sheetCount() == 1 && drawings->sheetIndex() == 0 && idle(); },
                            kTimeoutMs));
    CHECK(undoIs(QStringLiteral("Delete Details")));
    CHECK_FALSE(drawings->removeSheet(0)); // the last one stays
    REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.undo")));
    REQUIRE(QTest::qWaitFor([&] { return drawings->sheetCount() == 2 && idle(); }, kTimeoutMs));

    for (const QString& warning : w.host->warnings())
        UNSCOPED_INFO(warning.toStdString());
    CHECK(w.host->warnings().isEmpty());
}

TEST_CASE("the title block: fields and revisions edited in its panel, on the sheet and in the PDF and DXF; another "
          "template; a template saved to a library folder, edited by hand and used; a bad file refused",
          "[drawing][titleblock]")
{
    Window w;
    makePart(w);
    // A library folder RayCAD can write to, after the built-in library.
    QTemporaryDir libraryDir;
    REQUIRE(libraryDir.isValid());
    lib::LibraryStack* stack = w.host->app()->libraries();
    REQUIRE(stack != nullptr);
    {
        std::vector<std::string> dirs;
        std::size_t readOnly = 0;
        for (const lib::LibraryStack::RootInfo& r : stack->roots()) {
            if (r.open && !r.writable && dirs.size() == readOnly) {
                dirs.push_back(r.dir);
                ++readOnly;
            }
        }
        dirs.push_back(QDir::toNativeSeparators(libraryDir.path()).toStdString());
        stack->setRoots(dirs, readOnly);
    }
    auto* drawings = w.singleton<DrawingModel>("Drawings");
    auto* session = w.host->session();
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.new")));
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 4); }, kTimeoutMs));
    auto* sheet = qobject_cast<ui::SheetItem*>(w.find(QStringLiteral("drawingSheet")));
    REQUIRE(sheet != nullptr);
    REQUIRE(QTest::qWaitFor([&] { return sheet->width() > 100 && sheet->zoom() > 0.5; }, 5000));
    QTest::qWait(200);
    const auto idle = [&] {
        return viewsReady(drawings, 4) && w.settled();
    };
    const auto undoIs = [&](const QString& label) {
        return QTest::qWaitFor([&] { return session->undoText() == label; }, 5000);
    };
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QSignalSpy finished(drawings, &DrawingModel::exportFinished);
    const QString barePdf = dir.filePath(QStringLiteral("bare.pdf"));
    REQUIRE(drawings->exportPdf(barePdf));
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 1; }, kTimeoutMs));
    const int bareTexts = pdfTextObjects(barePdf);
    CHECK(bareTexts > 10);

    // ---- A double-click on the part number's cell opens the title block panel there ----
    const drawing::PlacedTitleCell* cell = nullptr;
    for (const drawing::PlacedTitleCell& c : drawings->graphics()->titleCells) {
        if (c.field == "partNumber")
            cell = &c;
    }
    REQUIRE(cell != nullptr);
    const QPoint at = screen(sheet, {(cell->box.min.x + cell->box.max.x) / 2, (cell->box.min.y + cell->box.max.y) / 2});
    REQUIRE(ray::test::focusWindow(w.window()));
    QTest::mouseDClick(w.window(), Qt::LeftButton, Qt::NoModifier, at);
    REQUIRE(QTest::qWaitFor(
        [&] {
            QQuickItem* panel = w.find(QStringLiteral("drawingTitlePanel"));
            QQuickItem* field = w.find(QStringLiteral("drawingTitleField.partNumber"));
            return panel != nullptr && panel->isVisible() && field != nullptr && field->hasActiveFocus();
        },
        5000));
    // An inch document's drawing has RayCAD's ANSI style template (13 cells' fields, 5 notes). Every field it shows
    // is in the panel; the automatic ones say what they show.
    REQUIRE(drawings->drawing()->titleBlock);
    CHECK(drawings->drawing()->titleBlock->id == "raycad-ansi");
    const QVariantList fields = drawings->titleFields();
    CHECK(fields.size() == 18);
    int automatic = 0;
    for (const QVariant& v : fields) {
        const QVariantMap f = v.toMap();
        const QString key = f.value(QStringLiteral("key")).toString();
        if (key == QStringLiteral("sheet")) {
            CHECK(f.value(QStringLiteral("automatic")).toString() == QStringLiteral("1 of 1"));
            ++automatic;
        }
        if (key == QStringLiteral("unitsNote")) {
            CHECK(f.value(QStringLiteral("automatic")).toString() == QStringLiteral("DIMENSIONS IN INCHES"));
            ++automatic;
        }
    }
    CHECK(automatic == 2);

    // ---- Fields typed in the panel, one right after the other: both land, each its own undo step ----
    typeInto(w, QStringLiteral("drawingTitleField.company"), QStringLiteral("Example Works"), Qt::Key_Tab);
    typeInto(w, QStringLiteral("drawingTitleField.material"), QStringLiteral("6061-T6"), Qt::Key_Return);
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::Drawing* d = drawings->drawing();
            return d != nullptr && d->fields.count("company") && d->fields.at("company") == "Example Works" &&
                   d->fields.count("material") && d->fields.at("material") == "6061-T6" && idle() &&
                   sheetShows(drawings, "Example Works") && sheetShows(drawings, "6061-T6");
        },
        kTimeoutMs));
    CHECK(undoIs(QStringLiteral("Edit Title Block Material")));

    // ---- A revision row added and described ----
    QMetaObject::invokeMethod(w.find(QStringLiteral("drawingRevisionAdd")), "click");
    REQUIRE(QTest::qWaitFor([&] { return drawings->revisions().size() == 1 && idle(); }, kTimeoutMs));
    CHECK(drawings->revisions()[0].toMap().value(QStringLiteral("rev")).toString() == QStringLiteral("A"));
    CHECK(undoIs(QStringLiteral("Add Revision A")));
    typeInto(w, QStringLiteral("drawingRevision.0.description"), QStringLiteral("First issue"), Qt::Key_Return);
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::Drawing* d = drawings->drawing();
            return d != nullptr && d->revisions.size() == 1 && d->revisions[0].description == "First issue" && idle() &&
                   sheetShows(drawings, "First issue");
        },
        kTimeoutMs));
    CHECK(undoIs(QStringLiteral("Edit Revision A")));
    CHECK(sheetShows(drawings, "DESCRIPTION")); // the table's header, in the top-right corner
    QTest::qWait(200);
    QDir().mkpath(QStringLiteral(RAY_SHOTS_DIR));
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_titleblock.png"));

    // ---- Exports: the fields and the revision in the DXF's TEXT layer, more text in the PDF ----
    const QString pdf = dir.filePath(QStringLiteral("titled.pdf"));
    const QString dxf = dir.filePath(QStringLiteral("titled.dxf"));
    REQUIRE(drawings->exportPdf(pdf));
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 2; }, kTimeoutMs));
    REQUIRE(drawings->exportDxf(dxf));
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 3; }, kTimeoutMs));
    CHECK(pdfTextObjects(pdf) > bareTexts);
    const QStringList titleTexts = dxfTexts(readFile(dxf), QStringLiteral("TEXT"));
    INFO(titleTexts.join(QStringLiteral(" | ")).toStdString());
    CHECK(titleTexts.contains(QStringLiteral("Example Works")));
    CHECK(titleTexts.contains(QStringLiteral("6061-T6")));
    CHECK(titleTexts.contains(QStringLiteral("First issue")));
    CHECK(titleTexts.contains(QStringLiteral("APPROVED")));
    CHECK(titleTexts.contains(QStringLiteral("UNLESS OTHERWISE SPECIFIED:")));

    // ---- Undo the description, redo it ----
    REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.undo")));
    REQUIRE(QTest::qWaitFor(
        [&] { return drawings->drawing()->revisions[0].description.empty() && !sheetShows(drawings, "First issue"); },
        kTimeoutMs));
    REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.redo")));
    REQUIRE(QTest::qWaitFor([&] { return sheetShows(drawings, "First issue") && idle(); }, kTimeoutMs));

    // ---- Another template: RayCAD's default (metric, ISO style) one; the fields and revision carry over ----
    REQUIRE(QTest::qWaitFor(
        [&] { return !drawings->titleTemplatesLoading() && drawings->titleTemplates().size() >= 2; }, kTimeoutMs));
    const QString metric = templateKey(drawings, QStringLiteral("raycad-metric"));
    REQUIRE_FALSE(metric.isEmpty());
    REQUIRE(drawings->useTitleTemplate(metric, false));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::Drawing* d = drawings->drawing();
            return !d->titleBlock && sheetShows(drawings, "Part number") && sheetShows(drawings, "Description") &&
                   !sheetShows(drawings, "REVISIONS") && sheetShows(drawings, "Example Works") &&
                   sheetShows(drawings, "First issue") && idle();
        },
        kTimeoutMs));
    CHECK(undoIs(QStringLiteral("Title Block RayCAD metric (ISO style)")));
    CHECK(drawings->titleFields().size() == 12);

    // ---- Saved to the library folder as a file ----
    QQuickItem* name = w.find(QStringLiteral("drawingTitleSaveName"));
    REQUIRE(name != nullptr);
    name->setProperty("text", QStringLiteral("Shop B"));
    const QString saved = QDir(libraryDir.path()).filePath(QStringLiteral("titleblocks/shop-b.titleblock.json"));
    CHECK(QDir::cleanPath(drawings->titleTemplatePath(
              QStringLiteral("Shop B"), static_cast<int>(stack->roots().size()) - 1)) == QDir::cleanPath(saved));
    QMetaObject::invokeMethod(w.find(QStringLiteral("drawingTitleSave")), "click");
    REQUIRE(QTest::qWaitFor([&] { return QFileInfo::exists(saved); }, 5000));
    {
        const QByteArray bytes = readFile(saved);
        auto t = drawing::titleTemplateFromJson(std::string_view(bytes.constData(), bytes.size()));
        REQUIRE(t);
        CHECK(t->id == "shop-b");
        CHECK(t->name == "Shop B");
        CHECK(t->cells == drawing::defaultTitleTemplate().cells);
    }
    // The button now offers to replace it.
    REQUIRE(QTest::qWaitFor(
        [&] {
            return w.find(QStringLiteral("drawingTitleSave"))->property("text").toString() ==
                   QStringLiteral("Replace in library");
        },
        5000));

    // ---- A shop edits the file by hand; read back and used ----
    {
        QByteArray bytes = readFile(saved);
        bytes.replace("\"Description\"", "\"Changes\"");
        QFile f(saved);
        REQUIRE(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(bytes);
    }
    drawings->refreshTitleTemplates();
    REQUIRE(QTest::qWaitFor(
        [&] {
            return !drawings->titleTemplatesLoading() && !templateKey(drawings, QStringLiteral("shop-b")).isEmpty();
        },
        kTimeoutMs));
    REQUIRE(drawings->useTitleTemplate(templateKey(drawings, QStringLiteral("shop-b")), false));
    REQUIRE(QTest::qWaitFor(
        [&] { return sheetShows(drawings, "Changes") && !sheetShows(drawings, "Description") && idle(); }, kTimeoutMs));
    CHECK(undoIs(QStringLiteral("Title Block Shop B")));

    // ---- A bad file: refused with what is wrong; the drawing keeps its own copy ----
    {
        QFile f(QDir(libraryDir.path()).filePath(QStringLiteral("titleblocks/broken.titleblock.json")));
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write(R"({"schema":1,"id":"broken","name":"Broken","block":{"width":100,"height":20,"cells":[)"
                R"({"x":0,"y":0,"width":50,"height":10,"lable":"Title"}]}})");
    }
    drawings->refreshTitleTemplates();
    QString broken;
    REQUIRE(QTest::qWaitFor(
        [&] {
            if (drawings->titleTemplatesLoading())
                return false;
            for (const QVariant& v : drawings->titleTemplates()) {
                const QVariantMap e = v.toMap();
                if (e.value(QStringLiteral("id")).toString() == QStringLiteral("broken"))
                    broken = e.value(QStringLiteral("key")).toString();
            }
            return !broken.isEmpty();
        },
        kTimeoutMs));
    CHECK_FALSE(drawings->useTitleTemplate(broken, false));
    CHECK(drawings->titleTemplateError().contains(QStringLiteral("'lable' is not a key")));
    CHECK(drawings->titleTemplateError().contains(QStringLiteral("broken.titleblock.json")));
    REQUIRE(QTest::qWaitFor([&] { return w.find(QStringLiteral("drawingTitleTemplateError"))->isVisible(); }, 5000));
    QTest::qWait(300);
    CHECK(drawings->drawing()->titleBlock->id == "shop-b");
    CHECK(sheetShows(drawings, "Changes"));
    QTest::qWait(200);
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_titleblock_metric.png"));

    // ---- Undo: back to RayCAD's default template (not stored in the drawing) ----
    REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.undo")));
    REQUIRE(QTest::qWaitFor([&] { return sheetShows(drawings, "Description") && idle(); }, kTimeoutMs));
    CHECK_FALSE(drawings->drawing()->titleBlock);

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
