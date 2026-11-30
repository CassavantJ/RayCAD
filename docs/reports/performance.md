# Performance pass (T-100)

Every row of PLAN.md section 9, measured on the development machine, with a verdict against the High column, the
load the machine was under, and for each row not met where the time goes and what to do about it. The table below is
written by `tools/perf_pass.py` (the json beside this file, `performance.json`, holds every measurement); the text
around it is not, and quotes the measurements it relies on with the load they were taken under.

## Read this first

- **The Low reference machine was not available.** PLAN.md asks for the pass on the Low reference machine (a UHD
  620-class laptop, open question 3). There is none. Everything here was measured on the development machine, which
  PLAN.md's own figures treat as High tier, and is judged against the **High** column. Where it means something a
  second measurement is given as a rough slower-machine **proxy**, not as the Low machine: the compute-bound rows
  again with the process pinned to the CPU's 16 E-cores (about 1.6 times slower per thread than a P-core,
  docs/KNOWN_FLAKES.md), and the GPU rows again on the integrated Intel UHD 770 (a faster GPU than a UHD 620).
- **Machine:** Intel Core i9-13900K (8 P-cores with hyper-threading, 16 E-cores, 32 logical processors), 64 GB DDR5
  (4 x 16 GB at 4800), NVIDIA GeForce RTX 3090 (driver 32.0.16.1692) driving the displays and an Intel UHD Graphics
  770 (driver 32.0.101.7088), Windows 11 (build 26200), MSVC Release build. The windows of the window measurements
  went on DISPLAY1 (`RAY_TEST_SCREEN`), a 2560 x 1440 monitor at 150 % scaling and 144 Hz.
- **Load.** The machine was shared with other work for the whole of this task. `tools/perf_pass.py` samples the
  overall CPU use for one second before and one second after every measurement and marks a row "not quiet
  (provisional)" when a sample is over 15 %. In the table committed with this report nearly every row is provisional:
  the machine ran at 30 to 71 % from other work. Quiet figures (6 to 12 %) for the rows whose verdict depends on load
  are in "Round 2: what changed", "Quiet measurements". The few figures below taken at about 4 % load say so; they were sampled
  with `Get-Counter` between runs, not by the script. **The verdicts are to be taken again on a quiet machine** with
  the command below; the rows whose verdict depends on load are named in "Rows not met".
- **Round 2 (after review) changed product code** for three proposals, each byte-identical to what it replaces
  (tests compare them) and with nothing under `include/ray` changed: healing in parallel (P1), the first view meshed
  in one call (P2) and backplots built in chunks (B1). No golden file changed. A per-tier mesh memory budget (P3) was
  tried, measured, gave no gain and was not kept. See "Round 2: what changed" below; the rest of the report was
  written in round 1 and its figures are round 1's unless it says otherwise.

## How to run it

```
python tools/perf_pass.py
```

from the repository root after a Release build (`tools\verify.cmd` makes one), on a machine nobody else is using. It
takes about 15 minutes (15.1 min in the last run), opens windows on the screen `RAY_TEST_SCREEN` names (it sets
DISPLAY1 itself when the variable is unset; never the primary screen), needs no network, and rewrites
`docs/reports/performance.json` and the table below. Options: `--no-proxy` (skip the E-core and second-GPU runs, about
a third of the time), `--only <step,...>` (re-measure some rows and keep the others), `--step50 <file>` (the 50 MB STEP
file; by default S3's synthetic `spikes/s3-step/data/f4_asm_24body.step`, 46.9 MiB, which is generated and not
committed: the script finds it in this checkout or, from a git worktree, in the main checkout), `--no-profile` (skip
the headless stage breakdown of the STEP open). Exit code 0 when every row was measured, met or not.

What it runs:

