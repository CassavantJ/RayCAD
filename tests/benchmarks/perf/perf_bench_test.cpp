// Measurements of PLAN.md section 9 that nothing else measured (task T-100). Each prints "[perf]" lines of key=value
// pairs for tools/perf_pass.py and asserts no budget (docs/reports/performance.md judges them). Run each case in a
// process of its own: the peak working set printed is the process's.
//
//   [orbit]          a 500k-triangle mesh orbited in an offscreen viewport (no window): per-frame wall time of a frame
//                    drawn and waited for, at 3840x2160 with the High preset and at 1920x1080 with the Medium and Low
//                    presets, the glass backdrop off and on
//   [open-headless]  the benchmark parts' saved documents opened and rebuilt by a headless app (no window)
//   [cam-memory-*]   a benchmark part opened, rebuilt and every operation of its CAM program generated: peak working
//   set [solve-200]      the full solve with diagnosis of the 200-curve sketch (S7's grid) on the calling thread
#include "sketch_test_util.h"
#include "viewport_testing.h"

#include <ray/api.h>
#include <ray/cam.h>
#include <ray/kernel.h>
#include <ray/sketch.h>
#include <ray_api/viewer.h>

#include <shape_testing.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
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

namespace {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

const std::string kSource = RAY_SOURCE_DIR;
const std::string kBuiltin = kSource + "/resources/library";
constexpr auto kWait = std::chrono::seconds(600);

double msSince(Clock::time_point t0)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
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

fs::path pathOf(const std::string& utf8Path)
{
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(utf8Path.data()), utf8Path.size()));
}
std::string utf8(const fs::path& p)
{
    const std::u8string s = p.u8string();
    return std::string(reinterpret_cast<const char*>(s.data()), s.size());
}

