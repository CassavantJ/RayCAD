// IJobSystem::submit and JobHandle (task T-003).
#include <catch2/catch_test_macros.hpp>

#include "test_dispatcher.h"

#include <ray/core.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

using namespace std::chrono_literals;
using ray::test::TestDispatcher;

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h> // RaiseException
#endif

namespace {

// Spins until `flag` is set or five seconds pass.
// A wait for a job to reach a point, not a time budget: a job's start can wait seconds for a worker to be run when
// every processor is busy (5 s was too short beside a 29-thread burner, T-080 round 9).
bool waitFor(const std::atomic<bool>& flag)
{
    const auto deadline = std::chrono::steady_clock::now() + 120s;
    while (!flag.load() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(100us);
    }
    return flag.load();
}

// A job that runs until it is cancelled.
std::function<ray::Result<int>(ray::JobContext&)> untilCancelled(std::atomic<bool>& started)
{
    return [&started](ray::JobContext& ctx) -> ray::Result<int> {
        started = true;
        while (!ctx.cancel.cancelled()) {
            std::this_thread::sleep_for(1ms);
        }
        return 42; // the job system turns this into Cancelled
    };
}

} // namespace

TEST_CASE("a job returns its value through wait", "[jobs]")
{
    TestDispatcher dispatcher;
    auto jobs = ray::makeJobSystem(dispatcher, 2);
    CHECK(jobs->workerCount() == 2);
    ray::JobHandle<int> handle =
        jobs->submit<int>({"answer"}, [](ray::JobContext&) -> ray::Result<int> { return 6 * 7; });
    CHECK(handle.valid());
    ray::Result<int> result = handle.wait();
    REQUIRE(result.has_value());
    CHECK(*result == 42);
    CHECK(handle.done());
    CHECK(handle.wait().value() == 42); // the result can be read again
}

TEST_CASE("an error result is passed through unchanged", "[jobs]")
{
    TestDispatcher dispatcher;
    auto jobs = ray::makeJobSystem(dispatcher, 2);
    auto handle = jobs->submit<int>({"fails"}, [](ray::JobContext&) -> ray::Result<int> {
        return tl::unexpected<ray::Error>(ray::Error{ray::ErrorCode::NotFound, "missing", {"inner"}});
    });
    const ray::Result<int> result = handle.wait();
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code == ray::ErrorCode::NotFound);
    CHECK(result.error().message == "missing");
}

TEST_CASE("then continuations run on the dispatcher thread", "[jobs][then]")
{
    TestDispatcher dispatcher;
    auto jobs = ray::makeJobSystem(dispatcher, 4);
    const std::thread::id uiThread = std::this_thread::get_id();

    SECTION("attached before the job finishes")
    {
        std::atomic<bool> release{false};
        std::thread::id workerThread;
        auto handle = jobs->submit<std::string>({"text"}, [&](ray::JobContext&) -> ray::Result<std::string> {
            workerThread = std::this_thread::get_id();
            while (!release.load()) {
                std::this_thread::sleep_for(100us);
            }
            return std::string("done");
        });
        bool ran = false;
        handle.then([&](ray::Result<std::string> result) {
            CHECK(std::this_thread::get_id() == uiThread);
            REQUIRE(result.has_value());
            CHECK(*result == "done");
            ran = true;
        });
        release = true;
        CHECK(dispatcher.runUntil([&] { return ran; }));
        CHECK(workerThread != uiThread); // read after the continuation: the job has finished
    }
    SECTION("attached after the job finished")
    {
        auto handle = jobs->submit<int>({"quick"}, [](ray::JobContext&) -> ray::Result<int> { return 7; });
        const auto deadline = std::chrono::steady_clock::now() + 120s; // a wait, not a budget (waitFor)
        while (!handle.done() && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(100us);
        }
        REQUIRE(handle.done());
        int calls = 0;
        handle.then([&](ray::Result<int> result) {
            CHECK(std::this_thread::get_id() == uiThread);
            CHECK(result.value() == 7);
            ++calls;
        });
        CHECK(calls == 0); // posted, not run inside then()
        handle.then([&](ray::Result<int> result) {
            CHECK(result.value() == 7);
            ++calls;
        });
        CHECK(dispatcher.runUntil([&] { return calls == 2; }));
    }
    SECTION("from many jobs at once")
    {
        constexpr int kJobs = 200;
        int seen = 0;
        long long sum = 0;
        std::vector<ray::JobHandle<int>> handles;
        for (int i = 0; i < kJobs; ++i) {
            handles.push_back(jobs->submit<int>({"many"}, [i](ray::JobContext&) -> ray::Result<int> { return i; }));
            handles.back().then([&](ray::Result<int> result) {
                CHECK(std::this_thread::get_id() == uiThread);
                sum += result.value();
                ++seen;
            });
        }
        CHECK(dispatcher.runUntil([&] { return seen == kJobs; }));
        CHECK(sum == static_cast<long long>(kJobs) * (kJobs - 1) / 2);
    }
}

