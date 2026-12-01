# The stock against the design (colour map)

After a simulation, the Simulate panel can colour the stock by how far each place is from the part as designed. Use it
to see stock left on a wall, or a gouge, before the part is cut.

## Turn it on

1. Simulate the setup (**Simulate** workspace, **Simulate**).
2. Under **Against the design**, tick **Colour the stock by its distance from the part**.
3. Set the **Tolerance (mm)**: 0.05 mm by default.

The stock is drawn in three colours, and the legend names each one:

- **Gouge:** inside the part by more than the tolerance.
- **Within the tolerance.**
- **Stock left:** more than the tolerance outside the part.

The summary under the legend gives the numbers: the most stock left, the deepest gouge (or "none") and the tolerance.
A value beyond the comparison's range reads "or more". The colours come from the theme, and the numbers mean you never
have to tell them apart by colour alone.

## Where on the timeline

The colours are for the stock where the timeline's playhead is. After a run that is the end of the run, and the
summary says "At the end of the run". While the playhead moves (playing, scrubbing, stepping) the plain stock shows.
Once it stops for a moment, the stock there is compared again, and the summary says where: "At 1:23 of 4:56". Comparing
takes a moment on a fine stock. It never holds up scrubbing, and a comparison the playhead has left is dropped.

## Read one place

Press **Probe a point**, then click the stock: the panel gives the position and its distance from the part, as "stock
left" or "gouge". Dragging still turns, pans and zooms the view while probing. Press **Stop probing** when done.

## How exact it is

- The stock is the simulation's, at the simulation's resolution (the tier's cell size). A wall can read up to about
  half a cell off, so set the tolerance above that for a finishing check, or simulate at a finer resolution.
- Distances are measured at the corners of the stock's triangles and read straight across each triangle. A triangle
  that crosses the tolerance is split there, so a small patch of stock left is never averaged away.
- The design part is the setup's part bodies. With several parts, each part's stock is compared with its own part.
- A setup with no part body (machined from sketch curves) has no design to compare with.

## What is not there yet

- A finer comparison than the simulation's cell size.
- Comparing against a tolerance per face (from the drawing's tolerances).