- The existing benchmarks, as their own executables (not through CTest, so the script controls the environment and
  the processor affinity), with `RAY_BENCH_ABSOLUTE=1`, so the timing checks of `tests/support/bench_ratio.h` print
  and assert their absolute times. An absolute check that fails makes its program exit non-zero; the time it printed
  is still recorded. That is expected under load (the adaptive engine's run exits 42 at 55 % load).
- `ray_bench_perf` (tests/benchmarks/perf), for the rows nothing measured without a window: the 500k-triangle orbit
  offscreen at 3840 x 2160 with the High preset (and at 1920 x 1080 with Medium and Low), glass off and on; the
  benchmark parts opened headless; the memory of a part with its whole CAM program generated; the 200-curve full solve
  with diagnosis; and the stage breakdown of the STEP open.
- `ray_bench_ui` (tests/benchmarks/ui), for the rows that need the application's window: the 50 MB STEP to the first
  shaded view and to the tier tolerance, the saved documents, 5 s idle with glass panels, and the hover latency.
  Vsync stays on (the UI tests set `QSG_NO_VSYNC=1`; these do not): they measure what a user sees.
- `packaging/windows/stage.py` into a temporary folder, for the installer size.

Neither new executable is a CTest test, so no tier runs them and nothing changed in `tests/tiers.cmake`. One lint
rule changed: `tools/lint_includes.py` lets `tests/benchmarks/ui/` include Qt headers, as `tests/ui/` may.

## The table

<!-- perf-table:begin (tools/perf_pass.py writes this table) -->
| Row | Target (Low / Medium / High) | Measured: best / median / worst (N) | Value judged (High) | Verdict | Load before / after (%) | E-core or 2nd-GPU proxy |
|-|-|-|-|-|-|-|
| Warm start to interactive start screen | 2.5 s / 1.5 s / 1.0 s | 648 ms / 673 ms / 1.61 s (N=10) | 673 ms | met, not quiet (provisional) | 11/7, 5/6, 6/8, 6/7 ... | 1.24 s median |
| Cold start (first launch after boot) | 3.0 s / 2.0 s / 1.5 s | - | - | not measured | - | - |
| Open 50 MB STEP to first shaded view | 40 s / 15 s / 10 s | 15.06 s / 15.06 s / 15.06 s (N=1) | 15.06 s | not met, not quiet (provisional) | 67/71, 70/40 | - |
| Background refinement of that file to the tier tolerance | n/a / 10 s / 15 s | 90.33 s / 90.33 s / 90.33 s (N=1) | 90.33 s | not met, not quiet (provisional) | 67/71 | - |
| Import peak memory, 50 MB STEP | 3 GB / 4 GB / 6 GB | 2.82 GB / 2.82 GB / 2.82 GB (N=1) | 2.82 GB | met, not quiet (provisional) | 67/71 | - |
| Open a saved .raycad (typical part, CAM program) | 1.0 s / 0.7 s / 0.5 s | 259 ms / 261 ms / 284 ms (N=3) | 261 ms | met, not quiet (provisional) | 41/67, 65/63 | - |
| Viewport, 500k triangles, orbit (95th percentile frame) | 30 / 60 / 60 FPS at 4K | 0.4 ms / 0.5 ms / 0.7 ms (N=120) | 0.5 ms | met, not quiet (provisional) | 63/68, 68/66 | Intel(R) UHD Graphics 770: p95 9.51 ms |
| Same with glass panels on | 30 / 60 / 60 FPS | 0.5 ms / 0.5 ms / 0.8 ms (N=120) | 0.6 ms | met, not quiet (provisional) | 63/68, 68/66 | Intel(R) UHD Graphics 770: p95 10.32 ms |
| Idle GPU use (frames over 5 s idle) | 0 / 0 / 0 frames/s | 0 frames / 0 frames / 0 frames (N=1) | 0 frames | met, not quiet (provisional) | 71/68 | - |
| Incremental rebuild, 100-feature part, edit feature 50 | 1.0 s / 0.7 s / 0.5 s | 1.33 s / 1.34 s / 1.37 s (N=5) | 1.34 s | not met, not quiet (provisional) | 67/71, 70/62 | 1.63 s median |
| Sketch drag step, one coupled group of up to 200 curves | 33 / 16 / 16 ms | 0.0 ms / 0.1 ms / 2.4 ms (N=24) | 2.4 ms | met, not quiet (provisional) | 60/61, 65/61 | 0.2 ms median |
| Sketch full solve with diagnosis, 200 curves | 2 s / 1 s / 1 s | 37.6 ms / 38.7 ms / 44.0 ms (N=7) | 38.7 ms | met, not quiet (provisional) | 63/58, 61/70 | 55.9 ms median |
| 2D adaptive, BP2 circular pocket | 2 s / 1 s / 0.5 s | 163 ms / 167 ms / 187 ms (N=3) | 167 ms | met, not quiet (provisional) | 66/56, 53/60, 58/44, 47/39 ... | 274 ms median |
| 2D adaptive, 90 x 60 mm pocket with two islands | 12 s / 6 s / 3 s | 2.98 s / 3.17 s / 3.38 s (N=3) | 3.17 s | not met, not quiet (provisional) | 66/56, 53/60, 58/44, 47/39 ... | 4.68 s median |
| Backplot build, 1 M moves | 150 / 100 / 60 ms | 50.3 ms / 52.9 ms / 55.5 ms (N=3) | 52.9 ms | met, not quiet (provisional) | 43/42, 39/38, 38/59, 60/64 ... | 66.6 ms median |
| Material-removal sim, 100k moves at tier resolution | 20 s / 15 s / 15 s on 4 threads, 10 s on 8 | 4.43 s / 4.43 s / 4.43 s (N=1) | 4.43 s | met, not quiet (provisional) | 60/60, 68/35, 31/36, 35/36 | 4 workers 7.74 s, 8 workers 4.60 s |
| Timeline seek | 250 / 150 / 100 ms | - / 8.1 ms / 69.3 ms | 69.3 ms | met, not quiet (provisional) | 60/60, 68/35, 31/36, 35/36 | 80 ms |
| Post 1 M moves | 5 s / 3 s / 2 s | 1.76 s / 1.88 s / 1.94 s (N=9) | 1.88 s | met, not quiet (provisional) | 35/33, 32/42, 37/34, 38/34 ... | 2.92 s median |
| Memory, typical part with full CAM program | 1.5 GB / 2.5 GB / 4 GB | 119 MB / 137 MB / 145 MB (N=3) | 145 MB | met, not quiet (provisional) | 35/33, 31/35, 31/33 | - |
| UI-thread stall | 50 / 50 / 33 ms | 2.4 ms / 11.4 ms / 510 ms (N=13) | 510 ms | not met, not quiet (provisional) | 34/35, 33/43, 45/47, 40/57 ... | - |
| Installer size | under 300 MB | 150 MB / 150 MB / 150 MB (N=1) | 150 MB | met, not quiet (provisional) | 54/37 | - |

How each row was measured (binary, test case, workload):

- **Warm start to interactive start screen**: raycad.exe --bench-start (process creation to first frame swapped), via tests/support/run_with_driver_priority.py; median of 10 after 2 discarded.
- **Cold start (first launch after boot)**: needs a reboot before each launch, which this script does not do; run `python tools/perf_pass.py --only warm-start` first thing after a reboot and read the first of warm-start's every_launch_ms in the json.
- **Open 50 MB STEP to first shaded view**: ray_bench_ui [open-step] on f4_asm_24body.step (46.9 MiB, S3's synthetic F4), High preset, one run; the stage breakdown from ray_bench_perf [step-stages] in the json.
- **Background refinement of that file to the tier tolerance**: ray_bench_ui [open-step] on f4_asm_24body.step (46.9 MiB, S3's synthetic F4), High preset, one run; the stage breakdown from ray_bench_perf [step-stages] in the json; settled minus first view.
- **Import peak memory, 50 MB STEP**: ray_bench_ui [open-step] on f4_asm_24body.step (46.9 MiB, S3's synthetic F4), High preset, one run; the stage breakdown from ray_bench_perf [step-stages] in the json; peak working set of the process.
- **Open a saved .raycad (typical part, CAM program)**: ray_bench_ui [open-raycad]: BP1, BP2, BP3 in a fresh window each, to settled (shown at the tier tolerance); the slowest part (BP1); 3 runs after 1 discarded.
- **Viewport, 500k triangles, orbit (95th percentile frame)**: ray_bench_perf [orbit]: offscreen viewport (no window), 3840x2160, High preset, 628924 triangles, 120 frames each drawn and waited for; value is the 95th percentile frame; NVIDIA GeForce RTX 3090.
- **Same with glass panels on**: ray_bench_perf [orbit]: offscreen viewport (no window), 3840x2160, High preset, 628924 triangles, 120 frames each drawn and waited for; value is the 95th percentile frame; NVIDIA GeForce RTX 3090.
- **Idle GPU use (frames over 5 s idle)**: ray_bench_ui [idle-5s]: BP1 open, glass panels on, 5 s watched: viewport frames and window swaps (the larger).
- **Incremental rebuild, 100-feature part, edit feature 50**: ray_doc_s4_tests [rebuild-bench] (ctest ray_doc_rebuild_bench): the middle edit (feature 50, 31 features rebuilt), 5 runs, 4 workers.
- **Sketch drag step, one coupled group of up to 200 curves**: ray_sketch_tests [bench] (ctest ray_sketch_drag_bench): S7 sketches at 50 to 200 curves, 6 drag cases, 200 steps each; value is the worst case's median step (stats over the cases' medians).
- **Sketch full solve with diagnosis, 200 curves**: ray_bench_perf [solve-200]: makePlaneGcsSolver()->solve() (diagnosis included) on S7's 200-curve grid, nearly / fully constrained and redundant, 7 runs after 1 discarded; the slowest variant.
- **2D adaptive, BP2 circular pocket**: ray_cam_adaptive_tests "Run time of PLAN.md section 9..." (ctest ray_cam_adaptive_tests_wallclock), RAY_BENCH_ABSOLUTE=1, run 3 times, each the best of 3; process on the P-cores; case p2.
- **2D adaptive, 90 x 60 mm pocket with two islands**: ray_cam_adaptive_tests "Run time of PLAN.md section 9..." (ctest ray_cam_adaptive_tests_wallclock), RAY_BENCH_ABSOLUTE=1, run 3 times, each the best of 3; process on the P-cores; case p3.
- **Backplot build, 1 M moves**: ray_sim_tests "1 M mixed moves build in under 150 ms" (in ctest ray_sim_tests_wallclock): the High tier's tolerance (0.01 mm), the chunked build the application uses (sim::detail::buildBackplotChunked, 8 workers), run 3 times, each the best of 3; the one-pass buildBackplot in extra.
- **Material-removal sim, 100k moves at tier resolution**: ray_sim_tests [bench-high] (in ctest ray_sim_tests_wallclock): the stock model at 0.05 mm on the benchmark workload (about 112k moves), seconds per 100k moves on 4 and on 8 workers (target 15 s on 4, 10 s on 8; the value is the 8-worker one, one run each); the full simulator (removal and gouge test) in extra.
- **Timeline seek**: ray_sim_tests "Simulator benchmark: run and seek at every tier's resolution" (ctest ray_sim_simulator_bench): High (0.05 mm, 8 workers): the slowest of the random seeks and of the worst-case seeks (a whole interval); median and p95 of the random seeks in extra.
- **Post 1 M moves**: ray_post_tests "post 1,000,000 moves" (ctest ray_post_tests_wallclock): iso-test.post.js, 3 processes of 3 runs each (stats over the 9).
- **Memory, typical part with full CAM program**: ray_bench_perf [cam-memory-BPn]: headless app, the part opened, rebuilt and every operation generated, one process per part; peak working set (the largest of the three parts).
- **UI-thread stall**: tests/ui/ui_watchdog.h (time the UI thread was busy or blocked in its worst gap): the [stall] cases of the viewport, start, measure, CAM and CAM operation window tests, the model test's by-hand part [e2e], and the opens of ray_bench_ui; the worst of all.
- **Installer size**: packaging/windows/stage.py into a temporary folder: the staged folder (what the installer and the zip hold) and the portable zip; the Inno Setup installer itself is built only in CI (.github/workflows/package.yml).

Hover pick to highlighted frame (not a section 9 row; ray_bench_ui [hover-latency], 40 hovers alternating between two faces, from the hover event to the swap of the first frame that shows the highlight):

| Glass | Waiting loop | Refresh | API | Answer median | Shown best / median / p95 / worst | Swaps |
|-|-|-|-|-|-|-|
| off | app | 144 Hz | d3d11 | 3.39 ms | 4.30 / 6.05 / 8.27 / 8.81 ms | 3 |
| on | app | 144 Hz | d3d11 | 3.48 ms | 4.50 / 6.32 / 8.13 / 8.49 ms | 3 |
| off | qtest | 144 Hz | d3d11 | 20.95 ms | 31.20 / 31.89 / 32.70 / 33.87 ms | 3 |

Measured 2026-11-30 05:58 on 13th Gen Intel(R) Core(TM) i9-13900K, 63.7 GB RAM, GPUs: Intel(R) UHD Graphics 770 (driver 32.0.101.7088); NVIDIA GeForce RTX 3090 (driver 32.0.16.1692); Windows-11-10.0.26200-SP0. Commit c48d50f. Total 15.1 min.
<!-- perf-table:end -->

## Round 2: what changed

Each a commit of its own, with `tools/perf_pass.py --only <row>` before and after. The load was not under my
control: it is given with each figure; "before" is the committed round-1 table unless stated. The final table above
was taken at 30 to 71 % load (other agents' work came back during it); the quiet figures are in "Quiet measurements"
below.

| Change | Commit | Row | Before | After | Load (before / after) |
|-|-|-|-|-|-|
| P1: heal and check the bodies of an import on OCCT's thread pool | 7dc3634 | 50 MB STEP to first view | 32.3 s | 21.0 s | 55-58 % / 44-53 % |
| P2: the first view's coarse meshes of all bodies in one BRepMesh call | fa0922f | 50 MB STEP to first view | 21.0 s | **13.1 s** | 44-53 % / 3-29 % |
| B1: backplots built in chunks on the job system | c48d50f | Backplot, 1 M moves, High | 95.4 ms (one pass, same run) | **49.9 ms** (met) | 30-39 % |
| P3: per-tier mesh memory budget (not kept) | none | STEP refinement | 67.8 s | 63.5 s, no real gain | 3-29 % / 8-30 % |

**P1, healing in parallel** (src/kernel/io_import.cpp, "HEALING IN PARALLEL"). Step 4 of the import heals
(`ShapeFix_Shape`), checks (`BRepCheck` through `detail::checkedValid`) and scans the faces of each body as one task
on OCCT's default thread pool (`OSD_ThreadPool::Launcher`), when there are two bodies or more.
- *What runs concurrently and why it is safe:* each task touches only its own body. `ShapeFix_Shape` writes into the
  TShapes it fixes (tolerances, pcurves, flags) and may edit geometry in place, so the pool path is taken only when no
  two bodies share a TShape or a geometry object: `bodiesShareState` collects, per body, every sub-shape's TShape and
  every surface, 3D curve, curve on surface, point representation, polygon and triangulation their TShapes reference,
  and any address seen in two bodies sends the whole import down the sequential path. Healing never ran under the data
  exchange lock: it already runs beside other imports' healing and beside booleans, checks and meshing on other
  shapes (the T-080 pool stress test), so the process-wide OCCT state it touches was already shared between threads.
  The default pool is never resized, and a launcher only try-locks free threads, so a mesh call holding some of them
  just leaves fewer.
- *Determinism:* results are stored by body index; names, warnings and the invalid flags are made afterwards on the
  I/O thread in body order, as before; a failure is reported for the lowest failing body index with the message the
  sequential path gives. `detail::setHealWorkers(1)` forces the old sequential loop, which is kept unchanged as the
  oracle.
- *Tests:* `tests/unit/kernel/heal_parallel_test.cpp` (quick tier). It imports a 14-body file built from corpus
  geometry and the assembly test files sequentially and then on 2, 4 and all pool threads, twice. It compares every
  body's canonical serialisation byte for byte (hence the topology and the SubIds the names are built from), the content
  hashes, names, colours, units and warnings, all equal; progress stays monotonic; a cancel during healing returns
  Cancelled. Run by hand with `RAY_PERF_STEP` on S3's 24-body 47 MB file, also equal. The kernel's cancel-latency
  test still passes.
- *Memory:* import peak working set 359 MB for the 47 MB file and 700 MB for S3's 100 MB 46-body file (S3's
  sequential: 356 and 697 MB). Healing adds nothing measurable; the mesh memory cap is not involved.
- *Speed:* healing stage 10.4 s (quiet) / 15.2 s (55 % load) before, 4.0 s at 57 % load after (`ray_kernel_io_probe`);
  the import 20.4 s to 8.8 s in the test, same run, about 55 % load.

**P2, the first view in one mesh call** (`kernel::tessellateMany` in the seam header
src/kernel/include/ray_kernel/mesh_batch.h, not a contract header; `api::viewer::meshBodies`; `SceneController`'s
coarse job). Each body is copied exactly as `tessellate()` copies it. The compound of the copies is meshed by ONE
`BRepMesh_IncrementalMesh` call with the same parameters, under the same lock and team, and each body's mesh is
extracted from its own copy. The copies share no sub-shape, so BRepMesh meshes each edge and face as it would alone.
- *Tests:* `tests/unit/kernel/mesh_batch_test.cpp` compares every field bit for bit (positions, normals, indices,
  face and edge ranges, edge polylines, failed faces) with `tessellate()` body by body, at 0.2 mm / 20 deg and
  0.05 mm / 12 deg, on corpus bodies: all equal. By hand on the 47 MB file: equal. No display mesh changes.
- *What it costs:* the call holds the mesh lock for its whole length (3.4 s here), and BRepMesh is given a cancel
  poll between faces (CancelIndicator) so a cancelled open does not keep it. The refinement stays one body per call,
  so a CAM mesh request never waits a minute behind it.
- *Speed:* coarse meshing of the 24 bodies 8.9 s one by one, 3.4 s in one call (headless, 3 to 6 % load).
- *Memory:* the window process peaked at 2.77 GB (6 GB High row; under the Low row's 3 GB as well).

**B1, backplots in chunks** (`sim::detail::buildBackplotChunked` in the seam header
src/sim/include/ray_sim/backplot_chunked.h). The moves are split into chunks of 65,536 by `IJobSystem::parallelChunks`:
- Each chunk starts where the moves before it left the tool: a move's end point, a cycle's return level above its
  hole, and for a dwell wherever the tool already was.
- Each chunk counts its vertices and plans its arcs, then writes them into its own range of the vertex array, which
  is sized once.
- The bounds are merged per chunk; floats compare exactly, so the order of the merge cannot matter.

The CAM workspace's preview and toolpath display and the simulation's display backplots use it. The one-pass
`buildBackplot` is unchanged, and so are the backplot goldens.
- *Tests:* `ray_sim_tests "[chunked]"` compares it with `buildBackplot` byte for byte (vertices, move index, bounds)
  on 1, 3 and 8 workers, at 0.2 and 0.01 mm. The toolpath spans three chunks of mixed moves, with a peck cycle
  returning to its initial level on a chunk boundary followed by dwells. A one-chunk toolpath and a cancel are also
  checked. The 1 M-move benchmark checks the same equality at every tolerance and prints the chunked time (not judged;
  no budget changed).
- *Speed:* 1 M moves at 0.01 mm, 95.4 ms one pass, 49.9 ms in chunks on 8 workers (30 to 39 % load). What remains is
  mostly the one serial step: sizing the 182 MB vertex array, which zero-fills it (the vector's own value
  initialisation, fixed by `std::vector<BackplotVertex>` in include/ray/sim.h).

**P3, a per-tier mesh memory budget: tried, not kept.** A process-wide budget (6 GB less 0.5 GB on High: 10 faces at
0.01 mm instead of 4) was set by the scene from its tier. Measured on the 47 MB file:
- The refinement took 63.5 s (window, 8 to 30 % load) against 67.8 s before.
- The headless High meshing took 56.0 s against 57.1 s.
- The window's peak rose from 2.77 to 2.93 GB.

There is no gain, because each body's refinement is bound by its one slow face: the plate with about 260 holes at
0.01 mm. More faces in flight do not shorten one face. The code was reverted. **The refinement row stays "not met"**:
63 to 71 s against 15 s.
- What would shorten it: meshing the slow faces of all bodies at once (one call, as P2), or a coarser High display
  tolerance (a product decision for PLAN.md 6.2).
- Why one call was not done for the refinement: it would hold the mesh lock for about a minute, blocking every other
  mesh call (CAM's exact meshes, another file's first view) behind a background job.
- The 6 GB import memory target stays, as you decided.

**A bug in round 1's proxies, fixed.** `tools/perf_pass.py` set the process affinity through ctypes without
argument types, so `GetProcessAffinityMask` / `SetProcessAffinityMask` failed silently. Every "E-core proxy" figure
of round 1 and of the earlier round-2 runs was in fact unpinned, and so was the adaptive check that was meant to run
on the P-cores. The function now declares its argument types and raises when Windows refuses. Verified: E-core mask
0xffff0000 set and read back. The table below is the first with working proxies: they now differ from the main
figures, e.g. warm start 1.24 s on the E-cores and the islands pocket 4.68 s.

**Quiet measurements (6 to 12 % load, taken between other agents' work), item 5:**

| Row | Quiet value | Verdict | Notes |
|-|-|-|-|
| Islands pocket | 2.92 s median (2.87 to 2.92 s), on the P-cores | met | E-core proxy 4.92 s |
| BP2 circular pocket | 0.162 s | met | |
| Incremental rebuild | 0.874 s median (0.863 to 0.879 s) | **not met, real** | E-core proxy 1.81 s |
| Open 50 MB STEP to first view | 13.3 s and 12.6 s | **not met, real** | A/B below |
| UI-thread stall | 34.5 ms (BP2's document opening), 26.6 / 22.4 ms (open-step) | **not met, marginal** | budget 33 ms |
| Post | 1.69 s median (1.67 to 1.71 s) | met | earlier pass, 3 to 14 % load |

*Rebuild, profiled at about 6 % load* (timing added by hand to the cut feature and to `kernel::boolean`'s attempt,
measured, then removed; nothing of it is committed). The middle edit rebuilds 31 features in 0.876 s:
- **kernel::boolean 508 ms over 21 cuts.** OCCT's `Build` 247 ms, `SimplifyResult` (UnifySameDomain on the whole
  result) 82 ms, the validation (incremental BRepCheck of the changed faces, closedness and the volume of the whole
  body) 133 ms, the private copies with geometry 37 ms, wrapping and history 4 ms.
- **Naming the results (naming::propagate) 145 ms.**
- **Sweeping the profiles 14 ms.**
- **The 9 fillets, the chamfer and the document's bookkeeping about 210 ms.**

Each boolean grows from 16 to 28 ms as the plate gains pockets. No single part reaches the 0.38 s that must go, and
every part guards a correctness rule of the kernel (immutable inputs, validity, unification) or naming determinism.
**Not fixed; proposals, each needing its own review:**
- Restrict UnifySameDomain to the faces the boolean touched (up to about −80 ms).
- Compute the volume check from the tool's box only, as LOCAL VOLUME CHANGE already does for small changes (part of
  the 133 ms).
- Run OCCT's boolean with `SetRunParallel(true)` once it is shown to give identical bytes (up to about −120 ms;
  determinism unproven).
- Skip rebuilding the fillets the edit cannot reach (document-level dependency pruning, about −200 ms).

*UI-thread stall.* It stays within 2 ms either side of 33 ms when quiet. The causes are BP2's document opening (about
300 small events filling the trees, round 1) and, at the first view of the 47 MB file, a single blocked wait in one
timer event (37.3 ms in one quiet run). Not fixed; proposal as round 1.

*Did P2 change the first view's stall or memory?* A/B on the same build at 4 to 11 % load, with the scene's one-call
meshing switched off by a temporary environment check (removed afterwards):

| | First view | Worst UI stall | Peak working set |
|-|-|-|-|
| one call (P2), run 1 | 13.3 s | 26.6 ms | 2.88 GB |
| one call (P2), run 2 | 12.6 s | 22.4 ms | 2.99 GB |
| one body at a time, run 1 | 19.3 s | 23.6 ms | 2.54 GB |
| one body at a time, run 2 | 21.4 s | 21.7 ms | 2.54 GB |

- **Stall:** unchanged within noise. The 39.7 ms (30 % load) and 510 ms (67 to 71 % load, the committed table)
  outliers are load: the UI thread was seen blocked, not working.
- **Peak working set:** P2 adds about 0.4 GB. The faces of all bodies are in flight at once, up to the kernel's
  memory model (30 faces at 0.2 mm, 2.56 GB); one body at a time rarely filled the team. That is within the 6 GB High
  row. On this 32-thread machine it is also near the Low row's 3 GB. A Low machine (a laptop with 8 threads) caps
  the team at 8, so it stays far lower: estimated, not measured.

## Rows not met

### Open 50 MB STEP to the first shaded view (10 s), and its refinement (15 s)

*Round 2: P1 and P2 below are done ("Round 2: what changed"): the first view went from 32.3 s to 13.1 s, still
over 10 s; P3 was tried and gave nothing; the refinement is unchanged (63 to 71 s). The text below is round 1's.*

Measured at about 4 % load, one run each, on S3's synthetic 46.9 MiB file (24 solids, 13,245 faces, 6,294 holes; no
real file of that size is in the corpus, as PLAN.md already notes): **28.7 s** to the first frame showing every body,
**64.4 s** more to the High tolerance, peak working set 2.5 GB (met), worst UI-thread stall 22.6 ms (met). At 55 %
load the committed table has 32.3 s and 71.5 s.

Where the time goes (`ray_bench_perf [step-stages]` and `ray_kernel_io_probe`, about 4 % load):

| Stage | Time |
|-|-|
| STEP read (stream parse) | 0.7 s |
| Model load (uncancellable) | 1.2 s |
| Transfer | 0.9 s |
| **Healing** (one `ShapeFix_Shape` per body, sequential) | **10.4 s** (io_probe: 10.6 s) |
| Placing bodies, checks | 0.3 s |
| Naming the imported elements (`naming::nameImported`, in `api::viewer::importModel`) | 3.8 s |
| Document open and first build, total (`IApp::open` + `waitForBuild`) | 14.6 s |
| **Coarse display mesh** (0.2 mm / 20 deg), every body one after another, as `SceneController` does | **9.1 s**, 1.43 M triangles |
| The window's first view after that (scene, uploads, first frame) | under 0.1 s (see below) |
| **High display mesh** (0.01 mm / 6 deg), every body one after another | **56.2 s**, 5.42 M triangles |

In the window the first view is the document's open and build followed by the coarse meshing and nothing else of
note: in the committed run (55 % load) the bodies reached the scene at 20.4 s (`bodies_ms`) and the first frame showed
them at 32.3 s, 11.9 s later, while the headless coarse meshing of the same run took 11.9 s and the headless open and
build 22.6 s. (The quiet window run, 28.7 s, and the quiet headless run, 14.6 + 9.1 s, were separate runs; the 5 s
between them is run-to-run and load difference, not work.)

Three findings:

1. **Healing is sequential on purpose** (src/kernel/io_import.cpp, step 4: the kernel has no job system to fan out to,
   and spike S3 had not soak-tested concurrent healing). S3 measured one `ShapeFix_Shape` per solid on a thread pool
   4.0 times faster on this very file (12.09 s to 2.99 s) with the same result.
2. **Meshing goes body by body under the kernel's process-wide mesh lock** (src/kernel/mesh.cpp; S3 found concurrent
   BRepMesh calls unsafe), with OCCT's `InParallel` inside each call. Each body of this file has one plate face with
   about 260 holes that dominates its call, so the 24 calls each end on one long face while the other threads wait:
   9.1 s, where S3 meshed the whole file in one `InParallel` call in 4.3 s, and one job per body in 2.6 s.
