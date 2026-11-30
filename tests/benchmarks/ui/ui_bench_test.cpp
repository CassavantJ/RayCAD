// Measurements of PLAN.md section 9 that need the application's window (task T-100). They print one "[perf]" line per
// measurement, as key=value pairs, for tools/perf_pass.py; none asserts a budget (docs/reports/performance.md judges
// them). Each case is meant to run alone in its own process (its peak working set is the process's).
//
//   [hover-latency]  a hover over a face to the first frame that shows its highlight (vsync on: what a user sees)
//   [open-step]      a large STEP file (RAY_PERF_STEP) to the first shaded view and to the end of the refinement to
//                    the tier tolerance; the process's peak working set; the UI-thread watchdog's worst stall
//   [open-raycad]    the benchmark parts' saved documents to the first shaded view and to settled
//   [idle-5s]        frames rendered and swapped over 5 s idle with a part shown and glass panels on
#include "../../ui/scene_graph_probe.h"
#include "../../ui/ui_watchdog.h"
#include "app_host.h"
#include "app_options.h"
#include "files.h"
#include "scene_controller.h"
#include "selection_model.h"
#include "viewport_item.h"

#include <ray_render/viewport.h>

#include <QtCore/QDir>
#include <QtCore/QEventLoop>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QTemporaryDir>
#include <QtCore/QTimer>
#include <QtGui/QGuiApplication>
#include <QtGui/QMouseEvent>
#include <QtGui/QScreen>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>
#include <QtQuick/QSGRendererInterface>
#include <QtTest/QTest>

#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// psapi.h needs windows.h first.
#include <psapi.h>
#endif

using namespace ray;
using ray::ui::AppHost;
using ray::ui::AppOptions;
using ray::ui::SceneController;
using ray::ui::SelectionModel;
using ray::ui::ViewportItem;

namespace {

const QString kBoxHole = QStringLiteral(RAY_KERNEL_TEST_DATA_DIR "/box_hole.step");
const QString kSource = QStringLiteral(RAY_SOURCE_DIR);
constexpr int kOpenTimeoutMs = 600000;

using Clock = std::chrono::steady_clock;
const Clock::time_point kEpoch = Clock::now();
double nowMs()
{
    return std::chrono::duration<double, std::milli>(Clock::now() - kEpoch).count();
}

double peakWorkingSetMb()
{
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc)))
        return double(pmc.PeakWorkingSetSize) / (1024.0 * 1024.0);
#endif
    return -1;
}

struct Stats {
    double best = 0, median = 0, p95 = 0, worst = 0;
    int n = 0;
};
Stats stats(std::vector<double> v)
{
    Stats s;
    if (v.empty())
        return s;
    std::sort(v.begin(), v.end());
    s.n = int(v.size());
    s.best = v.front();
    s.worst = v.back();
    s.median = v.size() % 2 ? v[v.size() / 2] : 0.5 * (v[v.size() / 2 - 1] + v[v.size() / 2]);
    s.p95 = v[std::min(v.size() - 1, std::size_t(std::ceil(0.95 * double(v.size()))) - 1)];
    return s;
}

// Render-thread events of a window, timestamped: the start of each frame's sync and each swap.
class FrameLog {
public:
    explicit FrameLog(QQuickWindow* window)
    {
        QObject::connect(
            window, &QQuickWindow::beforeSynchronizing, window, [this] { add(Kind::Sync); }, Qt::DirectConnection);
        QObject::connect(
            window, &QQuickWindow::frameSwapped, window, [this] { add(Kind::Swap); }, Qt::DirectConnection);
    }
    enum class Kind { Sync, Swap };
    struct Event {
        Kind kind;
        double ms;
    };
    void clear()
    {
        std::lock_guard lock(mutex_);
        events_.clear();
    }
    std::vector<Event> events() const
    {
        std::lock_guard lock(mutex_);
        return events_;
    }
    // The swap of the first frame whose sync began after `ms` (that frame carries what the UI thread set before it).
    std::optional<double> shownAfter(double ms) const
    {
        std::lock_guard lock(mutex_);
        bool synced = false;
        for (const Event& e : events_) {
            if (!synced && e.kind == Kind::Sync && e.ms > ms)
                synced = true;
            else if (synced && e.kind == Kind::Swap)
                return e.ms;
        }
        return std::nullopt;
    }
    int swapsBetween(double from, double to) const
    {
        std::lock_guard lock(mutex_);
        return int(std::count_if(events_.begin(), events_.end(),
                                 [&](const Event& e) { return e.kind == Kind::Swap && e.ms > from && e.ms <= to; }));
    }

private:
    void add(Kind k)
    {
        const double t = nowMs();
        std::lock_guard lock(mutex_);
        events_.push_back({k, t});
    }
    mutable std::mutex mutex_;
    std::vector<Event> events_;
};

