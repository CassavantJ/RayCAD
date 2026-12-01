// The NC program viewer (feature gap 9; NcProgram, src/ui/cam/nc_program.h) on the real Qt Quick window with the real
// application session and no document:
//   - an outside program opened: read on the job system, its backplot in the view, the editor holding the text, the
//     notice shown; a line highlights its move; the timeline draws up to a move
//   - an edit marks it modified and is read again; Save As writes the text as edited with the file's own line endings
//     and encoding; close takes the backplot away
//   - [nc5mb] a 5 MB program: how long the UI thread is held while it opens and is read (printed; the budget it is
//     held to is in the test)
#include "app_context.h"
#include "app_host.h"
#include "app_options.h"
#include "cam/nc_program.h"
#include "scene_controller.h"
#include "selection_model.h"
#include "viewport_item.h"

#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtCore/QTimer>
#include <QtGui/QGuiApplication>
#include <QtQml/QQmlApplicationEngine>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>
#include <QtTest/QTest>

#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <iostream>
#include <memory>

using namespace ray;
using ray::ui::AppHost;
using ray::ui::AppOptions;
using ray::ui::NcProgramModel;

namespace {

constexpr int kTimeoutMs = 60000;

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
        REQUIRE(host->viewport() != nullptr);
        REQUIRE(host->startSession(userData.path().toStdString()));
        host->viewport()->setAnimationsEnabled(false);
    }
    template <class T>
    T* singleton(const char* name) const
    {
        auto* s = host->engine()->singletonInstance<T*>(QStringLiteral("RayCad.Ui"), QString::fromLatin1(name));
        REQUIRE(s != nullptr);
        return s;
    }
    NcProgramModel* nc() const { return singleton<NcProgramModel>("NcProgram"); }
    QQuickItem* find(const QString& objectName) const { return findItem(host->window()->contentItem(), objectName); }
    static QQuickItem* findItem(QQuickItem* item, const QString& objectName)
    {
        if (item->objectName() == objectName)
            return item;
        for (QQuickItem* child : item->childItems())
            if (QQuickItem* found = findItem(child, objectName))
                return found;
        return nullptr;
    }
    bool waitRead() const
    {
        return QTest::qWaitFor([&] { return nc()->hasReading() && !nc()->busy(); }, kTimeoutMs);
    }
};

QString writeFile(const QTemporaryDir& dir, const QString& name, const QByteArray& bytes)
{
    const QString path = dir.filePath(name);
    QFile f(path);
    REQUIRE(f.open(QIODevice::WriteOnly));
    REQUIRE(f.write(bytes) == bytes.size());
    return path;
}

QByteArray readFile(const QString& path)
{
    QFile f(path);
    REQUIRE(f.open(QIODevice::ReadOnly));
    return f.readAll();
}

} // namespace

