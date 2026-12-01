# Mirror, patterns, shell, draft and split

These tools change a whole body or copy parts of it. They are in the Model menu: **Mirror and Pattern** (Mirror,
Linear Pattern, Circular Pattern) and **Shell, Draft and Split**.

## What can be copied

Mirror and the patterns copy either **a feature** or **the whole body** (the **Copy** choice in their panels).

- **A feature**: an extrude or revolve that joins or cuts, or a hole. Each copy is built again by the feature itself
  at its new place, so it joins or cuts as the original does, and a copied hole is still a hole (CAM finds its thread).
  The panel offers the feature that is current in the model tree when it can be copied, else the last one before the
  insertion point. Features defined by picked edges or faces (fillets, chamfers, direct edits) cannot be copied this
  way and are refused with a message; so is a feature that makes a new body (copy that body instead).
- **The whole body**: copies of the body join it (where they do not touch it they become separate solids of the same
  body). Mirror can instead make the image a new body (**Join to the body** off).

A copy that changes nothing (a boss mirrored about a plane it lies on) is skipped with a warning.

## Mirror

Model menu, Mirror and Pattern, **Mirror…**. **Plane**: the XY, YZ or XZ plane, a datum plane, or a planar face picked
in the view.

## Linear Pattern

**Direction**: the X, Y or Z axis, a datum axis, or a straight edge picked in the view (from its start to its end).
**Count** includes the original. **Spacing** is the distance between neighbouring copies. **Reverse direction** puts
the copies the other way.

**Second direction** (X, Y or Z axis) makes a grid: **Count 2** times **Count** places, **Spacing 2** apart along the
second direction, with **Reverse second direction**.

Counts are whole numbers, or expressions of parameters of the count kind; spacings are lengths or expressions.

## Circular Pattern

**Axis**: the X, Y or Z axis (through the origin), a datum axis, or a straight edge, a round edge or a cylindrical or
conical face picked in the view (its axis). **Count** includes the original. **Angle** (360 degrees when empty): a
full turn spaces the copies evenly (360 / Count apart); a smaller angle spreads them from the original to that angle
(Angle / (Count - 1) apart). The pattern turns counter-clockwise looking down the axis; **Reverse direction** turns it
the other way.

How long a pattern takes: each copy rebuilds the feature once and joins or cuts once on the whole body, and the copies
are built in parallel. In the project's measurement (Release build, 4 workers) a 10 x 10 pattern of a boss on a
filleted plate took 2.8 s, and 36 copies about an axis 0.3 s.

## Shell

Model menu, Shell, Draft and Split, **Shell…**. Click the faces to remove in the view (Shift adds, Ctrl toggles); the
body is hollowed to **Thickness**, open where those faces were. The walls go inside the body's surface, or outside it
with **Walls outside**. A shell the geometry kernel cannot build (a wall thicker than a concave radius or a narrow part
allows) fails with the kernel's message and leaves the body as it was.

## Draft

**Draft…**: click the faces to draft (planar, cylindrical or conical faces of one body), choose the **Neutral plane**
(a principal plane, a datum plane or a planar face) and the **Angle**. Each face turns about its line on the neutral
plane. The pull direction is the neutral plane's normal (**Reverse pull direction** turns it round); a positive angle
takes material from the side the pull direction points to, so the part narrows that way. A face that cannot be
drafted fails the feature with a message, and the body is left as it was.

## Split Body

**Split Body…**: choose the **Body** and the **Plane** (a principal plane, a datum plane, or a planar face picked in
the view). The part on the side the plane's normal points to becomes a new body; the rest stays the body. A plane
that misses the body fails with a message saying on which side the body lies.

## When the model changes

Copies are named from the original, copy by copy, so a fillet or a hole placed on a copy stays on that copy when the
original or the body changes. An edge, face or plane the tool was given is found again at every rebuild; if it is gone
the feature fails with a message. If it was split, a pattern direction or axis is used with a warning, and shell and
draft use all of the pieces.

What has been checked: every tool is built in the project's tests against closed-form volumes, through save and
reopen, undo and redo, and editing, and its faces are followed through upstream edits.