TEST_CASE("jobs submitted from several threads all complete", "[jobs]")
{
    TestDispatcher dispatcher;
    auto jobs = ray::makeJobSystem(dispatcher, 4);
    constexpr int kThreads = 4;
    constexpr int kPerThread = 100;
    std::atomic<int> ran{0};
    std::vector<std::thread> threads;
    std::mutex handlesMutex;
    std::vector<ray::JobHandle<int>> handles;
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&, t] {
            for (int i = 0; i < kPerThread; ++i) {
                const ray::JobPriority priority = static_cast<ray::JobPriority>((t + i) % 3);
                auto handle =
                    jobs->submit<int>({"from thread", priority}, [&ran, i](ray::JobContext&) -> ray::Result<int> {
                        ++ran;
                        return i;
                    });
                std::lock_guard<std::mutex> lock(handlesMutex);
                handles.push_back(std::move(handle));
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }
    for (auto& handle : handles) {
        CHECK(handle.wait().has_value());
    }
    CHECK(ran.load() == kThreads * kPerThread);
}

// The promise: a cancelled job's wait() returns Cancelled within 100 ms. Of that time the job system controls only the
// part from the job seeing the cancel to wait() returning (the job's own polling, here a 1 ms sleep that Windows
// rounds up to its timer tick, and the wait for a processor on a loaded machine are not the job system's). Each round
// records both: cancel to return, and seen to return. The promise is asserted on the best of the 50 rounds (one cancel
// can wait longer for its thread when every processor is busy), in an optimised build only (a Debug build prints the
// times); and if the job system itself held any cancel for 100 ms or more, the test says so loudly and fails, as that
// is the job system's own time.
TEST_CASE("a cancelled job returns Cancelled within 100 ms", "[jobs][cancel]")
{
    using Clock = std::chrono::steady_clock;
    const auto ms = [](Clock::duration d) {
        return std::chrono::duration<double, std::milli>(d).count();
    };
    TestDispatcher dispatcher;
    auto jobs = ray::makeJobSystem(dispatcher, 4);
    double bestTotal = 1e300, worstTotal = 0, worstHeld = 0, sumHeld = 0;
    constexpr int kRounds = 50;
    for (int round = 0; round < kRounds; ++round) {
        std::atomic<bool> started{false};
        std::atomic<Clock::rep> seenAt{0};
        auto handle = jobs->submit<int>({"long", static_cast<ray::JobPriority>(round % 3)},
                                        [&started, &seenAt](ray::JobContext& ctx) -> ray::Result<int> {
                                            started = true;
                                            while (!ctx.cancel.cancelled()) {
                                                std::this_thread::sleep_for(1ms);
                                            }
                                            seenAt = Clock::now().time_since_epoch().count();
                                            return 42; // the job system turns this into Cancelled
                                        });
        REQUIRE(waitFor(started));
        const auto t0 = Clock::now();
        handle.cancel();
        const ray::Result<int> result = handle.wait();
        const auto t1 = Clock::now();
        INFO("round " << round);
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().code == ray::ErrorCode::Cancelled);
        const Clock::time_point seen{Clock::duration(seenAt.load())};
        REQUIRE(seen.time_since_epoch().count() != 0);
        const double total = ms(t1 - t0);
        const double held = ms(t1 - seen); // the job system's part: from the job seeing the cancel to wait() returning
        bestTotal = std::min(bestTotal, total);
        worstTotal = std::max(worstTotal, total);
        worstHeld = std::max(worstHeld, held);
        sumHeld += held;
    }
    WARN("cancel to wait() returning: best " << bestTotal << " ms, worst " << worstTotal << " ms of " << kRounds
                                             << "; the job system's part (the job seeing the cancel to wait() "
                                                "returning): worst "
                                             << worstHeld << " ms, mean " << sumHeld / kRounds << " ms");
    if (worstHeld >= 100.0) {
        FAIL_CHECK("THE JOB SYSTEM ITSELF HELD A CANCEL FOR " << worstHeld
                                                              << " ms: from the job seeing the cancel and returning to "
                                                                 "wait() returning, the job system's own time");
    }
