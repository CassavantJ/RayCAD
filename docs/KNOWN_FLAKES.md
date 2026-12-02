# Known flakes

Failures seen once that did not repeat when the test was rerun alone. The development PC's CPU (an i9-13900K on a 2022
BIOS) is known to misexecute under sustained load, so each entry records the load it ran under. Naming blocks run at
most 2 at a time since 2026-11-27.

| Date | Platform | Test | Parallelism | What happened | Rerun alone |
|---|---|---|---|---|---|
| 2026-11-30 | Windows, MSVC Release | `ray_ui_cam_sim_tests_wallclock` (pocket part at 0.05 mm, scrub) | quick tier, machine at about 60 % from other work | scrub stall 1381.6 ms against 50 ms: the UI thread blocked 1330 ms (wait reason 6, UserRequest) inside one QTimer event | passed |
| 2026-11-27 | Windows, MSVC Release | `[random-directedit-holdout1]` (with placements) | 4 naming blocks at once, 8 workers each | exit 0xC0000374 (heap corruption) at start-up, before any sequence ran | passed, WRONG 0 |
| 2026-11-26 | Windows, MSVC Release | `[random-directedit-holdout2]` (with placements) | 4 naming blocks at once | exit 0xC0000374 once, on an earlier build of the round | passed in later runs |

## Timing checks

The development machine is shared: other builds and tests run beside every test, and its i9-13900K has two kinds of
core. A thread on an E-core runs the CAM work about 1.6 times slower than on a P-core; the clock drops when many cores
are busy; a hyper-thread sibling shares the core. So a wall-clock budget set on a quiet machine fails beside other work
without any change to the code (T-080 round 9 measured `ray_cam_adaptive_tests_wallclock` at 7495b42 and at 22712bf, A
and B alternately, 10 times each: the same distribution, best 2.88 to 3.68 s against a 3 s budget, following the load).
The checks are therefore of two kinds.

