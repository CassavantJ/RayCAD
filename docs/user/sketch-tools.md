# Sketch tools

This page describes the drawing and editing tools of the sketch toolbar: what each one asks for and what it leaves in
the sketch. It describes the program as it is today. To start a sketch, see [Getting started](getting-started.md),
step 1.

## How the drawing tools work

The sketch toolbar runs down the left of the view while a sketch is open. Pick a tool, then click in the view. The line
along the bottom of the window says what the tool wants next, for example "Click the centre".

- **Type a size instead of clicking.** While a tool is drawing, type a number and a field opens beside the pointer
  (for example the diameter of a circle). **Tab** moves to the next field (an angle, a height), **Enter** places the
  shape, **Esc** stops. Some typed sizes stay in the sketch as a dimension you can change later (a circle's diameter,
  a rectangle's width and height, an ellipse's minor radius); add a dimension yourself to hold any other size.
- **Snapping.** Points snap to ends, centres, midpoints, curves and alignments with other points, and the sketch keeps
  them there with a constraint. Hold **Alt** not to snap to the grid (View > Snap to Grid).
- **Construction.** **X** (Construction Geometry) makes the selection, or what you draw next, construction geometry:
  it guides the sketch and is not cut or extruded.
- **Units.** Typed sizes are in the document's units unless you type a unit (`12 mm`, `0.5 in`).

## Drawing tools

| Tool | Key | What you click or type |
|-|-|-|
| **Point** | P | Where the point goes, or type X and Y. Points mark hole positions for the Hole feature. |
| **Line** | L | The start, then each next point; or type a length (Tab: angle). Esc ends the chain of lines. |
| **Rectangle** | R | Two opposite corners; or the first corner and then type the width (Tab: height). |
| **Circle** | C | The centre, then a point on the circle; or type the diameter. |
| **Arc through three points** | A | The start, the end, then a point on the arc. |
| **Arc from centre, start and end** | Shift+A | The centre, the start, then the end. Move round the way the arc should go before the last click. |
| **Tangent arc** | Shift+T | The end of a line or arc to continue from, then where the arc ends. The arc leaves the curve smoothly. |
| **Slot** | S | The centres of the two round ends, then the width. |
| **Centre-point slot** | | The slot's centre, the centre of one end, then the width. The slot is the same either side of its centre. |
| **Arc slot** | | The centre of the arc the slot follows, its start, its end (move round the way it should go), then the width. |
| **Spline** | B | Control points one by one; Enter, or a click on the last point, finishes. |
| **Polygon** | | The centre, then a corner (inscribed) or the middle of a side (circumscribed); or type the diameter. The number of sides and inscribed or circumscribed are in the panel beside the toolbar. |
| **Ellipse** | | The centre, the end of the major axis (or type its radius, Tab: its angle), then the minor radius (click, or type it). |
| **Text** | | Where the text starts (the left end of its baseline). Then type the text, pick a font and a height in the panel, and choose **Apply**. |

Notes on the newer tools:

- **Ellipse.** The ellipse is drawn with its major axis as a construction line from the centre, so you can dimension
  the axis's length and angle or make it horizontal. If the third click is farther from the axis than the major
  radius, the two axes swap. An ellipse goes into a DXF file as a DXF ellipse and comes back from one the same way.
  Trimming an ellipse leaves an elliptical arc, which can be trimmed and extended again.
- **Centre-point slot.** The centre stays as a construction point, held midway between the two end centres.
- **Arc slot.** The slot's two long sides and two round ends are arcs held tangent where they meet, so it stays a slot
  when you drag it.
- **Text.** The text is written in a font installed on the PC and becomes fixed lines and curves: it cannot be edited
  as text afterwards. Delete it and write it again to change the words. A text whose characters the font does not have
  is refused with "The text has no outline in this font". The usual use is engraving (CAM, Engraving operation) or
  cutting letters through a plate.

## Editing tools

| Tool | Key | What it does |
|-|-|-|
| **Trim** | T | Click the piece of a curve to remove: the part between two crossings, or between a crossing and the end. |
| **Extend** | Shift+E | Click near the end of a line or arc; it grows to the next curve it meets. Elliptical arcs extend too. |
| **Offset** | O | Click a curve: its whole connected chain is chosen. Then click on the side to offset to, or type the distance. |
| **Fillet corner** | Shift+C | Click the corner where two lines meet; it is rounded. Type the radius first to change it (2 mm to start with); the radius you type is kept for the next corner. |
| **Chamfer corner** | | Click the corner where two lines meet; it is cut by a straight line. Type the distance first to change it; **Tab** gives a second distance for an unequal chamfer. The distance starts at 0.5 mm in a metric document and 0.03 in in an inch document, and the one you type is kept for the next corner. |

The chamfer keeps its distances as dimensions, so they can be changed later like any other dimension. The fillet's arc
is held tangent to both lines; add a radius dimension to it if its size must stay fixed.

## Selection tools

These work on what is selected (click the geometry first with **Select and drag**). Each opens a small panel beside
the toolbar with its options and an **Apply** button.

- **Mirror the selection** about the sketch's X or Y axis, or about a construction line. The copy stays symmetric
  with the original.
- **Linear pattern** copies the selection in a row along X, Y or a line, at a spacing you type. The spacing is a
  dimension you can change later.
- **Circular pattern** copies the selection round the sketch origin or a point. A circular pattern of points is one
  bolt circle for the Hole feature.
- **Project** brings model edges, faces (by their edges) or vertices into the sketch: **Alt**+click them in the view,
  then **Apply**. Projected geometry follows the model when it changes. If an edge it came from is gone, the sketch
  says so, and Model > Review References lists it.

## Copy and paste in a sketch

**Ctrl+C** in a sketch copies the selected geometry and the constraints between the copied pieces. **Ctrl+V** pastes
it into the sketch being edited:

- into the same sketch, the copy lands 10 mm (in X and Y) from the original so you can see it, and it is not tied to
  the sketch origin;
- into another sketch, in this document or another open one, it lands at the same coordinates and keeps its
  constraints to the origin.

The pasted geometry is selected afterwards, so you can drag it straight away. See [Copy and paste](copy-and-paste.md)
for copying whole features between documents.
