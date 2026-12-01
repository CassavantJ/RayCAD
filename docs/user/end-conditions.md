# How far an extrude or a revolve goes

An extrude moves the regions of a sketch straight out of its plane; a revolve turns them about an axis. The **End**
choice in their panels says where they stop. This page lists the choices and the rules RayCAD applies to them.

## Extrude

| End | What you give | Where it stops |
|-|-|-|
| Distance | **Distance** | That far from the sketch |
| Through all | nothing | Through the whole body it cuts, joins or intersects, worked out again at every rebuild, so it still goes through after the body grows |
| Up to face | a face, picked in the view | At the face: a planar face, or a cylindrical one, its surface extended past its edges |
| Offset from face | a face and **Offset** | The offset short of the face (a negative offset goes past it) |
| Up to vertex | a vertex, picked in the view | At the plane through the vertex square to the extrude |
| Up to next | nothing | Cut: where the body's material it first meets ends. Join: where it first meets the body |

Other choices of the Extrude panel:

- **Reverse direction** extrudes the other way from the sketch.
- **Symmetric** (with Distance) puts half the distance on each side of the sketch; **Both sides** (with Through all)
  goes through the whole body on both sides.
- **Other side** (with Distance) gives a second distance on the other side of the sketch: one extrude in two
  directions.
- **Draft** tapers the sides by an angle.
- **Operation**: a **New body**, or **Join**, **Cut** or **Intersect** with the body chosen under **Body**.

The picked face or vertex shows under **Ends at** in the panel ("A face", "A vertex"); click another to change it.

### Up to face

- A **planar face square to the extrude** ends it at a fixed length.
- A **planar face at an angle** ends it on that plane: each part of the profile goes as far as the plane is above it.
- A **cylindrical face** ends it on the cylinder: each line of the extrude stops where it meets the cylinder. The
  profile may lie outside the cylinder (the extrude stops on the near side) or inside it (it stops where it reaches
  the wall). **Offset from face** with a cylinder stops on a cylinder that much larger (from outside) or smaller (from
  inside).
- The face's surface is extended past the face's own edges, so a narrow face still stops a wide profile, as long as
  its surface lies across every part of the profile.

Refused with a message: a face that runs along the extrude direction (it cannot stop it), a face that crosses the
profile or lies behind the sketch, a cylinder that does not stop every line of the extrude (a profile wider than the
cylinder), and any face that is neither planar nor cylindrical.

### Up to next

Up to next needs a body to work on, so it does not go with **New body**.

- **Cut**: the extrude goes through the first run of material it meets on that side of the sketch and stops where that
  run ends. The end follows the shape of the material exactly: if the run ends on a curved face, the cut ends on that
  face, and material that starts again further on is left alone.
- **Join**: the new material fills the space from the sketch to where it first meets the body, and ends exactly on the
  body's faces there. If part of the profile meets nothing on that side, the extrude fails with "up to next found
  nothing in the way to stop at".

Up to next is worked out again at every rebuild from the body as it is just before the extrude.

## Revolve

| End | What you give | Where it stops |
|-|-|-|
| Angle | **Angle** (one full turn when empty) | After that angle |
| Up to face | a face, picked in the view | Where the turning profile reaches the face |

**Mid-plane** turns half the angle each way from the sketch. **Reverse direction** turns the other way.

For **Up to face**:

- A **planar face that holds the revolve's axis** stops the turn at that face's angle.
- **Any other planar face**, or a **cylindrical face**, stops each part of the profile where it meets the face's
  surface (extended past the face's edges). The face must stop the whole profile within one turn; one that leaves part
  of the profile turning freely is refused ("the face does not stop the whole profile within a turn"), and so is one
  whose surface crosses the profile.

## When the model changes

The face, vertex or body an end condition uses is found again at every rebuild. If an earlier change removes it, the
feature fails with a message; pick it again. The faces an end condition makes keep their names through edits that
move them (a slope made steeper, a cylinder made larger, a profile made wider), so fillets, holes and sketches placed
on them follow.

What has been checked: each end condition is built in the project's tests against a closed-form volume (an extrude to
a slope against its mean height, to a cylinder against the integral under the arc, a revolve to a plane and to a
cylinder against the integral of the angle each radius turns), and the faces they make are followed through an
upstream edit.
