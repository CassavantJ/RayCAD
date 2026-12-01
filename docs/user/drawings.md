# 2D drawings

A drawing is a shop print of your part: views on a sheet with a border and a title block, sent out as PDF or DXF.
It lives inside the `.raycad` file, next to the model and the CAM program, and it follows the model: change the part
and the views are made again.

This is the first cut. It has views, sheets, the title block and output. It does not yet have dimensions, notes,
tolerances or GD&T symbols, and the title block's fields cannot be edited from the window yet.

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
- **Print:** RayCAD writes the PDF to a temporary file and opens it in your PDF viewer; print from there.

## What is not there yet

- Dimensions, hole callouts, notes, tolerances, surface finish and GD&T symbols.
- Section and detail views from the window (the file format and the sheet already have them).
- More than one sheet from the window, custom sheet sizes, and editing the title block's fields or making your own
  title block.
- Undo steps are named after the kind of change ("Move Drawing View"), not after the view.