TEST_CASE("an outside NC program: read, backplot, linked lines, edit and save as written", "[nc]")
{
    Window w;
    NcProgramModel* nc = w.nc();
    QTemporaryDir dir;
    const QByteArray program = "%\r\nO1000 (OUTSIDE)\r\nG20\r\nG17 G90 G54\r\nT1 M6\r\nS1000 M3\r\nG0 X1. Y1.\r\n"
                               "G43 H1 Z1.\r\nG1 Z-0.1 F10.\r\nX2.\r\nG2 X3. Y2. I0. J1.\r\nG12 I0.5\r\nM30\r\n%\r\n";
    const QString path = writeFile(dir, QStringLiteral("outside.nc"), program);
    REQUIRE(nc->openFile(path));
    REQUIRE(w.waitRead());
    CHECK(nc->editable());
    CHECK(nc->isOpen());
    CHECK(nc->fileName() == QStringLiteral("outside.nc"));
    CHECK(nc->formatText() == QStringLiteral("UTF-8, CRLF"));
    CHECK(nc->moveCount() == 5);
    CHECK(nc->errorCount() >= 1); // G12 is not read
    CHECK(nc->unrecognisedCount() == 1);
    REQUIRE(nc->backplotItem().has_value());
    QQuickItem* editor = w.find(QStringLiteral("ncEditor"));
    REQUIRE(editor != nullptr);
    CHECK(editor->isVisible());
    CHECK(editor->property("text").toString() == QString::fromLatin1(program).replace(QStringLiteral("\r\n"), "\n"));
    QQuickItem* notice = w.find(QStringLiteral("ncNotice"));
    REQUIRE(notice != nullptr);
    CHECK(notice->isVisible());
    // No document is open, and the start screen gives way to the viewer.
    QQuickItem* start = w.find(QStringLiteral("startScreen"));
    CHECK((start == nullptr || !start->isVisible()));

    // A line highlights its move (line 10, 0-based 9: "X2."): the 4th move.
    auto* selection = w.singleton<ui::SelectionModel>("Selection");
    nc->selectLine(9);
    REQUIRE(selection->pathHighlight().has_value());
    CHECK(selection->pathHighlight()->item == *nc->backplotItem());
    CHECK(selection->pathHighlight()->moveIndex == 3);
    CHECK(nc->lineInfo().contains(QStringLiteral("move 4 of 5")));
    // The timeline: up to move 2, whose line is "G43 H1 Z1." (line 7).
    nc->setCurrentMove(1);
    CHECK(nc->currentMove() == 1);
    CHECK(nc->currentLine() == 7);
    nc->setCurrentMove(-1);

    // An edit: modified, read again; Save As writes it with CRLF, as the file had.
    const QString edited =
        editor->property("text").toString().replace(QStringLiteral("M30"), QStringLiteral("G0 Z1.\nM30"));
    editor->setProperty("text", edited);
    REQUIRE(QTest::qWaitFor([&] { return nc->modified(); }, 5000));
    REQUIRE(QTest::qWaitFor([&] { return nc->moveCount() == 6 && !nc->busy(); }, kTimeoutMs));
    const QString copy = dir.filePath(QStringLiteral("copy.nc"));
    REQUIRE(nc->saveAs(copy));
    CHECK_FALSE(nc->modified());
    QByteArray expected = program;
    expected.replace("M30\r\n", "G0 Z1.\r\nM30\r\n");
    CHECK(readFile(copy) == expected);
    CHECK(readFile(path) == program); // the original is untouched

    nc->close();
    CHECK_FALSE(nc->isOpen());
    CHECK_FALSE(nc->backplotItem().has_value());
    CHECK_FALSE(selection->pathHighlight().has_value());
}

TEST_CASE("an edit saved from the viewer keeps no-break spaces", "[nc]")
{
    Window w;
    NcProgramModel* nc = w.nc();
    QTemporaryDir dir;
    // A no-break space (U+00A0) in a comment, and one between words of a block.
    const QByteArray program = "%\nO1001 (PART\xC2\xA0"
                               "A)\nG0 X1.\xC2\xA0Y1.\nM30\n%\n";
    const QString path = writeFile(dir, QStringLiteral("nbsp.nc"), program);
    REQUIRE(nc->openFile(path));
    REQUIRE(w.waitRead());
    REQUIRE(nc->editable());
    QQuickItem* editor = w.find(QStringLiteral("ncEditor"));
    REQUIRE(editor != nullptr);
    // A line typed in before M30 (line 3), through the editor as a person would.
    const int at = nc->positionOfLine(3);
    REQUIRE(at > 0);
    REQUIRE(QMetaObject::invokeMethod(editor, "insert", Q_ARG(int, at), Q_ARG(QString, QStringLiteral("G0 Z1.\n"))));
    REQUIRE(QTest::qWaitFor([&] { return nc->modified(); }, 5000));
    const QString copy = dir.filePath(QStringLiteral("copy.nc"));
    REQUIRE(nc->saveAs(copy));
    QByteArray expected = program;
    expected.replace("M30\n", "G0 Z1.\nM30\n");
    CHECK(readFile(copy) == expected);
    nc->close();
}