struct Window {
    QTemporaryDir cache;
    QTemporaryDir userData;
    std::unique_ptr<AppHost> host;

    explicit Window(bool glass, QSize size = QSize(1440, 900))
    {
        AppOptions options;
        options.theme = QStringLiteral("dark");
        options.glass = glass;
        options.size = size;
        host = std::make_unique<AppHost>(options, cache.path());
        REQUIRE(host->optionError().isEmpty());
        REQUIRE(host->load());
        host->show();
        REQUIRE(QTest::qWaitForWindowExposed(host->window()));
        REQUIRE(view() != nullptr);
        REQUIRE(host->startSession(userData.path().toStdString()));
        host->files()->setUseNativeDialogs(false);
        view()->setAnimationsEnabled(false);
        // This machine's tier (PLAN.md 9 is judged per tier): the High preset, as on the development machine.
        scene()->setPreset(render::presetFor(render::Tier::High));
        (void)window()->grabWindow();
    }

    QQuickWindow* window() const { return host->window(); }
    ViewportItem* view() const { return host->viewport(); }
    SceneController* scene() const { return host->scene(); }
    SelectionModel* selection() const { return host->selection(); }

    bool settled() const
    {
        return !host->files()->busy() && scene()->ready() && !scene()->refining() && !view()->animating();
    }
    static QQuickItem* find(QQuickItem* item, const char* objectName)
    {
        if (item->objectName() == QLatin1String(objectName))
            return item;
        for (QQuickItem* child : item->childItems()) {
            if (QQuickItem* found = find(child, objectName))
                return found;
        }
        return nullptr;
    }
    void hover(QPointF pos) const
    {
        QMouseEvent e(QEvent::MouseMove, pos, window()->mapToGlobal(pos), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QGuiApplication::sendEvent(window(), &e);
    }
    std::optional<render::PickHit> pick(QPointF scenePos, std::uint8_t mask) const
    {
        bool done = false;
        std::optional<render::PickHit> out;
        const QPointF local = view()->mapFromScene(scenePos);
        view()->viewport()->pick(int(std::floor(local.x())), int(std::floor(local.y())), mask,
                                 [&](std::optional<render::PickHit> hit) {
                                     out = hit;
                                     done = true;
                                 });
        REQUIRE(QTest::qWaitFor([&] { return done; }, 5000));
        return out;
    }
};

const char* graphicsApiName(QQuickWindow* window)
{
    const QSGRendererInterface* ri = window->rendererInterface();
    switch (ri != nullptr ? ri->graphicsApi() : QSGRendererInterface::Unknown) {
    case QSGRendererInterface::Direct3D11:
        return "d3d11";
    case QSGRendererInterface::Direct3D12:
        return "d3d12";
    case QSGRendererInterface::Vulkan:
        return "vulkan";
    case QSGRendererInterface::OpenGL:
        return "opengl";
    default:
        return "other";
    }
}

const char* vsyncState()
{
    return qEnvironmentVariableIsSet("QSG_NO_VSYNC") ? "off" : "on";
}

// How the measuring loop waits for the answer and the frame. App: QEventLoop::exec, which sleeps until an event
// arrives and quits on the signal itself, as the application's own event loop runs. QTest: QTest::qWaitFor, which
// sleeps the UI thread 10 ms between passes over the events; a measurement taken with it reads up to 10 ms late at
// each of its waits (T-100: the earlier figure of 35 to 62 ms was largely this). Kept so the report shows both.
enum class Waiting { App, QTest };

// Hover to the swap of the frame that shows the highlight, alternating between two faces.
void measureHover(bool glass, Waiting waiting)
{
    Window w(glass);
    REQUIRE(w.host->files()->open(kBoxHole));
    REQUIRE(ray::test::waitFor([&] { return w.settled(); }, kOpenTimeoutMs));
    ray::test::waitMs(300);

    // Two points of the view over different faces, in the middle of the free viewport area (no panel over it),
    // where hovers reach the view.
    QQuickItem* area = w.find(w.window()->contentItem(), "viewportArea");
    REQUIRE(area != nullptr);
    const QPointF c = area->mapToScene(QPointF(area->width() / 2, area->height() / 2));
    std::vector<std::pair<QPointF, render::PickHit>> faces;
    const std::uint8_t mask = std::uint8_t(render::PickFilter::Faces);
    for (int i = -4; i <= 4 && faces.size() < 2; ++i) {
        for (int j = -4; j <= 4 && faces.size() < 2; ++j) {
            const QPointF p = c + QPointF(i * 25.0, j * 25.0);
            const auto hit = w.pick(p, mask);
            if (!hit)
                continue;
            if (faces.empty() || faces.front().second.item != hit->item ||
                faces.front().second.subIndex != hit->subIndex)
                faces.emplace_back(p, *hit);
        }
    }
    REQUIRE(faces.size() == 2);

    FrameLog log(w.window());
    double highlightAt = -1;
    QEventLoop loop;
    std::atomic<bool> wantShown{false};
    std::atomic<double> shownAfterMs{0};
    QObject::connect(w.selection(), &SelectionModel::highlightChanged, w.window(), [&] {
        if (highlightAt < 0) {
            highlightAt = nowMs();
            shownAfterMs = highlightAt;
            wantShown = true;
            loop.quit();
        }
    });
    // Render thread: the swap that shows the highlight ends the second wait.
    QObject::connect(
        w.window(), &QQuickWindow::frameSwapped, w.window(),
        [&] {
            if (wantShown && log.shownAfter(shownAfterMs.load()))
                QMetaObject::invokeMethod(&loop, &QEventLoop::quit, Qt::QueuedConnection);
        },
        Qt::DirectConnection);
    const auto wait = [&](const std::function<bool()>& done) {
        if (waiting == Waiting::QTest)
            return QTest::qWaitFor(done, 3000);
        QTimer guard;
        guard.setSingleShot(true);
        QObject::connect(&guard, &QTimer::timeout, &loop, &QEventLoop::quit);
        guard.start(3000);
        while (!done() && guard.isActive())
            loop.exec();
        return done();
    };

    // The cursor enters the view first: the item gets a hover enter there (which it does not pick), then moves.
    w.hover(c + QPointF(0, 120));
    ray::test::waitMs(200);
    constexpr int kRuns = 40;
    std::vector<double> answered, shown, swaps;
    for (int i = 0; i < kRuns; ++i) {
        ray::test::waitMs(120); // nothing in flight: each hover starts from an idle view
        wantShown = false;
        log.clear();
        highlightAt = -1;
        const double t0 = nowMs();
        w.hover(faces[std::size_t(i % 2)].first);
        REQUIRE(wait([&] { return highlightAt >= 0; }));
        const double h = highlightAt;
        REQUIRE(wait([&] { return log.shownAfter(h).has_value(); }));
        const double s = *log.shownAfter(h);
        answered.push_back(h - t0);
        shown.push_back(s - t0);
        swaps.push_back(log.swapsBetween(t0, s));
        if (i < 3) {
            // The timeline of the first runs, for the report: each frame's sync and swap from the hover.
            std::string line;
            for (const FrameLog::Event& e : log.events()) {
                if (e.ms <= s + 0.01) {
                    char buf[48];
                    std::snprintf(buf, sizeof buf, " %s@%.1f", e.kind == FrameLog::Kind::Sync ? "sync" : "swap",
                                  e.ms - t0);
                    line += buf;
                }
            }
            std::printf("[perf-detail] hover glass=%d wait=%s run %d: answer@%.1f;%s\n", glass ? 1 : 0,
                        waiting == Waiting::App ? "app" : "qtest", i, h - t0, line.c_str());
        }
    }
    wantShown = false;
    const Stats a = stats(answered), s = stats(shown), n = stats(swaps);
    const QScreen* screen = w.window()->screen();
    std::printf("[perf] row=hover-latency glass=%d wait=%s vsync=%s refresh_hz=%.0f api=%s n=%d "
                "answered_median_ms=%.2f shown_best_ms=%.2f shown_median_ms=%.2f shown_p95_ms=%.2f "
                "shown_worst_ms=%.2f swaps_median=%.0f swaps_worst=%.0f\n",
                glass ? 1 : 0, waiting == Waiting::App ? "app" : "qtest", vsyncState(),
                screen ? screen->refreshRate() : 0.0, graphicsApiName(w.window()), s.n, a.median, s.best, s.median,
                s.p95, s.worst, n.median, n.worst);
    std::fflush(stdout);
}

// Opens `path` in a fresh window: times to the first frame showing every body (coarse meshes) and to settled (the
// refinement to the tier tolerance done).
struct OpenTimes {
    double bodiesMs = -1; // the document's bodies reached the scene (the coarse meshing starts)
    double firstShownMs = -1;
    double settledMs = -1;
    double worstStallMs = 0;
    std::string stall;
};
OpenTimes openOnce(const QString& path, bool glass)
{
    Window w(glass);
    ray::test::waitMs(200);
    FrameLog log(w.window());
    double bodiesAt = -1;
    double readyAt = -1;
    double settledAt = -1;
    const auto check = [&] {
        if (bodiesAt < 0 && w.scene()->bodyCount() > 0)
            bodiesAt = nowMs();
        if (readyAt < 0 && w.scene()->bodyCount() > 0 && w.scene()->ready())
            readyAt = nowMs();
        if (readyAt >= 0 && settledAt < 0 && w.settled())
            settledAt = nowMs();
    };
    QObject::connect(w.scene(), &SceneController::stateChanged, w.window(), check);
    QObject::connect(w.scene(), &SceneController::bodiesChanged, w.window(), check);
    ray::test::UiWatchdog dog;
    dog.start();
    const double t0 = nowMs();
    REQUIRE(w.host->files()->open(path));
    REQUIRE(ray::test::waitFor(
        [&] {
            check();
            return settledAt >= 0;
        },
        kOpenTimeoutMs));
    REQUIRE(ray::test::waitFor([&] { return log.shownAfter(readyAt).has_value(); }, 10000));
    ray::test::waitMs(200);
    dog.stop();
    OpenTimes t;
    t.bodiesMs = bodiesAt - t0;
    t.firstShownMs = *log.shownAfter(readyAt) - t0;
    t.settledMs = settledAt - t0;
    t.worstStallMs = dog.worstStallMs();
    t.stall = dog.worst().describe();
    return t;
}

QString copyToTemp(const QTemporaryDir& dir, const QString& path)
{
    const QString copy = dir.filePath(QFileInfo(path).fileName());
    QFile::remove(copy);
    REQUIRE(QFile::copy(path, copy));
    return copy;
}

} // namespace