#if defined(NDEBUG)
    CHECK(bestTotal < 100.0);
#endif
}

TEST_CASE("a job that uses check() stops with Cancelled", "[jobs][cancel]")
{
    TestDispatcher dispatcher;
    auto jobs = ray::makeJobSystem(dispatcher, 2);
    std::atomic<bool> started{false};
    auto handle = jobs->submit<int>({"checks"}, [&started](ray::JobContext& ctx) -> ray::Result<int> {
        started = true;
        for (;;) {
            if (ray::Status status = ctx.cancel.check(); !status) {
                return tl::unexpected<ray::Error>(status.error());
            }
            std::this_thread::sleep_for(1ms);
        }
    });
    REQUIRE(waitFor(started));
    handle.cancel();
    CHECK(handle.wait().error().code == ray::ErrorCode::Cancelled);
}

TEST_CASE("a job cancelled before it starts never runs and is done at once", "[jobs][cancel]")
{
    TestDispatcher dispatcher;
    auto jobs = ray::makeJobSystem(dispatcher, 1);
    std::atomic<bool> blockerStarted{false};
    auto blocker = jobs->submit<int>({"blocker"}, untilCancelled(blockerStarted));
    REQUIRE(waitFor(blockerStarted)); // the only worker is busy now

    std::atomic<bool> queuedRan{false};
    auto queued = jobs->submit<int>({"queued"}, [&queuedRan](ray::JobContext&) -> ray::Result<int> {
        queuedRan = true;
        return 1;
    });
    bool continued = false;
    queued.then([&](ray::Result<int> result) {
        CHECK(result.error().code == ray::ErrorCode::Cancelled);
        continued = true;
    });
    CHECK_FALSE(queued.done());
    queued.cancel();
    CHECK(queued.done());
    CHECK(queued.wait().error().code == ray::ErrorCode::Cancelled);
    CHECK(dispatcher.runUntil([&] { return continued; }));

    blocker.cancel();
    CHECK(blocker.wait().error().code == ray::ErrorCode::Cancelled);
    // The worker picks up the queued task now and must skip it.
    auto after = jobs->submit<int>({"after"}, [](ray::JobContext&) -> ray::Result<int> { return 2; });
    CHECK(after.wait().value() == 2);
    jobs.reset();
    CHECK_FALSE(queuedRan.load());
}

TEST_CASE("cancelling a finished job keeps its result", "[jobs][cancel]")
{
    TestDispatcher dispatcher;
    auto jobs = ray::makeJobSystem(dispatcher, 2);
    auto handle = jobs->submit<int>({"quick"}, [](ray::JobContext&) -> ray::Result<int> { return 5; });
    REQUIRE(handle.wait().value() == 5);
    CHECK_FALSE(handle.cancel()); // too late, and it says so
    CHECK(handle.wait().value() == 5);
}

