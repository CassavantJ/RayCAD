<!-- Written by tests/benchmarks/parts (task T-104): do not edit. The test ray_bench_parts_bp2 fails when it differs from what the part's builder programs. -->
# BP2: the program as RayCAD generated it

Everything below is read back from the document BP2.raycad after generation. Inch. Feeds and speeds are the app's calculator (cam::computeFeeds) on the shipped tool presets, unreviewed. Cycle times are the app's estimate (cam::estimateCycleTime) with the machine definitions' unknown accelerations taken slow; nothing has been timed or cut on a machine.

- The outside is roughed adaptively in both setups, the area bounded by the block's bottom edges (it has no floor face), and finished by a contour at full depth.
- The 0.500 hole is drilled 31/64 to 1.15 in and reamed 1.00 in deep. The 31/64 drill and the 1/2 in reamer are not in the shipped library: they are defined in this document (Tools below).
- The shipped Mazak definition does not list rigid tapping: the M6 taps need a floating (tension and compression) holder, and the posts warn so.
- The part number BP2 is engraved 0.010 in deep with the 1/4 in spot drill (no engraving cutter is shipped), on the top between the step and the circular pocket.
- The 3/8-16 threads are milled with the shipped 6 mm single-profile thread mill in two radial passes.

## Tools

| T | Tool | Holder | Stick-out (in) | Source |
|-|-|-|-|-|
| 1 | 2 in 45 deg 4-insert face mill | CAT40 shell mill arbour 3/4 in pilot, 50.8 mm gauge | 0.236 | shipped library |
| 2 | 3/4 in 3FL carbide flat end mill | CAT40 end mill holder 3/4 in, 63.5 mm gauge | 1.500 | shipped library |
| 3 | 1/2 in 3FL carbide flat end mill | CAT40 end mill holder 1/2 in, 63.5 mm gauge | 1.000 | shipped library |
| 4 | 1/2 in 90 deg carbide spot drill | CAT40 ER32 collet chuck, 70 mm gauge | 0.625 | shipped library |
| 5 | 5 mm HSS-Co jobber drill | CAT40 keyless drill chuck 0-1/2 in, 100 mm gauge | 2.047 | shipped library |
| 6 | M6x1 HSS-E spiral point tap | CAT40 ER32 collet chuck, 70 mm gauge | 0.669 | shipped library |
| 7 | 31/64 in HSS-Co jobber drill | CAT40 keyless drill chuck 0-1/2 in, 100 mm gauge | 4.500 | defined in this document: not shipped; a copy of the 1/2 in jobber drill at 31/64 in, with its presets |
| 8 | 1/2 in carbide reamer | CAT40 ER32 collet chuck, 70 mm gauge | 1.500 | defined in this document: not shipped; a copy of the 10 mm H7 reamer at 1/2 in, with its presets |
| 9 | 1/4 in 90 deg carbide spot drill | CAT40 ER16 collet chuck, 70 mm gauge | 0.312 | shipped library |
| 10 | 5/16 in HSS-Co jobber drill | CAT40 keyless drill chuck 0-1/2 in, 100 mm gauge | 3.188 | shipped library |
| 11 | 6 mm single-profile 60 deg carbide thread mill | CAT40 ER16 collet chuck, 70 mm gauge | 0.787 | shipped library |

## Setup OP1

- Machine: Generic Mazak VMC, MAZATROL Smooth, EIA/ISO programs (VC-Ez 20 class); post mazak-smooth; program 2001; work offset G54
- Program comment: BP2 OP1 TOP
- Stock: box around the part: X -0.125 / +0.125, Y -0.125 / +0.125, Z -0.050 / +0.050
- Work zero: stock corner 0 (0: top front left); Z up (model +Z)

