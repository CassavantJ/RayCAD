# 2D drawings

A drawing is a shop print of your part: views on a sheet with a border and a title block, sent out as PDF or DXF.
It lives inside the `.raycad` file, next to the model and the CAM program, and it follows the model: change the part
and the views are made again.

It has views (base, projected, section and detail views), one or more sheets, the title block, dimensions and
annotations (notes, hole callouts, tolerances, surface finish, datums and feature control frames), and output. The
title block's fields cannot be edited from the window yet.

## Make a drawing

1. Open or model a part. The model must have built (no feature failed).
2. Choose **File > New Drawing from Part** (or search "drawing" in the command palette, Ctrl+K).

RayCAD lays out one sheet:

- **Sheet:** A3 for a metric document, ANSI B for an inch one, landscape.
- **Views:** a front view, the views from the top and the right side, and an isometric view.
- **Scale:** the largest standard scale (10:1, 5:1, 2:1, 1:1, 1:2, 1:5, 1:10 and so on) at which the three views fit
  above the title block. The isometric view gets a smaller scale if it does not fit in the free corner; its scale is
  then written under it.
- **Projection:** third angle (the view from the top goes above the front view, the view from the right goes to its
  right). The projection symbol in the title block says which.
- **Title block:** the part's name as the title and part number, the material set on the document, today's date,
  the scale, "Sheet 1 of 1", the sheet size and the units.

Making the drawing is one step on the Edit menu's undo list, like any other change.

## Work on the sheet

- **Pan:** drag with the middle or right mouse button, or hold Space and drag. **Zoom:** the mouse wheel, or + and -.
  **F** fits the sheet in the window.
- **Move a view:** drag it. A projected view stays lined up with the view it was projected from: the side views move
  only left and right, the top and bottom views only up and down. The arrow keys move the selected view 1 mm (10 mm
  with Shift). Delete removes it, with every view projected from it.
- **The toolbar** changes the sheet size (A4 to A0, ANSI A to E, or Custom), the sheet scale and the projection angle
  (first angle moves the projected views to the other side), opens the sheet's settings, adds a projected view of the
  selected view (pick the side) or an isometric view, and exports or prints.
- **The view's panel** sets its name, its own scale and whether it shows hidden edges (dashed), tangent edges (thin
  lines where round faces meet flat ones) and centre lines (holes and round bosses: a cross seen end on, a chain line
  seen from the side). It also sets the view's label and scale note (see below).

Every change is undoable.

## Section views

Choose **Section View** (S, on the toolbar or in **Edit > Drawing Views and Sheets**):

1. Click the view to cut (a view that is selected when you start the tool is taken straight away).
2. Click one end of the cutting line, then the other. The ends snap to the part's vertices, edge midpoints, circle
   centres and edges in that view. The line stays horizontal or vertical; hold **Ctrl** for a line at any angle. The
   line may run past the part: it only says where the cut is.
3. Click where the section view goes. Through a horizontal or vertical cut the section lines up with its view like a
   projected view (it moves only up and down, or only left and right, and follows its view when that moves).

The section looks the way the projection angle puts a view on that side: placed above the view in third angle, it
looks down at what is below the cut. **Shift+F** (or **Look the other way** in the panel) turns it round, while you
place it or afterwards with the section selected. The material between you and the cut is removed, the cut faces are
hatched at 45 degrees, and a part that lies wholly beyond the cut is shown whole.

On the view it was cut from, the cutting line is a thin chain line with thick ends and arrows that point the way the
section looks, each with the section's letter. Under the section is its label, `SECTION A-A`. Letters run A, B, C,
... over the whole drawing, without I, O and Q.

To change the cut, select the section: its cutting line gets a square grip at each end on the view it was cut from.
Drag one; it stays level with the other end unless you hold Ctrl.

## Detail views

Choose **Detail View** (E):

1. Click the view to take the detail from (a base, projected or section view).
2. Click the centre of the detail's circle (it snaps like the cutting line), then click its radius, or press at the
   centre and drag the radius out.
3. Click where the detail view goes.

The detail shows what is inside the circle at twice its view's scale until you choose another in its panel. A detail
of a section shows the cut and its hatching. The circle is drawn on its view with the letter beside it, and the
detail is labelled `DETAIL B` with `SCALE 2:1` (or whatever its scale is) under it. Select the detail to move its
circle by the grip at its centre, or resize it by the grip on its rim; the panel also takes the radius as a number.

## Labels and scale notes

Every view can have a label under it: sections and details have one by default (`SECTION A-A`, `DETAIL B`), other
views do not (switched on, it is the view's name in capitals). In the view's panel:

- **Label under the view** switches it on or off, and the text field under it replaces its words (empty: the
  default).
- **Letter** changes a section's or detail's letter; a name that was the default for the old letter follows.
- **Scale under it when not the sheet's** writes `SCALE 2:1` under any view whose scale is not the sheet's (on by
  default).

The words are the same for ISO and ASME drawings.

## Sheets

The tabs under the sheet show the drawing's sheets: click one to show it, **+** adds a sheet (or **Add Drawing
Sheet** in the Edit menu) with the size, scale and projection of the one shown. The title block's "Sheet 1 of 2"
counts them.

The **sheet settings** button on the toolbar (or a double-click on a tab) opens the sheet's panel: its name, size,
orientation (landscape or portrait), scale and projection, the arrows that move it left or right among the sheets,
and **Delete sheet**, which deletes it with its views and annotations (a drawing keeps at least one sheet).

**Custom** size takes a width and height in the drawing's units (millimetres, or inches for an inch drawing), from
10 mm to 10 m a side. Orientation swaps a custom sheet's width and height.

A base view moves to another sheet with the **Sheet** choice in its panel, together with the views made from it and
the dimensions on them. Views made from another view stay on its sheet.

