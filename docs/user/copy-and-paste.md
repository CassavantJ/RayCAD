# Copy and paste, within a document and between documents

RayCAD copies three kinds of things: sketch geometry, model features, and CAM operations and setups. Each has its own
clipboard, shared by every document open in this RayCAD window, so you can copy in one document and paste in another
(see [Several documents open](document-tabs.md)). This page describes the program as it is today.

The clipboards are RayCAD's own. What you copy does not go to the Windows clipboard, cannot be pasted into another
program, and is gone when RayCAD closes.

## Sketch geometry

In a sketch, select lines, arcs, circles, points or other curves, then press **Ctrl+C** (Copy Sketch Entities). The
copy takes the selected geometry, the points it is made from, and the constraints and dimensions among the copied
pieces. Constraints to geometry that was not copied are left behind.

Open the sketch to paste into, in this document or another one, and press **Ctrl+V** (Paste Sketch Entities):

- **Into the same sketch:** the copy lands 10 mm along X and Y from the original, so you can see it. Constraints that
  tied the original to the sketch origin are not copied, because they would pull the copy back onto the original.
- **Into another sketch:** the copy lands at the same sketch coordinates, with its constraints to the origin kept.

The pasted geometry is selected, ready to drag or dimension. Undo (**Ctrl+Z**) removes the whole paste.

## Features

Select a feature in the model tree, then choose **Edit > Copy Feature**. The copy takes the feature and the earlier
features it is made from: an extrude is copied with its sketch, for example.

Show the document to paste into and choose **Edit > Paste Feature**. The features are added at the end of that
document's history, with new ids, and rebuilt there.

Which body the pasted features work on:

- A feature that makes a new body makes a new body in this document too.
- A feature that cuts or joins a body that this document has (the same document you copied from, for example) works
  on that body.
- A feature that cuts or joins a body this document does not have works on this document's body instead. When the
  document has only one part body, that one is used. When it has more, a small panel asks **which body** to cut or
  join: pick it and choose **Paste**, or **Cancel** to paste nothing.
- When the document has no body at all, the paste is refused with a message: copy the sketch alone, paste it, and make
  the feature here.

References to faces and edges are copied as they are. In another document they may not be found (a fillet's edges, a
sketch placed on a face): the feature then shows that a reference needs picking again, and Model > Review References
lists it.

## CAM operations and setups

In the CAM tree, **Ctrl+C** copies the selected operations, or the selected setup with its operations; **Ctrl+V**
pastes copied operations after the selected operation or into the selected setup, and a copied setup after the
selected one. The same commands are in the Edit menu and the CAM menu (Copy Operations or Setup, Paste Operations or
Setup). This clipboard is also shared by every open document. Cut, duplicate and sorting by tool are in
[Copy, paste and sort in the CAM tree](copy-paste-and-sort.md).
