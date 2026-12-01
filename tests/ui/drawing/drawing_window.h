// Shared by the drawing window tests (drawing_view_test.cpp, drawing_tools_test.cpp, drawing_sheets_test.cpp): the
// real window with the real session (Window), a part made through the actions (makePart, addHole), and helpers that
// find what the sheet shows, drive it with the mouse and keyboard, and read the exported PDF and DXF.
#pragma once

#include "../window_focus.h"
#include "app_context.h"
#include "app_host.h"
#include "app_options.h"
#include "drawing/drawing_model.h"
#include "drawing/sheet_item.h"
#include "files.h"
#include "palette_commands.h"
#include "scene_controller.h"
#include "session.h"
#include "viewport_item.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QGuiApplication>
#include <QtQml/QQmlApplicationEngine>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>
#include <QtTest/QSignalSpy>
#include <QtTest/QTest>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace ray::drawtest {

using ray::ui::AppHost;
using ray::ui::AppOptions;
using ray::ui::DrawingModel;

inline constexpr int kTimeoutMs = 120000;

struct Window {
    QTemporaryDir cache;
    QTemporaryDir userData;
    std::unique_ptr<AppHost> host;

    Window()
    {
        AppOptions options;
        options.theme = QStringLiteral("dark");
        options.glass = false;
        options.size = QSize(1440, 900);
        host = std::make_unique<AppHost>(options, cache.path());
        REQUIRE(host->optionError().isEmpty());
        REQUIRE(host->load());
        host->show();
        REQUIRE(QTest::qWaitForWindowExposed(host->window()));
        REQUIRE(ray::test::focusWindow(host->window()));
        REQUIRE(host->startSession(userData.path().toStdString()));
        host->files()->setUseNativeDialogs(false);
        host->viewport()->setAnimationsEnabled(false);
    }
    QQuickWindow* window() const { return host->window(); }
    template <class T>
    T* singleton(const char* name) const
    {
        auto* s = host->engine()->singletonInstance<T*>(QStringLiteral("RayCad.Ui"), QString::fromLatin1(name));
        REQUIRE(s != nullptr);
        return s;
    }
    QQuickItem* find(const QString& objectName) const { return findItem(window()->contentItem(), objectName); }
    static QQuickItem* findItem(QQuickItem* item, const QString& objectName)
    {
        if (item->objectName() == objectName)
            return item;
        for (QQuickItem* child : item->childItems())
            if (QQuickItem* found = findItem(child, objectName))
                return found;
        return nullptr;
    }
    bool settled() const
    {
        api::OpenDocument* od = host->app()->active();
        return od != nullptr && !od->document->rebuildPending() && !host->scene()->meshing();
    }
    void invoke(const std::string& action, const std::string& args) const
    {
        JobHandle<api::ActionResult> job = host->app()->actions().invoke(action, args, api::Caller::User);
        REQUIRE(QTest::qWaitFor([&] { return job.done(); }, kTimeoutMs));
        auto r = job.wait();
        if (!r)
            FAIL(action << " failed: " << r.error().message);
    }
};

inline const std::string kSketch = "f0000000-0000-4000-8000-000000000001";
inline const std::string kExtrude = "f0000000-0000-4000-8000-000000000002";

// A 40 x 25 rectangle on XY extruded 10 mm (as the accessibility test makes its part).
inline void makePart(const Window& w)
{
    w.host->files()->newPart();
    REQUIRE(QTest::qWaitFor([&] { return w.host->session()->hasDocument(); }, kTimeoutMs));
    w.invoke(
        "feature.sketch.add",
        R"({"id":")" + kSketch +
            R"(","props":{"plane":{"principal":"xy"},"sketch":{"schema":1,"entities":[)"
            R"({"id":"e0000000-0000-4000-8000-000000000001","type":"point","x":0,"y":0},)"
            R"({"id":"e0000000-0000-4000-8000-000000000002","type":"point","x":40,"y":0},)"
            R"({"id":"e0000000-0000-4000-8000-000000000003","type":"point","x":40,"y":25},)"
            R"({"id":"e0000000-0000-4000-8000-000000000004","type":"point","x":0,"y":25},)"
            R"({"id":"e0000000-0000-4000-8000-000000000005","type":"line","a":"e0000000-0000-4000-8000-000000000001","b":"e0000000-0000-4000-8000-000000000002"},)"
            R"({"id":"e0000000-0000-4000-8000-000000000006","type":"line","a":"e0000000-0000-4000-8000-000000000002","b":"e0000000-0000-4000-8000-000000000003"},)"
            R"({"id":"e0000000-0000-4000-8000-000000000007","type":"line","a":"e0000000-0000-4000-8000-000000000003","b":"e0000000-0000-4000-8000-000000000004"},)"
            R"({"id":"e0000000-0000-4000-8000-000000000008","type":"line","a":"e0000000-0000-4000-8000-000000000004","b":"e0000000-0000-4000-8000-000000000001"})"
            R"(],"constraints":[]}}})");
    w.invoke("feature.extrude.add",
             R"({"id":")" + kExtrude + R"(","props":{"sketch":")" + kSketch +
                 R"(","distance":"10 mm","operation":"new","target":"b0000000-0000-4000-8000-000000000001"}})");
    REQUIRE(QTest::qWaitFor([&] { return w.settled() && w.host->scene()->bodyCount() == 1; }, kTimeoutMs));
}