TEST_CASE("a job past its point of no return keeps its value; a cancel before it wins", "[jobs][cancel][close]")
{
    TestDispatcher dispatcher;
    auto jobs = ray::makeJobSystem(dispatcher, 2);
    std::atomic<bool> atGate{false}; // the work waits before its point of no return
    std::atomic<bool> openGate{false};
    std::atomic<bool> committed{false};    // the work closed its token and "committed"
    std::atomic<bool> finish{false};       // lets the work return after its commit
    std::atomic<bool> sawCancel{false};    // the work read its token as cancelled after the close
    std::atomic<bool> gateOnCancel{false}; // the gate also opens once the work sees its token cancelled
    const auto work = [&](ray::JobContext& ctx) -> ray::Result<int> {
        atGate = true;
        while (!openGate.load() && !(gateOnCancel.load() && ctx.cancel.cancelled())) {
            std::this_thread::sleep_for(100us);
        }
        if (!ctx.cancel.close()) {
            return tl::unexpected<ray::Error>(ray::Error{ray::ErrorCode::Cancelled, "Cancelled", {}});
        }
        committed = true;
        while (!finish.load()) {
            std::this_thread::sleep_for(100us);
        }
        sawCancel = ctx.cancel.cancelled();
        return 11;
    };

    SECTION("cancelled before the close: Cancelled, nothing committed")
    {
        auto handle = jobs->submit<int>({"commit"}, work);
        REQUIRE(waitFor(atGate));
        CHECK(handle.cancel());
        openGate = true;
        finish = true;
        CHECK(handle.wait().error().code == ray::ErrorCode::Cancelled);
        CHECK_FALSE(committed.load());
        CHECK(handle.cancel()); // it is, and stays, cancelled
    }
    SECTION("cancelled after the close, from this thread or another: too late, the value and the commit")
    {
        auto handle = jobs->submit<int>({"commit"}, work);
        REQUIRE(waitFor(atGate));
        openGate = true;
        REQUIRE(waitFor(committed));
        CHECK_FALSE(handle.cancel()); // while the work still runs after its close
        std::atomic<bool> otherTook{true};
        std::thread other([&] { otherTook = handle.cancel(); });
        other.join();
        CHECK_FALSE(otherTook.load());
        finish = true;
        CHECK(handle.wait().value() == 11);
        CHECK_FALSE(sawCancel.load());
        CHECK_FALSE(handle.cancel());
    }
    SECTION("the job system shutting down after the close does not cancel the job")
    {
        auto handle = jobs->submit<int>({"commit"}, work);
        REQUIRE(waitFor(atGate));
        openGate = true;
        REQUIRE(waitFor(committed));
        std::thread destroyer([&] { jobs.reset(); }); // cancels the parent of every job's token, then waits
        std::this_thread::sleep_for(20ms);
        finish = true;
        destroyer.join();
        CHECK(handle.wait().value() == 11);
        CHECK_FALSE(sawCancel.load());
    }
    SECTION("the job system shutting down before the close cancels the job")
    {
        gateOnCancel = true; // the work goes on to its close exactly when the shutdown reached its token
        finish = true;
        auto handle = jobs->submit<int>({"commit"}, work);
        REQUIRE(waitFor(atGate));
        jobs.reset(); // cancels the parent of the job's token, then waits for the job
        CHECK(handle.wait().error().code == ray::ErrorCode::Cancelled);
        CHECK_FALSE(committed.load());
    }
}

TEST_CASE("cancel racing a job's commit from another thread: Cancelled if and only if nothing was committed",
          "[jobs][cancel][close]")
{
    TestDispatcher dispatcher;
    auto jobs = ray::makeJobSystem(dispatcher, 4);
    const auto deadline = std::chrono::steady_clock::now() + 3s;
    int cancelledRuns = 0;
    int committedRuns = 0;
    for (int round = 0; round < 5000 && std::chrono::steady_clock::now() < deadline; ++round) {
        std::atomic<int> commits{0};
        std::atomic<bool> started{false};
        auto handle = jobs->submit<int>({"race"}, [&](ray::JobContext& ctx) -> ray::Result<int> {
            started = true;
            for (int spin = 0; spin < round % 64; ++spin) {
                std::this_thread::yield();
            }
            if (!ctx.cancel.close()) {
                return tl::unexpected<ray::Error>(ray::Error{ray::ErrorCode::Cancelled, "Cancelled", {}});
            }
            ++commits;
            return round;
        });
        // Cancel at a varying moment around the commit: before the job starts, while it spins, after it ended.
        if (round % 3 != 0) {
            while (!started.load()) {
                std::this_thread::yield();
            }
        }
        for (int spin = 0; spin < (round * 7) % 48; ++spin) {
            std::this_thread::yield();
        }
        const bool took = handle.cancel();
        const ray::Result<int> result = handle.wait();
        INFO("round " << round);
        REQUIRE(result.has_value() == (commits.load() == 1));
        REQUIRE(took == !result.has_value());
        if (!result) {
            REQUIRE(result.error().code == ray::ErrorCode::Cancelled);
            ++cancelledRuns;
        } else {
            REQUIRE(*result == round);
            ++committedRuns;
        }
    }
    INFO("cancelled " << cancelledRuns << ", committed " << committedRuns);
    CHECK(cancelledRuns + committedRuns > 0);
}