class TempDir {
public:
    TempDir()
    {
        path_ = fs::temp_directory_path() / "raycad-bench-perf" / Uuid::generate().toString();
        fs::create_directories(path_);
    }
    ~TempDir()
    {
        std::error_code ec;
        fs::remove_all(path_, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    std::string file(const std::string& name) const { return utf8(path_ / name); }

private:
    fs::path path_;
};

std::unique_ptr<api::HeadlessApp> makeApp(const std::string& userDataDir)
{
    api::AppOptions options;
    options.userDataDir = userDataDir;
    options.builtinLibraryDir = kBuiltin;
    auto app = api::makeHeadlessApp(std::move(options));
    REQUIRE(app != nullptr);
    return app;
}

std::string documentPath(const char* part)
{
    return kSource + "/tests/benchmarks/parts/" + part + "/" + part + ".raycad";
}

// Opens a copy of a benchmark part (opening takes a lock and starts a journal beside the file) and waits for its build.
api::OpenDocument* openPart(api::HeadlessApp& app, const TempDir& dir, const char* part, double* openMs)
{
    const std::string copy = dir.file(std::string(part) + ".raycad");
    std::error_code ec;
    fs::remove(pathOf(copy), ec);
    fs::copy_file(pathOf(documentPath(part)), pathOf(copy));
    const auto t0 = Clock::now();
    auto od = app.wait(app.open(copy), kWait);
    if (!od) {
        FAIL(part << " does not open: " << od.error().message);
    }
    REQUIRE(app.waitForBuild(**od, kWait));
    if (openMs)
        *openMs = msSince(t0);
    return *od;
}

void orbitOnce(int w, int h, render::Tier tier, const char* tierName, bool glass,
               const std::shared_ptr<const kernel::Mesh>& mesh)
{
    using namespace ray::render;
    using namespace ray::render::test;
    std::string whyNot;
    auto vp = makeViewport(w, h, false, &whyNot);
    if (!vp)
        SKIP("no RHI backend could be created: " << whyNot);
    vp->setTheme(theme("graphite-dark"));
    vp->setPreset(presetFor(tier));
    vp->setBackdropEnabled(glass);
    vp->addMesh(mesh, Xform::identity(), MeshStyle{Token::ModelFace, Token::ModelEdge, 1.0f, true, false});
    Camera cam =
        standardViewCamera(StandardView::Iso, Box3{Vec3{-50, -50, -50}, Vec3{50, 50, 50}}, double(w) / double(h), true);
    vp->setCamera(cam);
    REQUIRE(vp->renderNow().has_value()); // uploads the mesh
    for (int i = 0; i < 5; ++i) {         // warm-up: pipelines, the backdrop's targets
        cam = orbitCamera(cam, 2, 0, cam.target);
        vp->setCamera(cam);
        REQUIRE(vp->renderNow().has_value());
    }
    constexpr int kFrames = 120;
    std::vector<double> wall, gpu;
    for (int i = 0; i < kFrames; ++i) {
        cam = orbitCamera(cam, 3, (i % 20 < 10) ? 0.5 : -0.5, cam.target);
        vp->setCamera(cam);
        const auto t0 = Clock::now();
        REQUIRE(vp->renderNow().has_value());
        wall.push_back(msSince(t0));
        const IViewport::FrameStats s = vp->lastFrameStats();
        if (s.gpuMs > 0)
            gpu.push_back(s.gpuMs);
    }
    const ViewportInfo info = vp->info();
    const Stats a = stats(wall), g = stats(gpu);
    std::printf("[perf] row=orbit width=%d height=%d tier=%s glass=%d triangles=%zu msaa=%d n=%d frame_best_ms=%.2f "
                "frame_median_ms=%.2f frame_p95_ms=%.2f frame_worst_ms=%.2f fps_at_p95=%.1f gpu_median_ms=%.2f "
                "gpu_p95_ms=%.2f backend=\"%s\" device=\"%s\"\n",
                w, h, tierName, glass ? 1 : 0, mesh->indices.size() / 3, info.sampleCount, a.n, a.best, a.median, a.p95,
                a.worst, a.p95 > 0 ? 1000.0 / a.p95 : 0.0, g.median, g.p95, info.backend.c_str(), info.device.c_str());
    std::fflush(stdout);
}

void camMemory(const char* part)
{
    TempDir dir;
    auto app = makeApp(dir.file("user"));
    double openMs = 0;
    api::OpenDocument* od = openPart(*app, dir, part, &openMs);
    const doc::DocStatePtr state = od->document->state();
    const doc::BuildResultPtr build = od->document->build();
    REQUIRE(state->cam != nullptr);
    const double afterOpen = peakWorkingSetMb();
    const auto t0 = Clock::now();
    std::vector<JobHandle<std::shared_ptr<const cam::Toolpath>>> jobs;
    std::size_t ops = 0;
    for (const cam::Setup& setup : state->cam->setups) {
        for (const OperationId& id : setup.operations) {
            jobs.push_back(app->cam()->generate(state, build, id));
            ++ops;
        }
    }
    std::size_t moves = 0;
    for (auto& job : jobs) {
        auto r = app->wait(std::move(job), kWait);
        if (!r) {
            FAIL(part << ": an operation failed: " << r.error().message);
        }
        if (*r)
            moves += (*r)->moves.size();
    }
    const double generateMs = msSince(t0);
    std::printf("[perf] row=cam-memory part=%s operations=%zu moves=%zu open_ms=%.0f generate_ms=%.0f "
                "peak_ws_after_open_mb=%.0f peak_ws_mb=%.0f\n",
                part, ops, moves, openMs, generateMs, afterOpen, peakWorkingSetMb());
    std::fflush(stdout);
}

} // namespace

TEST_CASE("a 500k-triangle mesh orbited offscreen, per tier preset, glass off and on", "[perf][orbit]")
{
    REQUIRE(render::ensureQtRuntime().has_value());
    // A sphere meshed finely enough for half a million triangles (as ray_render_frame_stats).
    const auto mesh =
        render::test::meshOf(kernel::testing::makeSphere(Vec3{0, 0, 0}, 50), 0.0008, 1.0 * render::test::kPi / 180);
    REQUIRE(mesh->indices.size() / 3 >= 500'000);
    for (const bool glass : {false, true}) {
        orbitOnce(3840, 2160, render::Tier::High, "High", glass, mesh);
        orbitOnce(1920, 1080, render::Tier::Medium, "Medium", glass, mesh);
        orbitOnce(1920, 1080, render::Tier::Low, "Low", glass, mesh);
    }
}

TEST_CASE("the benchmark parts' saved documents open and rebuild headless", "[perf][open-headless]")
{
    for (const char* part : {"BP1", "BP2", "BP3"}) {
        std::vector<double> times;
        constexpr int kRuns = 6; // the first is discarded (this process's first open of anything)
        for (int i = 0; i < kRuns; ++i) {
            TempDir dir;
            auto app = makeApp(dir.file("user"));
            double ms = 0;
            (void)openPart(*app, dir, part, &ms);
            if (i > 0)
                times.push_back(ms);
        }
        const Stats s = stats(times);
        std::printf("[perf] row=open-headless part=%s n=%d best_ms=%.1f median_ms=%.1f worst_ms=%.1f\n", part, s.n,
                    s.best, s.median, s.worst);
        std::fflush(stdout);
    }
}

TEST_CASE("BP1: open, rebuild and generate the whole CAM program; peak working set", "[perf][cam-memory-BP1]")
{
    camMemory("BP1");
}
TEST_CASE("BP2: open, rebuild and generate the whole CAM program; peak working set", "[perf][cam-memory-BP2]")
{
    camMemory("BP2");
}
TEST_CASE("BP3: open, rebuild and generate the whole CAM program; peak working set", "[perf][cam-memory-BP3]")
{
    camMemory("BP3");
}

TEST_CASE("a large STEP file's open, stage by stage, headless", "[perf][step-stages]")
{
    // Where the time of the window's "open a 50 MB STEP to the first shaded view" goes (RAY_PERF_STEP names it):
    // the import's own stages (as the kernel reports them), the document's open and build, then the display meshes
    // of every body at the first view's tolerance and at the High tier's, one body after another as the scene
    // meshes them (src/ui/scene_controller.cpp).
    const char* env = std::getenv("RAY_PERF_STEP");
    if (env == nullptr || !fs::exists(pathOf(env)))
        SKIP("RAY_PERF_STEP names no file (tools/perf_pass.py sets it)");
    const std::string path = env;
    {
        std::vector<std::pair<std::string, double>> stages;
        const auto t0 = Clock::now();
        JobContext ctx{CancelToken{}, Progress([&](double, std::string_view stage) {
                           if (stages.empty() || stages.back().first != stage)
                               stages.emplace_back(std::string(stage), msSince(t0));
                       })};
        auto model = api::viewer::importModel(path, ctx);
        REQUIRE(model.has_value());
        const double total = msSince(t0);
        std::string line;
        for (std::size_t i = 0; i < stages.size(); ++i) {
            const double end = i + 1 < stages.size() ? stages[i + 1].second : total;
            char buf[160];
            std::snprintf(buf, sizeof buf, " stage_%zu=\"%s:%.0f\"", i, stages[i].first.c_str(),
                          end - stages[i].second);
            line += buf;
        }
        std::printf("[perf] row=step-import bodies=%zu import_model_ms=%.0f%s\n", model->bodies.size(), total,
                    line.c_str());
        std::fflush(stdout);
    }
    TempDir dir;
    auto app = makeApp(dir.file("user"));
    const auto t0 = Clock::now();
    auto od = app->wait(app->open(path), kWait);
    REQUIRE(od.has_value());
    const double openMs = msSince(t0);
    REQUIRE(app->waitForBuild(**od, kWait));
    const double builtMs = msSince(t0);
    const doc::DocStatePtr state = (*od)->document->state();
    const doc::BuildResultPtr build = (*od)->document->build();
    const std::vector<api::viewer::Body> bodies = api::viewer::bodiesFromDocument(*state, *build);
    const auto meshAll = [&](double chord, double angle, std::size_t* triangles) {
        const auto m0 = Clock::now();
        *triangles = 0;
        for (const api::viewer::Body& b : bodies) {
            JobContext ctx;
            auto mesh = api::viewer::meshBody(b.shape, chord, angle, ctx);
            REQUIRE(mesh.has_value());
            *triangles += mesh->indices.size() / 3;
        }
        return msSince(m0);
    };
    std::size_t coarseTris = 0, fineTris = 0;
    const double coarseMs = meshAll(api::viewer::kCoarseChordMm, api::viewer::kCoarseAngleDeg, &coarseTris);
    // The first view as the scene meshes it since T-100: every body in one call (api::viewer::meshBodies).
    double batchMs = 0;
    {
        std::vector<kernel::Shape> shapes;
        for (const api::viewer::Body& b : bodies)
            shapes.push_back(b.shape);
        JobContext ctx;
        const auto m0 = Clock::now();
        auto all = api::viewer::meshBodies(shapes, api::viewer::kCoarseChordMm, api::viewer::kCoarseAngleDeg, ctx);
        batchMs = msSince(m0);
        REQUIRE(all.has_value());
    }
    const render::TierPreset high = render::presetFor(render::Tier::High);
    const double fineMs = meshAll(high.meshChordTolMm, high.meshAngleTolDeg, &fineTris);
    std::printf("[perf] row=step-stages bodies=%zu open_ms=%.0f open_and_build_ms=%.0f coarse_mesh_ms=%.0f "
                "coarse_mesh_one_call_ms=%.0f coarse_triangles=%zu high_mesh_ms=%.0f high_triangles=%zu "
                "peak_ws_mb=%.0f\n",
                bodies.size(), openMs, builtMs, coarseMs, batchMs, coarseTris, fineMs, fineTris, peakWorkingSetMb());
    std::fflush(stdout);
}

TEST_CASE("the full solve with diagnosis of a 200-curve sketch", "[perf][solve-200]")
{
    using namespace ray::sketch;
    using ray::sketch::test::Grid;
    using ray::sketch::test::GridVariant;
    using ray::sketch::test::makeGrid;
    for (const GridVariant variant : {GridVariant::Nearly, GridVariant::Fully, GridVariant::Redundant}) {
        const Grid g = makeGrid(4, variant, 0.3);
        std::vector<double> times;
        constexpr int kRuns = 8; // the first is discarded
        for (int i = 0; i < kRuns; ++i) {
            JobContext ctx;
            const auto t0 = Clock::now();
            auto r = makePlaneGcsSolver()->solve(g.sketch, ctx);
            const double ms = msSince(t0);
            REQUIRE(r.has_value());
            if (i > 0)
                times.push_back(ms);
        }
        const Stats s = stats(times);
        const char* name = variant == GridVariant::Nearly  ? "nearly"
                           : variant == GridVariant::Fully ? "fully"
                                                           : "redundant";
        std::printf("[perf] row=solve-200 variant=%s curves=%d n=%d best_ms=%.1f median_ms=%.1f worst_ms=%.1f\n", name,
                    g.curves, s.n, s.best, s.median, s.worst);
        std::fflush(stdout);
    }
}
