# OCCT upstream submission draft: a user break reaches the long geometric searches of a boolean

Prepared as files only. Nothing here has been sent anywhere: whether and how to submit it (issue, pull request,
forum) is the project owner's decision. Submitting would also need upstream's contribution terms accepted (Open
Cascade has asked contributors for a contribution licence agreement), which is the owner's call too.

| File | What |
|-|-|
| `occt-cancel-geometric-searches.patch` | the change, as a `git diff` against the OCCT 8.0.1 release source (`V8_0_1`), paths in upstream's `src/<Module>/<Toolkit>/<Package>/` layout; applies with `git apply` from the source root |
| `repro_cancel.cxx`, `CMakeLists.txt` | a standalone reproducer: a boolean cut on a public test part whose progress indicator starts to signal a user break at a chosen time, printing how long the cut runs on after that |
| `README.md` | this description; the "Description for upstream" section below is the text meant for the submission |

The patch is RayCAD's port patch `ports/opencascade/0012-geometric-searches-cancel.patch` made to stand on its own:
the RayCAD comments are neutral, and the edge/face job's hunk no longer depends on RayCAD's patch 0011 (which passes
a progress range to `IntTools_EdgeFace::Perform`; that API does not exist upstream). Upstream's `IntTools_EdgeFace`
is called as it is, with the job's range set as the thread's range around it.

## Description for upstream

### Problem

The Boolean operations (`BRepAlgoAPI_BooleanOperation`, `BRepAlgoAPI_Defeaturing` and the rest built on
`BOPAlgo_PaveFiller` and `BOPAlgo_Builder`) take a `Message_ProgressRange` and check `UserBreak()` between their
stages and between their parallel jobs. On large parts most of their time can go into searches that take no range
and never look at the indicator, so after the indicator starts to answer `UserBreak() = true` the operation runs on
until the search ends: seconds to minutes. An application that runs the operation on a worker thread and wants to
give the user a prompt "Cancel" has to abandon the thread and let it run, holding memory and CPU.

The searches seen running on after a break (stack samples of an abandoned thread):

- `IntCurveSurface_HInter::Perform` under `IntTools_EdgeFace` (the edge/face jobs of `BOPAlgo_PaveFiller`):
  `IntCurveSurface_InterUtils` `SortStartPoints` (a bubble sort over the start points) and `ProcessSortedPoints`.
- `IntWalk_PWalking::Perform` and `ExtendLineInCommonZone` under `IntTools_FaceFace` (the face/face jobs).
- `Approx_ComputeLine::Perform` (through `GeomInt_WLApprox`) approximating a long walked line in
  `IntTools_FaceFace::MakeCurve`.
- `BOPAlgo_PaveFiller::RemoveMicroSectionEdges` and the shrunk-range jobs of `FillShrunkData`, which measure every
  section edge.
- `BOPAlgo_Builder::PostTreat`: `BOPTools_AlgoTools::CorrectTolerances`, whose per-edge and per-face corrections
  (`CorrectPointOnCurve`, `CorrectCurveOnSurface`, and `CorrectWires`, which intersects the 2D curves at every vertex
  of a face) take seconds each on faces with long section curves.

### Change

- `Message_ProgressIndicator` gets a per-thread "current range": `ThreadRange()`, `SetThreadRange()`,
  `ThreadUserBreak()` (true if the calling thread has a range and its indicator signals a break), and the scope
  helper `ThreadRangeScope`, which sets a range for its lifetime and restores the previous one.
- The code that owns a range sets it as the thread's range around the calls that take none:
  `BOPAlgo_PaveFiller::Perform` for its whole run; the edge/face and face/face jobs (`BOPAlgo_EdgeFace`,
  `BOPAlgo_FaceFace`) for their intersection, with the job's own range; `BOPAlgo_Builder::PostTreat` around
  `CorrectTolerances`.
- The searches poll `ThreadUserBreak()` and stop: between the passes of the start-point sort and between start
  points (`IntCurveSurface_InterUtils.pxx`); in the marching loop of `IntWalk_PWalking::Perform` (the walk returns
  not done) and in `ExtendLineInCommonZone`; between the segments of `Approx_ComputeLine::Perform` (not all done);
  between section edges in `RemoveMicroSectionEdges`; before each shrunk-range job; before each per-edge and per-face
  correction job and between the vertices in `CorrectWires`.
- A partial result is never used. Every stopped stage is followed by a check the operation already makes or that the
  patch adds: `MakeBlocks` checks `UserBreak` after `RemoveMicroSectionEdges` (added), the filler checks it after its
  jobs and after `FillShrunkData` (existing), `PostTreat` after `CorrectTolerances` (added); the operation then ends
  with `BOPAlgo_AlertUserBreak`, as it does when a break is seen anywhere else.
- A run that is not broken does the same work as before: the only additions on its path are a thread-local pointer
  read and, when it is set, a call of the indicator's `UserBreak()` per loop iteration of the searches above.