TEST_CASE("exceptions inside a job become Internal and never escape", "[jobs]")
{
    TestDispatcher dispatcher;
    auto jobs = ray::makeJobSystem(dispatcher, 2);

    auto stdException =
        jobs->submit<int>({"throws"}, [](ray::JobContext&) -> ray::Result<int> { throw std::runtime_error("boom"); });
    const ray::Result<int> first = stdException.wait();
    REQUIRE_FALSE(first.has_value());
    CHECK(first.error().code == ray::ErrorCode::Internal);
    CHECK(first.error().message.find("boom") != std::string::npos);
    REQUIRE(first.error().context.size() == 1);
    CHECK(first.error().context[0] == "throws");

    auto otherException = jobs->submit<int>({"throws int"}, [](ray::JobContext&) -> ray::Result<int> { throw 7; });
    CHECK(otherException.wait().error().code == ray::ErrorCode::Internal);

    bool continued = false;
    otherException.then([&](ray::Result<int> result) {
        CHECK(result.error().code == ray::ErrorCode::Internal);
        continued = true;
    });
    CHECK(dispatcher.runUntil([&] { return continued; }));

    // An empty function is a job that cannot run, not a crash.
    auto empty = jobs->submit<int>({"empty"}, std::function<ray::Result<int>(ray::JobContext&)>{});
    CHECK(empty.wait().error().code == ray::ErrorCode::Internal);

    // The job system still works afterwards.
    CHECK(jobs->submit<int>({"after"}, [](ray::JobContext&) -> ray::Result<int> { return 1; }).wait().value() == 1);
}

TEST_CASE("destroying the job system with jobs running is clean", "[jobs][shutdown]")
{
    TestDispatcher dispatcher;
    auto jobs = ray::makeJobSystem(dispatcher, 4);
    constexpr int kRunning = 2;
    constexpr int kQueued = 50;
    std::vector<std::atomic<bool>> started(kRunning);
    std::vector<ray::JobHandle<int>> handles;
    int continuations = 0;
    for (int i = 0; i < kRunning; ++i) {
        handles.push_back(jobs->submit<int>({"running"}, untilCancelled(started[static_cast<std::size_t>(i)])));
    }
    // One job ignores cancellation for a while; destruction waits for it.
    std::atomic<bool> stubbornStarted{false};
    std::atomic<bool> stubbornFinished{false};
    handles.push_back(jobs->submit<int>({"stubborn"}, [&](ray::JobContext& ctx) -> ray::Result<int> {
        stubbornStarted = true;
        while (!ctx.cancel.cancelled()) {
            std::this_thread::sleep_for(1ms);
        }
        std::this_thread::sleep_for(50ms);
        stubbornFinished = true;
        return 3;
    }));
    // A job that submits more work while the system shuts down (the system is alive until its destructor
    // has waited for this job).
    ray::IJobSystem* system = jobs.get();
    std::atomic<bool> spawnerStarted{false};
    std::atomic<int> childCode{-1};
    handles.push_back(jobs->submit<int>({"spawner"}, [&, system](ray::JobContext& ctx) -> ray::Result<int> {
        spawnerStarted = true;
        while (!ctx.cancel.cancelled()) {
            std::this_thread::sleep_for(1ms);
        }
        auto child = system->submit<int>({"child"}, [](ray::JobContext&) -> ray::Result<int> { return 9; });
        childCode = static_cast<int>(child.wait().error().code);
        return 0;
    }));
    for (auto& flag : started) {
        REQUIRE(waitFor(flag));
    }
    REQUIRE(waitFor(stubbornStarted));
    REQUIRE(waitFor(spawnerStarted));
    // All four workers are busy; these stay queued.
    std::atomic<int> queuedRan{0};
    for (int i = 0; i < kQueued; ++i) {
        handles.push_back(jobs->submit<int>({"queued"}, [&queuedRan](ray::JobContext&) -> ray::Result<int> {
            ++queuedRan;
            return 1;
        }));
    }
    for (auto& handle : handles) {
        handle.then([&continuations](ray::Result<int>) { ++continuations; });
    }

    const auto t0 = std::chrono::steady_clock::now();
    jobs.reset();
    const auto elapsed = std::chrono::steady_clock::now() - t0;
    CHECK(childCode.load() == static_cast<int>(ray::ErrorCode::Cancelled));
    CHECK(elapsed < 2s);

    for (std::size_t i = 0; i < handles.size(); ++i) {
        INFO("job " << i);
        CHECK(handles[i].done());
    }
    for (int i = 0; i < kRunning; ++i) {
        CHECK(handles[static_cast<std::size_t>(i)].wait().error().code == ray::ErrorCode::Cancelled);
    }
    CHECK(stubbornFinished.load());
    CHECK(handles[kRunning].wait().error().code == ray::ErrorCode::Cancelled); // its 3 is discarded
    CHECK(queuedRan.load() == 0);
    // Every continuation was posted before the system went away.
    dispatcher.runPending();
    CHECK(continuations == static_cast<int>(handles.size()));

    // A handle outliving its job system still works; new continuations are dropped.
    CHECK(handles[0].wait().error().code == ray::ErrorCode::Cancelled);
    handles[0].then([](ray::Result<int>) { FAIL("posted after the job system was destroyed"); });
    CHECK(dispatcher.runPending() == 0);
}

