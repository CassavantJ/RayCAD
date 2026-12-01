# Several documents open: the tabs

RayCAD can have more than one document open at once. This page says how they are shown, how to move between them and
what each one remembers. It describes the program as it is today.

## Opening another document

**File > New Document** and **File > Open** add a document; the documents already open stay open. A document
recovered after a crash opens beside the others in the same way (see [Files and crash recovery](files-and-recovery.md)).

While more than one document is open, a row of tabs runs under the top bar, one tab per document. The tab of the
document shown is highlighted. A dot after the name (`bracket •`) means the document has changes that are not saved.
Hover a tab to see the file's full path. When there are more tabs than fit, the row scrolls sideways.

With one document open, the row is hidden and the window looks as it did before.

## Moving between documents

- Click a tab.
- **Ctrl+Tab** shows the next document, **Ctrl+Shift+Tab** the previous one (also **File > Next Document** and
  **File > Previous Document**, and in the command palette).

Each document keeps, while it is not shown:

- the view: the camera's position and zoom;
- the selection;
- the row selected in the model tree and in the CAM tree;
- the measurements pinned in the view.

They come back as they were when you return to its tab.

## When you cannot switch

A tool that is working on the document shown keeps that document in front until you finish or cancel it. Clicking
another tab then shows a message such as "Finish or close the sketch first: it works on the document shown", and the
document stays as it is. This applies to:

- an open sketch, or a new sketch waiting for its plane;
- a feature panel (Extrude, Fillet and the others) and direct edits;
- the CAM setup, operation, post and setup sheet panels, and the fixtures panel;
- a simulation while it runs;
- Replace Import.

Finish the tool (OK, Apply or Finish Sketch) or cancel it (Esc), then switch.

## Closing a document

The cross on a tab closes that document. **File > Close** closes the document shown. Either one asks first when the
document has unsaved changes: save it, discard the changes, or cancel. When the last tab but one is closed, the tab row
goes away.

## Copying between documents

Sketch geometry, features, and CAM operations and setups can be copied in one document and pasted into another. See
[Copy and paste](copy-and-paste.md).