// Every view made from the model as it is now.
inline bool viewsReady(const DrawingModel* m, int count)
{
    const auto g = m->graphics();
    if (!m->isOpen() || m->busy() || !g || static_cast<int>(g->views.size()) != count || m->staleCount() != 0)
        return false;
    for (const drawing::PlacedView& v : g->views) {
        if (v.stale || v.missing || !v.error.empty())
            return false;
    }
    return true;
}

inline const drawing::PlacedView* placed(const DrawingModel* m, const std::string& name)
{
    const auto g = m->graphics();
    if (!g)
        return nullptr;
    for (const drawing::PlacedView& v : g->views) {
        if (v.name == name)
            return &v;
    }
    return nullptr;
}

inline QByteArray readFile(const QString& path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

inline const std::string kHoleSketch = "f0000000-0000-4000-8000-000000000004";
inline const std::string kHole = "f0000000-0000-4000-8000-000000000005";

// The part with an 8 mm hole through it at the middle (20, 12.5), drilled up from the bottom face's plane so it stays
// through whatever the part's height.
inline void addHole(const Window& w)
{
    w.invoke("feature.sketch.add",
             R"({"id":")" + kHoleSketch +
                 R"(","props":{"plane":{"principal":"xy"},"sketch":{"schema":1,"entities":[{"id":)"
                 R"("e0000000-0000-4000-8000-000000000011","type":"point","x":20,"y":12.5}],"constraints":[]}}})");
    w.invoke("feature.hole.add", R"({"id":")" + kHole + R"(","props":{"sketch":")" + kHoleSketch +
                                     R"(","target":"b0000000-0000-4000-8000-000000000001","kind":"simple",)"
                                     R"("flip":true,"diameter":"8 mm","end":"through"}})");
    REQUIRE(QTest::qWaitFor([&] { return w.settled(); }, kTimeoutMs));
}

// A point of a view (view coordinates, model mm in its frame) on the sheet.
inline Vec2 onSheet(const drawing::PlacedView& v, Vec2 p)
{
    return {v.position.x + v.scale * (p.x - v.anchor.x), v.position.y + v.scale * (p.y - v.anchor.y)};
}

inline QPoint screen(ui::SheetItem* sheet, Vec2 s)
{
    return sheet->mapToScene(sheet->toItem(QPointF(s.x, s.y))).toPoint();
}

inline const drawing::PlacedAnnotation* placedAnnotation(const DrawingModel* m, const drawing::AnnotationId& id)
{
    const auto g = m->graphics();
    if (!g)
        return nullptr;
    for (const drawing::PlacedAnnotation& a : g->annotations) {
        if (a.id == id)
            return &a;
    }
    return nullptr;
}

// The texts an annotation draws on the sheet.
inline QStringList texts(const DrawingModel* m, const drawing::AnnotationId& id, drawing::Pen* pen = nullptr)
{
    QStringList out;
    const auto g = m->graphics();
    if (!g)
        return out;
    for (const drawing::Prim& p : g->prims) {
        if (p.annotation && *p.annotation == id) {
            if (pen != nullptr)
                *pen = p.pen;
            if (p.kind == drawing::Prim::Kind::Text)
                out << QString::fromStdString(p.text);
        }
    }
    return out;
}

// The annotations of the open sheet, in order.
inline std::vector<drawing::Annotation> sheetAnnotations(const DrawingModel* m)
{
    const drawing::Sheet* s = m->sheet();
    return s != nullptr ? s->annotations : std::vector<drawing::Annotation>{};
}

// The PDF's page content, decompressed (drawing_pdf_test.cpp has the why): its text objects counted.
inline QByteArray streamOf(const QByteArray& pdf, int number)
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
    // The stream's /Length (direct, or an object of its own): the data may itself end in '\n' or '\r'.
    const QString dict = QString::fromLatin1(pdf.mid(m.capturedEnd(), at - m.capturedEnd()));
    const QRegularExpressionMatch len =
        QRegularExpression(QStringLiteral("/Length\\s+(\\d+)(\\s+0\\s+R)?")).match(dict);
    if (!len.hasMatch())
        return {};
    qsizetype length = len.captured(1).toLongLong();
    if (!len.captured(2).isEmpty()) {
        const QRegularExpressionMatch obj =
            QRegularExpression(QStringLiteral("(?:^|[\\r\\n])%1 0 obj\\s*(\\d+)").arg(len.captured(1)))
                .match(QString::fromLatin1(pdf));
        if (!obj.hasMatch())
            return {};
        length = obj.captured(1).toLongLong();
    }
    return pdf.mid(at, length);
}

