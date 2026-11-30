<!-- Written by tests/benchmarks/parts (task T-104): do not edit. The test ray_bench_parts_bp3 fails when it differs from what the part's builder programs. -->
# BP3: the program as RayCAD generated it

Everything below is read back from the document BP3.raycad after generation. Inch. Feeds and speeds are the app's calculator (cam::computeFeeds) on the shipped tool presets, unreviewed. Cycle times are the app's estimate (cam::estimateCycleTime) with the machine definitions' unknown accelerations taken slow; nothing has been timed or cut on a machine.

- T1 and T2 are the same 1/2 in 4FL end mill: T1 roughs and faces, T2 only finishes the profile, so the finishing edge stays sharp.
- The through slot is roughed adaptively (the area inside its outline) and finished by a contour, half from each side (0.51 in from setup 1, 0.415 in from setup 2, 0.02 in overlapping): the 1/4 in end mill's 0.75 in flutes are shorter than the slot's 0.905 in from the stock top.
- The #10-32 holes are drilled through and tapped 0.5 in deep: the tap's 0.875 in flutes cannot tap the whole 0.875 in plus its lead.
- The profile's finish pass is programmed on the contour with G41 (cutter compensation in the control), with a spring pass; the control's D register must hold the tool's radius (or its wear).
- The shipped Fanuc definition gives no spindle power or rigid tapping: no power limit was applied to the feeds, and the taps need a floating holder.

## Tools

| T | Tool | Holder | Stick-out (in) | Source |
|-|-|-|-|-|
| 1 | 1/2 in 4FL carbide flat end mill | BT30 ER20 collet chuck, 60 mm gauge | 1.000 | shipped library |
| 2 | 1/2 in 4FL carbide flat end mill | BT30 ER20 collet chuck, 60 mm gauge | 1.000 | shipped library |
| 3 | 1/4 in 3FL carbide flat end mill | BT30 ER20 collet chuck, 60 mm gauge | 0.750 | shipped library |
| 4 | 1/4 in 90 deg carbide spot drill | BT30 ER20 collet chuck, 60 mm gauge | 0.312 | shipped library |
| 5 | #21 (0.159 in) HSS-Co jobber drill | BT30 ER20 collet chuck, 60 mm gauge | 2.000 | shipped library |
| 6 | #10-32 UNF HSS-E spiral point tap | BT30 ER20 collet chuck, 60 mm gauge | 0.875 | shipped library |
| 7 | 1/4 in 90 deg carbide chamfer mill | BT30 ER20 collet chuck, 60 mm gauge | 0.750 | shipped library |

## Setup OP1

- Machine: Generic Fanuc-controlled VMC (ROBODRILL class); post fanuc; program 3001; work offset G54
- Program comment: BP3 OP1 TOP - PARALLELS CLEAR OF HOLES
- Stock: box around the part: X -0.125 / +0.125, Y -0.125 / +0.125, Z -0.095 / +0.030
- Work zero: stock corner 0 (0: top front left); Z up (model +Z)

| # | Operation | Type | T | rpm | Feed (in/min) | Plunge | Cut (in) | Rapid (in) | Lowest Z (in) | Moves | Toolpath |
|-|-|-|-|-|-|-|-|-|-|-|-|
| 1 | Face top | face | 1 | 1754 | 14.0 | 7.0 | 36.5 | 1.8 | -0.0300 | 18 | dfd7ccdf32de |
| 2 | Rough profile | adaptive2d | 1 | 1754 | 25.9 | 12.9 | 225.2 | 18.1 | -0.9050 | 1800 | 8ab43dd14a85 |
| 3 | Rough slot from the top | adaptive2d | 3 | 3508 | 19.4 | 9.7 | 66.4 | 1.8 | -0.5100 | 510 | 09f2f8c8e0f5 |
| 4 | Finish slot from the top | contour2d | 3 | 4210 | 16.8 | 8.4 | 18.5 | 1.8 | -0.5100 | 39 | e9d809fe6564 |
| 5 | Finish profile, G41 with spring pass | contour2d | 2 | 2105 | 22.4 | 11.2 | 32.6 | 3.5 | -0.9050 | 40 | 09d2593f2f0a |
| 6 | Spot drill | drill | 4 | 1403 | 1.8 | 0.9 | 0.4 | 3.4 | -0.1350 | 4 | 29f265cc9c32 |
| 7 | Peck drill #21 | drill | 5 | 945 | 1.5 | 0.8 | 2.8 | 38.3 | -1.0757 | 4 | 1f60ff23730e |
| 8 | Tap #10-32 | drill | 6 | 328 | 10.3 | 5.1 | 2.7 | 3.0 | -0.5925 | 4 | 72035caba514 |
| 9 | Chamfer top edges | chamfer2d | 7 | 9264 | 26.8 | 13.4 | 15.8 | 3.0 | -0.0679 | 33 | 3478dd0e4944 |

Estimated cycle time 22 min 05 s (cutting 21 min 33 s, rapids 0 min 26 s, 7 tool changes 0 min 06 s); The machine's axis accelerations are not known: 1000 mm/s^2 was assumed.

Generator warnings: 
- Rough slot from the top: At Z-4.318, Z-8.636 and Z-12.954: the area around X34.924 Y28.575 is entered by a ramp: a helix of 4.762 mm does not fit
- Tap #10-32: The machine is not set up for rigid tapping: use a floating (tension and compression) tap holder; the post decides how the tapping cycle is written

