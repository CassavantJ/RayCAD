# Rib, sweep and loft

Model menu, **Rib, Sweep and Loft**. A rib grows sketch lines into walls; a sweep moves a profile along a path; a
loft makes a solid through several sections. Sweep and loft make a **New body** or **Join**, **Cut** or **Intersect**
with a body, as an extrude does.

## Rib

**Rib…**: choose the **Sketch** with the rib lines, the **Body** the rib joins and the **Thickness**.

- **Lines**: every line of the sketch that is not construction, or only the ones you click in the view. While the
  panel is open the sketch is drawn and the lines that will become ribs are shown in the accent colour; a click on a
  line picks it, a second click unpicks it. Choosing another sketch drops the picks.
- **Grows**:
  - **In the sketch plane**: each line grows square to itself, in the sketch plane, until it meets the body. The wall
    is **Thickness** thick across the sketch plane: centred on it (**Both sides of the sketch**), or on the side its
    normal points to (**First side**) or the other (**Second side**).
  - **Square to the sketch**: each line grows straight out of the sketch plane until it meets the body. The wall is
    **Thickness** wide across the line: centred on it, or to its left (First side) or right (Second side) seen looking
    down the sketch's normal.
- A rib grows toward the middle of the body by default; **Grow the other way** turns it round.

A rib whose line never meets the body that way, or whose line lies inside the material, fails with a message.

## Sweep

**Sweep…**: choose the **Sketch** whose regions are the profile and the **Path**:

- **A sketch**: the lines, arcs and splines of the **Path sketch** (not construction).
- **Model edges**: straight edges and arcs of the model, clicked in the view (Shift adds, Ctrl toggles).

The path's curves must meet end to end in one chain, in any order and either way round; the profile should lie at the
path's start, square to it. A profile too large for a tight bend of the path makes walls that cross; that is refused
and nothing is made.

**Twist** turns the profile about the path by that angle from start to end, evenly. It needs a straight path (one
line, or lines on one line); a bent path is refused. A twist keeps every section's area, so a twisted bar has the
volume of a straight one.

**Guide sketch**: a curve the profile's outline follows; the profile is scaled as it goes so that the guide stays on
its outline. The guide must start on the profile's outline; it runs from its end nearer the path's start. A guide and
a twist cannot be used together, and a profile with holes takes no guide. **The geometry kernel follows a guide for
some outlines and not others**: a circle along a guide that moves away from the path makes an exact cone frustum, but
a square or rectangle with the guide at a corner or on a side is refused ("the kernel cannot follow a guide with this
outline"). Other outlines have not been tried.

## Loft

**Loft…**: choose **Sketch** (the first section) and **Section 2**; each further row (up to **Section 6**) shows once
the one before it is chosen, and the loft goes through the sections down to the first row left at None. Each section
is the region of its sketch. **Straight between sections** makes flat or ruled sides from section to section instead
of a smooth surface through all of them.

- Sections must not all lie on one plane.
- **Holes**: sections with holes are lofted with them when every section has the same number of holes. Each hole goes
  on to the hole of the next section nearest to it (measured from the middle of each section's outline). Sections with
  different numbers of holes are refused.
- A loft through sections too different in shape, or twisted against each other, fails and nothing is made.

**Guide curves for a loft** are not offered: the geometry kernel RayCAD uses has no way to make a loft follow guide
curves soundly.

## When the model changes

The faces of a rib, sweep or loft are named from the sketch curves and regions they come from, so references to them
follow edits of the sketches, the path and the body. A face whose shape the edit changes (a twisted side after the path
gets longer, a hole wall whose taper changes) cannot be told to be the same face; RayCAD says so rather than guessing,
and the reference must be picked again.

What has been checked: each is built in the project's tests against closed-form volumes (a rib's triangle, a swept
tube, a lofted frustum with and without a hole, a twisted bar, a frustum along a guide), and their faces are followed
through edits.