inline QByteArray inflate(const QByteArray& z)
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

inline int pdfTextObjects(const QString& path)
{
    const QByteArray pdf = readFile(path);
    const QRegularExpressionMatch contents =
        QRegularExpression(QStringLiteral("/Contents\\s+(\\d+)\\s+0\\s+R")).match(QString::fromLatin1(pdf));
    if (!contents.hasMatch())
        return -1;
    const QString content = QString::fromLatin1(inflate(streamOf(pdf, contents.captured(1).toInt())));
    return static_cast<int>(content.count(QRegularExpression(QStringLiteral("(^|\\s)BT\\s"))));
}

// The DXF's TEXT entities on a layer: their text.
inline QStringList dxfTexts(const QByteArray& dxf, const QString& layer)
{
    QStringList lines = QString::fromLatin1(dxf).split(QLatin1Char('\n'));
    for (QString& l : lines)
        l = l.trimmed();
    QStringList out;
    for (qsizetype i = 0; i + 1 < lines.size(); i += 2) {
        if (lines[i] != QLatin1String("0") || lines[i + 1] != QLatin1String("TEXT"))
            continue;
        QString onLayer, text;
        for (qsizetype j = i + 2; j + 1 < lines.size() && lines[j] != QLatin1String("0"); j += 2) {
            if (lines[j] == QLatin1String("8"))
                onLayer = lines[j + 1];
            else if (lines[j] == QLatin1String("1"))
                text = lines[j + 1];
        }
        if (onLayer == layer)
            out << text;
    }
    return out;
}

inline const drawing::View* viewNamed(const DrawingModel* m, const std::string& name)
{
    const drawing::Sheet* s = m->sheet();
    if (s == nullptr)
        return nullptr;
    for (const drawing::View& v : s->views) {
        if (v.name == name)
            return &v;
    }
    return nullptr;
}

inline int pdfPages(const QByteArray& pdf)
{
    return static_cast<int>(
        QString::fromLatin1(pdf).count(QRegularExpression(QStringLiteral("/Type\\s*/Page(?![s\\w])"))));
}

inline bool sheetShows(const DrawingModel* m, const std::string& text)
{
    const auto g = m->graphics();
    if (!g)
        return false;
    return std::any_of(g->prims.begin(), g->prims.end(),
                       [&](const drawing::Prim& p) { return p.kind == drawing::Prim::Kind::Text && p.text == text; });
}

inline QString templateKey(const DrawingModel* m, const QString& id)
{
    for (const QVariant& v : m->titleTemplates()) {
        const QVariantMap e = v.toMap();
        if (e.value(QStringLiteral("id")).toString() == id && e.value(QStringLiteral("error")).toString().isEmpty())
            return e.value(QStringLiteral("key")).toString();
    }
    return {};
}

inline void typeInto(const Window& w, const QString& objectName, const QString& text, Qt::Key finish)
{
    QQuickItem* field = nullptr;
    REQUIRE(QTest::qWaitFor([&] { return (field = w.find(objectName)) != nullptr; }, 5000));
    REQUIRE(ray::test::focusWindow(w.window()));
    field->forceActiveFocus(Qt::TabFocusReason);
    REQUIRE(QTest::qWaitFor([&] { return field->hasActiveFocus(); }, 5000));
    QMetaObject::invokeMethod(field, "selectAll");
    for (const QChar c : text)
        QTest::keyClick(w.window(), c.toLatin1());
    QTest::keyClick(w.window(), finish);
}

