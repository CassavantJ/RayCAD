// Compute-bound timing checks judged against a reference workload (the [wallclock] run-time budgets of the CAM, sim
// and naming tests). docs/KNOWN_FLAKES.md, "Timing checks", says how to read their output.
//
// A wall-clock budget such as "the islands pocket in 3 s" holds on a quiet machine. Beside other work (builds, other
// tests, the normal case on a developer's machine) the same code runs slower: the clock drops when many cores are busy,
// Windows may run the thread on an E-core (about 1.7 times slower on this project's i9-13900K), and a hyper-thread
// sibling shares the core. So by default each measurement is bracketed by a reference workload timed on the same thread
// just before and just after it, and the check is on the ratio of the two: work time / reference time. The reference
// tracks the clock and the core it runs on, so the ratio stays put where the absolute time does not, while code that
// got slower still moves the ratio. Work on the calling thread is timed by the thread's own running time (not the time
// it waited for a processor when there was more work than processors), with the thread kept on one logical processor
// for the references and the work (PinToProcessor: Windows moves a thread between P- and E-cores in the middle of a
// run of seconds); work on several threads by the wall clock, its reference on as many threads.
//   - The reference (referenceWork in bench_ratio.cpp): a dependent floating-point chain (tracks the clock) and a
//     pointer chase through a 512 KB ring (tracks what a cache miss costs on the core: it stays in the core's L2 cache,
//     never in memory). Deterministic, single-threaded, 18 ms on a P-core. Arithmetic alone in L1 cache is only about
//     1.1 times slower on an E-core of the development machine, while the CAM work is about 1.6 times slower there, as
//     the L2 chase is (1.85): the mix is about 1.6. For work spread over N threads it runs on N threads at once
//     (referenceMs(N)), so that cores taken by other work count as they do for the work itself.
//   - A sample whose two references disagree by more than kMaxSpread (the machine changed while it ran) is discarded
//     and taken again, up to a bound. When no steady sample can be had the check is judged only if the verdict is the
//     same against either reference; else it is not judged, and the test case is reported as skipped, with "machine too
//     unsteady" and the numbers (finish() below; ctest shows it as skipped).
//   - The allowed ratio of a check is its absolute budget over the reference's idle time on the development machine
//     (idleReferenceMs): on that machine, quiet, the ratio check and the absolute one are the same check.
//   - RAY_BENCH_ABSOLUTE=1: the absolute budgets are asserted instead (the M8 performance pass, on a quiet machine).
//   - RAY_BENCH_SLOWDOWN=<factor> (test-only): every bracketed measurement spins on its thread for (factor - 1) times
//     the time it took, inside the timed span: the work made that much slower, to show the checks catch it.
// The absolute times are always printed.
#pragma once

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

