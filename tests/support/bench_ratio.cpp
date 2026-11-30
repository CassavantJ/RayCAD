// Timing checks against a reference workload (bench_ratio.h says what and why).
#include "bench_ratio.h"

#include <catch2/reporters/catch_reporter_event_listener.hpp>
#include <catch2/reporters/catch_reporter_registrars.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <intrin.h>
#else
#include <time.h>
#endif

namespace ray::bench {

namespace {

std::mutex& unsteadyMutex()
{
    static std::mutex m;
    return m;
}
// The checks of the running test case that could not be judged, and whether any test case of the run had such.
std::vector<std::string>& unsteadyChecks()
{
    static std::vector<std::string> v;
    return v;
}
std::atomic<bool> g_anyUnsteady{false};

volatile std::uint64_t g_sink = 0;

double envNumber(const char* name, double fallback)
{
    const char* text = std::getenv(name);
    if (text == nullptr || *text == '\0')
        return fallback;
    char* end = nullptr;
    const double v = std::strtod(text, &end);
    return end != text ? v : fallback;
}

std::string fixed(double v, int digits)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", digits, v);
    return buf;
}

} // namespace

// The development machine: i9-13900K (8 P-cores with hyper-threading, 16 E-cores), Windows 11, MSVC 19.51 Release.
// ray_cam_adaptive_tests "[.bench-reference]" prints the best of 200 references on 1, 4 and 8 threads (T-080 round 9,
// 2026-11-29). On one thread: 18.0 ms, the same in every run (pinned to a P-core, and unpinned); pinned to an E-core
// 29.3 ms. On 4 and 8 threads: PROVISIONAL, taken as the one-thread 18.0 ms. The best measured were 19.7 and 24.1 ms,
// but only with the machine 72 to 86% busy with other agents' work (it was never quiet that day), and a busy machine
// can only make them longer: on a quiet one each thread runs its own copy on a P-core of its own (there are 8), so the
// one-thread time is their floor. (Taking the busy 24.1 ms made the 8-worker allowances 25% tighter than the quiet
// budgets: the facing plate's High seek, 204 ms against 100, read 4.92 against 4.15.) Measure them on a quiet machine
// and change these, and only these, when the reference workload changes.
double idleReferenceMs(int threads)
{
    switch (threads) {
    case 1:
        return 18.0;
    case 4:
        return 18.0;
    case 8:
        return 18.0;
    default:
        FAIL_CHECK("bench::idleReferenceMs: no idle time measured for " << threads << " threads");
        return 1e300;
    }
}

bool absoluteMode()
{
    const char* text = std::getenv("RAY_BENCH_ABSOLUTE");
    return text != nullptr && std::strcmp(text, "1") == 0;
}

double injectedSlowdown()
{
    return std::max(1.0, envNumber("RAY_BENCH_SLOWDOWN", 1.0));
}

namespace {

// The reference's two parts, about two fifths and three fifths of its time on a P-core: so that on an E-core it is
// slower by about the factor the CAM work is (measured pinned to one processor, T-080 round 9: the chain alone 1.12
// times slower on an E-core, the chase alone 1.85, the islands pocket 1.57; the mix about 1.57).
constexpr int kFpSteps = 5'700'000;
constexpr int kChaseSteps = 3'500'000;

// A random cycle through 131,072 slots (512 KB): every step's address is the value read by the one before.
const std::vector<std::uint32_t>& chaseRing()
{
    static const std::vector<std::uint32_t> ring = [] {
        constexpr std::uint32_t kSlots = 131072;
        std::vector<std::uint32_t> order(kSlots);
        for (std::uint32_t i = 0; i < kSlots; ++i)
            order[i] = i;
        std::uint64_t s = 12345;
        for (std::uint32_t i = kSlots - 1; i > 0; --i) {
            s = s * 6364136223846793005ull + 1442695040888963407ull;
            std::swap(order[i], order[static_cast<std::uint32_t>((s >> 33) % (i + 1))]);
        }
        std::vector<std::uint32_t> next(kSlots);
        for (std::uint32_t i = 0; i < kSlots; ++i)
            next[order[i]] = order[(i + 1) % kSlots];
        return next;
    }();
    return ring;
}

} // namespace