TEST_CASE("a 5 MB program: the UI thread while it opens and is read", "[nc5mb]")
{
    Window w;
    NcProgramModel* nc = w.nc();
    QTemporaryDir dir;
    QByteArray big = "G21 G90 G17\r\nG0 X0. Y0. Z5.\r\nS8000 M3\r\nG1 Z-1. F500.\r\n";
    for (int i = 0; big.size() < 5 * 1024 * 1024; ++i)
        big += "X" + QByteArray::number(i % 200) + ".123 Y" + QByteArray::number((i * 7) % 150) + ".456\r\n";
    big += "M30\r\n";
    const QString path = writeFile(dir, QStringLiteral("big.nc"), big);
    // The longest time the UI thread does not come back to the event loop, measured by a 5 ms timer.
    QElapsedTimer clock;
    clock.start();
    qint64 last = 0, worst = 0;
    QTimer probe;
    probe.setInterval(5);
    QObject::connect(&probe, &QTimer::timeout, [&] {
        const qint64 now = clock.elapsed();
        worst = std::max(worst, now - last);
        last = now;
    });
    probe.start();
    QTest::qWait(50);
    worst = 0;
    last = clock.elapsed();
    QElapsedTimer open;
    open.start();
    REQUIRE(nc->openFile(path));
    const qint64 openMs = open.elapsed();
    REQUIRE(w.waitRead());
    const qint64 readMs = open.elapsed();
    // It opens read-only in the line list; the lines are there at once.
    CHECK_FALSE(nc->editable());
    CHECK(nc->lineCount() > 200000);
    QQuickItem* list = w.find(QStringLiteral("ncLines"));
    REQUIRE(list != nullptr);
    CHECK(list->isVisible());
    nc->setCurrentMove(150000); // the list follows the timeline
    QTest::qWait(200);
    const qint64 loadedMs = open.elapsed();
    const qint64 worstOpen = worst;
    // Into the editor when asked (a stall, said in the button's tooltip), then one keystroke and its re-read.
    QElapsedTimer toEditor;
    toEditor.start();
    nc->editLarge();
    const qint64 editLargeMs = toEditor.elapsed();
    CHECK(nc->editable());
    QQuickItem* editor = w.find(QStringLiteral("ncEditor"));
    REQUIRE(editor != nullptr);
    worst = 0;
    last = clock.elapsed();
    QElapsedTimer edit;
    edit.start();
    QMetaObject::invokeMethod(editor, "insert", Q_ARG(int, editor->property("length").toInt()),
                              Q_ARG(QString, "G0 Z5.\n"));
    REQUIRE(QTest::qWaitFor([&] { return nc->modified(); }, 10000));
    REQUIRE(QTest::qWaitFor([&] { return !nc->busy() && nc->hasReading(); }, kTimeoutMs));
    QTest::qWait(200);
    const qint64 editMs = edit.elapsed();
    probe.stop();
    std::cout << "5 MB program (" << big.size() << " bytes, " << nc->moveCount() << " moves): openFile " << openMs
              << " ms on the UI thread, read and drawn after " << readMs << " ms, settled after " << loadedMs
              << " ms, editLarge " << editLargeMs << " ms, longest UI-thread stall while opening " << worstOpen
              << " ms; after one edit: longest stall " << worst << " ms, re-read after " << editMs << " ms\n";
    CHECK(nc->moveCount() > 100000);
    // Budgets: opening a 5 MB file may hold the UI for a moment (the editor lays out the text) but not for seconds,
    // and an edit must not stall it beyond a few frames.
    CHECK(worstOpen < 300);
    CHECK(editor->property("length").toInt() > 4900000); // characters, CRLF read as one
    CHECK(worst < 250);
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