| # | Operation | Type | T | rpm | Feed (in/min) | Plunge | Cut (in) | Rapid (in) | Lowest Z (in) | Moves | Toolpath |
|-|-|-|-|-|-|-|-|-|-|-|-|
| 1 | Face top | face | 1 | 2506 | 39.5 | 19.7 | 12.5 | 1.8 | -0.0500 | 8 | ddab1fb10763 |
| 2 | Rough outside, 1.25 deep | adaptive2d | 2 | 4177 | 105.3 | 52.6 | 90.4 | 1.8 | -1.3000 | 125 | 93dfe125a26b |
| 3 | Finish outside, 1.25 deep | contour2d | 2 | 5012 | 144.6 | 72.3 | 19.5 | 1.8 | -1.3000 | 16 | 5a8511df7a0a |
| 4 | Open step | adaptive2d | 3 | 6265 | 105.3 | 52.6 | 106.4 | 35.7 | -0.5500 | 824 | 9ed2a2257c16 |
| 5 | Rough circular pocket | adaptive2d | 3 | 6265 | 105.3 | 52.6 | 87.4 | 1.8 | -0.8000 | 765 | e5e099f63b80 |
| 6 | Finish circular pocket wall | contour2d | 3 | 7519 | 120.3 | 60.2 | 21.4 | 1.8 | -0.8000 | 21 | a7b44cea4a6a |
| 7 | Spot drill | drill | 4 | 2506 | 12.5 | 6.3 | 1.2 | 8.7 | -0.1850 | 7 | 5af94a01c68d |
| 8 | Drill 5.0 mm for M6 | drill | 5 | 3819 | 15.0 | 7.5 | 3.5 | 26.1 | -0.7408 | 6 | 669785c6a2a0 |
| 9 | Tap M6x1 | drill | 6 | 795 | 31.3 | 15.6 | 5.4 | 7.6 | -0.6287 | 6 | 414ffe74c8ae |
| 10 | Drill 31/64 for ream | drill | 7 | 1552 | 15.5 | 7.8 | 1.4 | 6.1 | -1.3036 | 3 | 5d0198227db0 |
| 11 | Ream 0.500 | drill | 8 | 1503 | 17.8 | 8.9 | 2.2 | 1.8 | -1.0500 | 3 | 5bb7838b9e82 |
| 12 | Engrave part number | engrave | 9 | 5012 | 12.5 | 6.3 | 1.8 | 3.5 | -0.0600 | 33 | 34bf4cfb28e1 |

Estimated cycle time 6 min 33 s (cutting 4 min 31 s, rapids 0 min 32 s, 9 tool changes 1 min 30 s); The machine's axis accelerations are not known: 1000 mm/s^2 was assumed.; The machine's rapid rates are not known: 10000 mm/min was assumed.; The machine's maximum feeds are not known: feeds were held to the rapid rate.; The machine's tool change time is not known: 10 s was assumed.

Generator warnings: 
- Tap M6x1: The machine is not set up for rigid tapping: use a floating (tension and compression) tap holder; the post decides how the tapping cycle is written

## Setup OP2

- Machine: Generic Mazak VMC, MAZATROL Smooth, EIA/ISO programs (VC-Ez 20 class); post mazak-smooth; program 2002; work offset G55
- Program comment: BP2 OP2 FLIPPED - X0 Y0 Z0 ON MACHINED CORNER
- Stock: carried from the previous setup (its simulated stock, turned over)
- Work zero: a vertex of the part; Z out of the picked face (the part turned over)

| # | Operation | Type | T | rpm | Feed (in/min) | Plunge | Cut (in) | Rapid (in) | Lowest Z (in) | Moves | Toolpath |
|-|-|-|-|-|-|-|-|-|-|-|-|
| 1 | Face to 2.000 | face | 1 | 2506 | 39.5 | 19.7 | 12.5 | 1.8 | 0.0000 | 8 | ad46c4b97cba |
| 2 | Rough outside, remaining 0.75 | adaptive2d | 2 | 4177 | 105.3 | 52.6 | 60.2 | 1.8 | -0.7700 | 84 | 58ead12cb710 |
| 3 | Finish outside, remaining 0.75 | contour2d | 2 | 5012 | 144.6 | 72.3 | 18.6 | 1.8 | -0.7700 | 16 | 4f23ce477601 |
| 4 | Spot 3/8-16 | drill | 4 | 2506 | 12.5 | 6.3 | 0.6 | 3.9 | -0.2000 | 4 | 5ff96b4478bf |
| 5 | Drill 5/16 for 3/8-16 | drill | 10 | 2406 | 15.0 | 7.5 | 2.0 | 12.3 | -0.8647 | 4 | 04214f1d87f6 |
| 6 | Thread mill 3/8-16 | threadmill | 11 | 6631 | 18.8 | 9.4 | 19.1 | 3.5 | -0.6000 | 100 | adb7300ff2f2 |