3. **The refinement is capped by the memory model, by design.** At 0.01 mm the kernel lets about 5 faces be meshed at
   once (`concurrencyFor`: 2,560 MB budget, the Low tier's 3 GB row less 0.5 GB, over about 510 MB per face), so the
   process stays at 2.5 GB. S3's 15.5 s for this file at 0.01 mm used 32 threads and peaked at **15.6 GB**. The 15 s
   High refinement row and the 6 GB High memory row cannot both hold with Watson at 0.01 mm.

Proposals (none is contained in this pass: each changes the kernel's threading or an interface in `include/ray`):

- **P1, parallel healing per body** (src/kernel/io_import.cpp; needs a job system or worker threads in the kernel,
  which kernel.h does not give it today, and a soak test like the T-080 pool stress). Expected: healing 10.4 s to about
  2.6 s, first view **-7.8 s**.
- **P2, one mesh call for all of a scene's bodies** (a batch `tessellate` over several shapes, an addition to
  `include/ray/kernel.h`; SceneController meshes the batch and splits the result per body). Expected: coarse mesh 9.1 s
  to about 4.3 s (S3's whole-file `InParallel`), first view **-4.8 s**, and the same shape of gain for the refinement.
  The display meshes would need checking for identity against the per-body ones (S3 found `InParallel`
  bit-identical to single-threaded; per-face results should not depend on the grouping, not verified).
- **P3, a mesh memory budget per tier.** The kernel's cap uses the Low tier's budget on every machine. Telling it the
  tier's budget (6 GB on High: about 11 faces at 0.01 mm instead of 5) is an interface change (a process-wide setting
  or a `MeshOptions` field). Expected refinement: about 56 s to 25 to 30 s (an estimate from the thread count, not
  measured). To reach 15 s at the 6 GB row the High tolerance itself would have to move (S3: 0.05 mm took 5.8 s with
  `InParallel`): a product decision for PLAN.md 6.2 / 9.
- With P1 and P2 the first view would be about 11 to 16 s (14.6 + 9.1 s quiet, less 7.8 and 4.8 s), still at or
  over 10 s. What remains is reading and loading (2.8 s, not cancellable, S3), naming (3.8 s) and the coarse mesh.
  Reaching 10 s with margin needs the first view to start before the whole import ends (a body shown as soon as it is
  healed and coarsely meshed): a pipeline change, not a tuning.

### Incremental rebuild, 100-feature part, edit feature 50 (0.5 s)

1.11 s median (1.08 to 1.17 s, 5 runs) at 37 to 52 % load in the committed table (1.05 s in the earlier pass);
1.12 to 1.24 s at 58 % load in a separate run with
`RAYCAD_BENCH_DETAIL=1`, which splits the 31 rebuilt features by type: **21 extrude cuts 0.85 to 0.99 s** (about 45 ms
each), 9 fillets 0.21 to 0.25 s, 1 chamfer 0.03 s. The features rebuild as one serial chain on one growing body
(each cut is a boolean on the result of the one before), so the time is the sum of 21 booleans and their incremental
validity checks (src/kernel/boolean_history.cpp already checks only the changed faces). Not measured quiet; this row
is load-sensitive (the booleans are single-threaded and ran next to 30 to 60 % other load), so its verdict is
provisional. Proposal: re-run on a quiet machine first. If it is still over 0.5 s, split one cut's 45 ms between
the boolean, the validity check, the naming and the document's bookkeeping with a timing hook behind
`RAYCAD_BENCH_DETAIL` (src/doc), which this pass did not do; no fix is proposed before that split is known.

### 2D adaptive, the 90 x 60 mm pocket with two islands (3 s)

4.56 s median (4.53 to 4.57 s, 3 runs of best-of-3) with the process on the P-cores at 58 to 60 % load. The same check
measured 2.88 s on a quiet machine in T-080 round 9 (docs/KNOWN_FLAKES.md): with its hyper-threading sibling busy,
this work runs about 1.6 times slower, and 2.88 x 1.6 = 4.6 s, which is what was measured. **Provisional, expected
met with 4 % to spare on a quiet machine**; no proposal beyond the re-run. (The script runs this check on the P-cores:
the test itself keeps it on a core without a sibling, which on this CPU is an E-core, about 1.57 times slower.)

### Backplot build, 1 M moves (60 ms on High)

*Round 2: B1 below is done: 49.9 ms in chunks on 8 workers at 30 to 39 % load, met (provisional). The text below is
round 1's.*

The High tier draws backplots at its display tolerance, 0.01 mm: 7.42 M vertices, 182 MB. Measured 94 to 120 ms at
32 to 60 % load (best of 3 per run; 94.4 ms median of 3 runs in the committed table, 109 ms in the earlier pass); the Low level (0.2 mm, 2.52 M vertices,
the one the test judges) took 64 ms against its 150 ms. From the four tolerances the test prints, the time fits
about 45 ms per million moves (two passes over the 112-byte moves, one `atan2` per arc) plus about 7.5 ns per vertex
(first-touch page faults and the write of 24-byte vertices), which predicts 100 ms at 0.01 mm. Neither part is a
defect: src/sim/backplot.cpp already plans every arc once, allocates once and writes each vertex once.

Proposals: **B1, build in chunks on several threads** (the counting pass gives every move its first vertex, so chunks
can be written independently and the result is identical byte for byte); buildBackplot has no job system to run on
(`include/ray/sim.h` signature), so this is an interface change. Expected on 8 threads: the vertex part (55 ms) to
about 10 to 15 ms (memory-bound), the per-move part to about 10 ms: 100 ms to about 25 to 35 ms. **B2**, a backplot
tolerance for High that is not the mesh's 0.01 mm: 0.05 mm (3.93 M vertices) measured 81 ms at the same load, so B2
alone does not meet 60 ms.

### UI-thread stall (33 ms on High)

The worst of 14 measured stalls was **34.9 ms** (33.7 ms in the earlier pass), each time while BP2's saved document
opened in the window, at 55 to 60 % load; every other case was 2 to 25 ms. The watchdog's description of the worst gap (`ray_bench_ui [open-raycad]` prints it): about
45 ms after the open starts the UI thread runs for 23 to 33 ms without a gap, handling about 300 events, none longer
than 3.4 ms: queued calls (event type 43) and QML items being created for the trees (`Icon` items, type 68). It is a
burst of many small pieces of work, the model trees filling in one go, not one slow call. Under 50 ms (the Low and
Medium rows) everywhere; at 33 ms it is within load noise of the High row. **Provisional.** Proposal if it is over 33 ms
on a quiet machine: fill the feature and CAM trees in slices of a few rows per event-loop turn (src/ui; expected: the
burst split below 10 ms per slice).

### Post 1 M moves (2 s)

2.31 s median (1.96 to 2.65 s over 3 processes of 3 runs) at 55 to 63 % load in the committed table; 1.80 s median
(1.72 to 2.04 s) at 35 to 46 % load in the earlier pass. The post runs one QuickJS script on one thread, so the time
follows the load (clock and hyper-threading sibling) closely; it is within 10 % of its budget either way.
**Provisional; met in the less loaded pass.** Proposal: re-run on a quiet machine; if it is over 2 s there, profile the
script host's per-move calls (S8 measured 0.68 s for a toy post, so the shipped post's own work dominates).

