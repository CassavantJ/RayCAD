# 3D roughing and finishing

For parts that are not all flat floors and vertical walls: fillets, drafted walls, domes, ball-ended floors, moulds.
RayCAD has one 3D roughing operation and five 3D finishing operations. All are 3-axis: the tool stays along Z.

**Not run on a machine yet**, like every RayCAD program. Simulate the setup and check the colour map
(`colour-map.md`) before you cut.

## Choosing an operation

| Operation | Use it for | Tools |
| --- | --- | --- |
| **3D adaptive roughing** | Taking the bulk of the stock off round a 3D part, level by level, with a steady load | Flat, bull nose, ball |
| **3D parallel finishing** | Shallow and gently curved areas: straight passes one stepover apart | Ball, bull nose, flat |
| **3D waterline finishing** | Steep walls: closed contours at Z levels | Ball, bull nose, flat |
| **3D scallop finishing** | Mixed shallow and steep areas: passes a constant distance apart along the surface, so the finish is even | Ball, bull nose, flat |
| **3D pencil finishing** | Inside corners and small fillets that the other passes leave | Ball, bull nose |
| **3D flat-area finishing** | Only the flat faces looking up, each at its own height | Flat, bull nose |

A usual order: 3D adaptive roughing, then waterline on the steep walls and parallel (or scallop) on the shallow areas,
then pencil in the corners and flat-area on the flat faces.

## What they share

- **Geometry:** picking faces is optional. With faces picked, the tool stays within their outline seen from above
  (grown by the **Boundary offset**). With none, it covers the whole part.
- **Stock to leave:** a **Radial** and an **Axial** stock to leave, so a finish pass can follow a semi-finish pass.
- **Tolerance** and **Sample step:** how closely the passes follow the surface. Smaller is more accurate and makes a
  longer program.
- **Every point is checked** against the part with the tool's true shape (flat, bull nose or ball). No move cuts below
  the surface plus the stock to leave.
- **The shank and holder** are checked along every move. Where they would touch the part, that stretch is left uncut
  and a warning says so: a longer tool or a different holder will reach it.
- **Fixtures** are avoided like the part.
- **Links** between passes stay down only where the whole link is proven clear. Otherwise the tool retracts. Rapids
  are only at or above the top of the stock.
- **Leads** (finishing operations): **None**, **Horizontal arc**, **Line** or **Vertical arc**, with a **Lead radius**.
  A lead that cannot be proven clear is left out, and that pass end keeps its straight feed down.

## Each operation

- **3D adaptive roughing:** cuts levels from the top of the stock down to the lowest picked face (or the part's bottom)
  every **Stepdown**, plus a level on each flat face it can reach. Each level is cleared with the 2D adaptive's
  constant-load passes, keeping the stock to leave from everything of the part above the level, overhangs included.
  **Load (stepover)**, **Feed where the load rises**, and helix or ramp **Entry** as for 2D adaptive. **Rest
  machining** "Earlier operations" roughs only what the operations before it leave (`rest-machining.md`).
- **3D parallel finishing:** straight passes at the **Pass angle**, **Zigzag** or **One way**, with an optional **Cross
  pass** at 90 degrees. **Lowest slope** and **Steepest slope** limit it to the areas whose slope lies between them, for
  example 0 to 45 degrees, leaving the steep walls to waterline.
- **3D waterline finishing:** contours at Z levels, kept only where the part is **Steeper than** the given slope.
  **Levels** is a constant **Stepdown**, or **Scallop height**, which puts the levels closer where the wall is
  shallower, so the scallop stays within the height you give.
- **3D scallop finishing:** passes offset along the surface from the boundary inward, a constant **Stepover** apart, or
  spaced to leave a given **Scallop height** with a ball or bull nose. The finish stays about the same on flat,
  sloped and steep areas.
- **3D pencil finishing:** passes along the inside corners where a ball or bull nose touches two faces at once: inside
  edges, fillets smaller than the tool's corner, the feet of walls. **Corner angle at least** skips shallow bends.
  **Offset passes** adds passes either side, a **Stepover** apart.
- **3D flat-area finishing:** rings over each flat face looking up, at that face's height, as far as the tool can reach
  from the walls. Areas it cannot reach (under an overhang, narrower than the tool) are reported.

## Points to watch

- Only **3D adaptive roughing**, 2D adaptive and Pocket know what earlier operations removed (with rest machining). The
  finishing operations assume the part is roughed. They do not know how much stock is left, so check your semi-finish
  and finish stock to leave.
- Large or finely meshed parts and small tolerances take longer to generate. Generation runs in the background and
  can be cancelled.
