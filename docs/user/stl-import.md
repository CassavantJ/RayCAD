# STL meshes

STL files hold a model as flat triangles, with no units and no exact geometry. RayCAD imports them as reference
bodies: something to measure, place and machine around or from, not something to model on.

## Importing

File menu, Import… (or Open, or dropping the file on the window) takes **STL** files, ASCII or binary. An STL file
does not say what unit its numbers are in, so RayCAD asks: **Millimetres** or **Inches**. The unit is kept with the
import, so the file is read the same way if it has to be read again. Opened on its own, the new document takes that
unit.

The mesh becomes one body:

- Triangles that share corners are joined, and triangles a writer turned the wrong way round are turned back, so a
  closed mesh becomes a **solid**. An open mesh (with gaps or loose edges) is kept as surfaces, with a warning.
- In a mesh of up to 20,000 triangles, flat areas made of several triangles are merged into one face, so a meshed
  block has six faces. Larger meshes keep one face per triangle.
- Meshes of more than 100,000 triangles import with a warning (they are slow to show and to machine). More than
  2,000,000 triangles are refused; reduce the mesh in a mesh tool first.
- A file with several pieces becomes one body of several solids.

## What you can do with it

- **Move Body** moves it into place. Moving a large mesh is fast: a body of more than 20,000 faces is checked by its
  structure and by where every corner lands rather than by the full geometry check, which took over a minute on a
  100,000-triangle mesh (measured in a debug build; the move itself now takes a fraction of that).
- **Measure** it and **snap** to its corners.
- Use it as the **stock** of a CAM setup, if it is a closed solid. An open mesh cannot be stock.

A mesh is not editable geometry: a fillet, hole, extrude, pattern or direct edit that would change it is refused with
"'*name*' is an STL mesh: a reference, not editable geometry. It can be moved (Move Body), measured and used as
stock." This holds however the feature is added, from a panel or by a script through `feature.add` or `feature.edit`.

## Exporting

File menu, Export STL… writes the document's bodies as a binary STL in millimetres; see
[Files, saving and crash recovery](files-and-recovery.md), "Exporting".

What has been checked: ASCII and binary files, millimetres and inches, wrongly turned triangles, open meshes, a
103,680-triangle mesh imported and moved, the refusals, and save and reopen, in the project's tests. Meshes from many
different writers have not been tried.