Estimated cycle time 5 min 02 s (cutting 4 min 03 s, rapids 0 min 09 s, 5 tool changes 0 min 50 s); The machine's axis accelerations are not known: 1000 mm/s^2 was assumed.; The machine's rapid rates are not known: 10000 mm/min was assumed.; The machine's maximum feeds are not known: feeds were held to the rapid rate.; The machine's tool change time is not known: 10 s was assumed.

Generator warnings: none

## Feeds and speeds (calculated, unreviewed)

| Operation | T | Preset | ae (in) | ap (in) | Surface speed (ft/min) | Chip load (in/tooth) | Chip thinning | rpm | Feed (in/min) | Limits | Why this width and depth |
|-|-|-|-|-|-|-|-|-|-|-|-|
| Face top | 1 | face | 1.500 | 0.050 | 1312 | 0.0039 | 1.00 | 2506 | 39.5 | none | stepover three quarters of the cutter; one pass |
| Rough outside, 1.25 deep | 2 | rough | 0.112 | 0.433 | 820 | 0.0060 | 1.40 | 4177 | 105.3 | none | load 15 % of D, three levels of 0.58 D, entered from outside the stock |
| Finish outside, 1.25 deep | 2 | finish | 0.050 | 1.300 | 984 | 0.0048 | 2.00 | 5012 | 144.6 | none | finish preset; cuts 0.01 in at full depth, fed as for 0.05 (0.07 D) to keep chip thinning low |
| Open step | 3 | rough | 0.075 | 0.275 | 820 | 0.0040 | 1.40 | 6265 | 105.3 | none | load 15 % of D, two levels of 0.55 D |
| Rough circular pocket | 3 | rough | 0.075 | 0.267 | 820 | 0.0040 | 1.40 | 6265 | 105.3 | none | load 15 % of D, three levels of 0.53 D, helix entry |
| Finish circular pocket wall | 3 | finish | 0.050 | 0.800 | 984 | 0.0032 | 1.67 | 7519 | 120.3 | none | finish preset; cuts 0.01 in at full depth, fed as for 0.05 (0.1 D) to keep chip thinning low |
| Spot drill | 4 | spot | - | - | 328 | 0.0025 | 1.00 | 2506 | 12.5 | none | spot preset; 0.27 in spot |
| Drill 5.0 mm for M6 | 5 | drill | - | - | 197 | 0.0020 | 1.00 | 3819 | 15.0 | none | drill preset; pecks of 1 D |
| Tap M6x1 | 6 | tap | - | - | 49 | pitch | 1.00 | 795 | 31.3 | none | tap preset; feed = pitch x rpm |
| Drill 31/64 for ream | 7 | drill | - | - | 197 | 0.0050 | 1.00 | 1552 | 15.5 | none | drill preset; pecks of 1 D |
| Ream 0.500 | 8 | ream | - | - | 197 | 0.0020 | 1.00 | 1503 | 17.8 | none | ream preset |
| Engrave part number | 9 | spot | - | - | 328 | 0.0013 | 1.00 | 5012 | 12.5 | none | spot preset; 0.010 in deep |
| Face to 2.000 | 1 | face | 1.500 | 0.050 | 1312 | 0.0039 | 1.00 | 2506 | 39.5 | none | stepover three quarters of the cutter; one pass |
| Rough outside, remaining 0.75 | 2 | rough | 0.112 | 0.410 | 820 | 0.0060 | 1.40 | 4177 | 105.3 | none | load 15 % of D, two levels of 0.55 D, entered from outside the stock |
| Finish outside, remaining 0.75 | 2 | finish | 0.050 | 0.820 | 984 | 0.0048 | 2.00 | 5012 | 144.6 | none | finish preset; cuts 0.01 in at full depth, fed as for 0.05 (0.07 D) to keep chip thinning low |
| Spot 3/8-16 | 4 | spot | - | - | 328 | 0.0025 | 1.00 | 2506 | 12.5 | none | spot preset; 0.40 in spot (edge break) |
| Drill 5/16 for 3/8-16 | 10 | drill | - | - | 197 | 0.0031 | 1.00 | 2406 | 15.0 | none | drill preset; pecks of 1 D |
| Thread mill 3/8-16 | 11 | thread | 0.024 | 0.059 | 410 | 0.0006 | 1.67 | 6631 | 18.8 | none | thread preset; two radial passes |
