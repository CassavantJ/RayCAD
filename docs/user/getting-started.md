# Getting started: from a STEP file to G-code

This walks through one job from start to finish: open a part, set it up on the machine, drill its holes and post the
program. It takes about fifteen minutes the first time. Every step and every picture here comes from RayCAD's own
end-to-end test of this workflow, which clicks through the same window (`docs/user/screenshots/make_screenshots.py`
makes the pictures again from it).

> **Before you cut anything.** No RayCAD post-processor has been run on a real machine control yet, and none of the
> machine definitions that come with RayCAD has been checked against a real machine. Treat every program RayCAD writes
> as unproven. Prove it on the machine before cutting metal:
>
> 1. **Air cut:** raise the work offset, or run with no tool, and run the program above the part. Watch every move.
> 2. **Single block** through the first tool, with your hand on feed hold. Check the work offset, the tool length
>    offset and every tool change.
> 3. **First article in soft material** (wax, foam or plastic).
> 4. Then metal.
>
> The post dialog says the same every time you post with a post that has not been proven (step 6).

## What you need

- RayCAD installed (the installer or the portable zip; no administrator rights are needed for either).
- A STEP or IGES file of the part. The pictures use a plate with six through holes of 6.6 mm. In the RayCAD source
  it is `tests/corpus/files/raycad-synthetic/plate_thru_holes_1.stp`; any part with holes will do.

## 1. Open the part

![The start screen](images/00-start.png)

Start RayCAD. On the start screen choose **Open…** and pick the STEP file, or drop the file anywhere on the window.
**File > Open…** does the same later.

![The plate, opened](images/01-imported.png)

The part opens as a new document. The **Model** panel on the left lists the import and the body; the status line at
the bottom says what was read and in which unit. A STEP file that declares millimetres opens as a millimetre document
(here: "millimetres, the unit plate_thru_holes_1.stp declares"). A new, empty document starts in inches unless you
change **Units** in **Settings** (General).

Turn the view with the cube at the top right, or **Fit**, **Iso** and **Persp** under it.

The small X (red), Y (green) and Z (blue) axes with a dot are the model origin, 0, 0, 0. **View > Model Origin**
shows or hides it; RayCAD remembers the choice, separately for the CAM workspace, where it starts hidden because the
setup's WCS is the origin that matters there. In a sketch, the sketch's own origin is drawn with its X and Y axes:
start a line or a shape on it, or dimension from it, and that geometry is tied to the origin. **View > Sketch Grid**
(or the grid button on the sketch toolbar) shows a grid behind the sketch; its spacing follows the zoom. **View > Snap
to Grid** (the button beside it) sends points to the grid's crossings when nothing else is snapped to; hold **Alt**
not to snap. A DXF drawing opens as a sketch on the XY plane (File > Open or Import), or goes into the sketch being
edited (Model > Import DXF); **Model > Export DXF** writes the sketch being edited, or the one selected in the tree.
The sketch toolbar's **Polygon** draws a regular polygon from its centre; **Mirror**, **Linear Pattern** and
**Circular Pattern** copy the selection and keep the copies tied to it (a pattern's spacing or step angle is a
dimension you can change later, and a circular pattern of points is one bolt circle for the Hole feature).
**Project** brings model edges, faces (by their edges) or vertices into the sketch: Alt+click them in the view, then
Apply. The projected lines, arcs and circles follow the model when it changes; if an edge is gone, the sketch reports
it and Model > Review References shows it. The sketch toolbar also has an **Ellipse** (centre, end of the major axis,
minor radius; it goes to and from DXF as an ellipse; trimming it leaves an elliptical arc, which extends too), a sketch **Chamfer**, centre-point and arc **Slots**, and
**Text** in a system font (written as fixed lines and curves).

Every command is in the menus at the top left (**File**, **Edit**, **View**, the workspace's own menu and **Help**;
**Alt** with the underlined letter opens one) and in the command palette (**Ctrl+K**, or **Search commands**).

## 2. Go to the CAM workspace

![The CAM workspace with no setup yet](images/02-cam-workspace.png)

Choose **CAM** at the top of the window. The CAM panel replaces the Model panel. A document has no setup yet; choose
**New setup**.

## 3. Make a setup: how the part sits on the machine

![The setup panel](images/03-setup-panel.png)

The setup panel opens beside the view. Work through it from the top:

1. **Z face:** click the top face of the part in the view. Z points out of that face. **Flip Z** turns it round.
2. **Origin:** click one of the round markers on the stock in the view (its corners and centres), or choose it in
   **Origin**. The axes show where X, Y and Z will point.
3. **Stock:** **Box** around the part, with **Offset X**, **Y** and **Z** to add material on each side.
4. **Work offset** (G54 here) and **Program** number.
5. **Machine:** choose your machine. Its usual post is chosen with it in **Post**; change it if you need another.
6. **Material:** the stock material. The feeds and speeds are calculated from it.

The line at the bottom of the panel says what is still missing; when it says "Ready: OK adds the setup", choose
**OK**.

![The setup added](images/04-setup-added.png)

The setup is in the CAM tree with its work offset and machine, and the view shows the work offset's axes on the part.

## 4. Add a drilling operation

Point at the setup in the CAM tree. Buttons appear at the right end of its row; the **+** button is "New operation in
this setup" (or press **Shift+O**).

