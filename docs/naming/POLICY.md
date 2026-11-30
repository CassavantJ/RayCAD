# Naming: what a reference follows

The architect's policy (T-081b round 12, after review round 9 on the frozen block 5, seed 0x7E2B49C1D58A0000).

**For an element with identity, a reference follows the thing that made it.**

- The wall made by sketch line *k* is the same wall wherever line *k* goes, including when the profile is mirrored and
  moved.
- A whole end cap of a moved rib or slot is the same cap, even where its visible patch now lies elsewhere.
- An edge is the stretch between the same end elements: a slid end vertex does not make it another edge.
- An edge answer found by samples is Exact only if some sample lands in its interior, beyond tolerance from both of its
  ends; an answer that only touches the moved pick at an end is Repaired. (T-081b round 13, ruling A: revolve block 1
  18:24 edge 20, below. An edge answer by identity is unchanged.)

Geometry in place (where the picked ground went) is the test only for answers **without** identity.

## Examples (review round 9, `VERDICTS.md`)

| case | answer | by this policy |
|---|---|---|
| block 5 13:12 face 21 (slot R2 moved) | Exact {9} | R2's end cap, one face before and after, clipped otherwise by the block's edge: right |
| block 5 14:23 face 47 (rib R3 moved by its width) | Exact {46} | R3's start cap, its visible patch now below the plate: right |
| block 5, no placements, 6:13 face 4 and 11:14 face 16 | Exact | the moved wall's visible part (R2's arc wall, R1's wall s4): right |
| mirror and move of a profile (harness i2b, document S5) | Exact on the far wall | the wall of the same sketch line: right |
| block 5 11:18 edges 18 and 19 (chamfer R2 resized, deleted by R4) | Exact {18}, Exact {19} | the stretches between the same ends; the vertex the deleted chamfer left slid along the curve: right |
| revolve block 1 18:24 edge 20 (boss R1 moved by its width under the stationary groove R2; review round 11) | Repaired {22} | the stretch of the same cap/wall crossing on the other side of the groove, found by the samples; the one sample on it lies 0.0046 mm past its end, none inside it: it only touches the moved pick at an end, not Exact (Exact on it is wrong) |

Known miss: a pure mirror of a profile (no move) answers Broken although identity would hold (`KNOWN_MISSES.md`).

## How the oracle applies it

The oracle (`tests/naming/oracle/oracle.cpp`, `expect`) keeps its own model of identity, from the script alone:

- **WHOLE GENERATOR.** The pick was the whole face of one generator (a sweep's side wall from one profile entity, or a
  cap of one loop): its description names that one owner with no separators, and it was the only face on it at pick
  time. The edited script still has the generator, edited (moved, mirrored, resized), with exactly one face on it, not
  merged. Then that face is the expected answer, wherever it lies; the structural check does not apply to it.
- **SLID END.** The pick was one of two edges on the same two faces meeting at a vertex on only those faces, each with
  its other end on a third element, the two told apart by their owners. After the edit the curve is where it was, the
  element is again two such edges, and the one that ends on the pick's end element is the expected answer, as long as
  it holds part of the pick and neither edge lies on another pick-time edge's ground. This rule has not been attacked
  independently: the reviewer could not construct a case that exercises it (review round 10: a chamfer deleted by
  delete_fillet left the rim edges whole, with no two-face vertex); its only checks are its author's negatives.
  (Round 13, review round 11 revolve block 1 17:8 edge 48: a pick-time edge that meets the pick at a vertex and lies
  on another surface, tangent to the pick's curve there, is not that ground where it lies within the curve tolerance
  of the answer near that vertex.)
