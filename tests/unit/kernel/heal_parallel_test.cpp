// Healing the bodies of an import on OCCT's thread pool (T-100, io_import.cpp HEALING IN PARALLEL) gives exactly what
// healing them one after another gives: the same bodies in the same order, byte for byte (canonical serialisation,
// hence the same topology and the same SubIds the names are built on), the same names and colours and the same
// warnings in the same order, whatever the number of threads. The sequential path (kernel::detail::setHealWorkers(1))
// is the oracle. No OCCT header here (PLAN.md 0.4 rule 1).
#include <catch2/catch_test_macros.hpp>

#include "kernel_test_util.h"

#include <io_internal.h>
#include <shape_testing.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

using namespace ray;
using namespace ray::kernel;

namespace fs = std::filesystem;

namespace {

const std::string kData = RAY_KERNEL_TEST_DATA_DIR;
const std::string kCorpus = RAY_CORPUS_DIR;

std::string utf8(const fs::path& path)
{
    const std::u8string text = path.u8string();
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}

// Restores the default worker count when it goes.
struct HealWorkers {
    explicit HealWorkers(int n) { kernel::detail::setHealWorkers(n); }
    ~HealWorkers() { kernel::detail::setHealWorkers(0); }
};

struct Imported {
    ImportResult result;
    kernel::detail::HealRun run;
    std::vector<double> progress;
    double ms = 0;
};

Imported importWith(const std::string& path, int workers)
{
    HealWorkers scope(workers);
    Imported out;
    JobContext ctx{CancelToken{}, Progress([&out](double f, std::string_view) { out.progress.push_back(f); })};
    const auto t0 = std::chrono::steady_clock::now();
    Result<ImportResult> r = importStep(path, ImportOptions{}, ctx);
    out.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    INFO(path << " with " << workers << " heal workers: " << (r ? std::string() : r.error().message));
    REQUIRE(r.has_value());
    out.result = std::move(*r);
    out.run = kernel::detail::lastHealRun();
    return out;
}

// Equal to the last byte: bodies, their order, names, colours, shapes; warnings and their order.
void requireSame(const ImportResult& a, const ImportResult& b, const std::string& what)
{
    INFO(what);
    REQUIRE(a.bodies.size() == b.bodies.size());
    CHECK(a.sourceUnits == b.sourceUnits);
    CHECK(a.warnings == b.warnings);
    for (std::size_t i = 0; i < a.bodies.size(); ++i) {
        INFO("body " << i << " '" << a.bodies[i].name << "'");
        CHECK(a.bodies[i].name == b.bodies[i].name);
        CHECK(a.bodies[i].color == b.bodies[i].color);
        CHECK(serialize(a.bodies[i].shape) == serialize(b.bodies[i].shape));
        CHECK(a.bodies[i].shape.contentHash() == b.bodies[i].shape.contentHash());
    }
}

bool monotonic(const std::vector<double>& v)
{
    return std::is_sorted(v.begin(), v.end());
}

// A STEP file of many bodies of real geometry: the bodies of several corpus files (NIST test parts and synthetic
// parts), written into one file side by side.
std::string multiBodyFile(const fs::path& dir)
{
    const char* sources[] = {"nist-pmi/nist_ctc_01_asme1_rd_geometry.stp", "nist-pmi/nist_ctc_03_asme1_rc_geometry.stp",
                             "nist-pmi/nist_ftc_06_asme1_rd_geometry.stp", "nist-pmi/nist_ftc_07_asme1_rd_geometry.stp",
                             "nist-pmi/nist_ftc_09_asme1_rd_geometry.stp", "nist-pmi/nist_ftc_10_asme1_rb_geometry.stp",
                             "raycad-synthetic/rib_plate_3.stp",           "raycad-synthetic/fixture_plate_2.stp",
                             "raycad-synthetic/manifold_block_4.stp",      "raycad-synthetic/slot_through_4.stp",
                             "raycad-synthetic/l_bracket_4.stp",           "raycad-synthetic/fillet_block_4.stp",
                             "raycad-synthetic/plate_counterbore_5.stp",   "occt/screw.step"};
    std::vector<Shape> shapes;
    for (const char* source : sources) {
        JobContext ctx;
        Result<ImportResult> r = importStep(kCorpus + "/" + source, ImportOptions{}, ctx);
        INFO(source << ": " << (r ? std::string() : r.error().message));
        REQUIRE(r.has_value());
        for (ImportedBody& body : r->bodies)
            shapes.push_back(std::move(body.shape));
    }
    REQUIRE(shapes.size() >= 14);
    const std::string path = utf8(dir / "many_bodies.step");
    JobContext ctx;
    REQUIRE(exportStep(path, shapes, ctx).has_value());
    return path;
}

} // namespace

TEST_CASE("bodies healed on the thread pool are the bodies healed one after another", "[io][heal_parallel]")
{
    const fs::path dir = fs::temp_directory_path() / ("ray_heal_parallel_" + std::to_string(std::rand()));
    fs::create_directories(dir);
    const std::string many = multiBodyFile(dir);
    std::vector<std::string> files = {many, kData + "/assembly_mm.step", kData + "/assembly_inch.step",
                                      kData + "/loose_faces.step"};
    // RAY_PERF_STEP (tools/perf_pass.py's 50 MB file), when it names one: S3's 24-body file, by hand.
    if (const char* big = std::getenv("RAY_PERF_STEP"); big != nullptr && fs::exists(big))
        files.push_back(big);
    for (const std::string& file : files) {
        const Imported oracle = importWith(file, 1);
        CHECK(oracle.run.threads == 1);
        CHECK(monotonic(oracle.progress));
        for (const int workers : {2, 4, 0}) { // 0: the default, the whole pool
            const Imported pooled = importWith(file, workers);
            requireSame(oracle.result, pooled.result, file + " with " + std::to_string(workers) + " heal workers");
            CHECK(monotonic(pooled.progress));
            CHECK(pooled.run.bodies == oracle.run.bodies);
            std::printf("heal_parallel: %s: %d bodies, %d heal threads%s: import %.0f ms (one after another %.0f ms)\n",
                        fs::path(file).filename().string().c_str(), pooled.run.bodies, pooled.run.threads,
                        pooled.run.shared ? " (bodies share state: sequential)" : "", pooled.ms, oracle.ms);
            if (file == many) {
                // This file's bodies share nothing, so the pool path was taken.
                CHECK_FALSE(pooled.run.shared);
                CHECK(pooled.run.threads > 1);
            }
        }
        // And again, so that a result that depended on scheduling would show.
        requireSame(oracle.result, importWith(file, 0).result, file + " again on the whole pool");
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST_CASE("a cancel stops healing on the thread pool", "[io][heal_parallel]")
{
    const fs::path dir = fs::temp_directory_path() / ("ray_heal_cancel_" + std::to_string(std::rand()));
    fs::create_directories(dir);
    const std::string many = multiBodyFile(dir);
    HealWorkers scope(0);
    CancelSource source;
    // Cancel as soon as healing begins.
    JobContext ctx{source.token(), Progress([&source](double, std::string_view stage) {
                       if (stage == "Healing")
                           source.cancel();
                   })};
    Result<ImportResult> r = importStep(many, ImportOptions{}, ctx);
    REQUIRE_FALSE(r.has_value());
    CHECK(r.error().code == ErrorCode::Cancelled);
    kernel::detail::waitForIoThreads();
    std::error_code ec;
    fs::remove_all(dir, ec);
}
