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
  (provisional)" when a sample is over 15 %. In the table committed with this report every row is provisional: the
  machine ran at 30 to 60 % from other work. The few figures below taken at about 4 % load say so; they were sampled
  with `Get-Counter` between runs, not by the script. **The verdicts are to be taken again on a quiet machine** with
  the command below; the rows whose verdict depends on load are named in "Rows not met".
- **No product code was changed** (nothing under `src/`, nothing under `include/ray`), so no golden file can have
  changed. The fixes considered are written up as proposals: none was contained enough to make inside this pass (see
  each row).

## How to run it

```
python tools/perf_pass.py
```

from the repository root after a Release build (`tools\verify.cmd` makes one), on a machine nobody else is using. It
takes about 15 minutes (14.5 min here at 55 % load), opens windows on the screen `RAY_TEST_SCREEN` names (it sets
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
| Warm start to interactive start screen | 2.5 s / 1.5 s / 1.0 s | 742 ms / 767 ms / 846 ms (N=10) | 767 ms | met, not quiet (provisional) | 61/57, 57/58, 59/56, 57/54 ... | 757 ms median |
| Cold start (first launch after boot) | 3.0 s / 2.0 s / 1.5 s | - | - | not measured | - | - |
| Open 50 MB STEP to first shaded view | 40 s / 15 s / 10 s | 32.25 s / 32.25 s / 32.25 s (N=1) | 32.25 s | not met, not quiet (provisional) | 57/56, 56/58 | - |
| Background refinement of that file to the tier tolerance | n/a / 10 s / 15 s | 71.47 s / 71.47 s / 71.47 s (N=1) | 71.47 s | not met, not quiet (provisional) | 57/56 | - |
| Import peak memory, 50 MB STEP | 3 GB / 4 GB / 6 GB | 2.48 GB / 2.48 GB / 2.48 GB (N=1) | 2.48 GB | met, not quiet (provisional) | 57/56 | - |
| Open a saved .raycad (typical part, CAM program) | 1.0 s / 0.7 s / 0.5 s | 288 ms / 293 ms / 304 ms (N=3) | 293 ms | met, not quiet (provisional) | 55/60, 56/56 | - |
| Viewport, 500k triangles, orbit (95th percentile frame) | 30 / 60 / 60 FPS at 4K | 0.4 ms / 0.5 ms / 0.6 ms (N=120) | 0.5 ms | met, not quiet (provisional) | 55/58, 58/52 | Intel(R) UHD Graphics 770: p95 9.30 ms |
| Same with glass panels on | 30 / 60 / 60 FPS | 0.5 ms / 0.5 ms / 0.7 ms (N=120) | 0.6 ms | met, not quiet (provisional) | 55/58, 58/52 | Intel(R) UHD Graphics 770: p95 10.17 ms |
| Idle GPU use (frames over 5 s idle) | 0 / 0 / 0 frames/s | 0 frames / 0 frames / 0 frames (N=1) | 0 frames | met, not quiet (provisional) | 57/54 | - |
| Incremental rebuild, 100-feature part, edit feature 50 | 1.0 s / 0.7 s / 0.5 s | 1.08 s / 1.11 s / 1.17 s (N=5) | 1.11 s | not met, not quiet (provisional) | 52/37, 40/37 | 1.03 s median |
| Sketch drag step, one coupled group of up to 200 curves | 33 / 16 / 16 ms | 0.0 ms / 0.1 ms / 1.5 ms (N=24) | 1.5 ms | met, not quiet (provisional) | 38/32, 35/60 | 0.1 ms median |
| Sketch full solve with diagnosis, 200 curves | 2 s / 1 s / 1 s | 35.2 ms / 37.2 ms / 39.7 ms (N=7) | 37.2 ms | met, not quiet (provisional) | 60/62, 58/58 | 40.9 ms median |
| 2D adaptive, BP2 circular pocket | 2 s / 1 s / 0.5 s | 164 ms / 165 ms / 172 ms (N=3) | 165 ms | met, not quiet (provisional) | 58/58, 60/58, 59/58, 58/58 ... | 173 ms median |
| 2D adaptive, 90 x 60 mm pocket with two islands | 12 s / 6 s / 3 s | 4.53 s / 4.56 s / 4.57 s (N=3) | 4.56 s | not met, not quiet (provisional) | 58/58, 60/58, 59/58, 58/58 ... | 4.59 s median |
| Backplot build, 1 M moves | 150 / 100 / 60 ms | 94.3 ms / 94.4 ms / 96.3 ms (N=3) | 94.4 ms | not met, not quiet (provisional) | 40/42, 41/38, 34/32, 37/32 ... | 94.2 ms median |
| Material-removal sim, 100k moves at tier resolution | 20 s / 15 s / 15 s on 4 threads, 10 s on 8 | 4.35 s / 4.35 s / 4.35 s (N=1) | 4.35 s | met, not quiet (provisional) | 55/60, 57/59, 59/57, 57/61 | 4 workers 6.01 s, 8 workers 4.37 s |
| Timeline seek | 250 / 150 / 100 ms | - / 8.3 ms / 74.1 ms | 74.1 ms | met, not quiet (provisional) | 55/60, 57/59, 59/57, 57/61 | 78 ms |
| Post 1 M moves | 5 s / 3 s / 2 s | 1.96 s / 2.31 s / 2.65 s (N=9) | 2.31 s | not met, not quiet (provisional) | 62/63, 58/59, 55/58, 60/58 ... | 2.23 s median |
| Memory, typical part with full CAM program | 1.5 GB / 2.5 GB / 4 GB | 111 MB / 136 MB / 149 MB (N=3) | 149 MB | met, not quiet (provisional) | 59/59, 64/58, 54/54 | - |
| UI-thread stall | 50 / 50 / 33 ms | 1.9 ms / 9.7 ms / 34.9 ms (N=14) | 34.9 ms | not met, not quiet (provisional) | 53/58, 57/59, 58/58, 56/58 ... | - |
| Installer size | under 300 MB | 150 MB / 150 MB / 150 MB (N=1) | 150 MB | met, not quiet (provisional) | 59/56 | - |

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
- **Backplot build, 1 M moves**: ray_sim_tests "1 M mixed moves build in under 150 ms" (in ctest ray_sim_tests_wallclock): the High tier's tolerance (0.01 mm), run 3 times, each the best of 3.
- **Material-removal sim, 100k moves at tier resolution**: ray_sim_tests [bench-high] (in ctest ray_sim_tests_wallclock): the stock model at 0.05 mm on the benchmark workload (about 112k moves), seconds per 100k moves on 4 and on 8 workers (target 15 s on 4, 10 s on 8; the value is the 8-worker one, one run each); the full simulator (removal and gouge test) in extra.
- **Timeline seek**: ray_sim_tests "Simulator benchmark: run and seek at every tier's resolution" (ctest ray_sim_simulator_bench): High (0.05 mm, 8 workers): the slowest of the random seeks and of the worst-case seeks (a whole interval); median and p95 of the random seeks in extra.
- **Post 1 M moves**: ray_post_tests "post 1,000,000 moves" (ctest ray_post_tests_wallclock): iso-test.post.js, 3 processes of 3 runs each (stats over the 9).
- **Memory, typical part with full CAM program**: ray_bench_perf [cam-memory-BPn]: headless app, the part opened, rebuilt and every operation generated, one process per part; peak working set (the largest of the three parts).
- **UI-thread stall**: tests/ui/ui_watchdog.h (time the UI thread was busy or blocked in its worst gap): the [stall] cases of the viewport, start, measure, CAM and CAM operation window tests, the model test's by-hand part [e2e], and the opens of ray_bench_ui; the worst of all.
- **Installer size**: packaging/windows/stage.py into a temporary folder: the staged folder (what the installer and the zip hold) and the portable zip; the Inno Setup installer itself is built only in CI (.github/workflows/package.yml).

Hover pick to highlighted frame (not a section 9 row; ray_bench_ui [hover-latency], 40 hovers alternating between two faces, from the hover event to the swap of the first frame that shows the highlight):

| Glass | Waiting loop | Refresh | API | Answer median | Shown best / median / p95 / worst | Swaps |
|-|-|-|-|-|-|-|
| off | app | 144 Hz | d3d11 | 3.40 ms | 4.33 / 5.86 / 8.01 / 8.73 ms | 3 |
| on | app | 144 Hz | d3d11 | 3.42 ms | 4.33 / 6.29 / 8.31 / 8.81 ms | 3 |
| off | qtest | 144 Hz | d3d11 | 21.01 ms | 30.94 / 31.86 / 32.99 / 33.34 ms | 3 |

Measured 2026-11-30 04:10 on 13th Gen Intel(R) Core(TM) i9-13900K, 63.7 GB RAM, GPUs: Intel(R) UHD Graphics 770 (driver 32.0.101.7088); NVIDIA GeForce RTX 3090 (driver 32.0.16.1692); Windows-11-10.0.26200-SP0. Commit 48ae58b. Total 14.5 min.
<!-- perf-table:end -->

## Rows not met

### Open 50 MB STEP to the first shaded view (10 s), and its refinement (15 s)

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

Nothing under `src/` and nothing under `include/ray`.

- `tools/perf_pass.py` (new): the pass.
- `tests/benchmarks/perf/` (new): `ray_bench_perf`, the measurements without a window.
- `tests/benchmarks/ui/` (new): `ray_bench_ui`, the measurements in the window.
- `tests/CMakeLists.txt`: the two folders added; `ray_bench_ui` gets the listeners the window tests have (the screen
  of `RAY_TEST_SCREEN`, the driver threads, foreign input) and the UI-thread watchdog.
- `tools/lint_includes.py`: `tests/benchmarks/ui/` may include Qt headers.
- `docs/reports/performance.md` (this file) and `docs/reports/performance.json`.