std::uint64_t referenceWork() noexcept
{
    // A dependent floating-point chain: one multiply-add after another, no memory. Tracks the core's clock.
    double x = 1.0;
    for (int i = 0; i < kFpSteps; ++i)
        x = x * 1.0000001 + 1e-9;
    // A pointer chase through a 512 KB ring: in the core's L2 cache (2 MB on a P-core, 4 MB shared by four E-cores),
    // never in memory. Tracks the cost of a cache miss on the core, which is what makes the CAM and sim work about
    // 1.7 times slower on an E-core where arithmetic alone is 1.1 times slower (bench_ratio.h).
    const std::vector<std::uint32_t>& ring = chaseRing();
    std::uint32_t p = 0;
    std::uint64_t acc = 0;
    for (int i = 0; i < kChaseSteps; ++i) {
        p = ring[p];
        acc += p;
    }
    std::uint64_t bits = 0;
    std::memcpy(&bits, &x, sizeof bits);
    return acc ^ bits;
}

namespace {

#ifdef _WIN32
// Time-stamp counter ticks per ms, measured once against the steady clock over 50 ms.
double tscPerMs()
{
    static const double rate = [] {
        const Clock::time_point t0 = Clock::now();
        const std::uint64_t c0 = __rdtsc();
        while (Clock::now() - t0 < std::chrono::milliseconds(50)) {
        }
        const std::uint64_t c1 = __rdtsc();
        return static_cast<double>(c1 - c0) / std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    }();
    return rate;
}
#endif

} // namespace

double threadMs()
{
#ifdef _WIN32
    ULONG64 cycles = 0;
    QueryThreadCycleTime(GetCurrentThread(), &cycles);
    return static_cast<double>(cycles) / tscPerMs();
#else
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return static_cast<double>(ts.tv_sec) * 1e3 + static_cast<double>(ts.tv_nsec) * 1e-6;
#endif
}

Timed reference(int threads)
{
    threads = std::max(1, threads);
    static_cast<void>(chaseRing()); // made once, before any timing
#ifdef _WIN32
    static_cast<void>(tscPerMs());
#endif
    if (threads == 1) {
        const Clock::time_point t0 = Clock::now();
        const double c0 = threadMs();
        g_sink = g_sink + referenceWork();
        const double c1 = threadMs();
        return {std::chrono::duration<double, std::milli>(Clock::now() - t0).count(), c1 - c0};
    }
    // All at once: the helpers wait for the start, then the calling thread runs its own share; the time is until the
    // last one ends.
    std::atomic<bool> go{false};
    std::atomic<int> ready{0};
    std::vector<std::thread> helpers;
    helpers.reserve(static_cast<std::size_t>(threads - 1));
    for (int i = 1; i < threads; ++i) {
        helpers.emplace_back([&] {
            ready.fetch_add(1);
            while (!go.load(std::memory_order_acquire))
                std::this_thread::yield();
            g_sink = g_sink + referenceWork();
        });
    }
    while (ready.load() < threads - 1)
        std::this_thread::yield();
    const Clock::time_point t0 = Clock::now();
    go.store(true, std::memory_order_release);
    g_sink = g_sink + referenceWork();
    for (std::thread& t : helpers)
        t.join();
    return {std::chrono::duration<double, std::milli>(Clock::now() - t0).count(), -1};
}

namespace {
thread_local bool t_noSibling = false;
} // namespace

int noSiblingProcessor()
{
#ifdef _WIN32
    static const int chosen = [] {
        DWORD_PTR processMask = 0, systemMask = 0;
        if (!GetProcessAffinityMask(GetCurrentProcess(), &processMask, &systemMask))
            return -1;
        DWORD length = 0;
        GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &length);
        std::vector<unsigned char> buffer(length);
        auto* first = reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buffer.data());
        if (length == 0 || !GetLogicalProcessorInformationEx(RelationProcessorCore, first, &length))
            return -1;
        int found = -1;
        for (DWORD at = 0; at < length;) {
            const auto* info = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buffer.data() + at);
            if (info->Relationship == RelationProcessorCore && info->Processor.GroupCount == 1 &&
                info->Processor.GroupMask[0].Group == 0) {
                const KAFFINITY mask = info->Processor.GroupMask[0].Mask;
                const bool single = mask != 0 && (mask & (mask - 1)) == 0;
                if (single && (mask & processMask) != 0) {
                    int index = 0;
                    while (((mask >> index) & 1) == 0)
                        ++index;
                    found = index;
                }
            }
            at += info->Size;
        }
        return found;
    }();
    return chosen;
