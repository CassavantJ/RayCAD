# Machining from sketch curves

Plates, engraving and soft jaws often need no solid model: draw the outline, pockets and holes in a sketch, and machine
the sketch's curves directly.

## Which operations

| Operation | What it does with sketch curves |
| --- | --- |
| Contour | Runs beside the curves; set the tool side (outside or inside) |
| Pocket, 2D adaptive | With **Area** "Bounded by edges": clears the inside of each closed outline down to **Floor from the edges** below the sketch |
| Slot | With **Slot from** "Edges": cuts along the slot outline drawn in the sketch (its sides and end arcs), with a tool as wide as the slot |
| Engrave | Follows the curves at the engraving depth |
| Chamfer | Chamfers along a closed outline; **Material (sketch curves)** says whether the material is inside it (a plate's outline) or outside it (a hole's rim) |
| Drill | Drills at the sketch's points and at the centres of its circles; set **Depth from** to "A value" and give the depth |

The curves are lines, arcs, circles, splines, slots, ellipses and elliptical arcs. Construction geometry is left out. A
sketch slot counts as four curves (two sides and two end arcs). An ellipse or elliptical arc is cut as smooth pieces
within a few nanometres of it, and is picked as one curve. Points used by a curve (line ends, an ellipse's centre) are
not offered as drill points; standalone points are.

## Pick the curves

In the operation panel's geometry section, the sketch row has:

- a list of the document's sketches and **+**, which adds every curve (and point) of the chosen sketch;
- a pick button that draws the sketches in the view for picking:
  - **Click a drawn curve** to add it or take it away. The curve under the pointer is drawn thicker and named under the
    pick button.
  - **Shift+click** takes the whole chain: every curve joined to it end to end.
  - **Markers** appear only where a click on the drawing cannot reach: on standalone points, and on curves shorter
    than about 16 pixels on screen.
  - **A curve behind the model** (a sketch on the bottom face, seen from above) is not highlighted. The panel says it is
    behind the model, and you need two clicks in the same place to take it. Turn the view to see it directly.
- While you pick sketch curves, clicks do not select faces of the model.

The panel lists what is picked per sketch ("Plate sketch: 4 curves, 1 point"), each with a button to remove it.

## Where the cut happens

- The curves are machined where the sketch is now, on its plane. Moving or editing the sketch makes the toolpath out of
  date. Deleting a picked curve breaks the reference, and the operation asks you to pick the curves again.
- Closed chains bound areas: their inside is the pocket, hole or slot.
- **The part bodies are not checked for gouges by an operation with only sketch curves.** The sketch says what is cut,
  so a part body in the way is not an error. The operation panel says so, and the setup sheet names each such
  operation. Fixtures are still checked, and the simulation still checks every move against the part.

## A setup with no part body

For a plate or soft jaw that exists only as stock, make a setup whose body is the stock: in the setup panel, set the
body's role to **Ignore**, choose **Stock** "Solid body" and pick that body as **Stock body**. A setup with no part body
is allowed only with a solid-body stock. An STL mesh that is not closed (an open shell) cannot be stock: RayCAD refuses
it and says so. Close it in a mesh tool first.

## What is not there yet

- Text in a sketch. Engrave's own text field writes single-line text.
- Chamfering an open sketch chain (it needs a closed outline to know where the material is).
- Picking only part of a curve.