// ---------- the mouse on the window's controls ----------
// The item named `objectName`, once it is there and shown.
inline QQuickItem* shownItem(const Window& w, const QString& objectName)
{
    QQuickItem* item = nullptr;
    const bool there = QTest::qWaitFor(
        [&] {
            item = w.find(objectName);
            return item != nullptr && item->isVisible() && item->width() > 0;
        },
        5000);
    INFO("item " << objectName.toStdString());
    REQUIRE(there);
    return item;
}
inline QPoint centreOf(QQuickItem* item)
{
    return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
}
// A left click on the middle of the item.
inline void clickItem(const Window& w, QQuickItem* item, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
{
    REQUIRE(ray::test::focusWindow(w.window()));
    QTest::mouseClick(w.window(), Qt::LeftButton, modifiers, centreOf(item));
}
inline void clickItem(const Window& w, const QString& objectName)
{
    clickItem(w, shownItem(w, objectName));
}
// The combo box opened with a click and its row `index` clicked in the list that drops down.
inline void chooseInCombo(const Window& w, const QString& objectName, int index)
{
    QQuickItem* combo = shownItem(w, objectName);
    clickItem(w, combo);
    auto* popup = qvariant_cast<QObject*>(combo->property("popup"));
    REQUIRE(popup != nullptr);
    REQUIRE(QTest::qWaitFor([&] { return popup->property("visible").toBool(); }, 5000));
    auto* list = qvariant_cast<QQuickItem*>(popup->property("contentItem"));
    REQUIRE(list != nullptr);
    QMetaObject::invokeMethod(list, "positionViewAtIndex", Q_ARG(int, index), Q_ARG(int, 3)); // ListView.Contain
    QQuickItem* row = nullptr;
    const bool found = QTest::qWaitFor(
        [&] {
            auto* content = qvariant_cast<QQuickItem*>(list->property("contentItem"));
            if (content == nullptr)
                return false;
            for (QQuickItem* c : content->childItems()) {
                if (c->inherits("QQuickItemDelegate") && c->isVisible() && c->property("index").toInt() == index)
                    row = c;
            }
            return row != nullptr;
        },
        5000);
    INFO("combo " << objectName.toStdString() << " row " << index);
    REQUIRE(found);
    QTest::qWait(150); // the list has dropped down
    QTest::mouseClick(w.window(), Qt::LeftButton, Qt::NoModifier, centreOf(row));
    REQUIRE(QTest::qWaitFor([&] { return !popup->property("visible").toBool(); }, 5000));
}
// Text typed into a field with the mouse and keyboard: a click puts the caret in it, Ctrl+A selects what it holds, the
// keys replace it, then `finish`.
inline void clickAndType(const Window& w, const QString& objectName, const QString& text,
                         Qt::Key finish = Qt::Key_Return)
{
    QQuickItem* field = shownItem(w, objectName);
    QTest::qWait(50); // laid out where it is shown
    clickItem(w, field);
    const bool focused = QTest::qWaitFor([&] { return field->hasActiveFocus(); }, 5000);
    if (!focused) {
        QQuickItem* has = w.window()->activeFocusItem();
        UNSCOPED_INFO("field " << objectName.toStdString() << " at " << centreOf(field).x() << ", "
                               << centreOf(field).y() << " (" << field->width() << " x " << field->height()
                               << "); the focus is on " << (has ? has->objectName().toStdString() : "nothing") << " "
                               << (has ? has->metaObject()->className() : ""));
        w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_focus_failed.png"));
    }
    REQUIRE(focused);
    QTest::keyClick(w.window(), Qt::Key_A, Qt::ControlModifier);
    for (const QChar c : text)
        QTest::keyClick(w.window(), c.toLatin1());
    INFO("field " << objectName.toStdString() << " holds \"" << field->property("text").toString().toStdString()
                  << "\" before " << static_cast<int>(finish));
    CHECK(field->property("text").toString() == text);
    QTest::keyClick(w.window(), finish);
}
// The undo step's name becomes `text` (says what it is when not).
inline bool undoIs(const Window& w, const QString& text)
{
    const bool ok = QTest::qWaitFor([&] { return w.host->session()->undoText() == text; }, 10000);
    if (!ok)
        UNSCOPED_INFO("undo text: " << w.host->session()->undoText().toStdString() << ", wanted "
                                    << text.toStdString());
    return ok;
}
} // namespace ray::drawtest
