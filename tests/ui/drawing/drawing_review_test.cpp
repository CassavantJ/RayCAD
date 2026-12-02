// A drawing dimension's reference in the reference review panel, driven in the window (model/directedit_review.h,
// qml/panels/ReferenceReview.qml; api/references.cpp lists drawing annotations' references; DISPLAY1 only):
//   - a length dimension placed with the mouse on the front view's top edge (the edge snapped, the text above);
//   - its stored reference made one this build never issued (its names changed, as a reference from before a rename
//     would be): the edge is found again by its pick-time evidence, Repaired, and the dimension is drawn broken
//     ("Repaired, not confirmed") until the user confirms it;
//   - the drawing closed by mouse (the panel is not shown over a drawing); the status bar's badge opens the review
//     panel; the drawing's reference is listed under its drawing; its row clicked, Confirm clicked: one undo step; the
//     row goes; opened again, the dimension measures the edge;
//   - undone: Repaired again; Re-pick clicked, the edge picked in the view (the selection, as the view's click makes
//     it), Use clicked: the reference replaced (one step), the dimension measures again.
// Screenshots: build/shots/drawing_review_*.png.
#include "drawing_window.h"

#include "model/directedit_review.h"
#include "selection_model.h"

#include <ray/kernel.h>

#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace ray;
using namespace ray::drawtest;
using ray::ui::DrawingModel;
using ray::ui::ReferenceReviewModel;

namespace {

bool near3(Vec3 a, Vec3 b)
{
    return std::abs(a.x - b.x) < 1e-6 && std::abs(a.y - b.y) < 1e-6 && std::abs(a.z - b.z) < 1e-6;
}

// The review's row of the dimension's reference (-1 none).
int annotationRow(ReferenceReviewModel* review, const drawing::AnnotationId& id)
{
    for (int i = 0; i < review->rows().size(); ++i) {
        const api::references::Reference* r = review->referenceAt(i);
        if (r != nullptr && r->owner == api::references::Owner::Annotation && r->ownerId == id.value.toString())
            return i;
    }
    return -1;
}

const drawing::Annotation* storedAnnotation(const DrawingModel* m, const drawing::DrawingId& drawing,
                                            const drawing::AnnotationId& id, const Window& w)
{
    const doc::DocStatePtr s = w.host->app()->active()->document->state();
    if (!s->drawings)
        return nullptr;
    const drawing::Drawing* d = s->drawings->find(drawing);
    if (d == nullptr)
        return nullptr;
    for (const drawing::Sheet& sheet : d->sheets) {
        if (const drawing::Annotation* a = drawing::findAnnotation(sheet, id))
            return a;
    }
    (void)m;
    return nullptr;
}

} // namespace

