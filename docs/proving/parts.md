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
| Adaptive rough the 6.00 x 4.00 perimeter | Rough pass of the contour below (1/2 in end mill, three levels) | **gap**: adaptive roughing (G1) |
| Finish-contour the perimeter, full depth, four tabs | Contour: one roughing pass and a finish pass to the plate's bottom, four 0.03 in rectangular tabs | programmed (see the tabs note) |
| Two closed pockets 0.375 deep, 0.25 corners: adaptive | Adaptive roughing, 3/8 in end mill, helix entry, 0.01 wall and 0.005 floor left | programmed |
| ... then finish wall and floor | 2D pocket at the floor depth only (its rings take the floor) with one wall finishing pass | programmed |
| Four 1/4-20 UNC tapped through: spot, #7 drill, tap | Spot (0.28 in, also the edge break), #7 peck drill, rigid tap | programmed |
| Four 0.266 through holes | Spot, H drill, peck | programmed |
| ... with 0.44 x 0.26 counterbores | Milled: 2D pocket on each counterbore floor, 1/4 in end mill, helix entry, five levels | programmed by milling; **gap**: counterbore tool and cycle (G4) |
| 0.02 chamfer on top edges | Chamfer: perimeter and pocket rims, 1/2 in chamfer mill (not modelled) | programmed |
| Setup 2: flip, face to 0.625 | Stock carried from setup 1; work zero on a machined corner; face mill | programmed |
| Chamfer the perimeter | Chamfer of the bottom perimeter | programmed |
| Covers in-process stock | Setup 2's stock is setup 1's simulated stock (T-075) | programmed |

