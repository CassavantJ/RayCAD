# Standards tables

## threads.json

The thread table of the hole feature (task T-097): ISO metric coarse and fine, UNC and UNF, and NPT taper pipe
threads, with the major diameter, pitch (and threads per inch for inch sizes), basic minor diameter and a tap drill
for each size.
The UI reads it through the `standards.threads.list` action; the hole feature stores the chosen thread in its
props (`thread`), where CAM thread pickup (T-097b) reads it.

The file is generated. Do not edit it by hand: change `tools/gen_thread_table.py` and run

    python tools/gen_thread_table.py            # rewrites resources/standards/threads.json
    python tools/gen_thread_table.py --check    # exit 1 if the file is out of date

The program compiles the file in (`src/doc/CMakeLists.txt`), so the build tree and an installed program use the
same table without looking for files on disk.

### Where the values come from

Only facts and formulas, never a copied table. The inputs are:

- ISO metric sizes and their coarse and fine pitches (ISO 261 / ISO 262 preferred sizes) and the basic profile
  of ISO 68-1, as summarised in <https://en.wikipedia.org/wiki/ISO_metric_screw_thread>.
- UNC and UNF diameter / threads-per-inch pairs (ASME B1.1) and the number-size rule
  D = 0.060 in + 0.013 in x N, as summarised in <https://en.wikipedia.org/wiki/Unified_Thread_Standard>.
