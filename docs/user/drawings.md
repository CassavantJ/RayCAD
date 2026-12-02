# 2D drawings

A drawing is a shop print of your part: views on a sheet with a border and a title block, sent out as PDF or DXF.
It lives inside the `.raycad` file, next to the model and the CAM program, and it follows the model: change the part
and the views are made again.

It has views (base, projected, section, detail and auxiliary views, any of them but a detail broken to shorten
it), one or more sheets, the title block (with a revision table
and general notes), dimensions and annotations (notes, hole callouts, tolerances, surface finish, datums and feature
control frames), and output.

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
- **Title block:** RayCAD's metric template with general notes and zones for a metric document, its inch (ANSI style)
  template for an inch one (see "The title block" below). The part's name as the title and part number, the material
  set on the document, today's date, the scale, "1 of 1", the sheet size and the units.
- **Dimension style:** ISO for a metric document; ASME for an inch one (values such as `.500`, text horizontal, `2X`
  in hole callouts), so the general notes follow ASME too. Change it in the dimension style panel.

Making the drawing is one step on the Edit menu's undo list, like any other change.

## Work on the sheet

- **Pan:** drag with the middle or right mouse button, or hold Space and drag. **Zoom:** the mouse wheel, or + and -.
  **F** fits the sheet in the window.