TEST_CASE("hover over a face to the frame that shows its highlight", "[perf][hover-latency]")
{
    RAY_REQUIRE_RHI();
    measureHover(false, Waiting::App);
    measureHover(true, Waiting::App);
    measureHover(false, Waiting::QTest);
}

TEST_CASE("a large STEP file to the first shaded view and to the tier tolerance", "[perf][open-step]")
{
    RAY_REQUIRE_RHI();
    const QString path = qEnvironmentVariable("RAY_PERF_STEP");
    if (path.isEmpty() || !QFileInfo::exists(path))
        SKIP("RAY_PERF_STEP names no file (tools/perf_pass.py sets it)");
    const OpenTimes t = openOnce(path, false);
    std::printf("[perf] row=open-step file=%s mb=%.1f bodies_ms=%.1f first_shown_ms=%.1f settled_ms=%.1f "
                "refine_ms=%.1f peak_ws_mb=%.0f worst_stall_ms=%.1f\n",
                qPrintable(QFileInfo(path).fileName()), double(QFileInfo(path).size()) / (1024.0 * 1024.0), t.bodiesMs,
                t.firstShownMs, t.settledMs, t.settledMs - t.firstShownMs, peakWorkingSetMb(), t.worstStallMs);
    std::printf("[perf-detail] open-step worst stall: %s\n", t.stall.c_str());
    std::fflush(stdout);
}

