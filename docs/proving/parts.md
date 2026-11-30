# The benchmark parts as modelled and programmed (T-104)

PLAN.md section 12.3 proposes three parts (still awaiting the project owner's approval). This page says how each was
modelled and programmed in RayCAD, operation by operation against 12.3, what RayCAD cannot do yet (the gap list), and
every choice that needs a machinist's judgment. Nothing here has been run on a machine ([README.md](README.md)).

The numbers the app worked out (speeds, feeds, cycle times, toolpath lengths, generator warnings) are in
`tests/golden/benchmarks/BPn/program.md`, which the test rebuilds, so they cannot drift from the documents. The
documents are `tests/benchmarks/parts/BPn/BPn.raycad`; their builders, `tests/benchmarks/parts/BPn/bpN.cpp`, hold
every dimension below.

All three are inch documents. The part frame of each: origin at the part's bottom front left corner, Z up, the part's
top at its finished thickness. Stock is a box around the part: 0.125 in beyond it on every side, and the skins below.

## BP1 fixture plate: 6061-T6, Haas NGC (VF-2 class)

Modelled: plate 6.00 x 4.00 x 0.625; two pockets 2.00 x 1.50 with 0.25 corner radii, 0.375 deep, centred at X 1.75
and 4.25, Y 2.00 (the review pack's, `docs/reports/adaptive.md`); four 1/4-20 UNC tapped through holes (hole feature,
#7 tap drill) at X 2.5 and 3.5, Y 0.5 and 3.5; four 0.266 through holes with 0.44 x 0.26 counterbores at X 0.5 and
5.5, Y 0.5 and 3.5. Stock skins 0.03 above the top and 0.095 below the bottom (0.75 in all).

| 12.3 asks | In the document | |
|-|-|-|
| Setup 1: face top | Face top, 2 in face mill | programmed |
| Adaptive rough the 6.00 x 4.00 perimeter | Adaptive roughing of the area outside the plate's bottom edges (area "Bounded by edges"), 1/2 in end mill, two levels down to the plate's bottom, 0.01 left on the wall | programmed (G1, fixed) |
| Finish-contour the perimeter, full depth, four tabs | Contour: one pass at the plate's bottom, four 0.03 in rectangular tabs | programmed (see the tabs note) |
| Two closed pockets 0.375 deep, 0.25 corners: adaptive | Adaptive roughing, 3/8 in end mill, helix entry, 0.01 wall and 0.005 floor left | programmed |
| ... then finish wall and floor | 2D pocket at the floor depth only (its rings take the floor) with one wall finishing pass | programmed |
| Four 1/4-20 UNC tapped through: spot, #7 drill, tap | Spot (0.28 in, also the edge break), #7 peck drill, rigid tap | programmed |
| Four 0.266 through holes | Spot, H drill, peck | programmed |
| ... with 0.44 x 0.26 counterbores | Milled: 2D pocket on each counterbore floor, 1/4 in end mill, helix entry, five levels | programmed by milling; **gap**: counterbore tool and cycle (G4) |
| 0.02 chamfer on top edges | Chamfer: perimeter and pocket rims, 1/2 in chamfer mill (not modelled) | programmed |
| Setup 2: flip, face to 0.625 | Stock carried from setup 1; work zero on a machined corner; face mill | programmed |
| Chamfer the perimeter | Chamfer of the bottom perimeter | programmed |
| Covers in-process stock | Setup 2's stock is setup 1's simulated stock (T-075) | programmed |

Tabs: 12.3 asks for four tabs on a perimeter cut full depth. With the stock 0.125 in wider than the plate the adaptive
roughing takes everything round it but the 0.01 in finish allowance, and the 0.095 in skin under the plate holds it
to the stock, so the tabs (what the finish pass leaves of that allowance) hold nothing. They are programmed as asked (they exercise the tab moves in the posts) but leave four small lumps on the
walls at the plate's bottom, which setup 2's perimeter chamfer runs over: remove them by hand before setup 2, or the
owner may drop the tabs from 12.3.

## BP2 manifold block: 6061-T6, Mazak MAZATROL Smooth (VC-Ez 20 class)

Modelled: block 3.00 x 3.00 x 2.000; an open step along the whole front edge, 0.50 wide and 0.5 deep (the review
pack's); a circular pocket 1.500 across, 0.75 deep, centred at X 1.25, Y 1.75; four M6x1 tapped blind holes, thread
0.5 deep, drilled 5.0 mm 0.65 deep with a 135 degree point, at X 0.375 and 2.625, Y 0.875 and 2.625; one 0.500 hole at
X 2.5, Y 1.75, drilled 1.15 deep; on the bottom two 3/8-16 UNC holes, thread 0.6 deep, drilled 5/16 0.8 deep, at X
0.75 and 2.25, Y 1.5. Stock skins 0.05 above and below (2.1 in all).

| 12.3 asks | In the document | |
|-|-|-|
| Setup 1: face | Face top, 2 in face mill | programmed |
| Adaptive rough the outside to 3.00 square, 1.25 deep | Adaptive roughing of the area outside the block's bottom edges, its floor 0.75 above them, 3/4 in end mill, three levels, 0.01 left | programmed (G1, fixed) |
| ... then finish | Contour, one pass at the full 1.25 depth | programmed |
| Open-sided pocket (step) 0.5 deep | Adaptive roughing of the step's floor, open on three sides, entered from outside | programmed |
| Circular pocket 1.500, 0.75 deep, helix entry adaptive | Adaptive roughing, 1/2 in end mill, helix entry, 0.01 wall left | programmed |
| ... finish contour | Contour inside the pocket's floor edge, full depth | programmed |
| Four M6x1 tapped blind 0.5 deep | Spot, 5.0 mm peck drill, tap (floating holder: the Mazak definition has no rigid tapping) | programmed |
| One 0.500 reamed hole: spot, drill 31/64, ream | Spot, 31/64 peck drill to 1.15, ream 1.00 deep | programmed with two tools defined in the document (G5) |
| Engrave a part number | "BP2", 0.15 in high, 0.010 deep, single-line font, with the 1/4 in spot drill | programmed (no engraving cutter shipped, G5) |
| Setup 2: flip onto the finished square | Stock carried from setup 1; work zero on a machined corner | programmed (no vise or fixture modelled) |
| Face to 2.000 | Face mill | programmed |
| Adaptive and finish the remaining 0.75 of the outside | Adaptive roughing on the same edges (on top in this setup), its floor 0.77 below them (0.02 into setup 1's wall), on the stock carried from setup 1, two levels; contour finish 0.77 deep | programmed (G1, fixed) |
| Two 3/8-16 UNC thread-milled 0.6 deep | Spot, 5/16 peck drill, thread mill (6 mm single-profile tool, two radial passes) | programmed |

## BP3 steel bracket: 4140 pre-hard, FANUC (ROBODRILL class)

Modelled: a stepped profile 4.00 x 2.00 whose last 1.50 narrows to 1.25 wide with 0.3125 inside corner radii (the
review pack's), 0.875 thick; a 0.375 wide through slot 1.50 long with round ends, centred at X 1.25, Y 1.00; two
#10-32 UNF through holes (#21 drill), tapped 0.5 deep, at X 1.25, Y 0.4 and 1.6; on the back a pocket 0.90 x 0.75 with
0.15 corner radii, 0.25 deep, centred at X 3.25, Y 1.00. Stock skins 0.03 above and 0.095 below (1.0 in all).

| 12.3 asks | In the document | |
|-|-|-|
| Setup 1: face | Face top with the 1/2 in end mill (BT30 machine: no face mill) | programmed |
| Adaptive rough a stepped profile | Adaptive roughing of the area outside the profile's bottom edges, 1/2 in 4FL end mill, 8 % load, two levels down to the bracket's bottom, 0.01 left | programmed (G1, fixed) |
| ... with a 0.375 wide through slot | Adaptive roughing of the area inside the slot's outline, 1/4 in end mill, three levels, ramp entry, 0.005 left, then a contour finish pass; half the depth from each setup | programmed (G1, fixed); the slot operation (G2, fixed) is not used: a centre-line slot is as wide as its tool, and 12.3 asks for adaptive |
| Finish contour, spring pass, cutter compensation in control | Contour finish with G41 in the control (D2), straight and arc leads, spring pass, second 1/2 in end mill | programmed |
| Two 10-32 UNF tapped holes, peck drilled | Spot, #21 peck drill through, tap 0.5 deep (floating holder) | programmed; tapped 0.5, not through (G6) |
| 0.03 chamfer | Chamfer of the profile's and the slot's top edges, 1/4 in chamfer mill | programmed |
| Setup 2: flip, face to 0.875 | Stock carried from setup 1; work zero on a machined corner; end mill facing | programmed |
| Pocket 0.25 deep on the back face | 2D pocket, helix entry, wall and floor finishing | programmed |
| Deburr chamfer | 0.015 chamfer of the back's outline, slot and pocket edges | programmed |
| Covers steel feeds with chip thinning and power limits | Feeds from the calculator with chip thinning; no power limit, the FANUC definition gives no spindle power | chip thinning programmed; power limit **gap** (G7) |
| Covers wear compensation (G41/G42) | Compensation in the control (`G41 D2`); RayCAD's "wear" mode (computer and control together) is not used | programmed as 12.3's setup 1 says |

## Gap list

What section 12.3 asks for that RayCAD cannot do today, with where it would go. Nothing here was faked or worked
around by a new operation.

| # | Gap | Parts | What the documents do instead | Where it would go |
|-|-|-|-|-|
| G1 | Fixed after T-104. Adaptive roughing (and 2D pocketing) of an outside profile, or of a through feature, needed an up-facing floor face, which a part's outside cut down to its bottom, a through slot, or the remaining outside of a flipped part does not have. `adaptive2d` and `pocket2d` now take `area` "outside" ("Bounded by edges"): each closed chain of picked edges bounds an area, down to the edges' height plus `bottomOffset` (`src/cam/ops/edge_areas.h`, `docs/operation_types.md`). The documents use it; before and after below | BP1 perimeter, BP2 outside (both setups), BP3 profile and slot | - | done |
| G2 | Fixed after T-104. The slot operation needed the slot's floor face too; `slot` now takes `slotFrom` "edges" (a slot's outline, down to a height). BP3's slot is roughed adaptively instead (12.3 asks for adaptive; a centre-line slot would need a 3/8 in tool slotting full width in steel) | BP3 | - | done |
| G3 | No operation knows what earlier operations removed (`docs/operation_types.md`, "Known limits"): finish contours enter by ramping through air that the roughing already cleared (BP3's slot finish ramps 0.51 in down at 2 degrees through the slot the adaptive roughing has cleared: 14.6 in of its 18.5 in of path in each setup), a counterbore's helix does not use the drilled hole | all | Safe but slower entries | `src/cam/link.h` stock model fed from the carried or simulated stock (T-075 carries it between setups only) |
| G4 | No counterbore tool type and no counterbore cycle; counterbores are milled | BP1 | 2D pocket on each counterbore floor | `include/ray/libraries.h` `ToolType` (an interface change) and `src/cam/ops/drill*` (a counterbore cycle) |
| G5 | The shipped library has no 31/64 in drill, no 1/2 in reamer and no engraving cutter | BP2 | The two tools are defined in the document as copies of the shipped 1/2 in drill and 10 mm reamer, resized, with those tools' cutting data; the spot drill engraves | `resources/library/tools/` (`tools/gen_library.py`) |
| G6 | A tap whose flutes are shorter than a through hole plus the tap's lead is refused, though a tap's shank is narrower than the hole | BP3 | The #10-32 holes are tapped 0.5 deep | `src/cam/ops/drill_plan.cpp` (a shank-diameter check instead of the flute length), or a longer tap in the library |
| G7 | The machine definitions give no spindle power for the FANUC machine and no accelerations for any, so the feeds calculator applies no power limit there and the cycle times assume slow accelerations | BP3 (power), all (times) | Unlimited; slow-default times, said in `program.md` | `resources/library/machines/` (T-105 corrects them against the real machines) |
| G8 | Fixed (T-104 and its follow-up). Setup sheets of a setup whose stock comes from an earlier setup failed (`api::cam_setupsheet::make` and the desktop's dialog resolved the setup without the carried stock). `cam_setupsheet::Inputs::carried` and `views(..., carried)` take it, and the dialog asks the engine for it (`src/ui/cam/setupsheet_tool.cpp`); the window test "the setup sheet of a setup whose stock comes from an earlier setup" (`ray_ui_cam_sheet_tests`) failed before the fix and passes after it | all OP2 sheets | - | done |
| G9 | Setup sheets made without the desktop have no picture of the setup (it is taken from the 3D view) | all | "No picture" on the sheet | headless rendering in `src/render`, or the desktop's dialog |
| G10 | Section 12.3's "second setup located on machined faces": RayCAD puts the work zero on a vertex of the machined part, but does not model the vise, the parallels or the locating faces | all OP2 | Work zero on a machined corner; the setup instructions in the checklist | fixture bodies (T-077, `resources/library/fixtures/`) placed in the documents |

Also not done, and not a missing feature: the edge chamfers are machined but not modelled; holders and stick-outs are
the shipped ones (no tool assemblies measured); BP1 has not been programmed for the Mazak and FANUC machines (12.3's
"BP1 on all three"): change the setup's machine, recalculate the feeds and post again.

### Roughing before and after G1

The documents' outside and slot roughing were contour passes until the area bounded by edges was added; they are
adaptive now. Setup cycle times (`program.md`, estimated; the machines' accelerations are not known):

| Setup | Before (contour roughing) | After (adaptive, bounded by edges) |
|-|-|-|
| BP1 OP1 | 12 min 22 s | 12 min 39 s |
| BP1 OP2 | 1 min 04 s | 1 min 04 s (unchanged) |
| BP2 OP1 | 6 min 30 s | 6 min 33 s |
| BP2 OP2 | 5 min 03 s | 5 min 02 s |
| BP3 OP1 | 46 min 56 s | 22 min 05 s |
| BP3 OP2 | 26 min 39 s | 17 min 11 s |

The roughing alone, with the documents' tools, cutting data and parameters, on a plain model of each feature, through
the review pack's sweep checker (`ray_bench_adaptive_outside`, `tests/benchmarks/adaptive/review_pack_test.cpp`,
"[bp]"; wall stock 0 in both, tabs and finishing passes left out). Air: the share of the cutting length at 2 degrees of
engagement or less. Uncut, gouge and link removal are the checker's (limits 0.005 mm2, 10 um, 0.005 mm2):

| Feature | Before: time, air | After: time, air | After: uncut, gouge, link removed |
|-|-|-|-|
| BP1 perimeter | 51.8 s, 5.4 % | 77.8 s, 2.8 % | 0, 0.00 um, 0 |
| BP2 outside, setup 1 | 47.6 s, 11.7 % | 80.8 s, 5.9 % | 0, 4.12 um, 0 |
| BP2 outside, setup 2 | 34.3 s, 11.7 % | 54.1 s, 5.9 % | 0, 4.12 um, 0 |
| BP3 profile | 1459.3 s, 56.2 % | 582.9 s, 3.5 % | 0, 1.96 um, 0 |
| BP3 slot, one setup's half | 689.2 s, 29.5 % | 261.9 s, 12.3 % | 0, 0.00 um, 0 |

In aluminium, where the stock is only 0.125 in beyond the part, one contour pass at 0.115 in radial per level takes the
whole margin, and adaptive roughing at 15 % of D needs about two passes for it: it is slower there (17 s on BP1's first
setup and 3 s on BP2's in the documents, 1 s faster on BP2's second, the finish contours being fed faster than the
old combined passes), though it cuts less
air. In steel, where the contour needed three passes side by side at shallow levels, it is two to two and a half times
faster. A machinist may prefer the contour roughing back for BP1 and BP2 (a judgment, unreviewed).

## Machinist-judgment choices (all unreviewed)

Every value below was chosen by the author of T-104, who is not a machinist and has not run these parts. None has
been reviewed by anyone who runs a machine. Feeds and speeds are not chosen by hand: they are RayCAD's calculator
(`cam::computeFeeds`, T-048) on the shipped tools' presets, whose source each tool file states ("conservative generic
starting values computed by tools/gen_library.py ... compare with the published ranges in Machinery's Handbook ... and
the Wikipedia article 'Speeds and feeds'"); what is chosen here is the width and depth of cut they are calculated for.

| Choice | Value | Reasoning, and its source |
|-|-|-|
| Stock skins | 0.03 in on top (BP1, BP3), 0.05 (BP2); 0.095 below (BP1, BP3), 0.05 (BP2) | 12.3 gives stock and finished sizes only. A thin top skin is enough to face a saw-cut surface clean; the thicker bottom skin keeps the vise's grip and the setup 1 cuts inside the stock. General practice, not a table. |
| Work zero, setup 1 | Front left top corner of the saw-cut stock | Found with an edge finder on the blank before anything is machined. General practice. |
| Work zero, setup 2 | Machined corner, Z on the finished face; part turned over about X | 12.3: "located on machined faces". |
| Heights | Clearance 1.0 in, retract 0.2 (milling) or 0.1 (drilling, R plane above each hole), feed plane 0.1 above the stock top | Common round values clear of the vise jaws, which are not modelled. |
| Facing | 2 in face mill, 75 % stepover, one pass; on the BT30 machine the 1/2 in end mill | The skins are thin. A 2 in face mill on a BT30 spindle was avoided. |
| Outside and slot roughing | Adaptive, the area bounded by the part's (or the slot's) edges: 1/2 in (BP1), 3/4 in (BP2, flutes 1.5 in for the 1.3 in wall), 1/2 in 4FL (BP3 profile), 1/4 in (BP3 slot) end mills; 0.01 in left for finishing (0.005 in the slot) | Until G1 was fixed these were contour roughing passes (radial 0.115 in in aluminium, 0.15 in steel); the finish allowance is a usual value. |
| Adaptive roughing | Load 15 % of D in aluminium, 8 % in steel (the steel preset's most); levels 0.53 to 0.66 D in aluminium, 0.9 D (BP3 profile) and 0.68 D (BP3 slot) in steel; helix 75 % of D | The operation's description cites 10 % as the usual starting load; 15 % in aluminium is still light. Shallow levels in aluminium, to stay conservative; in steel a deeper level at a light load is the usual adaptive trade. |
| Finishing contours | Full depth in one pass; fed as for 0.05 in radial (0.1 D), though they cut 0.01 in | Feeding a 0.01 in cut with full chip thinning gave over 250 in/min in aluminium; taking 0.1 D keeps the finishing feed near the roughing feed. |
| BP3 slot | 1/4 in end mill, adaptive at 8 %, three levels of 0.17 in, ramp entry 2 degrees (a helix does not fit the 0.375 in slot: the generator warns so), contour finish of the 0.005 in left; half from each side | The tool's 0.75 in flutes cannot reach the whole 0.905 in. Before G1 was fixed: a contour at full slot width, levels of 0.04 in. |
| BP3 profile finish | Second 1/2 in end mill (T2), G41 in the control, spring pass, 0.1 in straight lead | 12.3 asks for compensation in control and a spring pass; a separate finisher keeps a sharp edge for the wall. |
| Spot drilling | 90 degree spot drills; spot diameter just over the thread's major diameter (0.28 for 1/4-20, 0.21 for #10-32, 0.27 for M6, 0.40 for 3/8-16) | The spot is also the hole's edge break. General practice. |
| Peck depths | 1 D in aluminium, 0.5 D in steel; first peck from the R plane | General practice for jobber drills. |
| Through holes | Drilled 3.5 mm past the part's bottom (through the 0.095 skin); taps 1 mm past it | So the holes are open when setup 2 faces the skin off; the parallels must be clear of the holes. |
| Tapping | Rigid on the Haas (its definition lists rigid tapping); floating holder on the Mazak and FANUC (their definitions do not) | Follows the shipped machine definitions, which are unverified. |
| Reaming | 31/64 drill to 1.15 in, ream 1.00 in; reamer stops 0.15 in above the drill's full diameter | Room for the reamer's chamfer and chips in a blind hole. General practice. |
| Thread milling | Shipped 6 mm single-profile thread mill, two radial passes, climb | A single-profile tool cuts any pitch; two passes for a 16 TPI thread in aluminium. |
| Counterbores | 1/4 in end mill, 2D pocket, five levels of 0.058 in, slot data | The ring in a 0.44 in bore cuts nearly full width. |
| Chamfers | 1/2 in 90 degree chamfer mill (BP1), 1/4 in (BP3, stick-out 0.75 in); tip 0.3 or 0.2 mm below the chamfer | The operation's default tip offset keeps the tip off the wall. |
| Holders | CAT40 for the Haas and the Mazak, BT30 ER20 for the ROBODRILL-class machine | The shipped holders; the Mazak's taper is assumed CAT40 (US machines), unverified. |
| Coolant | Flood on every operation | Usual for both materials. |
| Plunge and ramp feeds | Half and three quarters of the cutting feed | The operation panel's "Use calculated" rule (`src/cam/templates.cpp`). |
