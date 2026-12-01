# 2D drawings

A drawing is a shop print of your part: views on a sheet with a border and a title block, sent out as PDF or DXF.
It lives inside the `.raycad` file, next to the model and the CAM program, and it follows the model: change the part
and the views are made again.

It has views, sheets, the title block, dimensions and annotations (notes, hole callouts, tolerances, surface finish,
datums and feature control frames), and output. The title block's fields cannot be edited from the window yet.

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
- **The toolbar** changes the sheet size (A4 to A0, ANSI A to E), the sheet scale and the projection angle (first
  angle moves the projected views to the other side), adds a projected view of the selected view (pick the side) or an
  isometric view, and exports or prints.
- **The view's panel** sets its own scale and whether it shows hidden edges (dashed), tangent edges (thin lines where
  round faces meet flat ones) and centre lines (holes and round bosses: a cross seen end on, a chain line seen from the
  side).

Every change is undoable.

## Dimensions and annotations

The tools are on the drawing's toolbar after the view buttons, in **Edit > Dimension and Annotate**, and in the
command palette. Their keys work while a drawing is open:

| Tool | Key | What you pick |
| --- | --- | --- |
| Smart Dimension | D | A circle (diameter), an arc (radius), a line (its length), two lines that cross (the angle) or two points (the distance), then where the text goes |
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
"Sheet Scale 1:2".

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
- **Export DXF:** an R2000 DXF of the sheet at full size (millimetres, or inches for an inch drawing), one layer per
  kind of line: VISIBLE, HIDDEN, TANGENT, CENTER, HATCH, CUTTING, THIN, BORDER and TEXT, with the HIDDEN and CENTER
  line types and the line weights set per layer. Text is plain TEXT entities; a diameter sign is written as `%%c`.
  Dimensions and annotations are on the DIMENSION layer (broken ones on BROKEN), written as plain lines, arrowheads
  and text rather than DXF dimension entities.
- **Print:** RayCAD writes the PDF to a temporary file and opens it in your PDF viewer; print from there.

## What is not there yet

- Dimensions on section views, a decimals setting per dimension, and dragging a dimension's line apart from its
  text.
- Section and detail views from the window (the file format and the sheet already have them).
- More than one sheet from the window, custom sheet sizes, and editing the title block's fields or making your own
  title block.
