# STEP import: the NIST/MTC box comes in invalid with the default healing

Found by task T-080 round 2. Fixed in round 8 (see "The fix" below); the first part of this note is kept as it was
found.

## What was seen

`tests/corpus/cache/nist-mtc/nist_mtc_crada_box_rev-d.stp` (NIST/MTC CRADA box, revision D; one solid of 408 faces,
left out of `tests/corpus/directedit/set_nist.tsv` for this reason) was imported with each `ImportOptions::heal`
mode and the result put through BRepCheck (`testing::validityFaults`) and `massProps`:

| `heal` | What runs | Faults BRepCheck finds | Volume (mm3) |
|-|-|-|-|
| `Heal::None` | the STEP reader with its built-in shape fix off | nearly every face `BRepCheck_UnorientableShape` | 426,521 |
| `Heal::Reader` | the STEP reader's built-in shape fix (XSAlgo) | none: the solid is valid | 329,390 |
| `Heal::Full` (the default) | reader fix off, then `ShapeFix_Shape` | faces 1, 71, 395, 396, 397, 400 and 404 (face SubIds) `BRepCheck_UnorientableShape` | 329,389 |

So the file's shell has faces oriented inconsistently with their neighbours. The reader's own fix repairs all of them;
the default path (reader fix off, `ShapeFix_Shape` after) left seven unrepaired, and the import then warned that the
body "is not valid geometry after import".

How it was measured: a throwaway Catch2 case that called `importStep` with each `heal` value and printed
`testing::validityFaults(body.shape, 40)` and `massProps(body.shape)->volume`; Windows, Release, OCCT 8.0.1 with the
port patches of `ports/opencascade` at port-version 8.

## The fix (round 8)

`src/kernel/io_import.cpp`: with `Heal::Full` and a STEP file, when any body of the result fails its validity check
after `ShapeFix_Shape`, the file is read a second time with the reader's own fix on (`Heal::Reader`), and each such
body is replaced by its second-pass counterpart when that one is valid and has the same number of faces. The warning
for a replaced body is removed. Anything else about the second pass (it fails, gives a different number of bodies, its
body is invalid too, or the face counts differ) keeps the first result as it was, warning included. A cancel during
the second pass cancels the import.

Tried first and dropped, both only in a scratch build:
- `ShapeFix_Shell::FixFaceOrientation` on the shells of the invalid solid: it found nothing to fix and the seven faces
  stayed unorientable.
- Running `XSAlgo_ShapeProcessor` with the reader's parameters on the one body after the fact: it changed nothing. The
  reader works out the tolerances of its shape fix inside `STEPControl_ActorRead::Transfer`, so its fix can't be
  replayed on a body afterwards; reading the file again is the way to get it.

What it costs: nothing for a file whose bodies are all valid after `Heal::Full` (no second read). For a STEP file with
an invalid body, a second read and transfer; for the MTC box the import went from 456 ms to 859 ms (Windows Release,
one run each, not a benchmark).

Checked (Windows, Release; verified):
- New test in `tests/unit/kernel/io_test.cpp`, "a body whose shell has inconsistently oriented faces imports valid
  with the default healing" (`[kernel][io]`; skipped without the corpus cache): one body, valid, no "not valid
  geometry" warning, 408 faces, volume equal to the `Heal::Reader` import's within 1e-5 relative. It passes; the
  other `[io]` cases pass.
- The import corpus (`tools/import_corpus.py tests/corpus --verbose`, 343 STEP and IGES files) run before and after
  the change and compared line by line with the times stripped: one file differs, the MTC box (`valid_solids` 0 to 1,
  its warning gone). Files with at least one valid solid: 330 before, 331 after.

Not done: the MTC box is still left out of `tests/corpus/directedit/set_nist.tsv`. Adding it now would be possible, but
it changes the NIST set's counts, so it was left for whoever next re-baselines that set.