![The operation panel](images/05-operation-panel.png)

1. **Type:** **Drilling**. The other types today are Facing, 2D contour, 2D pocket, 2D adaptive roughing, Slot,
   Chamfer, Engraving and Thread milling; this guide uses drilling.
2. **Tool:** type in **Search tools** (for example "6 mm HSS"), or choose **Library** to open the whole tool library,
   and pick a tool. Only tools of the types the operation calls for are listed unless you tick **Show every tool**.

![The tool library](images/06-tool-library.png)

   In the tool library, select a tool and choose **Use this tool**; **Esc** closes the library and leaves the
   operation panel as it was. The built-in library is read-only; your own tools go in **My library**.

3. **Geometry:** click any face of each hole to drill. Each hole joins the list with its size and position, and is
   marked in the view; the count shows at the top of the panel. The **×** on a row takes that hole out again.

![Three holes picked](images/07-holes-picked.png)

4. **Heights:** **Clearance** is measured from the highest hole top, **Retract** and **Top** from each hole's top.
5. **Parameters:** the **Cycle** (here **Drill**), where the depth comes from (**The hole**) and how far the drill
   breaks through.
6. **Feeds and speeds:** the material comes from the setup. RayCAD shows the calculated spindle speed, feed, chip load,
   surface speed and power. Choose **Use calculated**, or type your own **Spindle speed** and **Cut feed**. Check them
   against the tool maker's figures and your machine: the panel says when it could not check a value against the
   machine (here, the machine's minimum spindle speed is not known).

![Feeds and speeds](images/08-feeds-and-speeds.png)

The view shows the toolpath before you commit it. When the bottom line says "Ready: OK adds the operation", choose
**OK**.

![The operation, up to date](images/09-up-to-date.png)

The operation is in the tree under its setup, marked **Up to date**, and the setup shows the estimated cycle time
("est."). The toolpath stays drawn on the part.

## 5. Post the program

Point at the setup again and choose its post button, "Post this setup" (or press **Ctrl+P**).

![The post dialog](images/10-post-dialog.png)

The dialog shows:

- the machine, the estimated cycle time and what it assumed;
- the post and the unit it writes ("haas-ngc, writing millimetres (G21)");
- the notice that this post has not been proven on a real machine (see the top of this page);
- **Post processor**, **Program number**, **Program comment** and **Units**;
- **Folder:** where the program is written. Choose it with **Browse…** the first time; RayCAD remembers it for the
  setup.
- **File name:** a pattern. `{doc}_{setup}` gives `plate_thru_holes_1_Setup_1.nc` here; the fields you can use are
  listed under it.

Choose **Post**. RayCAD writes the file and can show it: choose **Show G-code**.

![The G-code viewer](images/11-gcode-viewer.png)

In the G-code viewer, a line you click is highlighted on the toolpath in the view, and a move you click in the view
selects its line. Read the program through before it goes to the machine.

**Setup sheet…** in the same dialog (or **Ctrl+Shift+P** on the setup) makes the sheet for the operator.

## 6. When something changes

If you change an operation, its tool or the part, the operation is marked **Stale** and posting is blocked until its
toolpath is generated again. The post dialog names each operation that blocks it and why, with a **Generate** button for
each and **Generate all**.

![Posting blocked by a stale operation](images/12-post-blocked.png)

To leave part of a toolpath out (a pass you do not want, or everything in an area), right-click the operation in the
CAM tree and choose **Edit Toolpath…**. In the trim panel, the pass under the pointer is highlighted: click it to remove
it (again to keep it), or drag a box to remove every cut inside it at every depth (from the **Top** view the box is the
area drawn). **Apply** stores the edits with the operation and generates its toolpath again; the links around what was
removed are made again, and a piece the tool cannot enter safely is left out with a warning on the operation. The
edits stay with the operation when it is generated again after a change, and are reported when a pass they named is no
longer there. The tree marks a trimmed operation; **Clear Toolpath Edits** in the same menu gives the whole toolpath
back. (This part is checked by `tests/ui/cam/trim_test.cpp`, not by the flow test below.)

## 7. Save

**File > Save** writes a `.raycad` file with the part, the setups, the operations and the tools they use (copied into
the document from the library). RayCAD remembers the post dialog's settings for each setup on this computer. Toolpaths
are not saved in the file: when you open the document in a later session the operations say **Not
generated** until you generate them again, and posting is blocked until you do. See `files-and-recovery.md` for what
the file holds and what happens after a crash.

## Next

- `post-editing.md`: changing a post-processor for your control, and recording that it has been proven.
- `library-sharing.md`: tools, holders, machines and posts in a shared folder for the whole shop.
- `files-and-recovery.md`: the `.raycad` file, locking, and getting work back after a crash.

## How this page was checked

Every step above is a step of the end-to-end test `tests/ui/cam/flow_test.cpp` ("M2 in one window"), which runs it in
the real window and checks the result (the setup's machine, material and post; the holes picked; the calculated feeds;
the posted file's name, unit and drilling cycle; the blocked post after an edit; the reopened document). The pictures
are that test's own, taken by `screenshots/make_screenshots.py`. The labels quoted come from the pictures and from the
app's QML. Not checked: how long the steps take a new user (the fifteen minutes is an estimate), and opening a file
through the Windows file dialog (the test opens the file directly).
