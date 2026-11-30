# Known flakes

Failures seen once that did not repeat when the test was rerun alone. The development PC's CPU (an i9-13900K on a 2022
BIOS) is known to misexecute under sustained load, so each entry records the load it ran under. Naming blocks run at
most 2 at a time since 2026-11-27.

| Date | Platform | Test | Parallelism | What happened | Rerun alone |
|---|---|---|---|---|---|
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
- A sample whose two references disagree by more than 1.25 is taken again (6 tries). If none agrees, the check is still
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
| `ray_ui_cam_operation_tests` tap and dwell | the status line did not yet start "Dwell:" | the line follows the panel's state a moment after OK turns off | waits for it |
| `ray_ui_cam_tools_tests_wallclock`, `ray_ui_cam_post_tests_wallclock` | gaps of 51 to 82 ms against 50 ms | their own wall-clock watchdogs counted time the UI thread waited for a processor | `ui_watchdog.h` |
| `ray_cam_adaptive_tests_wallclock`, `ray_cam_adaptive2d_tests_wallclock` | p3 3.27 to 4.41 s against 3 s; the operation's addition 0.448 s against 0.25 s | load (no regression: see above) | ratio mode |