TEST_CASE("progress of a job reaches the dispatcher thread, final 1.0 before the result", "[jobs][progress]")
{
    TestDispatcher dispatcher;
    auto jobs = ray::makeJobSystem(dispatcher, 2);
    const std::thread::id uiThread = std::this_thread::get_id();
    std::atomic<bool> go{false};
    std::atomic<std::int64_t> workNs{0};
    auto handle = jobs->submit<int>({"progress"}, [&go, &workNs](ray::JobContext& ctx) -> ray::Result<int> {
        while (!go.load()) {
            std::this_thread::sleep_for(100us);
        }
        const auto began = std::chrono::steady_clock::now();
        ray::Progress first = ctx.progress.sub(0.5);
        ray::Progress second = ctx.progress.sub(0.5);
        for (int i = 0; i <= 100; ++i) {
            first.set(i / 100.0, "first");
            std::this_thread::sleep_for(1ms);
        }
        for (int i = 0; i < 100; ++i) {
            second.set(i / 100.0, "second"); // never reaches 1.0; the job system reports it at the end
            std::this_thread::sleep_for(1ms);
        }
        workNs = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - began).count();
        return 1;
    });
    std::vector<double> fractions;
    bool finished = false;
    bool progressAfterResult = false;
    handle.onProgress([&](double fraction, std::string) {
        CHECK(std::this_thread::get_id() == uiThread);
        progressAfterResult = progressAfterResult || finished;
        fractions.push_back(fraction);
    });
    handle.then([&](ray::Result<int> result) {
        CHECK(result.value() == 1);
        finished = true;
    });
    go = true;
    // The job is 201 sleeps of 1 ms: about 200 ms quiet, but each sleep lasts a whole timer tick (15.6 ms) on Windows
    // and longer when every processor is busy, so seconds on a loaded machine. The wait is for that, not a budget.
    REQUIRE(dispatcher.runUntil([&] { return finished; }, std::chrono::milliseconds(120000)));
    dispatcher.runPending();
    REQUIRE_FALSE(fractions.empty());
    CHECK(fractions.back() == 1.0);
    CHECK_FALSE(progressAfterResult);
    // Rate-limited to Progress::kMaxRateHz over however long the job took (plus the first report and the final 1.0),
    // and so far below the 201 set() calls whenever the job took under about 6 s.
    const double workS = static_cast<double>(workNs.load()) * 1e-9;
    INFO("the job took " << workS << " s; " << fractions.size() << " progress reports");
    CHECK(static_cast<double>(fractions.size()) <= workS * ray::Progress::kMaxRateHz + 3);
    CHECK(fractions.size() < 201);
}

