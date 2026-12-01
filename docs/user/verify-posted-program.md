# Verify Posted Program

This page explains how RayCAD checks a program that a post-processor wrote: what is checked, how to read the result,
and what the check cannot tell you.

**It checks the post, not the machine.** No RayCAD post has run on a real control yet. A program that passes this
check still needs proving at the machine: air cut, single block through the first tool, soft material, then metal.

## What it does

Every program a post writes is read back by RayCAD's own G-code reader. That reader is the same one the NC program
viewer uses (`nc-program-viewer.md`). It reads the program the way the control would, in that control's dialect:
FANUC, Mazak and generic ISO read one way, Haas another. It understands:

- canned cycles;
- work offsets G54 to G59 and the extended ones;
- cutter compensation G41/G42;
- arcs written with I J K or R;
- G90/G91 and G20/G21;
- G28 and G53 moves;
- subprogram calls.

Then RayCAD does two things with what it read:

1. **Compares** the program with the toolpaths it was posted from, move by move:
   - every point the toolpath reaches;
   - points along every feed move, whether a line or an arc;
   - the bottom of every drilling cycle;
   - every rapid along its length.
2. **Simulates** the program as read: material removal, collisions with the holder, shank, fixtures and part, rapids
   into stock, and gouges. It does the same for the toolpaths it was posted from. An event that the program has and
   the toolpaths do not is the post's doing. The report calls these new events.

Every part of a setup with several parts is simulated: each work offset and each copy of a pattern.

## Running it

- **After every post**, by default. When the program has been written, the post dialog shows the result under the file
  name. The check box **Verify the program after it is written** in the post dialog turns this on or off. So does
  **Verify after posting** under Settings, General, CAM. Both change the same setting.
- **On demand**: **Verify posted program** in the post dialog, or **Verify Posted Program** in the CAM menu and the
  command palette with a setup selected. This posts the setup in memory and checks it. Nothing is written to disk and
  no output folder is needed.

The check runs on a worker thread, so you can keep working. Big 3D programs take a few seconds.

## Reading the result

The first line says whether the program matches its toolpaths, with the largest deviation found and how many motions
were read:

```text
The program matches its toolpaths: largest deviation 0.0010 mm over 1520 motions read
```

A program that matches is shown in green. Anything else is shown as a warning, with a bold line above the report:

- **"Warning: the program does not match its toolpaths."** A point of the program is more than 0.01 mm from where the
  toolpath puts it. The report names the first differing block: its line number, the operation it belongs to, and the
  text of the line. Open the program in the G-code viewer at that line. Do not run the program until you know why it
  differs.
- **"Warning: the program could not be verified."** The check could not run. The reason is given, for example a setup
  whose stock comes from an earlier setup that cannot be simulated. Treat the program as unchecked.

Below the first line the report lists:

- each operation's largest deviation;
- lines the reader could not run, or did not understand, with their line numbers;
- how rapids were compared (dogleg or straight);
- how cutter compensation was modelled at outside corners;
- how many simulation events there were and over how many parts, with each new event named.

A new event is a strong sign of a post bug: for example a feed written as a rapid, or a retract left out.

## How rapids are compared

A control moves on G0 in one of two ways:

- **Dogleg**: each axis moves at its own rapid rate, so the path bends where the first axes arrive. This is the
  common default on FANUC-style controls.
- **Straight**: the control interpolates G0 as a line.

The machine definition says which, in `control.rapidMode` ("dogleg" or "straight"). When it says nothing, RayCAD
assumes dogleg and the report says so. Set it in your machine definition once you know what the control does: a
dogleg rapid can pass closer to a clamp than a straight one.

The first and last moves of each operation are compared by their end points only. They also carry the tool change
and the return home.

## How cutter compensation is modelled

With compensation in the control (G41/G42), the program holds the part's wall, not the tool's centre. To simulate it,
RayCAD moves the tool the way the control would:

- by the tool's radius;
- the move that turns compensation on ends beside the start of the next move;
- inside corners stop where the offset paths cross;
- outside corners follow the control's style:
  - FANUC-like controls (FANUC, Mazak, Haas in FANUC mode): the offset paths are extended to meet for turns up to
    90°. A sharper turn goes on by the radius along each move and joins the two ends with a straight move.
  - Generic ISO: an arc of the tool's radius about the corner.

Neither corner style has been proven on a control. The part's surface is the same either way; only the air the tool
sweeps outside a corner differs. An operation compensated for wear only is simulated on its path as written.

## What it cannot tell you

- **Whether the control reads the program the same way.** RayCAD's reader follows the published RS274/NGC rules and
  what is known of each control. Parameters on the machine can change how a cycle, a G28 or a rapid behaves.
- **Whether the machine definition is right**: travels, rapid rates, rigid tapping, the tool changer.
- **Whether the offsets on the machine are right**: work offsets, tool lengths, the D register for G41/G42.

## Checking every post at once

RayCAD's test suite runs this check on every shipped post, in millimetres and inches. It runs each post:

- as shipped;
- with its smoothing option on;
- with its other output formats: arcs by radius, a sequence number on every block, every decimal written out, and
  the other dwell form;
- on two work offsets with subprograms.

The test part's operations include every operation type, every drilling and boring cycle, trimmed toolpaths, and
repeated and mirrored operations, some of them with cutter compensation in the control. It covers the benchmark parts and a test part
that carries every operation type. This is the slow-tier test `ray_bench_parts_verifysweep`. It prints a table of
every program it checked.
