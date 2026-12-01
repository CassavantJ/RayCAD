# Subprograms in posted programs

When a setup runs the same work on several parts, RayCAD can write that work once as a subprogram and call it for
each part, instead of writing it out again for every part. The program gets shorter, and an edit at the control
changes every part at once.

It is off by default. Programs post exactly as they did before you turn it on.

## Turning it on

Every post has a property **subprograms** (group Output) in the post dialog. Turn it on there. Like the other
properties, the post dialog remembers it per setup.

A post may declare the property itself with its own default. The shipped posts leave it to RayCAD.

## What becomes a subprogram

An operation's moves become a subprogram when they come out as the same text on two or more parts. That happens for
a setup on several **work offsets** (the setup's parts, "Offsets": G54, G55, and so on). Each part runs the same
coordinates in its own work offset.

A **pattern** of parts (the setup's parts, "Pattern") does not use subprograms. Each part's moves are moved to its
place, so no two are the same text. The same goes for an operation repeated on a grid or round a centre (the Repeat
section of the operation panel): its copies are moved, so they are written out.

The tool change, spindle start, coolant and the work offset of each part stay in the main program. Only the moves go
into the subprogram. While the option is on, RayCAD restates every modal word at the start of each operation's moves,
so the moves read the same whatever ran before them.

When any subprograms were made, a warning in the post dialog says how many.

## What the program looks like

**FANUC, Mazak and generic ISO.** The main program calls `M98 P<number>`. Each subprogram is a program of its own
after the main program's `M30`: `O<number>` at the top, `M99` at the end. The numbers follow the setup's program
number: program 3001 calls 3002, 3003 and so on.

```text
O3001 (TWO PARTS)
...
G0 G90 G54 G17 X0. Y0.
G43 Z25. H1
M98 P3002
...
(WORK OFFSET G55)
G0 G90 G55 G17 X0. Y0.
G43 Z25. H1
M98 P3002
...
M30
O3002
G0 X-30. Y12. Z25.
G1 Z0. F400.
X80. F1200.
G0 Z25.
M99
%
```

**Haas (NGC and classic).** The main program calls a local subprogram, `M97 P<label>`. The subprograms follow `M30`
in the same program, each starting at its `N<label>` line (N90001, N90002, ...) and ending in `M99`.

The file holds the main program and its subprograms together. Most FANUC-style controls take such a file as several
programs when it is sent to them. If yours wants each program loaded on its own, split the file at the `O` lines.
Check the program numbers are free on the control: a subprogram number that is already in use there would be
overwritten.

Generic ISO uses `M98`/`M99` because RS274/NGC has no standard subprogram form. Check your control's manual.

## Checking it

**Verify Posted Program** (`verify-posted-program.md`) reads a program with subprograms the way the control does: each
call runs the subprogram, and each motion counts toward the part that called it. The NC program viewer reads them the
same way.

**No subprogram output has been run on a machine yet.** Single-block through the first call, and watch that the
control returns after `M99` to the line after the call.