#else
    return -1;
#endif
}

NoSiblingScope::NoSiblingScope() : previous_(t_noSibling)
{
    t_noSibling = true;
}

NoSiblingScope::~NoSiblingScope()
{
    t_noSibling = previous_;
}

PinToProcessor::PinToProcessor()
{
#ifdef _WIN32
    int target = static_cast<int>(GetCurrentProcessorNumber());
    if (t_noSibling && noSiblingProcessor() >= 0) {
        target = noSiblingProcessor();
        noSibling_ = true;
    }
    if (target >= 0 && target < 64) {
        previous_ = static_cast<std::uintptr_t>(SetThreadAffinityMask(GetCurrentThread(), DWORD_PTR(1) << target));
        if (previous_ != 0) {
            processor_ = target;
            if (noSibling_)
                SwitchToThread(); // move there now, before the first reference
        } else {
            noSibling_ = false;
        }
    }
#endif
}

PinToProcessor::~PinToProcessor()
{
#ifdef _WIN32
    if (previous_ != 0)
        SetThreadAffinityMask(GetCurrentThread(), static_cast<DWORD_PTR>(previous_));
#endif
}
Span::Span() : wall0_(Clock::now()), thread0_(threadMs()) {}

void Span::stretch()
{
    const double factor = injectedSlowdown();
    if (factor <= 1.0)
        return;
    const double until = threadMs() + (threadMs() - thread0_) * (factor - 1.0);
    double x = 1.0;
    while (threadMs() < until) {
        for (int i = 0; i < 1000; ++i)
            x = x * 1.0000001 + 1e-9;
    }
    g_sink = g_sink + static_cast<std::uint64_t>(x);
}

Timed Span::elapsed() const
{
    return {std::chrono::duration<double, std::milli>(Clock::now() - wall0_).count(), threadMs() - thread0_};
}

void stretchSince(Clock::time_point start)
{
    const double factor = injectedSlowdown();
    if (factor <= 1.0)
        return;
    const Clock::duration took = Clock::now() - start;
    const Clock::time_point until = Clock::now() + std::chrono::duration_cast<Clock::duration>(took * (factor - 1.0));
    double x = 1.0;
    while (Clock::now() < until) {
        for (int i = 0; i < 1000; ++i)
            x = x * 1.0000001 + 1e-9;
    }
    g_sink = g_sink + static_cast<std::uint64_t>(x);
}

double Sample::spread() const
{
    const double lo = std::min(refFirst(), refSecond());
    const double hi = std::max(refFirst(), refSecond());
    return lo > 0 ? hi / lo : 1e9;
}

double Sample::pessimisticRatio() const
{
    const double lo = std::min(refFirst(), refSecond());
    return lo > 0 ? work() / lo : 1e300;
}

double Sample::optimisticRatio() const
{
    const double hi = std::max(refFirst(), refSecond());
    return hi > 0 ? work() / hi : 0;
}
Sample better(const Sample& a, const Sample& b)
{
    if (a.steady() != b.steady())
        return a.steady() ? a : b;
    if (absoluteMode())
        return a.ms <= b.ms ? a : b;
    return a.ratio() <= b.ratio() ? a : b;
}

Sample worse(const Sample& a, const Sample& b)
{
    // An unsteady sample counts at its highest ratio (against the faster of its two references).
    const auto key = [](const Sample& s) {
        return s.steady() ? s.ratio() : s.pessimisticRatio();
    };
    const bool aWorse = absoluteMode() ? a.ms >= b.ms : key(a) >= key(b);
    Sample out = aWorse ? a : b;
    out.partUnsteady = !a.steady() || !b.steady();
    return out;
}