### Cold start (1.5 s): not measured

It needs a reboot before the launch, which this pass could not do (no system changes) and cannot be faked without
administrator rights (emptying the standby list). Proposal: right after a reboot, run
`python tools/perf_pass.py --only warm-start`; the json then lists every launch (`every_launch_ms`), the first being
the cold start. The warm start, measured, is 0.77 s median at 55 to 60 % load; its 12 launches
ranged 0.74 to 0.85 s and the first two (discarded) were no slower than the rest.

## Rows met

Briefly, with the numbers of the committed table (all at 30 to 60 % load; the budget in brackets): warm start 0.77 s
(1.0 s); open a saved document 0.29 s to settled in the window for the slowest part, BP1, 0.17 s headless (0.5 s); the
500k-triangle orbit at 3840 x 2160 with the High preset, 0.5 ms at the 95th percentile on the RTX 3090 (16.7 ms), 9.3 ms
on the UHD 770; the same with the glass backdrop, 0.6 ms and 10.2 ms; idle, 0 frames in 5 s with a part and glass panels
shown; sketch drag step, the worst case's median 1.5 ms (16 ms); full solve with diagnosis at 200 curves, 37 ms (1 s;
the S7 spike's 0.65 s predates the sparse solver); BP2 circular pocket 0.17 s (0.5 s); material removal at 0.05 mm,
4.4 s per 100k moves on 8 workers and 6.0 s on 4 (10 s and 15 s); slowest timeline seek 74 ms (100 ms); memory with a
benchmark part's whole CAM program generated, 149 MB at most, headless (4 GB; a headless process: the window adds Qt and
the GPU's share); import peak memory 2.5 GB (6 GB); installer: the staged folder 150 MB and the portable zip 58 MB
(300 MB).