namespace ray::bench {

using Clock = std::chrono::steady_clock;

// The reference's best time on the development machine (i9-13900K, Windows 11, MSVC Release), measured with the
// machine otherwise idle: on 1 thread, and on 4 and 8 threads at once. bench_ratio.cpp says how they were measured.
double idleReferenceMs(int threads);

// Two references that differ by more than this factor: the sample is discarded.
inline constexpr double kMaxSpread = 1.25;
// Tries for one steady sample before the check gives up on the machine.
inline constexpr int kMaxTries = 6;

// RAY_BENCH_ABSOLUTE=1.
bool absoluteMode();
// RAY_BENCH_SLOWDOWN, or 1.
double injectedSlowdown();

// The reference workload, once, on the calling thread. Returns a value that depends on all of it.
std::uint64_t referenceWork() noexcept;

// The calling thread's own running time so far, in ms: the time it ran on a processor, not the time it was ready and
// waited for one (Windows: QueryThreadCycleTime, which counts at the time-stamp counter's rate whatever the core's
// clock; elsewhere CLOCK_THREAD_CPUTIME_ID).
double threadMs();

// A time: on the wall clock, and as the calling thread's own running time (negative when the work was not all on the
// calling thread).
struct Timed {
    double wallMs = 0;
    double threadMs = -1;
};

// The reference on `threads` threads at once (the calling thread is one of them); its thread time is the calling
// thread's own, so only on one thread.
Timed reference(int threads = 1);
// Its wall-clock time.
inline double referenceMs(int threads = 1)
{
    return reference(threads).wallMs;
}

// A span of work on the calling thread, from construction: wall clock and the thread's own running time.
class Span {
public:
    Span();
    // With RAY_BENCH_SLOWDOWN: keeps the thread busy until it has run (factor - 1) times as long again as since the
    // start. Call it just before the end of the span.
    void stretch();
    Timed elapsed() const;

private:
    Clock::time_point wall0_;
    double thread0_;
};

// A logical processor that is a whole core, with no hyper-threading sibling (Windows: a core of
// GetLogicalProcessorInformationEx with one logical processor, among those the process may run on), or -1 when the
// machine has none. The last such processor in the system's order.
int noSiblingProcessor();

// While one lives, the calling thread stays on one logical processor (Windows; elsewhere it does nothing): the one it
// was on when it was made, or, inside a NoSiblingScope on a machine that has one, a core with no sibling. Around a
// bracket on one thread: the references and the work run on the same core, so on a machine with two kinds of core a
// thread moved between them in the middle of the work does not make the work look slower or faster than its
// references; and on a core with no sibling, a busy hyper-thread sibling cannot slow the work (the CAM work 1.6 times,
// the reference hardly) where the references do not see it.
class PinToProcessor {
public:
    PinToProcessor();
    ~PinToProcessor();
    PinToProcessor(const PinToProcessor&) = delete;
    PinToProcessor& operator=(const PinToProcessor&) = delete;
    int processor() const { return processor_; } // -1: not pinned
    bool noSibling() const { return noSibling_; }

private:
    std::uintptr_t previous_ = 0;
    int processor_ = -1;
    bool noSibling_ = false;
};

// While one lives, the brackets of the calling thread pin to noSiblingProcessor() when there is one (the checks with
// little to spare: the islands pocket). Without such a core they pin as before, and a failure with a busy sibling is a
// failure (the references cannot tell it): docs/KNOWN_FLAKES.md.
class NoSiblingScope {
public:
    NoSiblingScope();
    ~NoSiblingScope();
    NoSiblingScope(const NoSiblingScope&) = delete;
    NoSiblingScope& operator=(const NoSiblingScope&) = delete;

private:
    bool previous_;
};
// With RAY_BENCH_SLOWDOWN: spins on the calling thread for (factor - 1) times the wall-clock time since `start`, for
// work the test times on the wall clock itself (on other threads). Call it just before reading the span's end.
void stretchSince(Clock::time_point start);

// One measurement. On the calling thread (threadMs set), the ratio is of the thread's own running times, so a machine
// with more work than processors does not make it slower by the time the thread waited; on several threads it is of
// the wall-clock times.
struct Sample {
    double ms = 0;          // the work, wall clock
    double refBeforeMs = 0; // the reference just before it, wall clock
    double refAfterMs = 0;  // and just after
    double threadMs = -1;   // the work, the calling thread's own running time (negative: not measured)
    double refBeforeThreadMs = -1, refAfterThreadMs = -1;
    bool partUnsteady = false; // the worst of several samples (worse()), one of which was not steady
    int processor = -1;        // the logical processor it was pinned to (-1: not pinned)
    bool noSibling = false;    // that processor is a core with no hyper-threading sibling
    bool onThread() const { return threadMs >= 0 && refBeforeThreadMs > 0 && refAfterThreadMs > 0; }
    double work() const { return onThread() ? threadMs : ms; }
    double refFirst() const { return onThread() ? refBeforeThreadMs : refBeforeMs; }
    double refSecond() const { return onThread() ? refAfterThreadMs : refAfterMs; }
    double refMs() const { return 0.5 * (refFirst() + refSecond()); }
    double ratio() const { return refMs() > 0 ? work() / refMs() : 0; }
    // The ratio against the faster and against the slower of the two references.
    double pessimisticRatio() const;
    double optimisticRatio() const;
    double spread() const;
    bool steady() const { return !partUnsteady && spread() <= kMaxSpread; }
    void setWork(const Timed& t)
    {
        ms = t.wallMs;
        threadMs = t.threadMs;
    }
};

// Times `work` between two references on `threads` threads. `work` either returns nothing (the bracket times it, on
// the calling thread when `threads` is 1), or returns a Timed (a Span's elapsed(), after its stretch()) or a double
// (wall ms, after stretchSince) that it timed itself.
template <class F>
Sample bracket(F&& work, int threads = 1)
{
    Sample s;
    std::optional<PinToProcessor> pin;
    if (threads == 1) {
        pin.emplace();
        s.processor = pin->processor();
        s.noSibling = pin->noSibling();
    }
    const Timed before = reference(threads);
    s.refBeforeMs = before.wallMs;
    s.refBeforeThreadMs = before.threadMs;
    using R = std::invoke_result_t<F&>;
    if constexpr (std::is_void_v<R>) {
        Span span;
        work();
        span.stretch();
        Timed t = span.elapsed();
        if (threads != 1)
            t.threadMs = -1;
        s.setWork(t);
    } else if constexpr (std::is_same_v<std::decay_t<R>, Timed>) {
        s.setWork(work());
    } else {
        s.ms = static_cast<double>(work());
    }
    const Timed after = reference(threads);
    s.refAfterMs = after.wallMs;
    s.refAfterThreadMs = after.threadMs;
    return s;
}
// One measurement of `work`, taken again (up to kMaxTries) while its references disagree; in absolute mode taken once.
// The last try is returned when none is steady.
template <class F>
Sample steadySample(F&& work, int threads = 1)
{
    Sample s;
    for (int i = 0; i < (absoluteMode() ? 1 : kMaxTries); ++i) {
        s = bracket(work, threads);
        if (s.steady())
            break;
    }
    return s;
}

// A timing check: what is measured, its absolute budget (ms, on the development machine, quiet) and the threads the
// work runs on.
struct Check {
    std::string what;
    double budgetMs = 0;
    int threads = 1;
    double ratioBudget() const { return budgetMs / idleReferenceMs(threads); }
};

// Judges one measurement (the best, or the worst, of several: the caller picks the sample): prints the absolute time,
// the ratio and both budgets; asserts the absolute budget in absolute mode, else the ratio, unless the sample is not
// steady (then the test case is reported as skipped by finish()).
void judge(const Check& check, const Sample& sample);

// The better of two samples of the same work: a steady one before one that is not, then the lower ratio (the lower
// time in absolute mode).
Sample better(const Sample& a, const Sample& b);
// The worse of two samples of different work judged against the same limit (the higher ratio, or time), for a check
// on the worst of several measurements; it is not steady if either is not.
Sample worse(const Sample& a, const Sample& b);

// The best of `n` samples (steadySample each).
template <class F>
Sample bestOf(int n, F&& work, int threads = 1)
{
    Sample best = steadySample(work, threads);
    for (int i = 1; i < n; ++i)
        best = better(best, steadySample(work, threads));
    return best;
}

// At the end of a test case that judged timing checks: if any could not be judged for an unsteady machine, reports the
// case as skipped (SKIP, with the checks and their numbers), and the whole run exits with Catch2's "all skipped" code
// 4 when nothing failed (the listener in bench_ratio.cpp), so ctest shows the test as skipped, not passed.
void finish();

} // namespace ray::bench
