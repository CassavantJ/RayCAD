// Backplot speed (task T-037, PLAN.md section 9: 1 M moves in under 150 ms on the Low reference CPU). Timed against the
// wall clock, so it runs alone (ray_sim_tests_wallclock, tests/tiers.cmake), and the budget is checked only in an
// optimised build without sanitizers.
#include "backplot_test_util.h"
#include "tridexel_test_util.h" // jobs()

#include <ray_sim/backplot_chunked.h>

#include "../../support/bench_ratio.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <random>

using namespace ray;
using namespace ray::sim;
using namespace ray::sim::test;

namespace {

bool optimisedBuild()
{
#if !defined(NDEBUG) || defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
    return false;
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(undefined_behavior_sanitizer)
    return false;
#else
    return true;
#endif
#else
    return true;
#endif
}

double uni(std::mt19937_64& rng)
{
    return static_cast<double>(rng() >> 11) * 0x1.0p-53;
}

constexpr double kPi = 3.14159265358979323846;

// A continuous toolpath shaped like a mix of adaptive clearing, contours and drilling: 55% short cuts, 10% rapids,
// 25% XY arcs (radius 0.5 to 20 mm, 5 to 180 degrees), 3% full helix turns, 2% XZ/YZ arcs, 3% drill and peck cycles,
// 2% dwells.
cam::Toolpath mixedToolpath(std::size_t count)
{
    std::mt19937_64 rng(42);
    std::vector<Move> moves;
    moves.reserve(count);
    double x = 0, y = 0, z = 5;
    for (std::size_t i = 0; i < count; ++i) {
        const double p = uni(rng);
        if (std::abs(x) > 150 || std::abs(y) > 150) {
            x = 0, y = 0, z = 5;
            moves.push_back(rapid(x, y, z));
        } else if (p < 0.55) {
            const double a = uni(rng) * 2 * kPi, len = 0.1 + 1.9 * uni(rng);
            x += len * std::cos(a), y += len * std::sin(a);
            moves.push_back(line(x, y, z, 1500));
        } else if (p < 0.65) {
            x = (uni(rng) - 0.5) * 200, y = (uni(rng) - 0.5) * 200;
            moves.push_back(rapid(x, y, z));
        } else if (p < 0.90) {
            const double r = 0.5 + 19.5 * uni(rng), a = uni(rng) * 2 * kPi;
            const double cx = x + r * std::cos(a), cy = y + r * std::sin(a);
            const bool ccw = (rng() & 1) != 0;
            const double sweep = (5.0 + 175.0 * uni(rng)) * kPi / 180.0;
            const double b = a + kPi + (ccw ? sweep : -sweep);
            x = cx + r * std::cos(b), y = cy + r * std::sin(b);
            moves.push_back(arc(ccw, ArcPlane::XY, x, y, z, cx, cy, z));
        } else if (p < 0.93) {
            const double r = 2.0 + 8.0 * uni(rng);
            z -= 0.5;
            moves.push_back(arc(true, ArcPlane::XY, x, y, z, x + r, y, z));
        } else if (p < 0.95) {
            const double r = 1.0 + 4.0 * uni(rng);
            if ((rng() & 1) != 0) { // XZ: from +X of the centre to +Z of it
                const double cx = x - r, cz = z;
                x = cx, z = cz + r;
                moves.push_back(arc(true, ArcPlane::XZ, x, y, z, cx, y, cz));
            } else { // YZ: from +Y of the centre to +Z of it
                const double cy = y - r, cz = z;
                y = cy, z = cz + r;
                moves.push_back(arc(true, ArcPlane::YZ, x, y, z, x, cy, cz));
            }
        } else if (p < 0.98) {
            const bool peck = (rng() & 1) != 0;
            x += 5.0, z = 2.0;
            moves.push_back(
                cycle(peck ? MoveKind::CyclePeck : MoveKind::CycleDrill, x, y, -12.0, 2.0, peck ? 3.0 : 0.0));
        } else {
            moves.push_back(blankMove(MoveKind::Dwell, MoveRole::Cut));
        }
    }
    return toolpath(0, 0, 5, std::move(moves));
}

// The chunked build (T-100, ray_sim/backplot_chunked.h) against buildBackplot: the same bytes.
void requireSameBackplot(const Backplot& a, const Backplot& b)
{
    REQUIRE(a.lineVertices.size() == b.lineVertices.size());
    CHECK(std::memcmp(a.lineVertices.data(), b.lineVertices.data(), a.lineVertices.size() * sizeof(BackplotVertex)) ==
          0);
    CHECK(a.moveFirstVertex == b.moveFirstVertex);
    CHECK(std::memcmp(&a.bounds, &b.bounds, sizeof(Box3)) == 0);
}

Backplot chunked(const cam::Toolpath& tp, const Xform& xf, double tol, int workers)
{
    jobs().setWorkerCount(workers);
    JobContext ctx;
    Result<Backplot> bp = sim::detail::buildBackplotChunked(tp, xf, tol, nullptr, jobs(), ctx);
    jobs().setWorkerCount(8);
    REQUIRE(bp.has_value());
    return std::move(*bp);
}

} // namespace

