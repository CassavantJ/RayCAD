# Copy, paste, duplicate and sort operations

## Copy, cut, paste and duplicate

Select operations (or a setup) in the CAM tree, then:

| Command | Key | Where |
| --- | --- | --- |
| Copy | Ctrl+C | The CAM tree's right-click menu, **Edit**, **CAM** |
| Cut | Ctrl+X | The same |
| Paste | Ctrl+V | The same |
| Duplicate | Ctrl+D | The same |

The keys work while the CAM tree has the focus. Click an operation, then Ctrl+click or Shift+click to select several.

- **Paste** puts the copies after the selected operation, or at the end of the selected setup. A copy keeps everything:
  type, parameters, tool, feeds, heights and picked geometry. If its name is taken it gets a number: `Pocket (2)`.
- **Duplicate** is copy and paste in one step, straight after the original.
- **A setup** copies with all its operations.
- **Into another document:** copies carry the tools, holders, machine and material they use, so you can paste them
  into another open document. Their picked faces and edges belong to the other part, so pick the geometry again; the
  CAM tree marks each operation whose references need it.
- Each paste, cut or duplicate is one step on the undo list.
- The new toolpaths are not generated for you. The copies show as needing generation, as any new operation does.

The usual use is "the same again with one change": duplicate the roughing pass, then change the tool, the stock to
leave or the depth.

## Sort by tool

**Sort Operations by Tool** (the setup's right-click menu, or the **CAM** menu) reorders a setup's operations so it
changes tools as few times as it can, without changing the result. It never swaps two operations when:

- either works the whole part (facing, the 3D operations, or an operation with nothing picked on the model or in a
  sketch);
- both are hole operations: spot drill before drill before tap, ream or bore;
- they work the same face, edge or hole;
- the later one takes its rest material from the operations before it (rest machining "Earlier operations");
- the earlier one roughs (adaptive, pocket, slot) and the later one does not;
- the later one is a chamfer (walls are cut before their edges are chamfered);
- they use the same tool number.

Otherwise it keeps the loaded tool while another operation can use it. When the order already has the fewest changes
it can find, it leaves the order as it is.

The sort is one undo step. When it would save changes, the CAM tree shows a warning on the setup, for example "Sorting
by tool would save 3 tool changes, about 0:00:30", with the time taken from the machine's tool-change time and the
number of parts. The setup sheet shows the same note.

### Points to watch

- The rules above keep the order machining needs, as far as RayCAD can tell from the operations. They do not know your
  reasons. If two operations must stay in order for something RayCAD cannot see (a part that moves, a clamp you will
  shift), check the order after sorting, or use **Move Up** and **Move Down**.
- Repeated or mirrored operations (`repeat-and-mirror.md`) sort as one operation: the copies stay together.
- Operations on sketch curves (`sketch-curves.md`) work only their curves: two of them stay in order when they name
  the same curve or point.