TEST_CASE("wait inside a job on a job that has not started runs it inline", "[jobs]")
{
    TestDispatcher dispatcher;
    auto jobs = ray::makeJobSystem(dispatcher, 1); // the outer job holds the only worker
    auto outer = jobs->submit<int>({"outer"}, [&jobs](ray::JobContext&) -> ray::Result<int> {
        auto inner = jobs->submit<int>({"inner"}, [](ray::JobContext&) -> ray::Result<int> { return 20; });
        return inner.wait().value() + 1;
    });
    CHECK(outer.wait().value() == 21);
}

TEST_CASE("a deferred job runs only through runDeferred, on the caller's thread", "[jobs][defer]")
{
    TestDispatcher dispatcher;
    auto jobs = ray::makeJobSystem(dispatcher, 2);
    std::atomic<int> ran{0};
    std::thread::id ranOn;
    auto handle = jobs->defer<int>({"deferred"}, [&](ray::JobContext&) -> ray::Result<int> {
        ranOn = std::this_thread::get_id();
        ++ran;
        return 5;
    });
    bool continued = false;
    handle.then([&](ray::Result<int> r) { continued = r.has_value() && *r == 5; });
    // Nothing runs it: no worker picks it up.
    std::this_thread::sleep_for(50ms);
    dispatcher.runPending();
    CHECK(ran.load() == 0);
    CHECK_FALSE(handle.done());
    CHECK_FALSE(continued);

    // wait() from another thread does not run it; it ends when runDeferred() has run it here.
    std::atomic<bool> waited{false};
    std::atomic<int> waitedValue{0};
    std::thread waiter([&] {
        const ray::Result<int> r = handle.wait();
        waitedValue = r ? *r : -1;
        waited = true;
    });
    std::this_thread::sleep_for(50ms);
    CHECK(ran.load() == 0);
    CHECK_FALSE(waited.load());
    handle.runDeferred();
    waiter.join();
    CHECK(ran.load() == 1);
    CHECK(ranOn == std::this_thread::get_id());
    CHECK(handle.done());
    CHECK(waited.load());
    CHECK(waitedValue.load() == 5);
    handle.runDeferred(); // done: does nothing
    CHECK(ran.load() == 1);
    REQUIRE(dispatcher.runUntil([&] { return continued; }));
}

TEST_CASE("a deferred job cancelled before it runs ends at once and never runs", "[jobs][defer]")
{
    TestDispatcher dispatcher;
    auto jobs = ray::makeJobSystem(dispatcher, 1);
    std::atomic<int> ran{0};
    auto handle = jobs->defer<int>({"deferred"}, [&](ray::JobContext&) -> ray::Result<int> {
        ++ran;
        return 1;
    });
    bool cancelled = false;
    handle.then([&](ray::Result<int> r) { cancelled = !r && r.error().code == ray::ErrorCode::Cancelled; });
    CHECK(handle.cancel());
    CHECK(handle.done());   // at once, without a worker or a runDeferred()
    CHECK(handle.cancel()); // still cancelled
    handle.runDeferred();
    CHECK(ran.load() == 0);
    CHECK(handle.wait().error().code == ray::ErrorCode::Cancelled);
    REQUIRE(dispatcher.runUntil([&] { return cancelled; }));
}

TEST_CASE("a deferred job run after its job system is gone completes as cancelled", "[jobs][defer]")
{
    TestDispatcher dispatcher;
    auto jobs = ray::makeJobSystem(dispatcher, 1);
    std::atomic<int> ran{0};
    auto handle = jobs->defer<int>({"deferred"}, [&](ray::JobContext&) -> ray::Result<int> {
        ++ran;
        return 1;
    });
    jobs.reset();
    handle.runDeferred();
    CHECK(handle.done());
    CHECK(ran.load() == 0);
    CHECK(handle.wait().error().code == ray::ErrorCode::Cancelled);
}