- **Move a view:** drag it. A projected view stays lined up with the view it was projected from: the side views move
  only left and right, the top and bottom views only up and down. An auxiliary view moves only square to its edge. The arrow keys move the selected view 1 mm (10 mm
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

## Auxiliary views

An auxiliary view shows a slanted face at its true size: it looks square onto a face that another view sees edge on, as
a line. Choose **Auxiliary View** (U):

1. Click the view the slanted face is seen edge on in (a base, projected or auxiliary view).
2. Click the straight edge the face is seen on. RayCAD keeps a reference to that edge of the part, so the view follows
   it when the model changes. Or click two points along the line (they snap like a cutting line's ends): the view then
   keeps that direction whatever the model does.
3. Click where the view goes, on the side of the edge you want it.

The view looks square to the edge, from the side the projection angle puts it on (third angle: the side it is placed
on; first angle: the other side); **Shift+F** (or **Look the other way** in the panel) turns it to look from the other
side. The edge runs across the view from left to right, so the slanted face shows at its true length and width. It is
drawn at its view's scale.

It stays lined up with its view the way an unfolded drawing does: it moves only along the line through its view square
to the edge, so a feature on the face sits on a straight line square to the edge from where it shows on the edge.
Drag it to slide it along that line; move its view and it goes with it. On its view, an arrow beside the edge points
the way the auxiliary view looks, with its letter; under it is its label, `VIEW A`.

When the model changes, the view follows its edge: if the edge turns, the view turns with it (this goes in the same
undo step as the change). If the edge is gone, or is no longer straight, the view keeps the direction it had, is
outlined in the error colour and its panel says why; pick a new edge with the tool to replace it.

## Broken views

A long part fits a sheet at a readable scale when its middle is left out. Choose **Broken View** (K), or **Add a
break** in the selected view's panel:

1. Click the view to break (a base, projected, section or auxiliary view; not a detail).
2. Click where the first break line goes, then the second. Everything between them is left out, and the part beyond
   moves up to 5 mm from the rest. The lines are upright (the view gets shorter across) or level (shorter up and down):
   the tool starts with the view's longer side, and the choice in its panel changes it.

The break lines are thin lines with a zigzag in the middle, a little longer than the view; the panel makes them straight
lines instead, and sets the gap between them. A view can have several breaks, upright and level; ones that overlap act
as one. The part that holds the middle of the view's box stays where it is.

Everything on the view follows the break: its lines, hidden lines, hatching and centre lines (a hole the break leaves
out loses its centre mark), the points you snap to (nothing is offered in the gap; a point past the break is the
model's point there), the marks its sections and details put on it, and its dimensions and annotations. A dimension
across a break measures the model, not the sheet: the bar above, 200 mm long and broken, is still dimensioned `200`,
its dimension line runs across the gap with a small zigzag where it crosses the break, and a DXF DIMENSION entity
carries the factor (DIMLFAC) that gives 200 from its points.

To change a break, select the view: each break line has a square grip in the middle of the view; drag one to move that
line. The panel lists the breaks with their lines' positions (in the view's own coordinates, the model's size) to type,
and a button that deletes each.

## Labels and scale notes

Every view can have a label under it: sections, details and auxiliary views have one by default (`SECTION A-A`,
`DETAIL B`, `VIEW C`), other views do not (switched on, it is the view's name in capitals). In the view's panel:

- **Label under the view** switches it on or off, and the text field under it replaces its words (empty: the
  default).
- **Letter** changes a section's, detail's or auxiliary view's letter; a name that was the default for the old letter
  follows.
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

## The title block

The **title block** button on the drawing's toolbar opens the title block's panel. A double-click on a cell of the
title block on the sheet opens it at that field; a double-click on a row of the revision table opens it at that row.

- **Template:** the layout of the border and title block. The list has RayCAD's own templates and every template
  file in your library folders (see "Make your own template"). **For this sheet only** gives just the sheet shown
  that template; otherwise every sheet uses it. **Read the libraries again** picks up files added or changed since.
- **Fields:** every field the template shows, in its order. Type the text and press Enter or Tab. A field left empty
  fills itself in where RayCAD can (the grey text shows what): the title (the drawing's name), the material (the
  one set on the document, until you type another), the scale, the sheet ("1 of 2"), the size, the units, the
  revision (the newest row of the revision table) and the general notes. Empty a field again to go back to the
  automatic text.
- **Revisions:** **Add revision** adds a row with the next letter (A, B, ... without I, O and Q, or the next number)
  dated today. Each row has its letter, date, who approved it and what changed. The trash button deletes a row.
- **Edit template...:** opens the template editor (see "Edit the template in the window" below).
- **Save the template to a library:** writes the sheet's template, under the name you give, into one of your
  library folders RayCAD can write to (your own library or a shared one) as a file. The button says **Replace in
  library** when a file of that name is there already.

Every change is one undo step named after it: "Edit Title Block Material", "Add Revision B", "Edit Revision B",
"Delete Revision B", "Title Block RayCAD inch (ANSI style)", "Sheet Title Block Shop A3".

The drawing keeps its own copy of its template inside the `.raycad` file, so it looks the same on a PC that does not
have the template file, and a later change to the file does not change it. Choose the template again to take a
changed file.

### Edit the template in the window

**Edit template...** in the title block panel opens the template editor over the sheet: the template on a canvas, drawn
as the sheet draws it (the block, with the notes block and a revision table that sits on it; **Show the whole sheet**
shows the border and its zones too), and its properties on the right. **Done** closes it.

- **Cells:** **Add cell** puts a 30 x 10 mm cell where there is room in the block (make the block taller first to
  make room) and selects it. Click a cell to select it (or choose it in the list). Drag it to move it; drag one of the
  small squares on its corners and sides to resize it. Every edge you drag snaps to the edges of the other cells and
  the block when it comes within a few pixels of one, and otherwise to whole millimetres. With the canvas focused
  (Tab reaches it), the arrow keys move the selected cell 1 mm, Shift+arrows make it 1 mm wider, narrower, taller or
  lower, Delete removes it and Esc clears the selection. **Delete cell** removes it too.
- **The selected cell:** its position and size typed in millimetres, its label and label height, what it shows (a
  field from the list, fixed text, the projection symbol, a logo picture, or nothing), the text height, the
  alignment, a thick outline, and **Wrap the text over lines** with **Shrink down to** (see "Text that wraps" below).
  **A logo picture** (or **Choose logo...**) asks for a PNG or JPEG file; **Remove logo** takes it out.
- **Block and border:** the block's width and height, the border's four margins, zone markers (their size, text
  height and the corner they are counted from).
- **Revision table:** on or off, on the title block (growing up) or in the top-right corner (growing down), its title
  row, row height, text height, the most rows shown, and whether it is drawn with no revisions.
- **General notes:** on or off (switched on, RayCAD's general notes above the block, as wide as it), its position and
  width, text height, line spacing and frame. The lines themselves are edited in the file.
- **Save to a library:** as in the title block panel.

Every change is one undo step named after what changed: "Add Template Cell", "Move Template Cell Title", "Resize
Template Cell Title", "Edit Template Cell Title: Wrap", "Edit Template Cell Logo: Logo", "Edit Template: Block
Height". A change the template cannot take (a label too tall for its cell, say) is refused: the panel says why in red
and nothing changes. The edits go into the drawing's own copy of the template (the sheet's, when it has one of its
own; the other sheets keep theirs), so the template file in the library does not change until you save it there; the
template list then shows the drawing's template as "kept in the drawing".

### Logos

A cell can show a picture instead of text: your company's logo, say. Choose a PNG or JPEG file of at most 512 KB
(a logo is usually far smaller; a larger file is refused saying so). The template keeps the picture itself, so the
drawing (which keeps its own copy of the template) and a template file saved to a library carry it to any PC. The
picture is scaled to fit the cell, 1 mm in from its sides and below its label, keeping its shape, and placed left,
centred or right as the cell's alignment says.

- **On screen and in the PDF** it is drawn as a picture (all else stays lines and text).
- **In a DXF** a picture cannot be inside the file: DXF keeps it as an image that refers to a picture file. RayCAD
  writes the logo as a file beside the DXF, named after it (`bracket-Sheet1.dxf` gets `bracket-Sheet1-image1.png`),
  and the export message says so. Send it with the DXF and keep the two in the same folder: a program that opens the
  DXF without it shows an empty frame or nothing where the logo goes.

SVG pictures are not supported (convert the logo to PNG).

### Text that wraps

A cell with **Wrap the text over lines** (`"wrap": true` in the file) breaks its text over lines to fit the cell's
width (2 mm in from each side): between words, and a word too long for a line between its letters. When the lines
would be taller than the cell (below its label), the text gets smaller in steps of 0.1 mm, down to **Shrink down to**
(`minTextHeight`; without it the text keeps its height). If it still does not fit, the lines that fit are shown, the
last one ending in "…": the text never runs out of its cell. A cell without wrapping draws its text on one line, as
before. The widths are worked out the same way for the screen, the PDF and the DXF.

The general notes wrap too: a line longer than the notes block's width goes on over the next lines, and the block
grows.

### RayCAD's templates

RayCAD's templates were drawn for RayCAD; they are not copies of any other program's or of a published standard sheet.

- **RayCAD metric (ISO style)**, `raycad-metric`: a 180 x 40 mm block in a 10 mm border: company, title, units,
  tolerances, material, part number, revision, the projection symbol, drawn by, date, scale, sheet and size. Once the
  drawing has revisions, a revision table (Rev, Description, Date, Approved) grows up from the top of the block. A
  drawing made before templates existed uses this one and looks as it did.
- **RayCAD metric with notes and zones (ISO style)**, `raycad-metric-notes`: a 20 mm filing margin on the left and
  10 mm elsewhere, zone markers in the margin (numbers along the top and bottom counted from the left, letters down
  the sides), a 180 x 44 mm block (title, drawing number, company, material, revision, size, drawn, checked, approved,
  date, units, scale, sheet and the projection symbol), the general notes in a frame above the block (GENERAL NOTES:,
  then the same notes as the inch template, from the drawing's standard and units) and, once the drawing has
  revisions, the revision table in the top-right corner.
- **RayCAD inch (ANSI style)**, `raycad-ansi`: zone markers in the margin (numbers along the top and bottom counted
  from the right, letters up the sides), a 180 x 48 mm block (company, title, drawing number, material, drawn,
  checked, size, revision, date, approved, scale, sheet, units, projection), the revision table in the top-right
  corner (shown even when empty) and the general notes left of the block:

  ```
  UNLESS OTHERWISE SPECIFIED:
  DIMENSIONS IN INCHES
  TOLERANCES: .XX ±.01, .XXX ±.005, ANGULAR ±0.5°
  BREAK SHARP EDGES
  SURFACE FINISH Ra 125 µin
  DIMENSIONING AND TOLERANCING PER ASME Y14.5
  ```

  The notes follow the drawing's dimension standard and units until you type your own text for a line:

  | Field | ISO | ASME |
  | --- | --- | --- |
  | `unitsNote` | DIMENSIONS IN MM (or INCHES) | the same |
  | `toleranceNote` | TOLERANCES: LINEAR ±0.1, ANGULAR ±0.5° (inches: ±0.005) | TOLERANCES: X.X ±0.2, X.XX ±0.1, ANGULAR ±0.5° (inches: .XX ±.01, .XXX ±.005) |
  | `edgeNote` | BREAK SHARP EDGES | the same |
  | `finishNote` | SURFACE FINISH Ra 3.2 | the same in millimetres; SURFACE FINISH Ra 125 µin in inches |
  | `standardNote` | TOLERANCING PER ISO 8015 | DIMENSIONING AND TOLERANCING PER ASME Y14.5 |

  These are common starting values, not your shop's: check them, and type your own where they differ.

A new drawing of a metric document gets the metric template with notes and zones, of an inch document the inch one.
A drawing made before keeps the template it has (one without a template of its own keeps RayCAD metric), and its
dimension style (ISO unless it was changed).

### Make your own template

A template is a small JSON text file, `<name>.titleblock.json`, in the `titleblocks` folder of a library folder
(RayCAD's built-in library, a shared folder or your own library; [library-sharing.md](library-sharing.md) says where
they are). The quickest start: choose the RayCAD template closest to what you want, **Save the template to a
library** under your shop's name, then open the file in a text editor, change it, and choose it again in the panel.
RayCAD's own are in `resources\library\titleblocks` in the program folder; do not edit those (an update replaces
them), copy them.

A file with the same `id` as one in a lower library replaces it in the list (your own library over the shared ones,
the shared ones over RayCAD's), as library items do.

The format (`schemas/titleblock.schema.json` has it as a JSON Schema). All lengths are millimetres, also for inch
drawings. Cell positions are from the title block's lower-left corner; the block sits in the bottom-right corner of
the border.

```json
{
  "schema": 2,
  "id": "shop-a3",
  "name": "Shop A3",
  "comment": "Anything you like",
  "margins": { "left": 20, "bottom": 10, "right": 10, "top": 10 },
  "zones": { "size": 50, "textHeight": 3.5, "from": "topLeft" },
  "block": {
    "width": 180, "height": 40,
    "cells": [
      { "x": 0, "y": 30, "width": 180, "height": 10, "field": "company", "textHeight": 5, "align": "centre",
        "lineWeight": "thick" },
      { "x": 0, "y": 20, "width": 125, "height": 10, "label": "Title", "field": "title", "textHeight": 5 },
      { "x": 125, "y": 20, "width": 55, "height": 10, "label": "Checked by", "field": "checkedBy", "wrap": true,
        "minTextHeight": 2 },
      { "x": 0, "y": 0, "width": 40, "height": 20, "text": "SHOP COPY", "align": "centre" },
      { "x": 150, "y": 0, "width": 30, "height": 20, "label": "Projection", "projectionSymbol": true }
    ]
  },
  "revisions": {
    "anchor": "aboveTitle", "title": "REVISIONS", "rowHeight": 6, "textHeight": 2.5, "maxRows": 8, "showEmpty": false,
    "columns": [
      { "key": "rev", "title": "Rev", "width": 15 },
      { "key": "description", "title": "Description", "width": 95 },
      { "key": "date", "title": "Date", "width": 30 },
      { "key": "approved", "title": "Approved", "width": 40 }
    ]
  },
  "notes": {
    "x": -110, "y": 0, "width": 105, "textHeight": 2.5, "lineSpacing": 1.6, "frame": true,
    "lines": [
      { "text": "UNLESS OTHERWISE SPECIFIED:" },
      { "field": "toleranceNote" },
      { "text": "MATERIAL: ", "field": "material" }
    ]
  }
}
```

- `schema` is 1, or 2 for a template with a logo or a cell that wraps (RayCAD writes 2 only then, so an older RayCAD
  says the file needs a newer one instead of reading it without them). `id` is the file's name without `.titleblock.json` (letters, digits, `-`, `_` and `.`); `name` is
  what the list shows. `comment` is free text (cells and notes lines may have one too).
- `margins`: the border's distance from each sheet edge (10 each if left out). `zones` (optional): the border divided
  into equal zones about `size` wide and tall, numbered along the top and bottom and lettered (A to Z without I and O)
  up the sides, counted from the `topLeft` or `bottomRight` corner, written in the margin.
- `block`: the title block's `width` and `height` and its `cells`. A cell is `x`, `y`, `width`, `height`, and
  optionally a small `label` at its top left (`labelHeight`, default 1.8), the `field` it shows or fixed `text` (not
  both; `textHeight`, default 3.5; `align` `left`, `centre` or `right`), `lineWeight` `thin` (0.25 mm, the default)
  or `thick` (0.7 mm), or `"projectionSymbol": true` for the first or third angle symbol, or an `image`: a logo, a
  PNG or JPEG file of at most 512 KB written in base64 (the editor writes it for you; see "Logos"). `"wrap": true`
  breaks the text over lines, shrinking it down to `minTextHeight` (at most `textHeight`) when it does not fit (see
  "Text that wraps").
- Fields: `company`, `title`, `partNumber`, `material`, `drawnBy`, `checkedBy`, `approvedBy`, `date`, `revision`,
  `tolerance`, `scale`, `sheet`, `size`, `units`, `projection`, the notes' `unitsNote`, `toleranceNote`, `edgeNote`,
  `finishNote` and `standardNote`, or a name of your own (a letter, then letters, digits, `_`, `.` or `-`): it shows
  in the panel under the cell's label and is filled in there.
- `revisions` (optional): `anchor` `aboveTitle` (on the title block, right edges lined up, growing up, the newest at
  the top) or `topRight` (in the border's top-right corner, growing down, the newest at the bottom); an optional
  `title` row; up to four `columns` (`rev`, `description`, `date`, `approved`, each once) with their header text and
  width; `rowHeight`; `maxRows` (only the newest rows are drawn); `showEmpty` (draw the header with no revisions).
- `notes` (optional): the general notes, its lower-left corner at `x`, `y` from the title block's lower-left corner
  (a negative `x` is left of it), `width`, one line per entry from the top: fixed `text`, or a `field` with optional
  `text` before it (a line whose field is empty is left out). The block grows up as lines are added.

RayCAD reads a template strictly. A file with a mistake (an unknown key such as `"lable"`, a cell outside the block,
a negative width, a field name with a space, an `image` that is not a PNG or JPEG or is larger than 512 KB, a
`minTextHeight` without `wrap`, a newer `schema`) shows as "cannot be used" in the list; choosing it says
what is wrong and where ("cell 3: 'width' must be a number above 0"), and the drawing keeps the template it had.

On PDF and DXF the title block is drawn like the rest of the sheet: cell lines on the THIN layer (thick ones and the
outlines of the block and the revision table on BORDER), all text on TEXT, the projection symbol on VISIBLE and
CENTER, a logo as an image on THIN (in the DXF an IMAGE entity whose picture file is written beside it).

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
  the zoom. Views being made again after a model change offer nothing to snap to until they are ready. In a section
  view (and a detail of one) you can also snap to the cut: its lines (where the cut crosses the part's faces), the
  points where they meet, and the circles a cut through a hole leaves (see "Dimensions on a section" below).
- **Preview:** once a tool has what it needs, the dimension follows the pointer until you click where it goes.
- **Clear placement:** click where the text goes *on the part* (inside the view) and RayCAD finds it a place clear
  of the drawing instead: not over a view, the text of another dimension or annotation, or the title block (with
  its notes and revision table), and on the paper. A horizontal, vertical, aligned, baseline or chain dimension goes
  on the side of the view you clicked nearer (the lower half: below; the right half: right), its line 1.5 baseline
  spacings (10.5 mm in the ISO style) out from the view, its text centred between the extension lines; when that is
  taken, a baseline spacing (7 mm) further out, and so on, so several dimensions of one edge stack neatly. An
  ordinate set does the same square to the axis it measures. A diameter, radius, angle, hole callout, datum, surface
  finish or feature control frame moves out from what it points at through where you clicked (an angle from the
  corner, so it keeps the angle you clicked in) until it is clear. Another view in the way ends that side (a
  dimension never jumps over a view) and the other side is tried; if nothing is clear, the least crowded place is
  taken. The preview shows where it will go. Existing dimensions never move. Click off the part to put the text
  exactly where you click. Notes, centre marks and centre lines are always placed where you put them. (Scripts
  find such a place with `ray::api::drawing::placeText` before adding.)
- **Enter** finishes a set or a note's leaders. **Esc** drops what you have picked; press it again to put the tool
  away. Pressing the tool's key or button again also puts it away. A tool stays in use after each dimension, so you
  can place several.
- **Select** a dimension or annotation with a click (Ctrl or Shift adds to the selection). **Drag** its text to move
  it; the arrow keys move it 1 mm (10 mm with Shift). **Delete** removes the selected ones in one step.
- **Move a dimension's line apart from its text:** a selected horizontal, vertical, aligned, baseline or chain
  dimension has a square grip on its dimension line, a quarter of the way in from the end away from the text. Drag
  it to move the line nearer to or farther from the part (straight across the line only): the extension lines
  follow, and the text rides on the line at the place along it where you put it (it stays centred if you never moved
  it along). One undo step, "Move Line of Dimension 40". The line's distance from the part is then kept with the
  dimension. Dragging the text afterwards slides it along the line, and across the line it takes the line with it
  (the whole dimension moves, as before); a dimension whose line was never dragged works as it always did, its line
  through its text.
- **Edit** in the panel (or double-click it): the value written instead of the measured one (`<>` stands for the
  measured value inside other text), a prefix such as `2X` and a suffix such as `TYP`, the tolerance (symmetric,
  deviation, limits or a fit class such as `H7`: choosing Fit class starts it at `H7`, type yours over it), a note's
  text, a datum's letter, a finish's roughness and process, a frame's fields.
- **Decimals per dimension:** the **Decimals** list in a dimension's panel (also a hole callout's and a feature control
  frame's) gives it its own number of decimal places, 0 to 8, instead of the style's ("Decimals as the style (2)"
  goes back). An angle takes it in degrees. A symmetric or deviation tolerance follows the dimension's places, or
  has its own in **Tolerance decimals** (limits are values, so they follow the dimension's). Zeros follow the
  standard as ever: ISO and millimetres drop trailing zeros (`12.5` with 3 places), ASME in inches keeps them
  (`.5000` with 4 places). Each change is one undo step; a dimension that never had its own keeps the style's.
- **Dimension style:** the toolbar's style button opens the drawing's style: ISO or ASME (switching resets the style
  to that standard's defaults), decimals for lengths and angles, text height and arrow length.
- Values are written in the drawing's units (millimetres, or inches for an inch document). An ordinate set's origin
  (and any point level with it) is written `0` in every style, never `.000` or `0.00`.
- **Prefix and suffix spacing:** a prefix that is a word or a count, such as `2X`, `4x` or `TYP`, and a suffix that
  starts with a letter or digit, such as `TYP`, `REF` or `MAX`, get a space between them and the value when you typed
  none (`2X 40 TYP`); typing the space yourself gives the same, never two. Symbols stay against the value: `R`, `M`,
  `SR`, `Ø` and brackets (`R5`, `SR10`, `(40)`).

Dimensions are tied to the model's edges and vertices, not to the lines on the sheet: when the part changes, they
measure the new part. If an edge they were attached to is gone (the hole was deleted, say), the dimension does not
measure anything else: it turns red, shows `?` instead of a number, and the status line says how many dimensions need
attention. **Show** selects the next one; its panel says why, and offers **Re-attach** (pick its references again;
the rest of it is kept) and **Delete**. On PDF and paper a broken dimension is drawn dashed with its `?`.

A dimension whose edge changed so that RayCAD found only a likely match ("Repaired, not confirmed" in its panel) is
listed in the **reference review** (Ctrl+Shift+R, or Review References in the command palette) with the model's and
the CAM program's references, under "Dimension on Drawing 1, Sheet 1": click the row to see the edge in the 3D view,
**Confirm** to take the match (the dimension measures it again), or **Re-pick** to click the edge or vertex to use
instead. Either is one undo step on the dimension ("Edit Dimension"); the rest of the dimension is kept. Edges that
were split or merged, or are gone, are listed there too.

### Dimensions on a section

A section view can be dimensioned like any other view. Its cut lines (the hatched faces' outlines: where the cutting
plane crosses the part's faces), the points where they meet and the circles of holes the cut goes across can be
picked, and so can the edges beyond the cut that the section shows (an edge the cut shortened is measured as the piece
you see). A cut across a hole along its axis shows the hole's two walls as lines: dimension the hole's width between
them, or the wall's distance from the part's side.

A cut line is not an edge of the model, so RayCAD remembers it by the model face it was cut from (a point: by the
faces around it), and, where the cut crosses one face more than once (a face either side of a hole, a hole's two
walls), by its place among those lines from left to right (then bottom to top) in the view. When the part changes,
the cut is made again and the dimension measures the same line on the new part: a larger hole, a longer block, the
cutting line moved. It breaks (red, `?`) rather than measure another line when the face it was cut from is gone,
split or merged into another (the hole that made the wall was deleted), when RayCAD only found a likely match for that
face (it is then listed in the reference review as the face, and can be confirmed or re-picked there), or when the
cut now crosses that face a different number of times than when you picked it (then which line is which cannot be
told).

### The last value of a broken dimension

When a change breaks a dimension (it measured before the change and does not after it), RayCAD keeps the value the
dimension last showed, with the dimension in the `.raycad` file. This works for every dimension of every drawing in
the document, on every sheet, whether or not a drawing is open, and for changes made by a script too. It happens once
the model has rebuilt after the change (a moment after it, on a worker thread), and it is part of the change itself:
it adds no step to the undo list, so one **Undo** takes back the change and the kept values together, and **Redo**
brings both back. The broken dimension then shows its `?` with the old value under it, in parentheses and struck
through, all in red and dashed, for example `Ø?` over a struck `(Ø8)`. The old value is never drawn as a value: it
is there to say what the dimension said before, not what the part measures now. Its panel says "Last measured value
(out of date): Ø8". PDF and DXF draw it the same way (in DXF on the BROKEN layer, with the line through it).

The kept value goes again, in the same way, when a later change makes the dimension measure again; it also goes when
you re-attach the dimension, or edit it while it measures. A dimension that was already broken before a change keeps
whatever it had. Undo never keeps or clears anything. If you make another change, or undo, before the model has
rebuilt after a change, that change keeps nothing (redoing it keeps its values once the model has rebuilt). Opening a
document changes nothing: a document saved with a kept value opens with it, and a document recovered after a crash
comes back with the same kept values. Documents without drawings are not affected.

Every change is one undo step named after what it changed: "Add Dimension 40", "Move View Front", "Edit Note",
"Sheet Scale 1:2", "Add View Section A-A", "Move Cutting Line A-A", "Add View Auxiliary View C", "Add Break to
Front", "Move Break in Front", "Add Sheet 2".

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
- **Export DXF:** a DXF file holds one sheet. The **DXF** button opens a short menu: **Export DXF...** (with several
  sheets: **The sheet shown** writes that one, **Every sheet, one file each** writes `name-Sheet1.dxf`,
  `name-Sheet2.dxf`, ... next to the name you choose; also **File > Export All Drawing Sheets as DXF**), and **Editable
  dimensions (DIMENSION entities)**, unticked unless you tick it (it stays as you leave it until RayCAD closes). Each
  file is an R2000 DXF of the sheet at full size (millimetres, or inches for an inch drawing), one layer per kind of
  line: VISIBLE, HIDDEN, TANGENT, CENTER, HATCH, CUTTING, THIN, BORDER and TEXT, with the HIDDEN and CENTER line types
  and the line weights set per layer. Text is plain TEXT entities; a diameter sign is written as `%%c`. Dimensions and
  annotations are on the DIMENSION layer (broken ones on BROKEN).
  - By default (unticked) every dimension is written as plain lines, arrowheads (SOLIDs) and text, exactly as the
    sheet draws it. This is what to send to a customer: it looks the same in every program that opens it, including
    laser and plotter software that does not handle dimension entities.
  - **Editable dimensions (DIMENSION entities)**, when ticked: RayCAD's DIMENSION output has not been checked in other
    CAD programs yet, so another program may redraw these dimensions differently or refuse the file; check the file in
    the program that will open it before sending it out. Each length, diameter, radius, angle and ordinate value is a
    DXF DIMENSION entity that other CAD programs can recognise as a dimension and edit: horizontal and vertical ones (and
    a diameter seen edge on) are rotated linear dimensions, the others aligned, diameter, radius, two-line angular and
    ordinate dimensions; a baseline or chain set and an ordinate list give one per value. Each carries the lines,
    arrowheads and text RayCAD draws (in its own block), so a program that shows the block shows what RayCAD draws,
    and its measuring points, so a program that rebuilds it should measure the same value. Its text follows the dimension style `RAYCAD-ISO` or
    `RAYCAD-ASME` written into the file from the drawing's (text height, arrows, extension lines, decimals, text
    above or in the line, horizontal text, the zero rules), with a dimension's own decimals and tolerances
    (symmetric, deviation, limits) kept with it; a prefix, suffix, fit class or value you typed is kept as its text
    (`2X <> TYP`, where `<>` is the measured value). A view drawn at another scale than 1:1 still gives the model's
    size. Notes, hole callouts, datums, feature control frames, surface finish symbols, centre marks and lines, and
    broken dimensions stay plain lines and text.
- **Print:** RayCAD writes the PDF to a temporary file and opens it in your PDF viewer; print from there.

## What is not there yet

- A separate line grip on diameter, radius, angle and ordinate dimensions.
- A break that steps (a break along a line that is not square to the view), and breaks shown on the views lined up
  with a broken one (break each view on its own).
- A section or detail on another sheet than the view it was taken from.
- The template editor does not edit the general notes' lines or the revision table's columns (edit the file), and
  it has no copy and paste of cells.
- SVG logos (use PNG or JPEG).