- Number (#1 to #80) and letter (A to Z) gauge drill diameters, as listed in
  <https://en.wikipedia.org/wiki/Drill_bit_sizes>.
- The tap-drill rules of <https://en.wikipedia.org/wiki/Tap_and_die> (about 75 % thread).

Computed by the script (all in the file's `method` member too):

- Basic minor diameter: D1 = D - 2 x 5/8 H = D - 1.082532 P, with H = sqrt(3)/2 P.
- Metric tap drill: d = D - P, rounded to the nearest point of a grid of 0.05 mm below 3 mm, 0.1 mm from 3 mm to
  below 14 mm, 0.25 mm from 14 mm to 25 mm and 0.5 mm above 25 mm; a value half way between two points takes the
  larger. Example: M8x1.25 gives 6.75, rounded to 6.8 mm.
- Unified tap drill: d = D - 0.974279 P (P = 1/TPI), the "75 % thread" of the percentage-of-thread rule, which
  counts 2 x 3/4 H = 1.299038 P as full engagement; rounded to the nearest of the number and letter gauge drills
  and fractional drills in 1/64 in steps. Example: 1/4-20 gives 0.2013 in, rounded to #7 (0.201 in).

These rules reproduce the values the cited pages print (all 16 metric rows of the Tap and die chart; every UNC and
UNF preferred tap drill on the Unified Thread Standard page). A shop chart may still pick a drill one step away
(10.2 mm instead of 10.3 mm for M12x1.75 is common); check the material and the thread class before tapping.

### NPT taper pipe threads

The `npt` series (ASME B1.20.1), 1/16 in to 2 in, comes after the four series above. Its inputs are the threads
per inch, the actual outside diameter D, the hand-tight engagement L1 with the pitch diameter E1 at the hand-tight
plane, the effective thread length L2 and the tap drill of each size, the taper (1 in 16 on diameter) and the crest
and root flat width (0.038 P to 0.062 P), all as listed in <https://en.wikipedia.org/wiki/National_pipe_thread>. That
table has no tap drill for 1/16 in; it (letter C) comes from <https://en.wikipedia.org/wiki/List_of_drill_and_tap_sizes>.

- `majorDiameter` is the pipe's outside diameter D. The thread is tapered, so it is not a thread diameter at any one
  plane.
- `basicMinorDiameter` = E1 - L1/16 - h, with h = (sqrt(3)/2 - 2 x 0.038 x sqrt(3)/2) P = 0.800207 P: the minor
  diameter of the tapped hole at the small end of the hand-tight engagement (L1 in from the opening, E1 taken at the
  opening), for the thread height the narrowest crest and root flats leave.
- `tapDrill` is the listed drill. The pages do not say whether a taper reamer follows; the script checks that each
  drill lies between `basicMinorDiameter` and the minor diameter at the opening (E1 - h), so the drill is the one for
  tapping without a taper reamer. A reamed hole starts from a smaller drill.
- Extra fields: `taper` ("1:16 on diameter"), `handTightEngagement` (L1) and `effectiveThreadLength` (L2) in mm, with
  `handTightEngagementIn` and `effectiveThreadLengthIn` in inches.

Tapping NPT: a taper pipe tap is run in an ordinary tapping cycle (rigid or floating holder) to a depth, like any
tap. Because the thread is tapered, that depth decides how far the fitting goes in and how tight it seats: tap too
shallow and the fitting stands proud and may crack the part, too deep and it goes in too far to seal. Take the tapping depth from the fitting or a
thread gauge (L1 plus the wrench makeup, plus the tap's chamfer), not from the hole depth, and prove it on a test
piece. The tap drill in the table is for tapping without a taper reamer.

## screws.json

Clearance holes, counterbores and countersinks for socket head and flat (countersunk) head socket cap screws:
series `iso_metric_socket_head` (M1.6 to M24), `iso_metric_flat_head` (M2 to M24), `inch_socket_head` and
`inch_flat_head` (#4 to 1 in). Each size has `designation`, `nominalDiameter` and `clearance` {`close`, `normal`,
`loose`}; socket head sizes add `counterbore` {`diameter`, `depth`} and `head` {`diameter`, `height`}; flat head sizes
add `countersink` {`diameter`, `angle`} (and `head`) where the diameter is known. Inch series also give every length
in inches in the fields ending in `In` (`nominalDiameterIn`, `clearanceIn`, `counterboreIn`, `headIn`) and a
`clearanceDrill` {`close`, `normal`, `loose`} naming the drill for each clearance hole.

The file is generated. Do not edit it by hand: change `tools/gen_screw_table.py` and run

    python tools/gen_screw_table.py            # rewrites resources/standards/screws.json
    python tools/gen_screw_table.py --check    # exit 1 if the file is out of date

### Where the values come from

Only dimensions of standard sizes as given by free public summaries, and rules stated here; nothing is copied from a
handbook, a paid standard or a vendor catalogue.

- Metric clearance holes: ISO 273 fine, medium and coarse series (written `close`, `normal`, `loose`), as listed for
  DIN EN 20273 in <https://de.wikipedia.org/wiki/Durchgangsbohrung>; the metric table of
  <https://mechanicalc.com/reference/fastener-size-tables> gives the same values.
- Inch clearance holes: ASME B18.2.8 close, normal and loose minimum hole diameters, as summarised in
  <https://mechanicalc.com/reference/fastener-size-tables>. `clearanceDrill` is the fractional drill (1/64 in steps)
  within 0.0005 in of the listed diameter, else the number or letter gauge drill within 0.0005 in (the drill lists of
  `tools/gen_thread_table.py`); every hole has one.
- ISO 4762 socket head: dk max and k max, as summarised in <https://engineersedge.com/iso_socket_head_screw.htm>.
- ISO 10642 countersunk head: theoretical (sharp) dk max and k max, M3 to M20, as summarised in
  <https://engineersedge.com/hardware/bs_en_iso_10642_14583.htm>.
- ASME B18.3 inch socket head: A max and H max, as summarised in <https://www.engineersedge.com/cap_head.htm>. From
  1/4 in up these are 1.5 D and D, the nominal head of the socket screw entry of
  <https://en.wikipedia.org/wiki/List_of_screw_and_bolt_types> (the script checks it, as it checks that ISO 4762 k max
  equals d).
- Countersink angles: 90 degrees for metric (ISO 10642) and 82 degrees for inch (ASME B18.3) heads, as stated in
  <https://en.wikipedia.org/wiki/Countersink>.

Rules (also in the file's `method` member):

- Counterbore, metric: diameter = dk max + 0.1 d + 0.4 mm, rounded up to 0.5 mm; depth = k max + 0.05 d + 0.2 mm,
  rounded up to 0.1 mm, so the largest head sits below the surface. M6: 11.0 mm diameter, 6.5 mm deep.
- Counterbore, inch: diameter = A max + 0.1 D + 1/64 in, rounded up to 1/64 in; depth = H max + 0.05 D + 0.010 in,
  rounded up to 0.005 in. 1/4 in: 27/64 in diameter, 0.275 in deep.
- Countersink, metric: diameter = the theoretical (sharp) head diameter dk max, so the largest head sits flush;
  countersink deeper to set it below the surface.
- Millimetre values of the inch series are the inch values x 25.4.

These are typical values for general holes. Check the screw's own drawing (head size, head height, the chamfer or
fillet under the head) and the fit the assembly needs before machining.

### Not included

- The countersink diameter of ASME B18.3 inch flat head socket cap screws: no free public summary of the B18.3 flat
  head dimensions was found (the pages that list them are vendor catalogues or copies of the standard). The
  `inch_flat_head` sizes give the clearance holes and the 82 degree angle only; the user enters the countersink
  diameter.
- The countersink of metric flat head sizes M2, M2.5 and M24: the public ISO 10642 summary covers M3 to M20 only.
  Those sizes give their clearance holes only.
- Sizes below M1.6 / M2 and #4, and above M24 and 1 in: not needed yet; the sources above cover more sizes if they
  are wanted.
