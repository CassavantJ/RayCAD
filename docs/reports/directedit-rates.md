# Direct-edit acceptance rates (T-080, re-measured at the close of M6)

The success rates of `deleteFaces`, `resizeHole` and `offsetFaces` on the S9 set, set against the T-080 acceptance
lines in PLAN.md. Measured again in T-080 round 8 with no tuning: the code as it was on main at db4ac67.

How: ctest `ray_kernel_directedit_corpus` (`[directedit_corpus]`, `tests/unit/kernel/directedit_corpus_test.cpp`) with
`RAY_DIRECTEDIT_RESULTS` set so every case is written to a TSV, all 50 parts present (11 real, 39 synthetic; the two
fetch-only parts fetched), Windows 11, MSVC Release, OCCT 8.0.1 with the port patches at port-version 8, the test's own
20 s limit per case. 1,337 cases in 88 s: 1,250 succeeded, 83 were refused with a message, 4 ran into the time limit
and were cancelled. The test passed (it judges these same lines itself). Verified.

A request is "infeasible" when the test itself knows that no tool could do it (the hole would cut the part in two,
the moved face would leave the part): the test refuses such a request on purpose and says why. The plan's lines count
every request, so the "measured" column does; the feasible-only rate is shown beside it where the two differ.

## The S9 set

| Line (PLAN.md T-080) | Target | Measured | Count (succeeded / cases) | Feasible only | Met |
|-|-|-|-|-|-|
| delete plain hole | 95% | 96.7% | 119 / 123 | = | yes |
| delete hole with its counterbore, countersink or chamfer | 95% | 100% | 116 / 116 | = | yes |
| delete closed pocket | 95% | 100% | 36 / 36 | = | yes |
| resize hole larger | 97% | 99.4% | 175 / 176 | 175 / 175, 100% (1 infeasible) | yes |
| resize hole smaller | 95% | 98.3% | 173 / 176 | = | yes |
| push/pull planar face, out | 95% | 98.8% | 245 / 248 | 245 / 245, 100% (3 infeasible) | yes |
| push/pull planar face, in | 95% | 98.0% | 243 / 248 | 243 / 243, 100% (5 infeasible) | yes |
| delete a fillet that touches no other blend, real parts | 75% | 88.5% | 23 / 26 | = | yes |
| delete a whole blend run, real parts | 50% | 57.1% | 20 / 35 | = | yes |

Every line is met, so there is no list of fixes. S9 itself measured the blend-run line at 18 of 35.

What fails, for the record:
- Delete plain hole, 4: the three variants of synthetic family 16 ("manifold": "the faces around them can't be
  extended to close the gap") and one hole on NIST FTC 11 ("did not give the expected shape"). The line would need
  7 failures out of 123 to drop under 95%.
- Resize smaller, 3: the same three manifold variants ("the hole meets other features, so its wall can't be filled
  in").
- Lone fillet on real parts, 3: two "can't be extended" (CTC 03, CTC 05) and one time limit (CTC 05).
- Blend run on real parts, 15: 10 "did not give the expected shape" (CTC 04, FTC 08, FTC 10, FTC 11), 3 "failed its
  check" (CTC 02, CTC 04), 1 "can't be extended" (FTC 07), 2 time limits (CTC 05).
- The 4 time limits (CTC 02 and CTC 05, all fillet removals) were cancelled and returned within 25 ms of the cancel.
- The other refusals outside these lines are fillet removals on synthetic parts that join other fillets ("select the
  whole blend"), which is the intended answer and not counted by any line.

## The wider NIST set, for context

The same measurement on `tests/corpus/directedit/set_nist.tsv` (26 more real NIST parts, all present; ctest
`ray_kernel_directedit_nist`, `[directedit_nist]`, 209 s, passed). The plan's lines are set on the S9 set only, so
there is no "met" column. Verified.

| Line | Measured | Count | Feasible only |
|-|-|-|-|
| delete plain hole | 97.5% | 77 / 79 | = |
| delete hole with its counterbore, countersink or chamfer | 97.7% | 126 / 129 | = |
| delete closed pocket | 100% | 47 / 47 | = |
| resize hole larger | 98.4% | 125 / 127 | = |
| resize hole smaller | 96.1% | 122 / 127 | = |
| push/pull planar face, out | 94.5% | 121 / 128 | 121 / 122, 99.2% (6 infeasible) |
| push/pull planar face, in | 95.3% | 122 / 128 | 122 / 123, 99.2% (5 infeasible) |
| delete a lone fillet | 91.7% | 55 / 60 | = |
| delete a whole blend run | 56.2% | 41 / 73 | = |

Push out counts under 95% here only because of the 6 infeasible requests; of the feasible ones 1 failed.

## What these numbers do not cover

- The plan's step "add 20 or more real job-shop STEP files to the set before M6 and re-measure" is still open: every
  real part here is a NIST public test model (`tests/corpus/directedit/README.md`). The fillet and push/pull lines are
  the ones the plan expects to move on shop parts.
- Windows only. The Linux and macOS runs are deferred (docs/PORTING_DEBT.md).
- One run each. The outcomes are deterministic apart from the time limit, which only the 4 cancelled cases came near.
- The import change of the same round (a second read for STEP bodies left invalid by the default healing,
  docs/reports/import-mtc-box-heal.md) does not touch these parts: in the full import corpus only the MTC box, which is
  in neither set, imports differently.