Tabs: 12.3 asks for four tabs on a perimeter cut full depth. With the stock 0.125 in wider than the plate the roughing
pass takes everything round it, and the 0.095 in skin under the plate holds it to the stock, so the tabs hold
nothing. They are programmed as asked (they exercise the tab moves in the posts) but leave four small lumps on the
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
| Adaptive rough the outside to 3.00 square, 1.25 deep | Rough pass of the contour below (3/4 in end mill, four levels) | **gap**: adaptive roughing (G1) |
| ... then finish | Contour finish pass, full 1.25 depth | programmed |
| Open-sided pocket (step) 0.5 deep | Adaptive roughing of the step's floor, open on three sides, entered from outside | programmed |
| Circular pocket 1.500, 0.75 deep, helix entry adaptive | Adaptive roughing, 1/2 in end mill, helix entry, 0.01 wall left | programmed |
| ... finish contour | Contour inside the pocket's floor edge, full depth | programmed |
| Four M6x1 tapped blind 0.5 deep | Spot, 5.0 mm peck drill, tap (floating holder: the Mazak definition has no rigid tapping) | programmed |
| One 0.500 reamed hole: spot, drill 31/64, ream | Spot, 31/64 peck drill to 1.15, ream 1.00 deep | programmed with two tools defined in the document (G5) |
| Engrave a part number | "BP2", 0.15 in high, 0.010 deep, single-line font, with the 1/4 in spot drill | programmed (no engraving cutter shipped, G5) |
| Setup 2: flip onto the finished square | Stock carried from setup 1; work zero on a machined corner | programmed (no vise or fixture modelled) |
| Face to 2.000 | Face mill | programmed |
| Adaptive and finish the remaining 0.75 of the outside | Contour rough and finish passes 0.77 deep (0.02 into setup 1's wall) | adaptive part **gap** (G1); finish programmed |
| Two 3/8-16 UNC thread-milled 0.6 deep | Spot, 5/16 peck drill, thread mill (6 mm single-profile tool, two radial passes) | programmed |

## BP3 steel bracket: 4140 pre-hard, FANUC (ROBODRILL class)

Modelled: a stepped profile 4.00 x 2.00 whose last 1.50 narrows to 1.25 wide with 0.3125 inside corner radii (the
review pack's), 0.875 thick; a 0.375 wide through slot 1.50 long with round ends, centred at X 1.25, Y 1.00; two
#10-32 UNF through holes (#21 drill), tapped 0.5 deep, at X 1.25, Y 0.4 and 1.6; on the back a pocket 0.90 x 0.75 with
0.15 corner radii, 0.25 deep, centred at X 3.25, Y 1.00. Stock skins 0.03 above and 0.095 below (1.0 in all).

| 12.3 asks | In the document | |
|-|-|-|
| Setup 1: face | Face top with the 1/2 in end mill (BT30 machine: no face mill) | programmed |
| Adaptive rough a stepped profile | Contour roughing: three passes side by side 0.15 apart, seven levels, 0.01 left | **gap**: adaptive roughing (G1) |
| ... with a 0.375 wide through slot | Contour inside the slot, 1/4 in end mill, ramp entry, finish pass; half the depth from each setup | **gap**: adaptive and slot operations on a through slot (G1, G2); programmed by contour |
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
| G1 | Adaptive roughing (and 2D pocketing) of an outside profile, or of a through feature, needs an up-facing floor face. A part's outside that runs down to its bottom, a through slot, or the remaining outside of a flipped part has none. The review pack (T-062) measured these features on models with a floor added. | BP1 perimeter, BP2 outside (both setups), BP3 profile and slot | The roughing passes of a 2D contour (computer compensation, one or more radial passes per level) | `src/cam/ops/adaptive2d/op_plan.cpp` and `src/cam/ops/area_depths.*` (an area bounded by the stock outline and the part's silhouette, down to a height given in the operation instead of a face), the same for `pocket2d_plan.cpp`; its schema (`schemas/ops/adaptive2d.schema.json`) |
| G2 | The slot operation needs the slot's floor face too, so a through slot cannot be slotted | BP3 | Contour inside the slot | `src/cam/ops/slot_plan.cpp` (the same "down to a height" option) |
| G3 | No operation knows what earlier operations removed (`docs/operation_types.md`, "Known limits"): finish contours enter by ramping through air that the roughing already cleared, a counterbore's helix does not use the drilled hole | all | Safe but slower entries | `src/cam/link.h` stock model fed from the carried or simulated stock (T-075 carries it between setups only) |
| G4 | No counterbore tool type and no counterbore cycle; counterbores are milled | BP1 | 2D pocket on each counterbore floor | `include/ray/libraries.h` `ToolType` (an interface change) and `src/cam/ops/drill*` (a counterbore cycle) |
| G5 | The shipped library has no 31/64 in drill, no 1/2 in reamer and no engraving cutter | BP2 | The two tools are defined in the document as copies of the shipped 1/2 in drill and 10 mm reamer, resized, with those tools' cutting data; the spot drill engraves | `resources/library/tools/` (`tools/gen_library.py`) |
| G6 | A tap whose flutes are shorter than a through hole plus the tap's lead is refused, though a tap's shank is narrower than the hole | BP3 | The #10-32 holes are tapped 0.5 deep | `src/cam/ops/drill_plan.cpp` (a shank-diameter check instead of the flute length), or a longer tap in the library |
| G7 | The machine definitions give no spindle power for the FANUC machine and no accelerations for any, so the feeds calculator applies no power limit there and the cycle times assume slow accelerations | BP3 (power), all (times) | Unlimited; slow-default times, said in `program.md` | `resources/library/machines/` (T-105 corrects them against the real machines) |
| G8 | Setup sheets of a setup whose stock comes from an earlier setup failed (`api::cam_setupsheet::make` resolved the setup without the carried stock). Fixed for the API in this task (`Inputs::carried`); **the desktop's setup sheet dialog does not pass it yet**, so by reading its code (`src/ui/cam/setupsheet_tool.cpp`) it still fails for every second setup; not run in the desktop | all OP2 sheets | The test passes the engine's carried stock | `src/ui/cam/setupsheet_tool.cpp`: fetch `ICamEngine::carriedStock` for such setups and fill `Inputs::carried` |
| G9 | Setup sheets made without the desktop have no picture of the setup (it is taken from the 3D view) | all | "No picture" on the sheet | headless rendering in `src/render`, or the desktop's dialog |
| G10 | Section 12.3's "second setup located on machined faces": RayCAD puts the work zero on a vertex of the machined part, but does not model the vise, the parallels or the locating faces | all OP2 | Work zero on a machined corner; the setup instructions in the checklist | fixture bodies (T-077, `resources/library/fixtures/`) placed in the documents |

Also not done, and not a missing feature: the edge chamfers are machined but not modelled; holders and stick-outs are
the shipped ones (no tool assemblies measured); BP1 has not been programmed for the Mazak and FANUC machines (12.3's
"BP1 on all three"): change the setup's machine, recalculate the feeds and post again.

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
| Contour roughing | 1/2 in (BP1, BP3) and 3/4 in (BP2, flutes 1.5 in for the 1.3 in wall) end mills; radial 0.115 in (aluminium), 0.15 in (steel); levels 0.36 to 0.44 D in aluminium, 0.26 D in steel; 0.01 in left for finishing | Light radial cuts with moderate depth, as for a full-width-free profile; the finish allowance is a usual value. |
| Adaptive roughing | Load 15 % of D; levels 0.53 to 0.55 D; helix 75 % of D | The operation's description cites 10 % as the usual starting load; 15 % in aluminium is still light. Shallow levels were chosen over the operation's deeper ability, to stay conservative. |
| Finishing contours | Full depth in one pass; fed as for 0.05 in radial (0.1 D), though they cut 0.01 in | Feeding a 0.01 in cut with full chip thinning gave over 250 in/min in aluminium; taking 0.1 D keeps the finishing feed near the roughing feed. |
| BP3 slot | 1/4 in end mill, levels 0.04 in, slot data, ramp 2 degrees, half from each side | Full-width slotting in pre-hard steel: shallow levels; the tool's 0.75 in flutes cannot reach the whole 0.905 in. |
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