void judge(const Check& check, const Sample& sample)
{
    const double ratioBudget = check.ratioBudget();
    std::string line =
        check.what + ": " + fixed(sample.ms, 1) + " ms (budget " + fixed(check.budgetMs, 1) +
        " ms on the development machine, quiet); " + fixed(sample.ratio(), 2) + " times the reference (allowed " +
        fixed(ratioBudget, 2) + " = " + fixed(check.budgetMs, 1) + " / " + fixed(idleReferenceMs(check.threads), 1) +
        " ms), " +
        (sample.onThread()
             ? "the thread's own running time " + fixed(sample.threadMs, 1) + " ms, reference " +
                   fixed(sample.refBeforeThreadMs, 1) + " and " + fixed(sample.refAfterThreadMs, 1) + " ms (wall " +
                   fixed(sample.refBeforeMs, 1) + " and " + fixed(sample.refAfterMs, 1) + ") on 1 thread"
             : "wall clock, reference " + fixed(sample.refBeforeMs, 1) + " and " + fixed(sample.refAfterMs, 1) +
                   " ms on " + std::to_string(check.threads) + (check.threads == 1 ? " thread" : " threads"));
    if (sample.processor >= 0)
        line += ", pinned to logical processor " + std::to_string(sample.processor) +
                (sample.noSibling ? " (a core with no hyper-threading sibling)" : "");
    std::printf("[bench] %s%s\n", line.c_str(),
                absoluteMode()    ? " [absolute]"
                : sample.steady() ? ""
                                  : " [not steady]");
    std::fflush(stdout);
    if (absoluteMode()) {
        WARN(line << " [RAY_BENCH_ABSOLUTE: the absolute budget is checked]");
        INFO(line);
        CHECK(sample.ms <= check.budgetMs);
        return;
    }
    if (!sample.steady()) {
        // The references disagree, but the verdict may not depend on which of them held during the work: within the
        // limit even against the faster one, or over it even against the slower one.
        if (sample.pessimisticRatio() <= ratioBudget) {
            line += " [references " + fixed(sample.spread(), 2) + " apart; within the limit against either]";
            WARN(line);
            INFO(line);
            CHECK(sample.pessimisticRatio() <= ratioBudget);
            return;
        }
        if (sample.optimisticRatio() > ratioBudget) {
            line += " [references " + fixed(sample.spread(), 2) + " apart; over the limit against either]";
            WARN(line);
            INFO(line);
            CHECK(sample.optimisticRatio() <= ratioBudget);
            return;
        }
        line += " [NOT JUDGED: the machine changed under the measurement, references " + fixed(sample.spread(), 2) +
                " apart, and the verdict depends on which held]";
        WARN(line);
        std::lock_guard<std::mutex> lock(unsteadyMutex());
        unsteadyChecks().push_back(line);
        return;
    }
    WARN(line);
    INFO(line);
    CHECK(sample.ratio() <= ratioBudget);
}

void finish()
{
    std::vector<std::string> unsteady;
    {
        std::lock_guard<std::mutex> lock(unsteadyMutex());
        unsteady.swap(unsteadyChecks());
    }
    if (unsteady.empty())
        return;
    g_anyUnsteady.store(true);
    std::ostringstream text;
    text << "MACHINE TOO UNSTEADY: " << unsteady.size()
         << " timing check(s) could not be judged (no sample whose references agreed within " << kMaxSpread << " in "
         << kMaxTries << " tries); this is not a pass. Rerun alone.";
    for (const std::string& u : unsteady)
        text << "\n  " << u;
    SKIP(text.str());
}

namespace {

// Exits with Catch2's "all test cases skipped" code (4) when a timing check could not be judged and nothing failed, so
// that ctest (SKIP_RETURN_CODE 4) reports the test as skipped rather than passed.
class UnsteadyExitListener : public Catch::EventListenerBase {
public:
    using Catch::EventListenerBase::EventListenerBase;
    void testRunEnded(const Catch::TestRunStats& stats) override
    {
        if (g_anyUnsteady.load() && stats.totals.assertions.failed == 0 && stats.totals.testCases.failed == 0) {
            std::fputs("bench_ratio: a timing check could not be judged (machine too unsteady): exit code 4\n", stdout);
            std::fflush(stdout);
            std::fflush(stderr);
            std::_Exit(4);
        }
    }
};

} // namespace

} // namespace ray::bench

CATCH_REGISTER_LISTENER(ray::bench::UnsteadyExitListener)

// The idle times above: the best of 200 references on 1, 4 and 8 threads, printed. Hidden; run by hand with the machine
// otherwise idle.
TEST_CASE("bench_ratio: the reference's idle time", "[.bench-reference]")
{
    for (const int threads : {1, 4, 8}) {
        double best = 1e300, sum = 0;
        for (int i = 0; i < 200; ++i) {
            const double ms = ray::bench::referenceMs(threads);
            best = std::min(best, ms);
            sum += ms;
        }
        std::printf("bench reference on %d thread(s): best %.2f ms, mean %.2f ms of 200\n", threads, best, sum / 200);
    }
}