## Dimensions and annotations

The tools are on the drawing's toolbar after the view buttons, in **Edit > Dimension and Annotate**, and in the
command palette. Their keys work while a drawing is open:

| Tool | Key | What you pick |
| --- | --- | --- |
| Smart Dimension (Drawing Dimension in the command palette) | D | A circle (diameter), an arc (radius), a line (its length), two lines that cross (the angle) or two points (the distance), then where the text goes |
| Horizontal, Vertical, Aligned | H, V, A | A line, or two points, then the text |
| Diameter, Radius | Shift+D, R | A circle or an arc, then the text |
| Angle | Shift+A | Two lines, then the text (the angle is the one on the side of the text) |
| Ordinate | O | The origin, then the points; Enter (or a click away from the part) places the values |
| Baseline, Chain | B, C | The base (or first) point, then the next points; Enter (or a click away from the part) places the set |
| Hole Callout | Shift+H | An edge of a hole made by the Hole feature, in any view, then the text: size, depth, thread and count come from the feature |
| Note | N | Where its leaders point (on the part, or on empty paper), Enter, then where the text goes; type it and press Enter (Shift+Enter starts a new line) |
| Surface Finish | Shift+S | The edge it applies to (or none), then where the symbol goes; set the roughness and process in the panel first |
| Datum Feature | Shift+T | The edge, then where the symbol goes; the letter is the next free one, or what you type in the panel |
| Feature Control Frame | G | The feature for a leader (or none), then where the frame goes; fill in the characteristic, tolerance, diameter zone, material modifier and up to three datums in the panel first |
| Centre Mark, Centre Line | Shift+C, Shift+L | A circle; or two circles or two lines (added as soon as the last one is picked) |

- **Snapping:** while a tool is active the pointer is a crosshair and snaps to the part's vertices (a square), edge
  midpoints (a triangle), circle centres (a ringed cross) and whole edges (drawn over), within a few pixels whatever
  the zoom. Views being made again after a model change offer nothing to snap to until they are ready; section views
  never do.
- **Preview:** once a tool has what it needs, the dimension follows the pointer until you click where it goes.
- **Enter** finishes a set or a note's leaders. **Esc** drops what you have picked; press it again to put the tool
  away. Pressing the tool's key or button again also puts it away. A tool stays in use after each dimension, so you
  can place several.
- **Select** a dimension or annotation with a click (Ctrl or Shift adds to the selection). **Drag** its text to move
  it; the arrow keys move it 1 mm (10 mm with Shift). **Delete** removes the selected ones in one step.
- **Edit** in the panel (or double-click it): the value written instead of the measured one (`<>` stands for the
  measured value inside other text), a prefix such as `2X` and a suffix such as `TYP`, the tolerance (symmetric,
  deviation, limits or a fit class such as `H7`), a note's text, a datum's letter, a finish's roughness and process,
  a frame's fields.
- **Dimension style:** the toolbar's style button opens the drawing's style: ISO or ASME (switching resets the style
  to that standard's defaults), decimals for lengths and angles, text height and arrow length.
- Values are written in the drawing's units (millimetres, or inches for an inch document).

Dimensions are tied to the model's edges and vertices, not to the lines on the sheet: when the part changes, they
measure the new part. If an edge they were attached to is gone (the hole was deleted, say), the dimension does not
measure anything else: it turns red, shows `?` instead of a number, and the status line says how many dimensions need
attention. **Show** selects the next one; its panel says why, and offers **Re-attach** (pick its references again;
the rest of it is kept) and **Delete**. On PDF and paper a broken dimension is drawn dashed with its `?`.

Every change is one undo step named after what it changed: "Add Dimension 40", "Move View Front", "Edit Note",
"Sheet Scale 1:2", "Add View Section A-A", "Move Cutting Line A-A", "Add Sheet 2".

## When the model changes

Views are worked out from the model with an exact hidden-line calculation, on a worker thread. After you edit the
part, each view keeps showing its old lines with a dashed warning-coloured outline, and the status line says
"Updating views...", until its new lines are ready (well under a second for a simple part, a few seconds for a large
one). A view that cannot be made shows why.

Exports never use old lines: PDF and DXF wait for every view to be made from the current model, and are refused while
the model is still rebuilding.

## Send it out

- **Export PDF:** a vector PDF, one page per sheet, the page exactly the sheet's size, black on white. Line widths
  follow ISO 128: visible edges 0.5 mm, the border 0.7 mm, everything else 0.25 mm.
- **Export DXF:** a DXF file holds one sheet. With one sheet the **DXF** button writes it; with several it asks:
  **The sheet shown** writes that one, **Every sheet, one file each** writes `name-Sheet1.dxf`, `name-Sheet2.dxf`,
  ... next to the name you choose (also **File > Export All Drawing Sheets as DXF**). Each is an R2000 DXF of the
  sheet at full size (millimetres, or inches for an inch drawing), one layer per
  kind of line: VISIBLE, HIDDEN, TANGENT, CENTER, HATCH, CUTTING, THIN, BORDER and TEXT, with the HIDDEN and CENTER
  line types and the line weights set per layer. Text is plain TEXT entities; a diameter sign is written as `%%c`.
  Dimensions and annotations are on the DIMENSION layer (broken ones on BROKEN), written as plain lines, arrowheads
  and text rather than DXF dimension entities.
- **Print:** RayCAD writes the PDF to a temporary file and opens it in your PDF viewer; print from there.

## What is not there yet

- Dimensions on section views, a decimals setting per dimension, and dragging a dimension's line apart from its
  text.
- Auxiliary views (looking square onto a slanted face) and broken views (a long part with its middle left out).
- A section or detail on another sheet than the view it was taken from.
- Editing the title block's fields or making your own title block.
