# Reference geometry: datum planes, axes and points

Datum planes, datum axes and datum points are construction geometry: they hold no material, but sketches and
features can be placed on them or measured from them. They are features in the model tree like any other, so they
move when the model they are made from changes. All three are in the Model menu under **Reference Geometry**.

## Datum planes

Model menu, Reference Geometry, **Datum Plane…** (Shift+D). The **Plane** choice says how the plane is made:

| Plane | What you give | The plane |
|-|-|-|
| Offset from a plane | **Base**: the XY, YZ or XZ plane, another datum plane, or a planar face picked in the view; **Offset** | The base moved along its normal by the offset |
| At an angle about an axis | **Base**, **Axis** (a model axis, a datum axis, or an edge picked in the view), **Angle** | The base turned about the axis; it holds the axis |
| Through three points | Three vertices or datum points, picked in the view | The plane through them; X runs from the first point to the second |
| Between two planes | **Base** and **Second plane** | Half way between two parallel planes; between two that are not parallel, the plane that halves the angle between them |
| Tangent to a cylinder | **Base** and a cylindrical face picked in the view | Touching the cylinder, parallel to the base, on the side the base's normal points to |

Every mode also takes an **Offset** (the plane is moved that far along its normal at the end) and **Flip the normal**.
**Tangent to a cylinder** with Flip touches the cylinder on the other side.

To sketch on a datum plane, start a new sketch and click the datum plane in the view, or choose it in the plane list.

## Datum axes

Model menu, Reference Geometry, **Datum Axis…**. The **Axis** choice:

- **Along an edge**: a straight edge (from its start to its end), or a round edge (its axis, through its centre).
- **Axis of a cylinder**: the axis of a cylindrical or conical face.
- **Through two points**: two vertices or datum points picked in the view.
- **Where two planes meet**: **First plane** and **Second plane** (principal planes, datum planes or planar faces).
  Planes that are parallel have no line in common, and the feature fails with a message.

**Reverse the axis** turns its direction round. The direction matters to a linear pattern (which way the copies go)
and a circular pattern (which way it turns).

## Datum points

Model menu, Reference Geometry, **Datum Point…**. The **Point** choice: **At a vertex**, **At coordinates** (X, Y and
Z, as numbers or expressions of parameters), **Centre of a round edge**, or **Middle of an edge**.

## Where they are used

- **Sketches** go on datum planes.
- **Mirror** and **Split Body** take a datum plane as their plane, and **Draft** as its neutral plane.
- **Linear Pattern** takes a datum axis as its direction, and **Circular Pattern** as its axis. **Datum Plane** in the
  "At an angle" mode takes a datum axis as its axis.
- **Datum Plane** "Through three points" and **Datum Axis** "Through two points" take datum points as well as
  vertices.

Wherever a panel asks for an axis, the datum axes are in its list. You can also click a datum axis in the view: while
such a panel is open the datum axes are drawn thicker in the accent colour, and a click within a few pixels of one
makes it the panel's axis or direction. In the same way, while a panel asks for points, a click on a datum point picks
it and a second click unpicks it; the pick line of the panel counts them ("2 datum points"). Datum planes are picked
by clicking inside their frame while a plane is asked for (a new sketch, or the Datum Plane panel's base).

## Seeing them

Datum planes are drawn as a square frame around the model, datum axes as a dashed line across it, datum points as a
small cross. The eye beside a datum in the model tree hides it and shows it again; a hidden datum still works. A datum
after the rollback bar is not built and not drawn.

## When what a datum was made from changes

A datum is made from what its references pick at the time it is rebuilt: an edge, a face or a vertex of the model as
it is at that point in the history. If an earlier change splits the picked element, the datum uses its first piece.
If the element is gone, or RayCAD can only guess which element it has become, the datum fails with a message naming
what was picked, and the features that use the datum fail with it. Pick the element again (edit the datum), or
confirm the guess in the reference review.

What has been checked: each mode is built in the project's tests and checked through a feature that uses it (a body
split by the plane, a circular pattern about the axis, an axis through two datum points); picking a datum axis and
datum points by clicking them is covered by a test of the window. Datums in large models have not been timed.
