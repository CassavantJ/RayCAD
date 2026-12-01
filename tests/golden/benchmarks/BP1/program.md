<!-- Written by tests/benchmarks/parts (task T-104): do not edit. The test ray_bench_parts_bp1 fails when it differs from what the part's builder programs. -->
# BP1: the program as RayCAD generated it

Everything below is read back from the document BP1.raycad after generation. Inch. Feeds and speeds are the app's calculator (cam::computeFeeds) on the shipped tool presets, unreviewed. Cycle times are the app's estimate (cam::estimateCycleTime) with the machine definitions' unknown accelerations taken slow; nothing has been timed or cut on a machine.

- Stock skins: 0.03 in above the plate's top, 0.095 in below its bottom. The through holes are drilled and tapped past the stock's bottom: set the parallels clear of the holes (the program comment says so).
- The perimeter is roughed adaptively (the area outside the plate's bottom edges) and finished by a contour to the plate's bottom with four 0.03 in tabs, as section 12.3 asks. The skin under it already holds the plate, so the tabs hold nothing; they stay as small lumps (the 0.01 in finish allowance) on the walls next to the machined top in setup 2, where the perimeter chamfer runs over them. Remove them before setup 2.
- The counterbores are milled (a 2D pocket on each counterbore floor, 1/4 in end mill, helix entry): RayCAD has no counterbore tool type or cycle.
- The 1/4-20 holes are tapped rigid: the shipped Haas definition lists rigid tapping. The spot drill makes the 0.28 in edge break on the tapped holes.

## Tools

| T | Tool | Holder | Stick-out (in) | Source |
|-|-|-|-|-|
| 1 | 2 in 45 deg 4-insert face mill | CAT40 shell mill arbour 3/4 in pilot, 50.8 mm gauge | 0.236 | shipped library |
| 2 | 1/2 in 3FL carbide flat end mill | CAT40 end mill holder 1/2 in, 63.5 mm gauge | 1.000 | shipped library |
| 3 | 3/8 in 3FL carbide flat end mill | CAT40 ER32 collet chuck, 70 mm gauge | 1.000 | shipped library |
| 4 | 1/2 in 90 deg carbide spot drill | CAT40 ER32 collet chuck, 70 mm gauge | 0.625 | shipped library |
| 5 | #7 (0.201 in) HSS-Co jobber drill | CAT40 keyless drill chuck 0-1/2 in, 100 mm gauge | 2.438 | shipped library |
| 6 | H (0.266 in) HSS-Co jobber drill | CAT40 keyless drill chuck 0-1/2 in, 100 mm gauge | 2.875 | shipped library |
| 7 | 1/4-20 UNC HSS-E spiral point tap | CAT40 ER32 collet chuck, 70 mm gauge | 1.000 | shipped library |
| 8 | 1/4 in 3FL carbide flat end mill | CAT40 ER16 collet chuck, 70 mm gauge | 0.750 | shipped library |
| 9 | 1/2 in 90 deg carbide chamfer mill | CAT40 ER32 collet chuck, 70 mm gauge | 0.250 | shipped library |

## Setup OP1

- Machine: Generic VMC, Haas NGC style (VF-2 class); post haas-ngc; program 1001; work offset G54
- Program comment: BP1 OP1 TOP - PARALLELS CLEAR OF HOLES
- Stock: box around the part: X -0.125 / +0.125, Y -0.125 / +0.125, Z -0.095 / +0.030
- Work zero: stock corner 0 (0: top front left); Z up (model +Z)

| # | Operation | Type | T | rpm | Feed (in/min) | Plunge | Cut (in) | Rapid (in) | Lowest Z (in) | Moves | Toolpath |
|-|-|-|-|-|-|-|-|-|-|-|-|
| 1 | Face top | face | 1 | 2506 | 39.5 | 19.7 | 27.9 | 1.8 | -0.0300 | 10 | a63d80f07f7a |
| 2 | Rough pockets | adaptive2d | 3 | 8100 | 102.1 | 51.0 | 309.0 | 7.4 | -0.4000 | 4254 | 1c7bbcdf6ac8 |
| 3 | Finish pockets | pocket2d | 3 | 8100 | 58.7 | 29.3 | 67.6 | 4.4 | -0.4050 | 136 | 97cb1bb5d1b9 |
| 4 | Rough perimeter | adaptive2d | 2 | 6265 | 105.3 | 52.6 | 132.4 | 1.8 | -0.6550 | 296 | 9cfe393e1f2f |
| 5 | Finish perimeter, tabs | contour2d | 2 | 7519 | 120.3 | 60.2 | 29.4 | 1.8 | -0.6550 | 48 | 8537923ab0f3 |
| 6 | Spot drill | drill | 4 | 2506 | 12.5 | 6.3 | 1.9 | 16.7 | -0.1700 | 10 | 39f9a03b75ef |
| 7 | Drill #7 for 1/4-20 | drill | 5 | 3740 | 15.0 | 7.5 | 3.9 | 26.1 | -0.8344 | 6 | 45b3e9eec0c9 |
| 8 | Drill H through | drill | 6 | 2826 | 15.0 | 7.5 | 3.9 | 28.2 | -0.8479 | 6 | 39e92999d8d6 |
| 9 | Tap 1/4-20 | drill | 7 | 751 | 37.6 | 18.8 | 6.9 | 6.8 | -0.7944 | 6 | da073416f376 |
| 10 | Counterbores | pocket2d | 8 | 8100 | 38.8 | 19.4 | 95.9 | 17.9 | -0.2900 | 510 | 6b50bc978c22 |
| 11 | Chamfer top edges | chamfer2d | 9 | 8100 | 114.6 | 57.3 | 34.0 | 6.2 | -0.0618 | 44 | 0a3389da0eb6 |

Estimated cycle time 12 min 39 s (cutting 11 min 20 s, rapids 0 min 41 s, 9 tool changes 0 min 38 s); The machine's axis accelerations are not known: 1000 mm/s^2 was assumed.

Generator warnings: none

## Setup OP2

- Machine: Generic VMC, Haas NGC style (VF-2 class); post haas-ngc; program 1002; work offset G55
- Program comment: BP1 OP2 FLIPPED - X0 Y0 Z0 ON MACHINED CORNER
- Stock: carried from the previous setup (its simulated stock, turned over)
- Work zero: a vertex of the part; Z out of the picked face (the part turned over)

| # | Operation | Type | T | rpm | Feed (in/min) | Plunge | Cut (in) | Rapid (in) | Lowest Z (in) | Moves | Toolpath |
|-|-|-|-|-|-|-|-|-|-|-|-|
| 1 | Face to thickness | face | 1 | 2506 | 39.5 | 19.7 | 28.0 | 1.8 | 0.0000 | 10 | 001c0564280e |
| 2 | Chamfer perimeter | chamfer2d | 9 | 8100 | 114.6 | 57.3 | 20.5 | 1.8 | -0.0318 | 14 | 987370be7bf2 |

Estimated cycle time 1 min 04 s (cutting 0 min 54 s, rapids 0 min 01 s, 2 tool changes 0 min 08 s); The machine's axis accelerations are not known: 1000 mm/s^2 was assumed.

Generator warnings: none

## Feeds and speeds (calculated, unreviewed)

| Operation | T | Preset | ae (in) | ap (in) | Surface speed (ft/min) | Chip load (in/tooth) | Chip thinning | rpm | Feed (in/min) | Limits | Why this width and depth |
|-|-|-|-|-|-|-|-|-|-|-|-|
| Face top | 1 | face | 1.500 | 0.030 | 1312 | 0.0039 | 1.00 | 2506 | 39.5 | none | stepover three quarters of the cutter; one pass |
| Rough pockets | 3 | rough | 0.056 | 0.203 | 820 | 0.0030 | 1.40 | 8100 | 102.1 | max rpm | load 15 % of D, two levels of 0.54 D |
| Finish pockets | 3 | finish | 0.169 | 0.005 | 984 | 0.0024 | 1.01 | 8100 | 58.7 | max rpm | finish preset; rings at 45 % of D take the 0.005 floor stock, then one wall pass |
| Rough perimeter | 2 | rough | 0.075 | 0.328 | 820 | 0.0040 | 1.40 | 6265 | 105.3 | none | load 15 % of D, two levels of 0.655 D, entered from outside the stock |
| Finish perimeter, tabs | 2 | finish | 0.050 | 0.655 | 984 | 0.0032 | 1.67 | 7519 | 120.3 | none | finish preset; cuts 0.01 in at full depth, fed as for 0.05 (0.1 D) to keep chip thinning low |
| Spot drill | 4 | spot | - | - | 328 | 0.0025 | 1.00 | 2506 | 12.5 | none | spot preset; 0.28 in spot (edge break) |
| Drill #7 for 1/4-20 | 5 | drill | - | - | 197 | 0.0020 | 1.00 | 3740 | 15.0 | none | drill preset; pecks of 1 D |
| Drill H through | 6 | drill | - | - | 197 | 0.0027 | 1.00 | 2826 | 15.0 | none | drill preset; pecks of 1 D |
| Tap 1/4-20 | 7 | tap | - | - | 49 | pitch | 1.00 | 751 | 37.6 | none | tap preset; feed = pitch x rpm |
| Counterbores | 8 | slot | 0.250 | 0.060 | 656 | 0.0016 | 1.00 | 8100 | 38.8 | max rpm | slot preset: the ring in a 0.44 bore cuts nearly full width; levels of 0.24 D |
| Chamfer top edges | 9 | chamfer | 0.020 | 0.032 | 656 | 0.0020 | 1.77 | 8100 | 114.6 | max rpm | chamfer preset; 0.02 x 45 deg |
| Face to thickness | 1 | face | 1.500 | 0.095 | 1312 | 0.0039 | 1.00 | 2506 | 39.5 | none | stepover three quarters of the cutter; one pass |
| Chamfer perimeter | 9 | chamfer | 0.020 | 0.032 | 656 | 0.0020 | 1.77 | 8100 | 114.6 | max rpm | chamfer preset; 0.02 x 45 deg |
