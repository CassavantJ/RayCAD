# Holes, threads and screws: the tables behind the hole feature

The hole feature (Design workspace, **Hole**) can size a hole for you from two tables that ship with RayCAD:

- a **thread table**, for tapped holes: ISO metric coarse and fine, UNC, UNF and NPT pipe threads;
- a **screw table**, for clearance holes, counterbores and countersinks of socket head and flat head cap screws, metric
  and inch.

The values fill in the hole's fields and stay editable: what is in the fields is what is modelled and machined.

## Tapped holes

Turn on **Tapped (thread)**, then choose:

- **Thread series**:
  - ISO metric coarse
  - ISO metric fine
  - Unified coarse (UNC)
  - Unified fine (UNF)
  - NPT pipe thread
- **Size**: the list shows each size with its tap drill, for example "M8x1.25 (drill 6.8)". The hole is modelled at
  the tap drill's diameter.
- **Class** (optional, for example 6H or 2B): written on the hole and the setup sheet; not used for any size.
- **Thread depth** (optional): how deep the full thread goes. Empty: the whole hole.

The thread stays with the hole. CAM reads it:

- the drilling operation's tap cycle takes the pitch from the hole, and the post checks the tap's feed against it;
- thread milling takes the diameter, pitch and length from the hole;
- the hole recognition used by templates sorts tapped holes from plain ones.

### Where the tap drills come from

They are worked out by rule from public facts, not copied from a chart:

- metric: the major diameter less the pitch, rounded to a usual drill size (M8x1.25: 6.8 mm);
- unified: about 75 % thread, rounded to the nearest number, letter or fractional drill (1/4-20: #7).

A shop chart may pick a drill one step away (10.2 mm instead of 10.3 mm for M12x1.75 is common). Check the material
and the thread class before tapping. `resources/standards/README.md` gives the sources and the rules in full.

### NPT pipe threads

An NPT thread is tapered, 1 in 16 on the diameter. It is tapped with the ordinary tapping cycle, to a depth, like a
straight tap. That depth decides how far the fitting goes in and how tight it seats:

- tap too shallow and the fitting stands proud and may crack the part;
- tap too deep and it goes in too far to seal.

Set the thread depth from the fitting or a thread gauge: the hand-tight engagement, plus the wrench make-up, plus the
tap's chamfer. Gauge the first part. The hole panel says this when you choose an NPT size.

The tap drill listed is for tapping without a taper reamer. The model shows the hole straight at that drill.

## Clearance holes, counterbores and countersinks for screws

With **Tapped** off, choose:

- **Screw**:
  - Metric socket head cap screw (M1.6 to M24)
  - Metric flat (countersunk) head socket cap screw (M2 to M24)
  - Inch socket head cap screw (#4 to 1 in)
  - Inch flat (countersunk) head socket cap screw (#4 to 1 in)

  The list starts on the metric or inch series to match the document's units.
- **Screw size**.
- **Fit**: Close, Normal or Loose clearance. Metric holes follow ISO 273 (fine, medium, coarse) and inch holes ASME
  B18.2.8.

What is filled in:

- **Diameter**: the clearance hole for the fit. For inch screws the table also names the drill for it.
- **Counterbore**, for socket head screws with the hole's kind set to Counterbore: a diameter and depth that put the
  largest head of that size just below the surface. M6: 11.0 mm across, 6.5 mm deep. 1/4 in: 27/64 in across, 0.275 in
  deep.
- **Countersink**, for flat head screws with the hole's kind set to Countersink: the head's largest diameter and the
  angle (90° metric, 82° inch), so the head sits flush. Countersink deeper to set it below the surface.

What the table does not give:

- the countersink diameter of inch flat head screws (no free public source was found): enter it from the screw's
  drawing;
- the countersink of metric flat head M2, M2.5 and M24.

These are typical values for general holes. Check the screw's own drawing (head size, head height, the chamfer or
fillet under the head) and the fit the assembly needs before machining. `resources/standards/README.md` lists every
source and rule.

## Machining them

RayCAD has no counterbore or countersink tool type yet. Mill a counterbore as a 2D pocket on its floor, or with the
helical bore operation (its counterbore target). Make a countersink with a chamfer mill or a spot drill (the chamfer
operation, or a spot drilling cycle with the spot diameter set).