Files: `Message_ProgressIndicator.hxx/.cxx`, `BOPAlgo_PaveFiller.cxx`, `BOPAlgo_PaveFiller_5.cxx`,
`BOPAlgo_PaveFiller_6.cxx`, `BOPAlgo_PaveFiller_9.cxx`, `BOPAlgo_Builder.cxx`, `BOPTools_AlgoTools_1.cxx`,
`IntCurveSurface_InterUtils.pxx`, `IntWalk_PWalking.cxx`, `Approx_ComputeLine.gxx`.

### Design notes and limits

- Why a thread-local range and not a range argument: the searches sit several layers under the operation, in
  generic (`.gxx`) and template code instantiated in many places, and in classes such as `IntWalk_PWalking` and
  `IntCurveSurface_HInter` whose public interfaces have no range. Passing a `Message_ProgressRange` down would change
  those interfaces; the thread-local range changes one class's interface (additions only). If explicit ranges are
  preferred, the poll points listed above are where they would be checked.
- `UserBreak()` is called much more often than before (once per walk step, sort pass, start point, vertex). An
  indicator's `UserBreak()` should already be cheap, but one that is slow will slow the searches when a range is set.
- With `SetRunParallel(true)` the edge/face and face/face jobs set the range themselves on whichever thread runs them,
  so they are covered. The per-edge and per-face correction jobs of `CorrectTolerances` and the shrunk-range jobs,
  when the parallel tool runs them on other threads, see no thread range and do not stop early; on the calling
  thread they do. Covering them would mean setting the range inside those jobs too.
- The range pointer is only valid while its scope lives; the patch sets it only through `ThreadRangeScope` around
  calls that complete inside the scope.

### Reproducer

`repro_cancel.cxx` reads a STEP file, finds the holes of its first solid, and cuts a chosen hole with a cylinder 1.25
times its radius (`BRepAlgoAPI_Cut`, serial). Its progress indicator answers `UserBreak() = true` from a given time
on; the program prints how long `Build()` ran on after that.

Test part: NIST CAD model "CTC 02", AP203 file with PMI, `nist_ctc_02_asme1_ap203.stp` (3,361,535 bytes, SHA-256
`ae0049980cb11cb224447e1738b499d8e1c79423782b7a8e8489a4d5316660cc`), from NIST's MBE PMI validation and conformance
test models; a work of the US Government, public domain. On it, `repro_cancel nist_ctc_02_asme1_ap203.stp list`
finds 147 holes; `scan 3` showed hole 12 (radius 57.5 mm, axis direction -X) as the one cut that takes longer than
3 s.

    repro_cancel nist_ctc_02_asme1_ap203.stp cut 12 <seconds until the break>

How long `Build()` ran on after the break began (Windows 11 x64, MSVC 19.51, Release, serial; one run each):

| Break begins at | OCCT 8.0.1 | OCCT 8.0.1 with the patch |
|-|-|-|
| 1 s | 20.0 s | 0.17 s |
| 2 s | 18.6 s | 0.19 s |
| 4 s | 16.7 s | 0.14 s |
| 6 s | 12.9 s | 0.11 s |
| 8 s | 9.8 s | 0.06 s |
| 10 s | 3.4 s | 0.04 s |
| 12 s | 0.8 s | 0.05 s |
| 30 s (machine busy with a parallel compile) | 179.6 s | 0.24 s |

Every broken run ended not done (`IsDone()` false). Without a break this cut is long: on
unmodified 8.0.1 it had not finished after 7.5 minutes, when it was stopped.

Unbroken runs give the same result: `repro_cancel nist_ctc_02_asme1_ap203.stp scan 30` cut each of the 146 other
holes to completion, and every cut gave the same outcome and the same number of faces with and without the patch.

How the patched build was made: the TKBO toolkit was compiled from the 8.0.1 source with the patch applied (the same
code-generation flags as the OCCT CMake build), and TKernel, TKGeomAlgo and TKGeomBase came from a build of 8.0.1 that
carries this patch's changes to those toolkits and no others. The unmodified column is a plain 8.0.1 build
(vcpkg's packaging patches only, none of them in the toolkits the cut uses).

Not checked: OCCT's own test suites (DRAW and GTest) with the patch; a build or run on Linux or macOS; parallel mode
(`SetRunParallel(true)`, set `REPRO_PARALLEL=1` for the reproducer); whether the patch applies to the current master
branch (it was made against the `V8_0_1` tag; the touched files may have moved on since).

Build of the reproducer:

    cmake -S . -B build -DOpenCASCADE_DIR=<folder holding OpenCASCADEConfig.cmake>
    cmake --build build --config Release

or by hand, for example with MSVC from the OCCT include and lib folders:

    cl /O2 /MD /EHsc /std:c++17 /D_CRT_SECURE_NO_WARNINGS /I<inc> repro_cancel.cxx /link /LIBPATH:<lib> TKernel.lib
       TKMath.lib TKG2d.lib TKG3d.lib TKGeomBase.lib TKBRep.lib TKGeomAlgo.lib TKTopAlgo.lib TKPrim.lib TKBO.lib
       TKShHealing.lib TKXSBase.lib TKDESTEP.lib TKDE.lib