Notes on the method of some rows: the orbit is offscreen (no window, no present), each frame drawn and waited for, so
it is the frame's cost, not a display rate; the GPU rows "need real GPUs" (PLAN.md) and were measured on two. The
memory row is the peak working set of a headless process; the import memory row that of the whole window process.

## Hover pick to the highlighted frame (the known item)

Not a section 9 row. Measured with `ray_bench_ui [hover-latency]`: box_hole.step in the window, 40 hovers alternating
between two faces, each from the hover event to the swap of the first frame whose sync began after the highlight was
set, vsync on, Direct3D 11, DISPLAY1 at 144 Hz.

| Waiting loop of the measurement | Answer (median) | Highlight shown: best / median / p95 / worst |
|-|-|-|
| `QTest::qWaitFor` (as UI tests wait) | 20.8 ms | 30.7 / 31.4 / 32.6 / 32.7 ms |
| `QEventLoop::exec` (as the application waits) | 3.2 ms | 4.2 / 5.4 / 7.9 / 8.5 ms |

(About 4 % load. At 55 % load in the committed table: 5.9 ms median with the event loop, 31.9 ms with qWaitFor.)

**Cause: the measurement, not the product.** `QTest::qWaitFor` processes the pending events, then sleeps the UI thread
10 ms before it looks again (Qt 6.12, `qtestsupport_core.h`: `qSleep(std::min(10ms, remaining))`). A hover needs
three steps on the UI thread: the frame request that carries the pick, the pick's answer (which sets the highlight),
and the frame request that draws it; each waited up to 10 ms for the sleeping thread. The frame timeline shows it: with
qWaitFor the pick frame synced at 10.3 to 10.7 ms after the hover, the answer was taken at 20.6 to 21.4 ms and the
highlight frame synced at 30.8 to 31.5 ms; with an event loop the same three were at 2.0 to 2.1, 2.6 to 3.1 and 4.1 to
6.0 ms. At 60 Hz, where vsync adds up to a frame at each frame request, that harness gives about 35 to 62 ms, the
earlier figure. The application's own event loop wakes for each posted event, so a user sees the event-loop row. The
pick result is not out of step with the frames: the answer arrives at the end of the frame that read the ID buffer
(Direct3D 11 completes the read-back at the end of that frame), and the next frame shows it.