TEST_CASE("a drawing dimension's repaired reference confirmed in the review panel by mouse, then re-picked",
          "[drawing][review]")
{
    Window w;
    makePart(w);
    auto* drawings = w.singleton<DrawingModel>("Drawings");
    auto* review = w.singleton<ReferenceReviewModel>("References");
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.new")));
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 4); }, kTimeoutMs));
    auto* sheet = qobject_cast<ui::SheetItem*>(w.find(QStringLiteral("drawingSheet")));
    REQUIRE(sheet != nullptr);
    REQUIRE(QTest::qWaitFor([&] { return sheet->width() > 100 && sheet->zoom() > 0.5; }, 5000));
    REQUIRE(ray::test::focusWindow(w.window()));
    const drawing::DrawingId drawingId{Uuid::fromString(drawings->drawingId().toStdString())};
    const auto idle = [&] {
        return !drawings->toolBusy() && !drawings->busy();
    };
    const auto hover = [&](Vec2 p) {
        QTest::mouseMove(w.window(), screen(sheet, p));
        QTest::qWait(30);
    };
    const auto click = [&](Vec2 p) {
        QTest::mouseClick(w.window(), Qt::LeftButton, Qt::NoModifier, screen(sheet, p));
        REQUIRE(QTest::qWaitFor(idle, kTimeoutMs));
    };
    const auto len = [&](double mm) {
        const drawing::Drawing* d = drawings->drawing();
        return QString::fromStdString(drawing::formatLength(mm, d->style, d->units));
    };
    QDir().mkpath(QStringLiteral(RAY_SHOTS_DIR));

    // ---- A length dimension of the front view's top edge, by mouse ----
    const drawing::PlacedView* front = placed(drawings, "Front");
    REQUIRE(front != nullptr);
    const Vec2 onEdge = onSheet(*front, {12, 10});
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.tool.smart")));
    hover(onEdge);
    REQUIRE(QTest::qWaitFor(
        [&] { return drawings->snap() && drawings->snap()->shape == api::drawing::PickCandidate::Shape::Line; },
        10000));
    click(onEdge);
    click({onSheet(*front, {20, 10}).x, onEdge.y + 12});
    REQUIRE(QTest::qWaitFor(
        [&] {
            const auto all = sheetAnnotations(drawings);
            if (all.size() != 1 || !idle())
                return false;
            const drawing::PlacedAnnotation* p = placedAnnotation(drawings, all.back().id);
            return p != nullptr && p->status == drawing::AnnotationStatus::Ok;
        },
        kTimeoutMs));
    drawings->cancelTool();
    drawings->cancelTool();
    drawing::Annotation dim = sheetAnnotations(drawings).back();
    REQUIRE(dim.refs.size() == 1);
    REQUIRE(dim.refs[0].topo);
    CHECK(texts(drawings, dim.id).contains(len(40)));

    // ---- Its reference made one this build never issued: Repaired, the dimension broken until confirmed ----
    for (Hash256& n : dim.refs[0].topo->names)
        n.bytes[0] ^= 0x5a;
    for (Hash256& f : dim.refs[0].topo->families)
        f.bytes[0] ^= 0x5a;
    const std::vector<Hash256> mangled = dim.refs[0].topo->names;
    {
        const doc::Command edit = api::drawing::annotationEditCommand(drawingId, dim, "Edit Dimension");
        w.invoke(edit.name, edit.argsJson);
    }
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::PlacedAnnotation* p = placedAnnotation(drawings, dim.id);
            return idle() && p != nullptr && p->status == drawing::AnnotationStatus::Broken;
        },
        kTimeoutMs));
    {
        const drawing::PlacedAnnotation* p = placedAnnotation(drawings, dim.id);
        INFO(p->reason);
        CHECK(p->reason.find("Repaired, not confirmed") != std::string::npos);
    }

    // ---- The drawing closed by mouse; the badge opens the review; the row confirmed by mouse ----
    const auto openReview = [&] {
        clickItem(w, QStringLiteral("drawingClose"));
        REQUIRE(QTest::qWaitFor([&] { return !drawings->isOpen(); }, 10000));
        REQUIRE(QTest::qWaitFor([&] { return !review->busy() && annotationRow(review, dim.id) >= 0; }, kTimeoutMs));
        QTest::qWait(200);
        if (!review->shown())
            clickItem(w, QStringLiteral("referenceBadge"));
        if (!QTest::qWaitFor([&] { return review->shown(); }, 5000)) {
            w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_review_failed.png"));
            QQuickItem* badge = w.find(QStringLiteral("referenceBadge"));
            UNSCOPED_INFO("badge " << (badge ? badge->property("text").toString().toStdString() : "none") << " at "
                                   << (badge ? centreOf(badge).x() : -1) << ", " << (badge ? centreOf(badge).y() : -1));
        }
        REQUIRE(review->shown());
        shownItem(w, QStringLiteral("referenceReview"));
    };
    openReview();
    int row = annotationRow(review, dim.id);
    REQUIRE(row >= 0);
    {
        const api::references::Reference* r = review->referenceAt(row);
        CHECK(r->state == naming::ResolveState::Repaired);
        CHECK(r->drawingId == drawingId.value.toString());
        const QVariantMap m = review->rows().at(row).toMap();
        CHECK(m.value(QStringLiteral("canConfirm")).toBool());
        REQUIRE_FALSE(r->drawingName.empty());
        // Under its drawing: the group row above it names the drawing.
        int group = row - 1;
        while (group >= 0 &&
               review->rows().at(group).toMap().value(QStringLiteral("kind")).toString() != QStringLiteral("group"))
            --group;
        REQUIRE(group >= 0);
        const QString title = review->rows().at(group).toMap().value(QStringLiteral("title")).toString();
        INFO("group: " << title.toStdString()
                       << "; place: " << m.value(QStringLiteral("place")).toString().toStdString());
        CHECK(title.contains(QString::fromStdString(r->drawingName)));
    }
    clickItem(w, QStringLiteral("referenceRow.%1").arg(row));
    REQUIRE(QTest::qWaitFor([&] { return review->current() == row; }, 5000));
    QTest::qWait(200);
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_review_listed.png"));
    const std::size_t undoBefore = w.host->app()->active()->document->undoCount();
    clickItem(w, QStringLiteral("referenceConfirm.%1").arg(row));
    REQUIRE(
        QTest::qWaitFor([&] { return w.host->app()->active()->document->undoCount() == undoBefore + 1; }, kTimeoutMs));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::Annotation* a = storedAnnotation(drawings, drawingId, dim.id, w);
            return a != nullptr && a->refs[0].topo->repairConfirmed;
        },
        kTimeoutMs));
    CHECK(storedAnnotation(drawings, drawingId, dim.id, w)->refs[0].topo->names == mangled); // the same, confirmed
    REQUIRE(QTest::qWaitFor([&] { return !review->busy() && annotationRow(review, dim.id) < 0; }, kTimeoutMs));
    // Opened again: it measures the edge.
    REQUIRE(drawings->openDrawing(QString::fromStdString(drawingId.value.toString())));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::PlacedAnnotation* p = placedAnnotation(drawings, dim.id);
            return viewsReady(drawings, 4) && p != nullptr && p->status == drawing::AnnotationStatus::Ok;
        },
        kTimeoutMs));
    CHECK(texts(drawings, dim.id).contains(len(40)));

    // ---- Undone: Repaired again; Re-pick, the edge picked in the view, Use ----
    REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.undo")));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::Annotation* a = storedAnnotation(drawings, drawingId, dim.id, w);
            const drawing::PlacedAnnotation* p = placedAnnotation(drawings, dim.id);
            return a != nullptr && !a->refs[0].topo->repairConfirmed && idle() && p != nullptr &&
                   p->status == drawing::AnnotationStatus::Broken;
        },
        kTimeoutMs));
    openReview();
    // The listing settled (closing the drawing lists again), then the row clicked: its actions show.
    QTest::qWait(300);
    REQUIRE(QTest::qWaitFor([&] { return !review->busy(); }, kTimeoutMs));
    row = annotationRow(review, dim.id);
    REQUIRE(row >= 0);
    if (review->current() != row)
        clickItem(w, QStringLiteral("referenceRow.%1").arg(row));
    REQUIRE(QTest::qWaitFor([&] { return review->current() == row; }, 5000));
    shownItem(w, QStringLiteral("referenceRepick.%1").arg(row));
    QTest::qWait(100);
    clickItem(w, QStringLiteral("referenceRepick.%1").arg(row));
    if (!QTest::qWaitFor([&] { return review->picking(); }, 5000)) {
        w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_review_failed.png"));
        UNSCOPED_INFO("message: " << review->message().toStdString() << "; current " << review->current() << ", row "
                                  << row);
    }
    REQUIRE(review->picking());
    {
        // The front view's top edge in the model: z 10 along x at y 0 (the front) or y 25 (the back): the edge the
        // repair found, as a click on it in the view selects it.
        const doc::BuildResultPtr build = w.host->app()->active()->document->build();
        REQUIRE(build);
        REQUIRE_FALSE(build->bodies.empty());
        const kernel::Shape& shape = build->bodies.begin()->second.shape;
        const naming::Resolved found = [&] {
            const doc::BuiltBody& b = build->bodies.begin()->second;
            auto resolver = naming::makeResolver({naming::ResolverBody{build->bodies.begin()->first, b.map, b.shape}});
            return resolver->resolve(*storedAnnotation(drawings, drawingId, dim.id, w)->refs[0].topo);
        }();
        REQUIRE(found.elements.size() == 1);
        const auto info = kernel::curveInfo(shape, found.elements[0]);
        REQUIRE(info);
        CHECK(std::abs(info->start.z - 10) < 1e-6);
        CHECK(std::abs(info->end.z - 10) < 1e-6);
        CHECK(std::abs(std::abs(info->end.x - info->start.x) - 40) < 1e-6);
        CHECK((near3(info->start, {info->start.x, 0, 10}) || near3(info->start, {info->start.x, 25, 10})));
        const render::ItemId item = w.host->scene()->itemForBody(0);
        REQUIRE(item != 0);
        render::PickHit hit{item, kernel::SubKind::Edge, found.elements[0].index,
                            Vec3{(info->start.x + info->end.x) / 2, (info->start.y + info->end.y) / 2, 10}, 0};
        w.host->selection()->applyBox({hit}, Qt::NoModifier);
    }
    REQUIRE(QTest::qWaitFor([&] { return review->pickCount() == 1; }, 5000));
    QTest::qWait(150);
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_review_repick.png"));
    const std::size_t undoRepick = w.host->app()->active()->document->undoCount();
    clickItem(w, QStringLiteral("referenceUse.%1").arg(row));
    REQUIRE(
        QTest::qWaitFor([&] { return w.host->app()->active()->document->undoCount() == undoRepick + 1; }, kTimeoutMs));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::Annotation* a = storedAnnotation(drawings, drawingId, dim.id, w);
            return a != nullptr && a->refs[0].topo->names != mangled;
        },
        kTimeoutMs));
    CHECK_FALSE(review->picking());
    REQUIRE(QTest::qWaitFor([&] { return !review->busy() && annotationRow(review, dim.id) < 0; }, kTimeoutMs));
    REQUIRE(drawings->openDrawing(QString::fromStdString(drawingId.value.toString())));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::PlacedAnnotation* p = placedAnnotation(drawings, dim.id);
            return viewsReady(drawings, 4) && p != nullptr && p->status == drawing::AnnotationStatus::Ok;
        },
        kTimeoutMs));
    CHECK(texts(drawings, dim.id).contains(len(40)));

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