TEST_CASE("the backplot built in chunks on the job system is the backplot built in one pass",
          "[sim][backplot][chunked]")
{
    // A few chunks of mixed moves, with what crosses a chunk boundary placed on one: a cycle that returns to its
    // initial level just before a boundary and a dwell right after it (the next chunk starts where the cycle left the
    // tool), and an arc just before the next one.
    cam::Toolpath tp = mixedToolpath(3 * sim::detail::kBackplotChunkMoves + 1234);
    const std::size_t k = sim::detail::kBackplotChunkMoves;
    tp.moves[k - 1] = levels(cycle(MoveKind::CyclePeck, 10, 20, -8.0, 2.0, 2.5), 0.0, 25.0, cam::CycleReturn::Initial);
    tp.moves[k] = blankMove(MoveKind::Dwell, MoveRole::Cut);
    tp.moves[k + 1] = blankMove(MoveKind::Dwell, MoveRole::Cut);
    tp.moves[2 * k - 1] = arc(true, ArcPlane::XY, 0, 0, 3, 5, 0, 3);
    const Xform modelFromWcs{{0.0, -1.0, 0.0, 120.5, 1.0, 0.0, 0.0, -40.25, 0.0, 0.0, 1.0, 35.0}};
    for (const double tol : {0.2, 0.01}) {
        const Backplot one = buildBackplot(tp, modelFromWcs, tol);
        for (const int workers : {1, 3, 8}) {
            INFO("tolerance " << tol << ", " << workers << " workers");
            requireSameBackplot(one, chunked(tp, modelFromWcs, tol, workers));
        }
    }
    // A toolpath of one chunk or less is built in one pass.
    const cam::Toolpath small = mixedToolpath(1000);
    requireSameBackplot(buildBackplot(small, Xform::identity(), 0.05), chunked(small, Xform::identity(), 0.05, 8));
    // A cancel stops it.
    CancelSource source;
    source.cancel();
    JobContext cancelled{source.token(), {}};
    const Result<Backplot> r = sim::detail::buildBackplotChunked(tp, modelFromWcs, 0.01, nullptr, jobs(), cancelled);
    REQUIRE_FALSE(r.has_value());
    CHECK(r.error().code == ErrorCode::Cancelled);
}

TEST_CASE("1 M mixed moves build in under 150 ms", "[sim][backplot][bench][wallclock]")
{
    const std::size_t kMoves = 1'000'000;
    const cam::Toolpath tp = mixedToolpath(kMoves);
    REQUIRE(tp.moves.size() == kMoves);
    // A setup's WCS turned and shifted in the model, as a real one is.
    const Xform modelFromWcs{{0.0, -1.0, 0.0, 120.5, 1.0, 0.0, 0.0, -40.25, 0.0, 0.0, 1.0, 35.0}};
    // PLAN.md section 9 budgets the build per tier; each tier draws at its own display tolerance (TierPreset::
    // meshChordTolMm: Low 0.2, Medium 0.05, High 0.01). The acceptance bullet of T-037 is the Low one, checked here;
    // the others and 1 um are printed.
    struct Level {
        const char* tier;
        double tol, budgetMs;
        bool checked;
    };
    const Level levels[] = {{"Low", 0.2, 150.0, true},
                            {"Medium", 0.05, 100.0, false},
                            {"High", 0.01, 60.0, false},
                            {"none", 0.001, 0, false}};
    // The checked level is judged against the reference workload (tests/support/bench_ratio.h; the build runs on one
    // thread), the best of 3 steady samples after a warm-up run; the allowed ratio keeps the budget on the development
    // machine, quiet (reference 18.0 ms there): 150 / 18.0 = 8.33. RAY_BENCH_ABSOLUTE=1 checks the budget itself.
    for (const Level& level : levels) {
        std::size_t vertices = 0, bytes = 0;
        const auto build = [&] {
            Backplot bp = buildBackplot(tp, modelFromWcs, level.tol);
            vertices = bp.lineVertices.size();
            bytes = bp.lineVertices.capacity() * sizeof(BackplotVertex) +
                    bp.moveFirstVertex.capacity() * sizeof(std::uint32_t);
            return bp;
        };
        checkLayout(tp, build()); // the first run also warms the allocator and the caches
        const bench::Sample best = bench::bestOf(3, [&] { static_cast<void>(build()); });
        std::cout << "[sim] backplot of " << kMoves << " mixed moves at " << level.tol << " mm (tier " << level.tier
                  << ", budget " << level.budgetMs << " ms on its reference machine): " << best.ms
                  << " ms (best of 3), " << vertices << " vertices, " << (static_cast<double>(bytes) / 1e6) << " MB ("
                  << sizeof(BackplotVertex) << " bytes per vertex)\n";
        if (level.checked && optimisedBuild()) {
            bench::judge({std::string("backplot of 1 M moves, tier ") + level.tier, level.budgetMs}, best);
        }
        // T-100: the build src/api uses, in chunks on the job system's 8 workers (ray_sim/backplot_chunked.h); the
        // best of 3 after a warm-up, on the wall clock. Printed, not judged.
        {
            JobContext ctx;
            const auto chunkedBuild = [&] {
                Result<Backplot> bp =
                    sim::detail::buildBackplotChunked(tp, modelFromWcs, level.tol, nullptr, jobs(), ctx);
                REQUIRE(bp.has_value());
                return std::move(*bp);
            };
            requireSameBackplot(build(), chunkedBuild());
            double bestMs = 1e300;
            for (int i = 0; i < 3; ++i) {
                const auto t0 = std::chrono::steady_clock::now();
                static_cast<void>(chunkedBuild());
                bestMs = std::min(
                    bestMs, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            }
            std::cout << "[sim] backplot of " << kMoves << " mixed moves at " << level.tol << " mm (tier " << level.tier
                      << "), in chunks on " << jobs().workerCount() << " workers: " << bestMs << " ms (best of 3)\n";
        }
    }
    bench::finish();
}
