# Fillets and chamfers

**Fillet…** (Shift+G) rounds edges; **Chamfer…** (Shift+B) bevels them. Both are in the Model menu.

## Picking the edges

Click edges in the view (Shift adds, Ctrl toggles). Edges selected before the panel opened are taken too. The fillet
also rounds the edges that run on smoothly from a picked one (a tangent chain): picking one edge of a rounded slot
rounds the whole outline, and a warning lists the extra edges.

When you edit a fillet, the model as it was before the fillet is shown with the fillet's own edges picked: Ctrl-click
takes one off, Shift-click adds one.

## Fillet

- **Radius**: the fillet radius.
- **End radius**: leave it empty for a constant radius. With an end radius the fillet is variable: it runs linearly
  from **Radius** at the start of each picked edge's run to **End radius** at its end.
- **Round**:
  - **Picked edges**: the edges you click.
  - **Edges between faces**: click a face, then Shift-click the faces it meets. Every edge between the first face and
    the others is rounded, as the faces are when the model is rebuilt, so an edge added between them later is rounded
    too. Faces that share no edge are refused with a message.

A radius too large for the edges it rounds is refused by the geometry kernel with a message; the model is left as it
was.

## Chamfer

**Distance**: the same distance back along both faces from each picked edge.

## When the model changes

A fillet's edges and faces are found again at every rebuild. If an edge was split by an earlier change, the fillet
rounds all of its pieces; if it is gone, the fillet fails with a message and the edge must be picked again. The
fillet's own faces keep their names when the model before it changes without changing them. When a change alters a
fillet face's shape (a variable fillet's edge made longer changes how its radius runs), RayCAD says it cannot tell the
new face is the same one rather than guessing.

What has been checked: a 1 to 3 mm variable fillet along a 40 mm edge against the closed-form volume, a face fillet of
a block's top against its front and back, and the message for faces that share no edge, in the project's tests.