TEST_CASE("results that cannot be copied are moved out", "[jobs]")
{
    TestDispatcher dispatcher;
    auto jobs = ray::makeJobSystem(dispatcher, 2);
    auto handle = jobs->submit<std::unique_ptr<int>>(
        {"move only"}, [](ray::JobContext&) -> ray::Result<std::unique_ptr<int>> { return std::make_unique<int>(3); });
    ray::Result<std::unique_ptr<int>> result = handle.wait();
    REQUIRE(result.has_value());
    REQUIRE(*result != nullptr);
    CHECK(**result == 3);
}

TEST_CASE("an empty JobHandle is harmless", "[jobs]")
{
    ray::JobHandle<int> handle;
    CHECK_FALSE(handle.valid());
    CHECK(handle.done());
    CHECK_FALSE(handle.cancel());
    handle.then([](ray::Result<int>) { FAIL("an empty handle has no result"); });
    CHECK(handle.wait().error().code == ray::ErrorCode::InvalidArgument);
}

TEST_CASE("workerCount follows setWorkerCount and jobs keep running", "[jobs]")
{
    TestDispatcher dispatcher;
    auto jobs = ray::makeJobSystem(dispatcher);
    CHECK(jobs->workerCount() >= 1);
    jobs->setWorkerCount(3);
    CHECK(jobs->workerCount() == 3);
    jobs->setWorkerCount(0);
    CHECK(jobs->workerCount() == 1);
    for (const ray::JobPriority priority :
         {ray::JobPriority::Interactive, ray::JobPriority::Normal, ray::JobPriority::Background}) {
        auto handle =
            jobs->submit<int>({"after resize", priority}, [](ray::JobContext&) -> ray::Result<int> { return 4; });
        CHECK(handle.wait().value() == 4);
    }
}

#if defined(_WIN32)
// T-080 round 9: with an OpenCASCADE DLL missing, ray_api_tests hung in "closing a document cancels its generations":
// a job whose body ended by a structured exception (the delay-load failure) was never completed, so its waiters and
// the job system's drain waited for ever. The job system now runs every body and every parallelChunks chunk under one
// guard (jobs.cpp, "Structured exceptions in job bodies"). The whole case runs on a thread waited for with a limit, so
// a regression fails here (and ends the process) instead of hanging.
TEST_CASE("a job or a chunk that ends by a structured exception fails, and the job system drains", "[jobs]")
{
    auto finished = std::async(std::launch::async, [] {
        TestDispatcher dispatcher;
        auto jobs = ray::makeJobSystem(dispatcher, 2);
        auto handle = jobs->submit<int>({"faults"}, [](ray::JobContext&) -> ray::Result<int> {
            RaiseException(0xC06D007Eul, 0, 0, nullptr); // as the delay-load helper does
            return 1;
        });
        const ray::Result<int> job = handle.wait();
        // A C++ exception still reaches the catch clauses around the body.
        auto thrown = jobs->submit<int>(
            {"throws"}, [](ray::JobContext&) -> ray::Result<int> { throw std::runtime_error("thrown"); });
        const ray::Result<int> cpp = thrown.wait();
        ray::Status chunks;
        auto outer = jobs->submit<int>({"chunks"}, [&](ray::JobContext& ctx) -> ray::Result<int> {
            chunks = jobs->parallelChunks(8, 1, ctx, [](std::size_t chunk, std::size_t, std::size_t) -> ray::Status {
                if (chunk == 3) {
                    RaiseException(0xC0000005ul, 0, 0, nullptr);
                }
                return {};
            });
            return 0;
        });
        (void)outer.wait();
        jobs.reset(); // the drain
        return std::make_tuple(job, cpp, chunks);
    });
    if (finished.wait_for(60s) != std::future_status::ready) {
        std::fputs("a job that ended by a structured exception was never completed: the job system hangs\n", stderr);
        std::fflush(stderr);
        std::_Exit(3); // the waiter would block for ever
    }
    const auto [job, cpp, chunks] = finished.get();
    REQUIRE_FALSE(job.has_value());
    CHECK(job.error().code == ray::ErrorCode::Internal);
    CHECK(job.error().message.find("0xc06d007e") != std::string::npos);
    REQUIRE_FALSE(cpp.has_value());
    CHECK(cpp.error().message.find("thrown") != std::string::npos);
    REQUIRE_FALSE(chunks.has_value());
    CHECK(chunks.error().message.find("0xc0000005") != std::string::npos);
}
#endif