**Compute-bound run times** (`ray_cam_adaptive_tests_wallclock`, `ray_cam_adaptive2d_tests_wallclock`,
`ray_naming_tests_wallclock`, `ray_sim_tests_wallclock`, `ray_sim_simulator_bench`): `tests/support/bench_ratio.h`.
- **Ratio mode** (the default). Each measurement is bracketed by a reference workload timed on the same thread (on as
  many threads as the work's workers, for the multi-worker benchmarks) just before and just after it, and judged by
  work time / reference time. Work on the test's own thread is timed by the thread's own running time, with the thread
  kept on one logical processor from the first reference to the second: without that, a thread Windows moved between a
  P-core and an E-core during a run of seconds, or one that waited for a processor, read up to 1.6 times its ratio
  (the islands pocket at 145 to 262 times the reference over 20 runs with the machine fully busy). Multi-worker work is
  timed on the wall clock. The allowed ratio is the absolute budget over the reference's time on the development
  machine, quiet (`bench::idleReferenceMs`, 18.0 ms on one thread), so on that machine, quiet, it is the same check.
  The reference is a floating-point chain and a pointer chase in a 512 KB ring (in the core's L2 cache): arithmetic
  alone is only 1.1 times slower on an E-core, the chase 1.85, the mix about 1.6, as the work is.
- The islands pocket (`p3`, with 4% to spare: 2.88 s quiet against 3 s) and its operation in
  `ray_cam_adaptive2d_tests_wallclock` are measured on a core with no hyper-threading sibling when the machine has
  one (`bench::NoSiblingScope`; found with `GetLogicalProcessorInformationEx`, a core with one logical processor;
  on the development machine an E-core): a busy sibling slows that work 1.6 times while the reference hardly moves,
  so beside other work on a hyper-threaded core it failed 15 of 20 runs at 50% load and 20 of 20 at 90%. The
  allowance stays the P-core's (3000 / 18.0 ms): the work and the reference are 1.57 and 1.63 times slower on an
  E-core, so the ratio reads about 4% lower there than on a quiet P-core. **On a machine without such a core** the
  measurement stays on a hyper-threaded core, and p3 under heavy load can fail; only a change the references see
  (their two times more than 1.25 apart) makes it "too unsteady". There, `RAY_BENCH_ABSOLUTE=1` on a quiet machine
  is the arbiter.- **Known limit, multi-worker checks** (the stock model runs and the simulator's runs and seeks, on 4 or 8 workers):
  their work is timed on the wall clock against a reference on as many threads, which follows a machine that is busy
  but not one that is oversubscribed for longer than the reference runs. Beside a 29-thread burner the 4-worker High
  stock model run read up to 1.28 times its allowance (2 of 10 runs); beside a 16-thread burner the simulator's
  slowest random seek, the worst of 40 seeks of about 100 ms each, read up to 1.23 times its allowance (3 of 5 runs).
  Pinned to eight E-cores (no siblings) they passed. Their 4- and 8-thread idle reference (18.0 ms, the one-thread
  time) is provisional: measure it on a quiet machine.- A sample whose two references disagree by more than 1.25 is taken again (6 tries). If none agrees, the check is still
  judged when the verdict is the same against either reference; otherwise it is **not judged**: the output says
  `MACHINE TOO UNSTEADY` with the numbers, the test case is reported as skipped, and the test exits 4, which ctest
  shows as "Skipped". That is not a pass: rerun it alone.
- **Absolute mode**, `RAY_BENCH_ABSOLUTE=1`: the absolute budgets are asserted instead, as before. For the M8
  performance pass, on a quiet machine.
- Every check prints one `[bench]` line: the absolute time and its budget, the ratio and its allowance, both
  references.
- `RAY_BENCH_SLOWDOWN=<factor>` (test-only) makes every bracketed measurement that much slower (it spins on the
  thread for the extra time, inside the timed span), to show that a check catches a slowdown.

**UI-thread stalls** (the `[stall]` and `[wallclock]` cases of the UI tests): `tests/ui/ui_watchdog.h` judges the time
the UI thread itself was busy or blocked in its worst gap, not the time it was runnable and waited for a processor.
Since T-080 round 9 `ray_ui_cam_tools_tests_wallclock` and `ray_ui_cam_post_tests_wallclock` use it too (they had their
own wall-clock tick timers). `RAY_TEST_UI_STALL_MS=<ms>` (test-only) keeps the UI thread busy that long inside their
measured stretch, to show the check catches a stall.

**Cancel latencies** (the direct-edit, rebuild, io and job-system cancel checks) are not judged by the reference: what
they wait for is a thread to be scheduled, not computation. They assert the promise on the best of several cancels, in
Release only, and print the worst; the job-system check also measures its own part (from the job seeing the cancel to
`wait()` returning) and fails loudly if that alone reaches 100 ms.

### Fixed in T-080 round 9 (failed under load, passed alone)

| Test | What happened | Cause | Now |
|---|---|---|---|
| `ray_core_jobs_tests` "a cancelled job returns Cancelled within 100 ms" | 196 and 216 ms | the job polls with a 1 ms sleep, which waits for its thread to be run; the job system's own part measured 0.02 ms at worst | best of 50 asserted in Release; the job system's part measured and checked on its own |
| `ray_core_jobs_tests` "progress of a job reaches the dispatcher thread" | `runUntil` timed out at 5 s | the job is 201 sleeps of 1 ms, each a whole timer tick or more on a loaded machine | waits 120 s; the progress count is checked against the job's own duration |
| `ray_ui_start_tests` crash recovery | `bodyCount() == 1` was 0 | `settled()` also holds in the moment before the reopened body reaches the scene (presumed, not traced) | waits for the body |
| `ray_ui_cam_operation_tests` tap and dwell | the status line did not yet start "Dwell:" (and once read "Generating the preview… 0%" where "Fix the error above first" was due) | the line follows the panel's state a moment after OK turns off | waits for both; prints the model's own line beside the window's. Twice in 20 runs at 90% load (round 10, before the second wait was added) the line stayed empty for the whole 60 s wait: not explained; if it comes back, the model's line in the message says whether the panel's line or the model is behind |
| `ray_ui_cam_tools_tests_wallclock`, `ray_ui_cam_post_tests_wallclock` | gaps of 51 to 82 ms against 50 ms | their own wall-clock watchdogs counted time the UI thread waited for a processor | `ui_watchdog.h` |
| `ray_cam_adaptive_tests_wallclock`, `ray_cam_adaptive2d_tests_wallclock` | p3 3.27 to 4.41 s against 3 s; the operation's addition 0.448 s against 0.25 s | load (no regression: see above) | ratio mode |

### Fixed in T-080 round 10

| Test | What happened | Cause | Now |
|---|---|---|---|
| `ray_api_tests` | timed out at 300 s in quick tiers on a busy machine; a replay with the OpenCASCADE DLLs off PATH hung | (1) slowness: 19 s alone, 218 to 339 s beside a 32-thread burner with the same CPU time (waiting for processors at thread hand-offs); (2) with a DLL missing, the delay-load failure inside the data exchange set-up's `std::call_once` left the once claimed for good, and the next import waited for ever (product, src/kernel) | eight CTest entries (`ray_api_tests_<part>`, by file), each well under 300 s at full load; `kWait` 120 s, under the timeout, so a stuck wait names itself; `detail::callOnceGuarded` (src/kernel/once_guard.h) |
| `ray_api_tests` "closing a document cancels its generations" (DLLs off PATH) | waited 5 min | the generation it waits for never starts when the part cannot be built; `kWait` was 5 min, longer than the entry's timeout | fails after 120 s, naming the wait |
| any job | a job (or a `parallelChunks` chunk) whose body ended by a structured exception was never completed, or ended the process | `catch (...)` under /EHsc does not see structured exceptions | the job system runs every body under one guard (jobs.cpp) and completes the job with an Internal error naming the exception |
| `ray_core_jobs_tests` (90% load) | `waitFor` of a job's start failed at 5 s | a fresh pool's first task waited 337 ms (median) and up to 0.7 s for its thread beside a 32-thread burner, longer with more load: normal-priority threads waiting for a processor, not the pool | waits of 120 s (`TestDispatcher::runUntil` too) |

Waits shorter than their CTest entry's timeout (300 s unless set): `kWait` of the api, CAM engine, fixture and template
tests 120 s; the benchmark parts' `kWait`, the CAM document, fixture, sim session and BP1 waits and the direct-edit
test's settle 240 s.
### Open

| Test | What happened | Seen | Status |
|---|---|---|---|
| `ray_doc_s4_revolve` | access violation 9 s into a run that takes 51 s alone | once, in a quick tier on a quiet machine (the tier after naming round 15 was merged; that merge changes no product code) | not reproduced in 5 reruns alone; not traced. The development machine is known to misexecute now and then, so one crash is not evidence either way; a second one is |
| `ray_naming_oracle_tests` | heap corruption (exit 0xc0000374) 38 s into a run that takes 20 s alone | once, in the quick tier after the feature-gap testing pass was merged (a54e181), while the application was also open | not reproduced in 6 reruns alone; not traced. That merge made pattern copies build in parallel on the job system, so a real race is possible; the oracle itself uses no patterns. A second occurrence, here or in CI, is to be treated as real |
| `ray_post_output_tests` | `output_test.cpp(916)`: a temporary output file was still in the folder at the end of the locked-file case over the loopback share | once, in a full quick tier (6964fec, 211 tests in parallel) | passed 3 reruns alone. The write to a locked target fails as it should; the temporary file's removal seems to have been refused for a moment (another process holding it, or a delete still pending on the share). Fixed in the product: writeProgramFile now retries a failed write's temporary-file removal up to 8 times over about 1.6 s (waits doubling from 25 ms to 400 ms), checking the file is gone after each, and when it still cannot be removed the error names the file and its folder so the user can delete it (`src/post/output.cpp`). Tests: the fake file system refusing the first removes, and on the local disk the temporary file held open without delete sharing for 200 ms (removed on a later try) and throughout (named in the error). A recurrence in the SMB case now means the file stayed for more than 1.6 s |

### Explained 2026-11-30: the sim scrub stall is the graphics driver's

`ray_ui_cam_sim_tests_wallclock`, pocket part at 0.1 mm: scrub stalls of 91 to 176 ms against 50 ms, alone on a quiet
machine, in 8 of 10 runs at main and 9 of 10 at 8360b92 (before the T-100 round 2 commits, so not caused by them).
Traced (temporary instrumentation, removed): the UI thread waits in Qt Quick's sync for the render thread, and the
render thread is blocked in the kernel (KWAIT_REASON 27, WrResource; it ran 0.1 to 3 ms of the 100 to 175) inside
`D3DKMTCreateAllocation`, which the NVIDIA Direct3D 11 driver calls for an allocation of its own while `QRhi::endFrame`
runs the frame's commands. Nothing else in the process was in the graphics kernel then. It happens once, 3.2 to 3.8 s
after the previous tier's scrub ends, whatever the test is doing then; the 0.1 mm scrub began 3.5 s after the 0.2 mm
one ended, so the wait fell 0.1 to 0.3 s into it. Ruled out by experiment (2 to 5 runs each): the stock's upload size,
rate, page size and chunking, dynamic or fresh buffers, MSAA, the backplot limit, mesh tolerances and the driver's
threading option. Moving the next tier by 3 s moved the stall into its playback; Direct3D 12 stalled for seconds. The
test now lets the window sit idle 6 s between tiers (`kDriverSettleMs` in `tests/ui/cam/sim_test.cpp`), so a tier
measures its own work; the watchdog's report now also says when the render thread was itself blocked, and with what
wait reason. **Known limit**: the hitch is real for a user who scrubs at 0.1 mm about 3.5 s after another scrub (1 run
of 4 in a Medium-only reproduction); the hidden case "measure: Low then Medium with no pause between them" keeps the
schedule that showed it. Not found: what holds the kernel lock (needs kernel tracing, which needs an administrator). The 1.38 s
stall seen once under load (above) is probably the same wait, not verified.