## Setup OP2

- Machine: Generic Fanuc-controlled VMC (ROBODRILL class); post fanuc; program 3002; work offset G55
- Program comment: BP3 OP2 FLIPPED - X0 Y0 Z0 ON MACHINED CORNER
- Stock: carried from the previous setup (its simulated stock, turned over)
- Work zero: a vertex of the part; Z out of the picked face (the part turned over)

| # | Operation | Type | T | rpm | Feed (in/min) | Plunge | Cut (in) | Rapid (in) | Lowest Z (in) | Moves | Toolpath |
|-|-|-|-|-|-|-|-|-|-|-|-|
| 1 | Face to 0.875 | face | 1 | 1754 | 14.0 | 7.0 | 36.6 | 1.8 | 0.0000 | 18 | e19e8c070a53 |
| 2 | Rough slot from the back | adaptive2d | 3 | 3508 | 19.4 | 9.7 | 66.6 | 1.8 | -0.4150 | 540 | 43e6e0262d05 |
| 3 | Finish slot from the back | contour2d | 3 | 4210 | 16.8 | 8.4 | 18.5 | 1.8 | -0.4150 | 39 | fb0a0bd147ff |
| 4 | Back pocket | pocket2d | 3 | 3508 | 10.7 | 5.4 | 82.1 | 5.3 | -0.2500 | 365 | 822ea632af8c |
| 5 | Deburr back edges | chamfer2d | 7 | 14035 | 43.3 | 21.7 | 19.5 | 5.5 | -0.0229 | 48 | f777e00ab31b |

Estimated cycle time 17 min 11 s (cutting 17 min 01 s, rapids 0 min 08 s, 3 tool changes 0 min 03 s); The machine's axis accelerations are not known: 1000 mm/s^2 was assumed.

Generator warnings: 
- Rough slot from the back: At Z-1.905, Z-6.223 and Z-10.541: the area around X31.749 Y25.401 is entered by a ramp: a helix of 4.762 mm does not fit

## Feeds and speeds (calculated, unreviewed)

| Operation | T | Preset | ae (in) | ap (in) | Surface speed (ft/min) | Chip load (in/tooth) | Chip thinning | rpm | Feed (in/min) | Limits | Why this width and depth |
|-|-|-|-|-|-|-|-|-|-|-|-|
| Face top | 1 | rough | 0.375 | 0.030 | 230 | 0.0020 | 1.00 | 1754 | 14.0 | none | end mill facing: stepover three quarters of D, one pass of 0.03 |
| Rough profile | 1 | rough | 0.040 | 0.453 | 230 | 0.0020 | 1.84 | 1754 | 25.9 | none | load 8 % of D (the steel preset's most), two levels of 0.9 D, entered from outside the stock |
| Rough slot from the top | 3 | rough | 0.020 | 0.170 | 230 | 0.0010 | 1.84 | 3508 | 19.4 | none | load 8 % of D, three levels of 0.68 D in steel |
| Finish slot from the top | 3 | finish | 0.025 | 0.510 | 276 | 0.0008 | 1.67 | 4210 | 16.8 | none | finish preset; cuts 0.005 in at full depth, fed as for 0.025 (0.1 D) |
| Finish profile, G41 with spring pass | 2 | finish | 0.050 | 0.905 | 276 | 0.0016 | 1.67 | 2105 | 22.4 | none | finish preset; cuts 0.01 in at full depth, fed as for 0.05 (0.1 D) to keep chip thinning low |
| Spot drill | 4 | spot | - | - | 92 | 0.0006 | 1.00 | 1403 | 1.8 | none | spot preset; 0.21 in spot (edge break) |
| Peck drill #21 | 5 | drill | - | - | 39 | 0.0008 | 1.00 | 945 | 1.5 | none | drill preset; pecks of 0.5 D in steel |
| Tap #10-32 | 6 | tap | - | - | 16 | pitch | 1.00 | 328 | 10.3 | none | tap preset; feed = pitch x rpm |
| Chamfer top edges | 7 | chamfer | 0.030 | 0.038 | 184 | 0.0005 | 1.45 | 9264 | 26.8 | none | chamfer preset; 0.03 x 45 deg |
| Face to 0.875 | 1 | rough | 0.375 | 0.095 | 230 | 0.0020 | 1.00 | 1754 | 14.0 | none | end mill facing: stepover three quarters of D, one pass of 0.095 |
| Rough slot from the back | 3 | rough | 0.020 | 0.170 | 230 | 0.0010 | 1.84 | 3508 | 19.4 | none | load 8 % of D, three levels of 0.68 D in steel |
| Finish slot from the back | 3 | finish | 0.025 | 0.510 | 276 | 0.0008 | 1.67 | 4210 | 16.8 | none | finish preset; cuts 0.005 in at full depth, fed as for 0.025 (0.1 D) |
| Back pocket | 3 | rough | 0.100 | 0.050 | 230 | 0.0010 | 1.02 | 3508 | 10.7 | none | rough preset; rings at 40 % of D, levels of 0.2 D in steel |
| Deburr back edges | 7 | chamfer | 0.015 | 0.023 | 184 | 0.0005 | 1.54 | 14035 | 43.3 | none | chamfer preset; 0.015 deburr |
