# Repeat and mirror an operation

When the part has the same feature again (a row of pockets, a bolt circle of counterbores, a mirrored pair of slots),
program it once and let the operation repeat its toolpath. This is for repeats within one part; for several parts,
see `several-parts.md`.

In the operation panel's **Repeat** section, set **Repeat the toolpath**:

- **None** (the default): the toolpath once.
- **Grid:** copies along X and Y: **Copies along X**, **Spacing along X**, **Copies along Y**, **Spacing along Y**. The
  counts include the original. A negative spacing goes the other way.
- **Circular:** copies turned about a centre: **Copies** (with the original), **Angle between copies** (counter-
  clockwise; 0 spreads them over a whole turn), **Centre X** and **Centre Y** in the setup's work coordinates.
- **Mirror:** a second toolpath for the mirrored feature: **Mirror across** X or Y, and **Mirror plane at** (where the
  plane crosses that axis, in work coordinates).

Pick the geometry of the first feature only. The operation cuts it, then each copy in turn. Between copies the tool
rises to the toolpath's highest point, moves across, and comes down at the next copy's start.

## Mirror is not a flipped copy

A mirrored copy of a toolpath would run the other way round: climb milling would become conventional, and G41 would
become G42. RayCAD instead makes the operation again on the mirrored geometry, so the mirrored feature is cut the way
the operation says: climb stays climb, and the leads and compensation are right for it.

## What is checked

- The operation checks the **first copy only**, against the part, the fixtures and the stock. The toolpath carries a
  warning that says so.
- A mirrored toolpath is checked against the mirrored part, which is the real part only where the part is symmetric.
  A warning says so.
- **Simulate the setup** to check every copy against the real part, the fixtures and the stock. This is the check that
  counts.

## Points to watch

- Circular copies turn about Z. An operation with arcs out of the XY plane (a helix is fine; arcs in XZ or YZ are not)
  is refused for a circular repeat.
- Sort by tool treats the operation and its copies as one operation.
- The posted program writes every copy out in full (no subprograms for copies within a part).