- **GENERATOR ELEMENT** (round 13, review round 11 on revolve block 1). A reference records the pick by the generator
  element it is, where the owners its face lies on only coincide with it at pick time: a face on a cut's start cap
  where the cut starts inside material (the cap's own side, wholly inside the cut's profile), otherwise described by
  imported faces or cuts' start caps (6:33 face 17, the floor of slot R4 on the hub's top); and an offset's strip on
  a plane bordering the moved face, otherwise described by that plane as the push grew it (4:37 face 7, R3's rise on
  the end I/i0). Its edges and vertices are described by that element too, except as follows. Edges and vertices a
  rise strip shares with the face it moved follow that face; they do not die with the strip. Only strip-only elements
  (the strip face, strip-to-strip corner edges, strip-only edges) are gone when the strip is suppressed or not built.
  (Round 15, the architect's ruling P1 after review round 14: review block 6 9:27, the floor's outline follows the
  floor.) The element then moves with its generator: a cut's start cap follows the cut's walls where a direct edit
  moves or resizes them (round 15, review round 14 on sorted 13:31: the corner of a slot's floor, the slot widened by a
  push of its wall), and a rise strip is carried by the move of the sweep whose face its offset moved (holdout1 17:37:
  the strip's crossing with a torus that stayed does not slide along it). The generator's own choices keep the
  descriptions they had.
- **OWNER GONE** (round 15, the architect's ruling P2 after review round 14). When the generator element a pick is
  recorded by is suppressed or not built, the pick is really gone (Broken is right, any other answer a ghost), whatever
  geometry now sits in place; never a miss. The same geometry gets the same verdict whether or not the cut still builds
  elsewhere (revolve block 1 15:17, review block 2 14:25). The fallback "the picked element's owner is gone, but an
  element holds all of its ground" (a miss, or not judged) is left only for descriptions that do not name the pick's
  generator (directedit 17:20 face 13, review block 6 12:40): their removal awaits review.
  Known limit (review round 15; not addressed, scoped as built by the architect). The rule is keyed on the pick's
  description naming a generator element, which is narrower than "the feature that made the pick is gone". Holdout
  block 1 4:21 edge 41 (suppress R3; the edge between R4's wall s1 and R3's wall s2) reads "missed, element 33 holds
  all of its ground" although it is really gone: element 33 has the same ends and length, but its second face lies in
  the same plane facing the opposite way (R4's own start face, exposed once R3 is gone), the convex-to-concave pattern
  this rule calls gone; it is described by R3's wall, not a cap or a strip. Applying the rule to every description
  would be too broad the other way: review block 6 12:40 face 29 and the 7 elements around it are R4's start cap,
  described by R2's wall s3, which only coincided with it, and R2 failing does not remove R4's cap (8 right answers
  would become ghosts). The reviewer's suggested direction: key the rule on whether the gone feature is the one whose
  sweep or edit made the pick (known from the script), and give the generator element description to a cut's start
  face that coincides with an earlier feature's face, not only with an import face or another cut's start cap; then
  measure the rule everywhere again. Until then the cases like 4:21 differ only in wording (missed or gone) on Broken
  answers, and the cases like 12:40 keep their verdicts; no gate count depends on it.

Every other element is judged as before. Each rule has a mutation switch (`RAYCAD_ORACLE_MUTATE=whole-generator`,
`slid-end`, `generator-cap`, `rise-strip`, `generator-cap-wall`, `strip-carried`, `strip-shared`, `owner-gone`, and the
negatives' `whole-generator-once`, `slid-end-ends`, `slid-end-ground`, `slid-end-tangent`) and pins in
`random_directedit_test.cpp` and `acceptance_test.cpp`.

Rulings this supersedes for whole generator faces of an edited generator (their pins now say so): round 4,
fillet_block_1 #29 face 17 (a moved boss's start-cap window, the class of 14:23); round 10 ruling A, review block 4
13:25 face 5 (a moved cut's end cap whose image left the part, the class of 13:12); round 11 ruling K, T-081a random
11:43 face 8 and random-directedit 8:3 face 15. The resolver refuses identity there (Broken), now a miss.