Before / after: 31.4 ms (harness that sleeps) / 5.4 ms (event loop), median, same build; nothing in `src/` changed.
Measuring tests that time UI latency should wait with `ray::test::waitFor` (tests/ui/ui_watchdog.h) or an event loop,
never `QTest::qWaitFor`.

Two smaller things seen on the way, not fixed (no measurable latency):

- Each hover pick renders three window frames where two are needed: `ViewportRenderer::render()` asks for one more
  frame while a read-back is in flight (`busy()`), but on Direct3D 11 the read-back completes at the end of the same
  frame, so the extra frame draws nothing new (the timeline shows it 0.4 to 0.8 ms after the pick frame). Proposal:
  ask for the follow-up frame only when the read-back is still pending after the frame ends (`afterFrameEnd`), saving
  one full-window frame (with the glass blur) per hover pick while the cursor moves over the model.
- `ViewportItem` picks on hover moves only, not on the hover enter, so when the cursor comes into the view from a panel
  the first highlight waits for the next mouse move (a few ms with a real mouse). The benchmark enters the view first
  for that reason.

## Files changed

Nothing under `include/ray`. Under `src/` (round 2):

- `src/kernel/io_import.cpp`, `src/kernel/io_internal.h` (P1): healing and checking on the pool, the shared-state
  check, the `setHealWorkers` / `lastHealRun` test hooks.
