# Rest machining

Rough with a large tool, then clear the corners and narrow places it could not reach with a smaller one, without the
small tool cutting air over everything the large one already took.

Available on **2D adaptive**, **Pocket** and **3D adaptive roughing**. In the operation panel, set **Rest machining**:

- **Off** (the default): the operation cuts its whole area, as if nothing had been cut before it in the setup (only
  stock carried from an earlier setup is known).
- **Earlier operations:** the operation cuts only what the operations before it in the setup leave. RayCAD generates
  those operations (or uses their toolpaths if they are up to date), runs the setup's starting stock through them, and
  gives this operation what is left.
- **A larger tool** (2D adaptive and Pocket only): the operation cuts what a tool of the **Earlier tool diameter** and
  **Earlier tool corner radius** would leave in the same areas. Use it when that tool is not in this setup, or to keep
  the operation independent of the others. It assumes that tool roughed the same areas to the same floors, with no
  more stock left on.

## What to expect

- **Order matters.** With "Earlier operations", reordering, editing or suppressing an operation before this one makes
  it out of date, and generating it generates them first. Sort by tool never moves it ahead of them.
- **It errs toward more material.** The leftover material is worked out at 0.25 mm, and every approximation counts a
  little more material, never less. Material thinner than 0.5 mm is not chased, but it is still treated as material
  when the tool moves between cuts.
- **2D adaptive** clears only the zones around what is left (no light pass along the walls). **Pocket** keeps only the
  parts of its rings that come near it. **3D adaptive** roughs only the material left, level by level.
- **Nothing left:** the toolpath is empty and the operation says so in a warning. That is not an error.
- **Contours** have no rest option: a contour makes the wall, and the skin it takes off is thinner than the rest
  model can see.

## Checking it

Simulate the setup. The leftover material between operations is what the simulation shows, at the simulation's own
resolution. The colour map (`colour-map.md`) shows where stock is still left after the last operation.