TEST_CASE("the benchmark parts' saved documents to the first shaded view and to settled", "[perf][open-raycad]")
{
    RAY_REQUIRE_RHI();
    QTemporaryDir dir;
    for (const char* part : {"BP1", "BP2", "BP3"}) {
        const QString source =
            kSource + QStringLiteral("/tests/benchmarks/parts/%1/%1.raycad").arg(QLatin1String(part));
        REQUIRE(QFileInfo::exists(source));
        std::vector<double> shown, settled, stall;
        constexpr int kRuns = 4; // the first is discarded (cold caches of this process)
        for (int i = 0; i < kRuns; ++i) {
            const QString copy = copyToTemp(dir, source);
            const OpenTimes t = openOnce(copy, false);
            if (i == 0)
                continue;
            shown.push_back(t.firstShownMs);
            settled.push_back(t.settledMs);
            stall.push_back(t.worstStallMs);
            std::printf("[perf-detail] open-raycad %s run %d worst stall: %s\n", part, i, t.stall.c_str());
            QDir(dir.path()).removeRecursively();
            QDir().mkpath(dir.path());
        }
        const Stats a = stats(shown), b = stats(settled), c = stats(stall);
        std::printf("[perf] row=open-raycad part=%s n=%d first_shown_best_ms=%.1f first_shown_median_ms=%.1f "
                    "first_shown_worst_ms=%.1f settled_best_ms=%.1f settled_median_ms=%.1f settled_worst_ms=%.1f "
                    "worst_stall_ms=%.1f\n",
                    part, a.n, a.best, a.median, a.worst, b.best, b.median, b.worst, c.worst);
        std::fflush(stdout);
    }
}

TEST_CASE("an idle window with a part and glass panels draws nothing for 5 s", "[perf][idle-5s]")
{
    RAY_REQUIRE_RHI();
    Window w(true);
    QTemporaryDir dir;
    const QString copy = copyToTemp(dir, kSource + QStringLiteral("/tests/benchmarks/parts/BP1/BP1.raycad"));
    REQUIRE(w.host->files()->open(copy));
    REQUIRE(QTest::qWaitFor([&] { return w.settled(); }, kOpenTimeoutMs));
    // Let the last frames and uploads finish, then watch.
    QTest::qWait(1000);
    FrameLog log(w.window());
    const std::uint64_t before = w.view()->viewport()->info().framesRendered;
    const double t0 = nowMs();
    QTest::qWait(5000);
    const double t1 = nowMs();
    const std::uint64_t rendered = w.view()->viewport()->info().framesRendered - before;
    const int swapped = log.swapsBetween(t0, t1);
    std::printf("[perf] row=idle glass=1 seconds=%.1f viewport_frames=%llu window_swaps=%d\n", (t1 - t0) / 1000.0,
                static_cast<unsigned long long>(rendered), swapped);
    std::fflush(stdout);
}

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    return Catch::Session().run(argc, argv);
}