- `src/kernel/mesh.cpp`, `src/kernel/include/ray_kernel/mesh_batch.h` (new), `src/kernel/CMakeLists.txt` (P2):
  `tessellateMany`; the seam folder is a PUBLIC include directory of ray_kernel.
- `src/api/viewer.cpp`, `src/api/include/ray_api/viewer.h` (P2): `meshBodies`.
- `src/ui/scene_controller.cpp` (P2): the coarse job meshes all bodies in one call, one by one if that fails.
- `src/sim/backplot.cpp`, `src/sim/include/ray_sim/backplot_chunked.h` (new), `src/sim/CMakeLists.txt` (B1): the
  chunked build; Walker gains a chunk mode; the seam folder is a PUBLIC include directory of ray_sim.
- `src/api/cam_operation.cpp`, `src/api/include/ray_api/cam_operation.h`, `src/api/cam_sim_session.cpp`,
  `src/ui/cam/operation_tool.cpp`, `src/ui/cam/operation_view.cpp` (B1): the display backplots use the chunked build.

Tests and tools:

- `tools/perf_pass.py` (new): the pass.
- `tests/benchmarks/perf/` (new): `ray_bench_perf`, the measurements without a window.
- `tests/benchmarks/ui/` (new): `ray_bench_ui`, the measurements in the window.
- `tests/CMakeLists.txt`: the two folders added; `ray_bench_ui` gets the listeners the window tests have (the screen
  of `RAY_TEST_SCREEN`, the driver threads, foreign input) and the UI-thread watchdog.
- `tools/lint_includes.py`: `tests/benchmarks/ui/` may include Qt headers.
- Round 2: `tests/unit/kernel/heal_parallel_test.cpp` and `mesh_batch_test.cpp` (new, in `ray_kernel_tests`), the
  `[chunked]` case and the chunked timing in `tests/unit/sim/backplot_bench_test.cpp`, the one-call coarse timing in
  `ray_bench_perf [step-stages]` (`coarse_mesh_one_call_ms`), and perf_pass's backplot row reading the chunked build.
- `docs/reports/performance.md` (this file) and `docs/reports/performance.json`.
