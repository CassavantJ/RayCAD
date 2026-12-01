# Several parts in one setup

One setup can run its program on several copies of the part: two vises on the table, or a fixture plate with a row of
parts. You program one part; RayCAD repeats the program for the others in the posted G-code.

**Not run on a control yet.** The offset changes RayCAD writes between parts are listed per post in
`docs/post_review/README.md` ("Several parts per setup"). Prove the program on the machine before you trust it: air
cut, single block through the first offset change, then metal.

## Set it up

Open the setup (double-click it in the CAM tree, or **New Setup**) and find the **Parts** row:

- **One part** (the default): the setup as it always was. Its program and setup sheet are unchanged.
- **Several work offsets:** one part per work offset. The first part is at the setup's own **Work offset** (G54, say).
  In **Other offsets**, list the others, for example `G55 G56`. Each part needs its own offset; the panel refuses an
  offset that is listed twice. **Shown apart** only spaces the parts out in the view so you can see them; it does not
  change the program, because the operator sets each offset at the machine.
- **Grid of parts:** one work offset, and copies of the part on a grid: **Parts along X**, **X spacing**, **Parts along
  Y**, **Y spacing**. The program is moved by the spacing in X and Y in the G-code.

Then choose the **Order**:

- **Each tool on every part:** each tool runs on every part before the next tool change. This means fewer tool changes.
- **Whole program per part:** the whole program on one part, then the next. This means a tool change per operation
  and part, but each part is finished before the next is started.

The view shows a work-offset triad on each part. The CAM tree shows how many parts the setup has.

## What the program does

- **Several work offsets.** Between two parts cut by the same tool, the post writes what it writes before a tool
  change, without the tool change: the tool retracts, the spindle and coolant stop, a comment names the part (`PART 2
  OF 3`) and the offset, and the modes are stated again with the new offset, the spindle, the tool length (`G43`) and
  the coolant. The program never assumes the control carries modes across the offset change.
- **Grid of parts.** One offset. Between parts the tool rises to the next operation's clearance height before it moves
  across.
- Offsets past G59 use each post's own extended form (FANUC and Mazak `G54.1 P..`, Haas `G110`-`G129` and `G154 P..`).
  None of these has been checked on a machine.
- **Subprograms.** Most posts have a `subprograms` property (`post-editing.md`). With several work offsets and the
  property on, an operation's moves are written once as a subprogram and called for each part (`M98 P..`, or `M97 P..`
  on Haas). A grid's parts are moved copies, so their moves differ and are not made into subprograms.

## Checking it

- **Simulate** runs every part: the stock, the collisions and the gouges of each one. Each run of an operation is named
  by its part on the timeline and in the problem list.
- **Verify after post** reads the posted program back, follows the offset changes and subprogram calls, and compares it
  with the toolpaths.
- The **setup sheet** lists the parts with their offsets (or the grid), and the cycle-time estimate counts every part.

## What is not there yet

- Parts at an angle to each other (a tombstone, or vises turned on the table). Every part has the setup's orientation.
- A different program per part. Every part gets the same operations.
- Probing each part's offset. Set them at the machine.
