# Feature gaps against SolidWorks, Fusion and Mastercam

Written 2026-11-30, against the tree at commit fc81591 (sketch grid). Grid snapping, being added in parallel, is counted
as present.

The question was whether RayCAD has the features that matter, compared with SolidWorks (with SOLIDWORKS CAM), Autodesk
Fusion and Mastercam Mill. The comparison is for one user: a small job shop with three 3-axis vertical mills, rigid
tapping and no probing.

**Sources.** Competitor capabilities come from public pages only: vendor help and product pages, vendor blogs, reseller
comparisons, and search-result summaries of vendor pages. Those pages are listed in section 5. Nothing was downloaded
and nothing behind a login was read.

Some vendor sites could not be read directly:
- solidworks.com product pages timed out.
- help.solidworks.com returns an empty page to automated readers, so SolidWorks rows rest on search-result text of its
  help pages.
- autodesk.com marketing pages refused automated reading; help.autodesk.com worked.

**RayCAD's state** was checked in the code and user docs. The file or action named in each row is where it was found.
"Deliberately out of v1" means `BRIEF.md` or `PLAN.md` puts it in v1.x, v2 or Later, or excludes it.

**Legend**

Competitor columns:

| Mark | Meaning |
|-|-|
| Y | A public source confirms it |
| P | Partly, or only in a higher tier or a paid add-on (the note says which) |
| N | A source says it is absent |
| NC | Not confirmed from a public source |
| NC-b | Not confirmed, but believed to exist |

Tier shorthand:
- **SWC-Std / SWC-Pro:** SOLIDWORKS CAM Standard / Professional.
- **Ext:** Fusion Manufacturing Extension.
- **Mill / Mill 3D:** Mastercam Mill / Mill 3D.

---

## 1. What matters most

These are the gaps that matter most to a 3-axis job shop, most important first.

1. **DXF files cannot be opened.** The reader is written and tested (`sketch::importDxf`), but the app refuses `.dxf`
   with "not available yet" (`src/api/app.cpp`). Customers send DXF profiles every week. All three competitors read
   them.
2. **Operations in a setup know nothing of each other's cuts.**
   - Today only stock carried from an earlier setup is known (`docs/operation_types.md`, "Known limits").
   - So a finishing or smaller-tool operation cuts air over material already removed.
   - There is no rest roughing of the corners a large adaptive tool left.
   - All three competitors do rest machining. The brief schedules it for v2, so this is an owner decision (section 3).
3. **The sketcher has no mirror, linear pattern, circular pattern or polygon.**
   - A bolt pattern, a hole grid on a fixture plate or a hex pocket must be drawn and constrained point by point.
   - Feature patterns and mirror are also absent; they are planned for v1.x.
4. **Model edges cannot be projected into a sketch.**
   - This blocks the job-shop routine of drawing a soft-jaw or fixture cavity from the part outline.
   - It also blocks adding a pocket that lines up with features of an imported STEP part.
   - SolidWorks (Convert Entities) and Fusion (Project) both have it.
5. **Operations cannot be duplicated or copied.**
   - The only reuse is "save as template, then apply" (`cam.templates.saveFrom`); no duplicate or copy command exists.
   - Programmers copy an operation to make the finish pass, the second depth or the same cut with another tool dozens
     of times a day.
6. **There is one work offset per setup and no pattern of parts** (`Wcs::workOffset`). A shop running two vises, or
   several parts on a plate, must post one program per part or edit the G-code by hand.

The largest risk is not a missing feature: no posted program has run on a control yet (`docs/reports/m8-status.md`,
T-105).

---

## 2. Comparison tables

Repository paths are relative to the root.

### 2.1 Sketching

| Feature | SW | Fusion | MC | RayCAD | Confirmed in |
|-|-|-|-|-|-|
| Line, circle, rectangle, point | Y | Y | Y | Present | `sketch.tool.line/circle/rectangle/point`, `src/ui/sketch/sketch_tools.h` |
| Arcs | Y | Y (several kinds) | Y | Partial: centre and tangent arcs; no three-point arc tool found (T-092 asked for three kinds) | `sketch.tool.arcCenter`, `sketch.tool.arcTangent` |
| Slot, spline | Y | Y | NC-b | Present | `include/ray/sketch.h` (`Slot`, `Spline`), `sketch.tool.slot/spline` |
| Polygon, ellipse | Y | Y | NC-b | Absent | `include/ray/sketch.h` entity list |
| Text in a sketch | Y | NC-b | Y (notes chained for engraving) | Absent in sketches. The engrave operation has its own text. | `include/ray/sketch.h`; `schemas/ops/engrave.schema.json` |
| Geometric constraints | Y | Y | P (wireframe, little constraint solving) | Present: coincident, collinear, concentric, midpoint, fix, horizontal, vertical, parallel, perpendicular, tangent, equal, symmetric, point-on-curve | `include/ray/sketch.h`, `sketch.constrain.*` |
| Driving and driven dimensions with expressions | Y | Y | P | Present | `include/ray/sketch.h` (`expression`, `driven`), `sketch.constrain.dimension/driven` |
| Trim, extend, offset, split, sketch fillet | Y | Y | NC-b | Present | `sketch.tool.trim/extend/offset/fillet`, `sketch.split` |
| Sketch chamfer | Y | NC-b | NC-b | Absent | `sketch.tool.*` list |
| Mirror entities | Y | Y | NC-b | Absent | `sketch.tool.*` list |
| Linear and circular sketch pattern | Y | Y | NC-b | Absent | `sketch.tool.*` list |
| Construction geometry | Y | NC-b | n/a | Present | `sketch.tool.construction`, `Entity::construction` |
| Project or convert model edges | Y | Y | NC-b | Absent | No projection in `src/doc/features/sketch_feature.h` or the sketch tools |
| Sketch on a datum plane or planar face | NC-b | NC-b | n/a | Present | `include/ray/sketch.h` (where a sketch lives) |
| Snapping with inferred constraints | NC-b | NC-b | NC-b | Present: points, axes, curves, tangency, model origin | `src/ui/sketch/sketch_tools.h` |
| Grid and grid snap | NC-b | NC-b | NC-b | Present. The grid landed in fc81591; snap is counted as present per the brief. | `view.toggleSketchGrid`, `src/ui/sketch/sketch_mode.h` |
| DXF into a sketch | Y | Y | Y | Partial: reader done (R12 to 2018, lines, arcs, circles, polylines, splines), not reachable from the app | `src/sketch/dxf_read.cpp`; refusal in `src/api/app.cpp` |
| DXF out of a sketch | NC-b | Y | Y | Partial: writer done, no command found | `sketch::exportDxf`, `src/sketch/dxf_write.cpp` |

### 2.2 Part modelling

| Feature | SW | Fusion | MC | RayCAD | Confirmed in |
|-|-|-|-|-|-|
| Extrude and cut | Y | Y | P (solids in all tiers; depth not checked) | Present: distance, through all, one side or symmetric, draft angle, new/join/cut/intersect. No "up to face". | `src/doc/features/extrude_feature.h` |
| Revolve | Y | Y | NC-b | Present | `src/doc/features/revolve_feature.cpp` |
| Fillet, chamfer | Y | Y | NC-b | Present | `model.tool.fillet/chamfer` |
| Hole feature with thread standards | Y (Hole Wizard) | NC-b | P (hole recognition on solids) | Present: simple, tapped, counterbore, countersink and tapped combinations; UNC, UNF, metric coarse and fine. Thread spec stored for CAM. No screw clearance or head tables, no pipe threads. | `src/doc/features/hole_feature.h`, `hole_standards.cpp` |
| Cosmetic or modelled threads | Y (cosmetic) | Y (both) | NC | Partial: spec stored; thread not modelled; no thread display found | `hole_feature.h` |
| Shell, draft | Y | Y | NC-b | Absent. Deliberately v1.x. A draft angle exists on extrude only. | `PLAN.md` 0.2 row 3 |
| Linear and circular pattern, mirror feature | Y | Y | NC | Absent. Deliberately v1.x. | `PLAN.md` 0.2 row 3, 12 |
| Rib, loft, sweep | Y | Y | NC-b | Being built: solid rib, sweep along a path and loft between sections (join, cut, intersect, new body). These are solid features, not surfacing; the brief's non-goal is industrial-design surfacing only, and the owner asked for them. | `BRIEF.md` (non-goals), `src/doc/features/sweep_features.h` |
| Datum planes | Y | Y | NC | Partial: offset from a principal plane, datum or face, with flip. No angled, three-point or mid-plane planes; no datum axes or points. | `src/doc/features/datum_plane_feature.h` |
| Parameters and expressions | Y | NC-b | N-b | Present: parameter table, expressions in dimensions, features and operation fields | `model.parameters`, `src/doc/expr.cpp`, `docs/operation_types.md` |
| Configurations or design tables | Y | NC-b | N-b | Absent. Deliberately v2. | `BRIEF.md` CAD table |
| Direct edit | Y (Move Face, Delete Face) | Y (Press Pull, Offset/Replace Face) | Y (Model Prep push-pull, fillet removal) | Partial: delete faces (heal), select a whole blend run, push/pull planar faces, resize hole. No move or rotate face, no replace face. The brief has "v1 basic, v2 full". | `directEdit.*`, `src/kernel/directedit.cpp` |
| Replace an imported part with a revision and keep references | NC | NC | NC | Present | `file.replaceImport`, `src/naming/rematch*` |
| Multi-body | NC-b | Y (combine, split) | Y | Partial: extrude "new" makes more bodies, and fixture bodies exist. No combine or split. Split body is v1.x; full multi-body is v2. | `extrude_feature.h`, `PLAN.md` 0.2 rows 3 and 8 |
| Feature tree: edit, rename, suppress, rollback | NC-b | NC-b | n/a | Present | `model.feature.*`, `model.rollback.*` |
| Measure | NC-b | NC-b | NC | Present: distance, angle, radius, minimum internal corner radius, bounding box, pinned results | `measure.*` actions |
| Section view | Y | NC-b | NC | Present | `view.section.*`, `src/ui/section_model.cpp` |
| Mass properties | Y | NC-b | NC | Present | `measure.massProperties` |
| Draft analysis | NC | NC | NC | Present | `view.draft.*` |
| Materials and appearances | NC-b | NC-b | NC | Absent for display. The stock material exists for feeds only. | `Setup::material` in `include/ray/cam.h` |
| Interference check | Y | P (contact sets) | NC | Partial: fixture against part and stock, in simulation only | `include/ray/sim.h` (`FixtureHitsPart`, `FixtureHitsStock`) |

### 2.3 Assemblies, fixtures and vises

| Feature | SW | Fusion | MC | RayCAD | Confirmed in |
|-|-|-|-|-|-|
| Mates or joints | NC-b | Y | N-b (splits assemblies into parts) | Partial: a fixture body is placed face-to-face with a gap, angle and offsets. No general assemblies (v2). | `src/doc/features/transform_body_feature.h` |
| Vise and fixture content | P (Toolbox in Pro/Premium; no vise confirmed) | NC | NC | Present: generic 6-inch vise and four parallel sets | `resources/library/fixtures/` |
| Fixtures as collision bodies in CAM | P (SWC-Pro assembly mode) | Y | Y | Present | `Setup::fixtureBodies`, `cam.fixtures.open`, `HolderHitsFixture` |
| Motion studies | P (Premium) | Y | N-b | Absent. Not planned. | none |

### 2.4 Drawings

| Feature | SW | Fusion | MC | RayCAD | Confirmed in |
|-|-|-|-|-|-|
| 2D drawings with views, dimensions, title blocks, PDF and DXF output | Y (all tiers) | Y | P (wireframe dimensions) | Partial. Sheets A4-A0 and ANSI A-E, first and third angle; base, projected and isometric views from an exact hidden-line projection (hidden, tangent edges, centre marks and lines), kept associative with the model; section and detail views in the model and sheet but not yet placeable from the window; a default title block; vector PDF, layered DXF, print through the PDF viewer. No dimensions or annotations yet. | `src/drawing`, `ray_api/drawing.h`, `src/ui/drawing`, `docs/user/drawings.md` |
| GD&T, PMI | NC-b | Y | NC | Absent. Deliberately v2. | `BRIEF.md` |

### 2.5 Import and export

| Format | SW | Fusion | MC | RayCAD | Confirmed in |
|-|-|-|-|-|-|
| STEP | Y | Y | Y (AP203/214/242) | Present: import with heal options; export AP214 | `src/kernel/io_import.cpp`, `io_export.cpp`, `file.exportStep` |
| IGES | Y | P (export needs a commercial licence) | Y | Present: import and export | same, `file.exportIges` |
| STL | Y (export) | Y | Y | Partial: export only | `file.exportStl`; `src/api/app.cpp` opens only `.raycad`, STEP and IGES |
| Parasolid, ACIS | Y | P (Parasolid import, SAT export) | Y | Absent. Parasolid needs a paid translator, and the budget for paid components is $0. | `BRIEF.md` constraints |
| Other vendors' native files | Y (3D Interconnect) | P (commercial) | Y (some read-only or extra cost) | Absent. Same reason. | `BRIEF.md` |
| STEP AP242 with PMI, 3MF, OBJ | NC | Y (3MF, OBJ) | Y (AP242, 3MF) | Absent. Deliberately v2. | `BRIEF.md` CAD table |

### 2.6 CAM setup

| Feature | SW | Fusion | MC | RayCAD | Confirmed in |
|-|-|-|-|-|-|
| Stock: box, cylinder, from a solid, from the previous setup | NC-b | Y | P (in-process stock in Mill and up) | Present | `StockDef` in `include/ray/cam.h` |
| WCS from geometry, origin choice, G54 and up | NC-b | Y | NC-b | Present: Z from a face, X from an edge, stock corner, top centre or model point, flips, work-offset number | `Wcs` in `include/ray/cam.h` |
| Multiple setups per part | NC-b | Y | NC-b | Present | `cam.setup.add`, `CamState::setups` |
| In-process stock carried between setups | NC-b | Y | Y (Mill and up) | Present | `FromSetupStock`, `src/cam/stock.cpp` |
| Several work offsets or parts in one setup | NC-b | NC-b | NC-b | Present (gap 6): work offsets or a pattern of parts, by part or by tool | `Setup::parts` in `include/ray/cam.h` |
| Probing: WCS, in-process, tool setting | P (SWC-Pro) | Y (WCS probing in base; more in Ext) | P (paid add-on) | Absent. Deliberately v2; this shop has no probes. | `BRIEF.md` CAM table |
| Machine definitions | Y | Y | Y | Present: four definitions marked unverified | `resources/library/machines/`, `schemas/machine.schema.json` |

### 2.7 Tool library, feeds and speeds

| Feature | SW | Fusion | MC | RayCAD | Confirmed in |
|-|-|-|-|-|-|
| Tool library with geometry | Y | Y | Y | Present: 12 types, from flat, ball and bull end mills to thread mills and engraving cutters | `schemas/tool.schema.json`, `cam.toolLibrary.open` |
| Holders with geometry, stick-out | Y | NC-b | Y | Present | `schemas/holder.schema.json` (segments), `ToolRef::stickOut` |
| Cutting data per material | Y (TechDB) | Y (presets) | NC-b | Present: tool presets and 8 materials | `resources/library/materials/`, tool `presets` |
| Feeds and speeds calculator with chip thinning and machine limits | P (VoluMill wizard, SWC-Pro) | NC | NC | Present: rpm, power and torque limits, with the limit named | `src/cam/feeds.cpp`, `docs/operation_types.md` "Feeds the panel offers" |
| Vendor catalogue import | NC | Y | Y (Sandvik) | Absent. Deliberately v2. | `BRIEF.md` CAM table |
| Library shared on a network folder | NC | Y (cloud) | NC | Present | `docs/user/library-sharing.md` |

### 2.8 2D operations

| Operation | SW | Fusion | MC | RayCAD | Confirmed in |
|-|-|-|-|-|-|
| Face | NC-b | NC-b | NC-b | Present: zigzag or one way, stepover, overhang, depths | `schemas/ops/face.schema.json` |
| Contour | Y | Y | Y | Present: leads, ramp, rough passes, finish and spring passes, tabs, compensation in computer, control or wear, axial and radial stock | `schemas/ops/contour2d.schema.json` |
| Pocket | Y | Y | Y | Present: islands, open edges, helix, ramp or pre-drill entry, wall and floor finish | `schemas/ops/pocket2d.schema.json` |
| 2D adaptive or high-speed roughing | P (VoluMill, SWC-Pro) | Y | P (Dynamic in Mill and up) | Present: helix, ramp, pre-drill or open-edge entry; reduced feed under load | `schemas/ops/adaptive2d.schema.json`, `docs/reports/adaptive.md` |
| Slot | NC | NC-b | NC | Present | `schemas/ops/slot.schema.json` |
| Chamfer and deburr | NC | P (deburr in Ext) | Y | Present: chamfer mill or spot drill on top edges | `schemas/ops/chamfer2d.schema.json` |
| Engrave and trace | Y | NC-b | Y (Mill and up) | Present: edges and single-line text | `schemas/ops/engrave.schema.json` |
| Thread milling | Y | Y | Y | Present: internal and external, single or multi-form, radial passes | `schemas/ops/threadmill.schema.json` |
| Circular or helical bore milling | Y (bore) | Y | NC-b | Partial: no dedicated operation; a round pocket goes through `pocket2d`. Not tested here. | `src/cam/ops/` list |
| Drilling cycles | Y | Y (including fine bore and back bore) | Y | Present: spot, drill, peck, chip break, tap (left or right; rigid by machine and post), bore, ream, dwell. No fine-bore (G76) or back-bore cycle. | `schemas/ops/drill.schema.json`, `resources/library/posts/fanuc.post.js` (M29) |
| Hole recognition and hole ordering | Y (AFR in SWC-Std) | P (Ext) | P (FBM, Mill and up) | Present: recognised on any solid, shortest-path order, thread from hole features | `src/cam/holes.cpp`, `T-034`, `T-097b` |
| Pocket, slot and boss recognition | Y | NC | P (FBM Mill) | Absent. Deliberately v2. | `BRIEF.md` CAM table |

### 2.9 3D operations

| Operation | SW | Fusion | MC | RayCAD |
|-|-|-|-|-|
| 3D adaptive roughing | P (Area Clearance in SWC-Std; VoluMill 3D later) | Y | Y (OptiRough; sources disagree on tier) | Absent, deliberately v2 |
| Parallel | NC (CAMWorks only) | Y | Y | Absent, v2 |
| Scallop | P (SWC-Pro option) | Y | Y | Absent, v2 |
| Waterline | Y (Z-Level, SWC-Std) | Y | Y | Absent, v2 |
| Pencil | N-b | Y | Y | Absent, v2 |
| Flat area | Y (SWC-Std) | NC-b | Y | Absent, v2 |
| Steep and shallow | N-b | P (Ext) | P | Absent, v2 |
| Morph, flowline, spiral, radial | N-b | Y | Y | Absent, not in the v2 list |
| Project, blend | N-b | NC-b | Y | Absent, not in the v2 list |
| 3D rest machining | Y | Y | Y | Absent, v2 |

RayCAD's state for every row is in `BRIEF.md` ("3D finishing", "v1 2D, v2 3D") and `PLAN.md` 0.2 row 5. No 3D
operation types exist in `src/cam/ops/`.

### 2.10 Toolpath controls

| Control | SW | Fusion | MC | RayCAD | Confirmed in |
|-|-|-|-|-|-|
| Lead-in and lead-out | NC-b | Y | Y | Present (contour: arc, line or none) | `contour2d.schema.json` |
| Ramp and helix entry | NC-b | Y | NC-b | Present (pocket, adaptive, slot, contour) | op schemas, `src/cam/ops/plunge_entry.h` |
| Tabs | NC | Y | NC-b | Present (rectangular, triangular) | `contour2d.schema.json` |
| Stock to leave, radial and axial | NC-b | NC-b | NC-b | Present | op schemas |
| Multiple depths, finish and spring passes | NC-b | Y | Y | Present | op schemas |
| Compensation in control, wear | NC-b | Y | Y | Present | `contour2d.schema.json` `compensation` |
| Heights, retracts, stay-down links | NC-b | NC-b | Y | Present | `Heights`, `LinkOptions` in `include/ray/cam.h` |
| Feed reduced where engagement rises | P (VoluMill) | Y (Optimal Load) | Y | Present (adaptive) | `adaptive2d.schema.json` `reducedFeed` |
| Arc fitting | NC | NC | NC | Present | `src/cam/geom2d_fit.cpp` |
| Smoothing codes in the post | NC | NC | NC | Present: a property in every shipped post (Haas G187, Mazak G61.1 or G05 P2, FANUC G05.1 Q1 or G08 P1, generic ISO G64 with an optional P tolerance, or G61); all unverified on a control | `resources/library/posts/*.post.js` |
| Operation order | NC-b | P (hole templates group by tool) | NC-b | Present: move up and down, sort by tool with a warning on avoidable tool changes (gap B6) | `cam.tree.sortByTool`, `src/api/cam_sort.cpp` |
| Duplicate, copy and paste an operation | NC-b | NC-b | NC-b | Present (gap 5): operations and setups, one undo step each | `cam.operation.paste`, `cam.setup.paste` |
| Pattern or transform of operations | NC-b | NC-b | NC-b | Present: an operation's toolpath repeated on a grid or round a centre, or mirrored (a second toolpath the operation generates on the reflected geometry, cut the same way round); the Repeat section of the operation panel | `OpPattern` in `include/ray/cam.h`, `src/cam/pattern.h` |
| Toolpath trim or edit | NC | P (Ext) | Y | Present (gap B16): passes picked in the view and regions dragged are removed, stored on the operation and applied again after every generation; the links after the first removal made again by linking against the stock the kept cuts leave, a piece no safe entry reaches left out with a warning. Not: moving or adding moves, or editing a single move | `cam.operation.trim`, `src/cam/toolpath_edit.h`, the CAM tree's "Edit Toolpath…" |
| Rest material within a setup | Y | Y | Y | Partial: only stock from an earlier setup is known; operations in one setup do not see each other's cuts. Rest machining is v2 in the brief. | `docs/operation_types.md` "Known limits", `src/cam/ops/adaptive2d/engine.h` |
| Feed optimisation by material removal | P | P (Ext) | Y | Absent. Deliberately Later. | `BRIEF.md` |

### 2.11 Automation

| Feature | SW | Fusion | MC | RayCAD | Confirmed in |
|-|-|-|-|-|-|
| Operation templates | Y (TechDB) | Y | NC-b | Present: save, apply to picked geometry or to all recognised holes of a kind, re-apply; shop starter templates | `src/cam/templates.cpp`, `resources/library/templates/` |
| Rules by feature, material and machine | Y (TechDB) | NC | NC | Partial: templates carry material, machine and `when` conditions; the full rules database is v2 | `schemas/optemplate.schema.json`, `BRIEF.md` |
| Toolpaths go stale and regenerate after model edits | NC-b | NC-b | NC-b | Present: posting is refused while anything is stale | `toolpaths.regenerateStale`, `PLAN.md` T-032 and T-047 |

### 2.12 Simulation and verification

| Feature | SW | Fusion | MC | RayCAD | Confirmed in |
|-|-|-|-|-|-|
| Backplot by move type | NC-b | NC-b | NC-b | Present | `src/sim/backplot.cpp` |
| Material-removal simulation | Y | Y | Y | Present: CPU tri-dexel, timeline, events jump to the G-code line | `src/sim/tridexel*.cpp`, `cam.sim.*` |
| Tool, shank and holder collisions with stock, part and fixtures | Y | Y | Y | Present | `EventKind` in `include/ray/sim.h` |
| Rapid into stock, plunge with a non-centre-cutting tool, tool too short | NC | NC | NC | Present | same |
| Gouge against the design model | NC | NC | NC | Present | `src/sim/simulator_gouge.cpp` |
| Machine travel limits | NC-b | Y | Y | Present | `TravelLimit` |
| Machine kinematic simulation | N (CAMWorks add-on) | Y | P (Mill and up) | Absent. Deliberately v2. | `BRIEF.md` |
| Simulation of the posted G-code | NC | NC | Y (post-driven) | Present: Verify Posted Program, and after every post by default: the program read back, compared and simulated (B14) | `src/api/include/ray_api/cam_verify_post.h` |
| As-machined against design, colour map | NC | NC-b | Y | Present (gap B8, pulled forward from v2): gouge, within-tolerance and stock-left bands in theme colours at the timeline's position, a legend, a tolerance, the largest values in mm and a probe | `sim::DeviationField` in `include/ray/sim.h`, `src/ui/cam/sim_tool.cpp` |
| Cycle-time estimate | NC-b | NC-b | NC-b | Present: per-axis acceleration, rapid and feed limits, tool change time | `src/cam/cycletime.cpp` |

### 2.13 Posting and NC output

| Feature | SW | Fusion | MC | RayCAD | Confirmed in |
|-|-|-|-|-|-|
| Post library | P (generic posts; custom through resellers) | Y | Y (3,400+) | Present: Fanuc, Haas classic and NGC, Mazak Matrix and Smooth, generic ISO. None proven on a machine. | `resources/library/posts/`, `docs/reports/m8-status.md` |
| Editable posts | Y (UPG) | Y (JavaScript) | Y (MP language) | Present: JavaScript in a sandbox, with a full user guide | `docs/user/post-editing.md`, `include/ray/post_api.d.ts` |
| NC viewer linked to the toolpath | Y (NC editor with backplot) | NC | Y (Code Expert) | Present: the posted program linked line to move both ways; an outside NC program opened, backplotted and edited (gap 9) | `src/ui/cam/post_view.h`, `src/ui/cam/nc_program.h` |
| Subprograms | NC | NC | NC | Present: the host property `subprograms` on every post writes work repeated over work offsets once, called by M98 (M97 on Haas) | `src/post/engine_subprograms.cpp` |
| Output to a folder with naming rules | NC | NC | NC | Present | `src/post/output_fs.cpp` |
| DNC, transfer to the control | P (CIMCO in the CAMWorks matrix) | NC | NC | Absent. Deliberately Later. | `BRIEF.md` |

### 2.14 Shop documents

| Feature | SW | Fusion | MC | RayCAD | Confirmed in |
|-|-|-|-|-|-|
| Setup sheet with tool list | Y (named in 2024 what's new) | Y | NC-b (Active Reports, community sources only) | Present: HTML and PDF, WCS and stock, fixture image, tools with stick-out and holders, per-operation summary, cycle time | `src/post/setupsheet.cpp`, `cam.setupSheet.open` |

### 2.15 Usability

None of the competitor rows here could be confirmed from a public page in this pass. All are believed (NC-b).

| Feature | RayCAD | Confirmed in |
|-|-|-|
| Undo and redo across CAD and CAM | Present | `edit.undo/redo`, `PLAN.md` 0.4 rule 7 |
| Command search | Present | `ui.commandPalette` |
| Remappable shortcuts | Present | `src/ui/shortcuts.cpp`, `ShortcutSettings.qml` |
| Inch and mm | Present | `src/ui/units.cpp` |
| Selection filters: face, edge, vertex, body, feature, operation | Present | `SelectionFilterBar.qml`, `selection.*` |
| View tools: view cube, standard views, projection, fit, hide and isolate, origin | Present | `view.*` |
| Menu bar | Present | `ShellMenuBar.qml` |
| Autosave journal and crash recovery | Present | `docs/user/files-and-recovery.md` |
| Start screen | Present | `StartScreen.qml` |
| Several documents open at once | Absent: one document at a time | `PLAN.md` 0.6 "Known gaps" |

### 2.16 Data management and extensibility

| Feature | SW | Fusion | MC | RayCAD | Confirmed in |
|-|-|-|-|-|-|
| Version history | P (PDM in Pro and Premium) | NC-b (cloud versions) | NC | Partial: the file stores commits, branches and named versions; there is no user interface (v2) | `include/ray/store.h` |
| Scripting and API | Y | Y (Python, C++, TypeScript) | Y (C-Hook, NET-Hook) | Partial: one action registry behind the UI, a headless CLI and JavaScript posts. No public scripting API or MCP server (v2). | `src/api/registry.cpp`, `apps/raycad-cli/main.cpp`, `BRIEF.md` |

### 2.17 Scope markers

| Capability | SW | Fusion | MC | RayCAD |
|-|-|-|-|-|
| 3+2 indexing | P (SWC-Pro) | P (Ext; not in personal use) | Y (Mill and up) | Deliberately v2 |
| Simultaneous 4/5-axis | N (CAMWorks only) | P (Ext) | P (Mill 3D option) | Deliberately Later |
| Turning | P (SWC-Pro, 2-axis) | NC-b | Separate product | Deliberately v2 |
| Mill-turn | N (CAMWorks) | NC-b | Separate product | Deliberately Later |
| Wire EDM | NC | NC-b | Separate product | Not planned |
| Router | NC | NC-b | Separate product | Not planned. The 2D operations and tabs cover a lot of it. |
| Additive | NC | P (Ext, metal) | NC | Not planned |
| Nesting | NC | P (Ext, multi-sheet) | Y (all tiers) | Not planned |
| Sheet metal | Y | NC-b | NC | Out of scope (`BRIEF.md`) |

**Open-source baseline, FreeCAD CAM** (read through a public mirror of its wiki).
- 2.5D operations: profile, pocket, facing, helix, adaptive, slot, drilling, thread milling, engrave, deburr, V-carve.
- 3D operations: 3D surface and waterline, both experimental.
- Dressups: tags, ramp, leads, dogbone, boundary, array and mirror.
- Other: a setup sheet and a newer stock simulator; posts for hobby and industrial controls, written in Python.
- It does not model clamps and has no machine simulation.

RayCAD already exceeds it on:
- simulation checks;
- the feeds calculator;
- hole recognition with templates;
- staleness.

FreeCAD has what RayCAD lacks:
- 3D operations;
- operation arrays;
- the dogbone dressup.

---

## 3. Ranked gap list

The tiers are:
- **A:** important for the v1 user; a machinist would expect it on day one.
- **B:** valuable soon after v1.
- **C:** out of scope for a 3-axis job-shop tool, or a different product.

Each tier is ranked by value to a 3-axis job shop, not by how many competitors have the feature.

**Sizes** follow the plan's scale, in agent work: S under a day, M one to three days, L longer (to be split).

### Tier A

**A1. Open DXF files into a sketch, and export sketch DXF.** Size S.
- *Why:* 2D profiles from customers and from older jobs arrive as DXF, and plate work starts there.
- *Builds on:* `sketch::importDxf` and `exportDxf` (tested in T-091), the sketch feature commands, and the open path in
  `src/api/app.cpp`.
- *Still to do:* choose the plane, choose the unit when the file has none, then create a sketch feature.

**A2. Operations see the material earlier operations in the same setup removed.** Size M, 2D only.
- *What:*
  - no air cutting over material already removed;
  - `adaptive2d` and `pocket2d` can rough only what a larger tool left, such as corners and narrow areas.
- *Why:* rough with a large tool, then clear corners with a small one. This happens on nearly every pocketed part.
  Without it the small tool re-cuts the whole pocket in air, or the programmer draws boundaries by hand.
- *Builds on:*
  - the stock carried between setups (T-075, `stockSlices`);
  - the tri-dexel simulator;
  - the adaptive engine's `cleared` input, which already supports rest-style entry (`src/cam/ops/adaptive2d/engine.h`).
- *Note:* the brief schedules rest machining for v2. Pulling the 2D form into v1.x is an owner decision.

**A3. Sketch mirror, linear pattern, circular pattern and polygon.** Size S to M.
- *Why:* bolt circles, hole grids on fixture plates, hex pockets and symmetric profiles. The hole feature already takes
  every point of a sketch, so a point pattern gives a hole pattern with no new feature type.
- *Builds on:* the sketch model and solver (the symmetric and equal constraints exist), and the sketch tools in
  `src/ui/sketch/sketch_tools.*`.

**A4. Project model edges into a sketch.** Size M.
- *What:* project chosen edges, and the part's outline at the sketch plane.
- *Why:*
  - soft jaws and nests cut to the part outline;
  - fixture plates sized from a part;
  - a pocket added to an imported STEP part that must line up with what is there.
- *Builds on:*
  - `naming::TopoRef`, so projected curves follow the model;
  - `kernel::sliceAt` and `silhouette` (T-050);
  - sketch entities with a reference flag, so they are not free geometry.

**A5. Duplicate, copy and paste operations, and setups.** Size S.
- *Why:* the most common CAM edit is "same again with a change": a finish pass, another depth, another tool, the
  second setup. Saving a template for each is slow.
- *Builds on:* `cam.operation.add` and the CAM command set (`src/doc/commands/cam_commands.cpp`), and the CAM tree
  context menu.

### Tier B

**B1. Several work offsets or parts per setup.** Size M.
- *What:* repeat a setup's program at G54 to G59, or over a pattern of part positions, ordered by tool or by part.
- *Why:* two vises, or several parts on a plate, is how a shop runs a lot of parts. Today that means a program per part
  or hand edits. This may be Tier A for shops that run production lots.
- *Builds on:* `Wcs::workOffset`, `Setup::partBodies`, the post's work-offset output, and the sim's fixture bodies.

**B2. Feature linear and circular pattern, mirror, shell, draft and split body.** Size M each.
- *Why:* repeated pockets, symmetric parts, and fixture plates.
- *State:* these are already planned for v1.x (`PLAN.md` 12).
- *Builds on:* `kernel::transformed` and booleans with naming propagation.

**B3. Basic 3D roughing and finishing.** Size L.
- *What:* 3D adaptive, parallel, waterline, scallop, pencil, flat area and rest finishing.
- *Why:*
  - fillets, ball-nosed floors and drafted walls on otherwise 2.5D parts;
  - mould and die work if the shop takes it.
- *State:* deliberately v2.
- *Builds on:*
  - the planned own drop-cutter and waterline on a BVH (`PLAN.md` 0.2 row 5);
  - the adaptive engine;
  - the simulator's gouge check.

**B4. Open, backplot and edit an outside NC program.** Size M.
- *Why:* shops re-run and tweak old programs, and edits made at the control come back. Backplotting a file you did not
  post is a daily check.
- *Builds on:* the G-code viewer (`post_view`), backplot and the simulator.
- *Decision needed:* a product G-code reader. The test-only reader (`tests/unit/post/roundtrip/`) is deliberately kept
  apart from `src/post`.

**B5. Hole-making extras.** Size S to M.
- *What:*
  - clearance and counterbore sizes for common screws;
  - pipe threads (NPT) for manifolds;
  - fine-bore and back-bore cycles;
  - a helical bore and counterbore milling operation with a finish pass.
- *Why:* every fixture plate has socket-head counterbores, and manifold work needs pipe taps.
- *Builds on:* `hole_standards.cpp` and `resources/standards/threads.json`, `drill.schema.json` cycles, `threadmill`
  (taper), and `pocket2d`.

**B6. Sort operations by tool, and warn on avoidable tool changes.** Size S.
- *Builds on:* `cam.operation.reorder` and the cycle-time estimate's tool-change time.

**B7. Machine from sketch curves directly.** Size M.
- *What:* pick sketch chains as contour, pocket and engrave geometry, without first making a solid.
- *Why:* quick plate and engraving jobs, and soft jaws.
- *Today:* geometry is picked on model faces and edges only (`docs/operation_types.md`).
- *Builds on:* the `x-geometry` kinds in the schema form, and sketch loops (`sketch::closedLoops`).

**B8. As-machined against design colour map.** Size M.
- *Why:* proves no stock was left on a wall before the part is cut.
- *State:* deliberately v2.
- *Builds on:* `DeviationMap` (declared), the gouge check's exact distances, and the final stock mesh.

**B9. Reference geometry and extents.** Size S to M.
- *What:* planes at an angle, through three points or at mid-plane; datum axes and points; extrude "up to face".
- *Builds on:* `datum_plane_feature`, `extrude_feature`.

**B10. More than one document open.** Size M.
- *Why:* comparing a part with its fixture, or copying from an old job.
- *Builds on:* the app's document list. `IApp` already looks documents up by id.

**B11. Tool catalogue import.** Size M.
- *What:* CSV first, then ISO 13399 or GTC.
- *State:* deliberately v2.
- *Builds on:* `src/lib`, `schemas/tool.schema.json` (`vendor`, `productId`).

**B12. Named versions and a visual diff.** Size M.
- *State:* deliberately v2.
- *Builds on:* `store.h` commits and refs.

**B13. Pocket, slot and boss recognition.** Size L.
- *What:* feature recognition with rules by material and machine.
- *State:* deliberately v2.
- *Builds on:* hole recognition, templates and `when` conditions.

**B14. Simulation of the posted G-code.** Size L.
- *Why:* the only check that sees post bugs, which matters while no post is proven on a machine.
- *State:* deliberately v2.
- *Builds on:* the same reader as B4, and the simulator.

**B15. Public scripting API and MCP server.** Size L.
- *State:* deliberately v2.
- *Builds on:* the action registry and `raycad-cli`.

**B16. Toolpath trimming and pass deletion.** Size M.
- *Builds on:* `Toolpath` IR and the invariant checker.
- *State:* present (`docs/operation_types.md`, "Trimming a toolpath"): remove a pass or a region, in the CAM
  workspace's trim mode or through `cam.operation.trim`.

**B17. STL import as reference or stock.** Size S.
- *Builds on:* the kernel mesh code and `SolidStock`.

### Tier C

These are out of scope for this user, or a different product. The source of each decision is given.

| Item | Why | Source |
|-|-|-|
| 2D drawings: dimensions and annotations | Views, sheets and output are built (section 2.4); dimensions, callouts and symbols are next. | `BRIEF.md`, section 2.4 |
| Probing | Deliberately v2. This shop has no probes. | `BRIEF.md` |
| PMI, MBD and tolerance-based machining | Deliberately v2 | `BRIEF.md` |
| Configurations | Deliberately v2 | `BRIEF.md` |
| Machine kinematic simulation | Deliberately v2. For a 3-axis mill, travel limits and holder checks, which exist, cover most of it. | `BRIEF.md` |
| 3+2 indexing | Deliberately v2 | `BRIEF.md` |
| Simultaneous 4/5-axis, mill-turn | Deliberately Later | `BRIEF.md` |
| Turning | Deliberately v2 | `BRIEF.md` |
| Feed optimisation beyond adaptive | Deliberately Later | `BRIEF.md` |
| DNC and machine monitoring | Deliberately Later | `BRIEF.md` |
| Cloud sync | Deliberately Later | `BRIEF.md` |
| Loft, sweep, rib, surfacing | Surfacing is a brief non-goal | `BRIEF.md` |
| Sheet metal | Out of scope | `BRIEF.md` |
| Appearances and rendering | Out of scope | `BRIEF.md` |
| Motion studies, general assemblies beyond fixtures | Full multi-body and assemblies are v2; motion is not planned | `PLAN.md` |
| Wire EDM, additive, nesting, router specifics | Different products | none |
| Parasolid and native SolidWorks, Inventor or CATIA import | Need paid translators; the budget is $0 | `BRIEF.md` |
| Ellipse and sketch text | Little use in a 3-axis job shop. Engraving text exists in the engrave operation. | none |

---

## 4. What RayCAD does that is worth keeping distinct

- **It refuses to post stale work.** Toolpaths go stale when the model changes, and posting is refused while anything
  is stale, failed or broken. A reference review lists split, merged, repaired and broken references for confirmation.
- **It replaces an imported STEP with a revision.** Unchanged faces keep their names, and the affected operations are
  marked. None of the three competitors advertises this on the pages read.
- **The simulation names the problem and the line.**
  - Timeline markers jump to the move and the G-code line.
  - Checks cover rapids into stock and holder or shank collisions with stock, part and fixtures.
  - There is a gouge check against the design and a tool-too-short check with a suggested stick-out.
  - These checks give the same results on every hardware tier.
- **The feeds calculator respects the machine.** It caps feeds by machine power and torque and says which limit
  applied. The minimum-internal-corner-radius measure picks the tool.
- **Posts are plain JavaScript.**
  - Each post cites the control manual it follows.
  - Posts run in a sandbox, give byte-identical output, and come with a full user guide.
  - Every post is honestly marked unproven until someone has run it.
- **The shop owns its data.**
  - Plain-folder libraries can be shared on a network drive.
  - Files are local, with a crash journal.
  - It runs on weak hardware.
  - It is open source.

---

## 5. Sources

**Marks used below:**
- **F:** fetched and read.
- **S:** relied on the text of a search result for the page; the page itself was not opened.

Pages that could not be read are listed with the sites at the top of this report.

### SolidWorks and SOLIDWORKS CAM

- F https://www.goengineer.com/blog/solidworks-cam-overview-standard-vs-professional
- F https://www.goengineer.com/solidworks/cam
- F https://www.goengineer.com/blog/comparing-solidworks-packages
- F https://www.cati.com/?p=130118
- F https://camworks.com/camworks-is-powering-solidworks-cam/
- F https://blogs.solidworks.com/products/solidworks/whats-new-in-solidworks-cam-2020
- F https://blogs.solidworks.com/products/solidworks/whats-new-solidworks-cam-2018
- S https://www.solidworks.com/product/solidworks-cam
- S https://blogs.solidworks.com/solidworksblog/2018/11/solidworks-cam-professional-2019-adds-rest-machining-to-volumill.html
- S https://help.solidworks.com/2024/English/WhatsNew/c_wn2024_cam_probe_tool_output_options.htm
- S https://camworks.com/universal-post-generator/
- S https://www.goengineer.com/en-us/blog/solidworks-cam-features-and-allowable-operations
- S https://www.javelin-tech.com/blog/2019/09/solidworks-cam-standard-milling-setup-simulate-toolpaths/
- S https://help.solidworks.com/2022/english/SolidWorks/sldworks/r_sketch_toolbar.htm
- S https://help.solidworks.com/2026/English/SolidWorks/sldworks/c_Sketch_Text.htm
- S https://help.solidworks.com/2017/English/SolidWorks/sldworks/c_Mirror_Entities.htm
- S https://help.solidworks.com/2016/english/SolidWorks/sldworks/c_sketch_tools_top.htm
- S https://help.solidworks.com/2024/English/SolidWorks/Sldworks/c_Features_Top.htm
- S https://help.solidworks.com/2026/English/SolidWorks/sldworks/c_cosmetic_threads.htm
- S https://help.solidworks.com/2024/English/SolidWorks/sldworks/r_HIDD_DVE_HW_HOLE_SPEC.htm
- S https://help.solidworks.com/2026/english/solidworks/sldworks/t_Deleting_Faces.htm
- S https://help.solidworks.com/2015/english/SolidWorks/sldworks/hidd_dve_feat_move_face.htm
- S https://help.solidworks.com/2015/english/solidworks/sldworks/c_mass_and_section_properties_overview.htm
- S https://help.solidworks.com/2026/English/SolidWorks/Sldworks/c_sw_3d_interconnect.htm
- S https://help.solidworks.com/2018/English/WhatsNew/c_enhanced_import_export.htm
- S https://help.solidworks.com/2024/English/api/sldworksapi/SolidWorks.Interop.sldworks~SolidWorks.Interop.sldworks.IFeatureManager~HoleWizard5.html

### Autodesk Fusion

- F https://help.autodesk.com/cloudhelp/ENU/Fusion-CAM/files/2D-ADAPTIVE-READ.htm
- F https://help.autodesk.com/cloudhelp/ENU/Fusion-CAM/files/3D-STEEP-AND-SHALLOW-READ.htm
- F https://help.autodesk.com/cloudhelp/ENU/Fusion-CAM/files/MFG-DRILLING-OVERVIEW.htm
- F https://help.autodesk.com/cloudhelp/ENU/Fusion-CAM/files/GUID-A4AAF46E-F757-4797-A678-261C201D85F7.htm
- F https://help.autodesk.com/cloudhelp/ENU/Fusion-CAM/files/MFG-REF-DRILLING-CYCLES.htm
- F https://help.autodesk.com/cloudhelp/ENU/Fusion-CAM/files/MFG-REF-SETUP-STOCK.htm
- F https://help.autodesk.com/cloudhelp/ENU/Fusion-Designs/files/TPD-SUPPORTED-FILE-FORMATS.htm
- F https://help.autodesk.com/cloudhelp/ENU/Fusion-GenerativeDesign/files/GD-SKETCH-TOOLS.htm
- F https://help.autodesk.com/cloudhelp/ENU/Fusion-Model/files/SLD-MODIFY-SOLID-BODY.htm
- S https://help.autodesk.com/cloudhelp/ENU/Fusion-CAM/files/GUID75B6821B-DE26-4E3B-AF10-4A54131CD9E4.htm
- S https://help.autodesk.com/cloudhelp/ENU/Fusion-CAM/files/GUIDBE716640-5872-425C-AA96-4A9C2B71AA82.htm
- S https://help.autodesk.com/cloudhelp/ENU/Fusion-CAM/files/GUID09E44604-DAD8-47D6-ADC6-C100869DE724.htm
- S https://help.autodesk.com/cloudhelp/ENU/Fusion-CAM/files/GUID77067110-3D88-4DA7-B171-6B27F04CF8B3.htm
- S https://help.autodesk.com/cloudhelp/ENU/Fusion-CAM/files/GUID-B7EDA6D6-B7A2-4307-83A5-DA79C4DDA11A.htm
- S https://help.autodesk.com/cloudhelp/ENU/Fusion-CAM/files/MFG-TRIM-OVERVIEW.htm
- S https://help.autodesk.com/cloudhelp/ENU/Fusion-CAM/files/MFG-PROBE-WCS-OVERVIEW.htm
- S https://help.autodesk.com/cloudhelp/ENU/Fusion-CAM/files/MFG-PROBING-OVERVIEW.htm
- S https://help.autodesk.com/cloudhelp/ENU/Fusion-CAM/files/MFG-POST-PROCESSING-OVERVIEW.htm
- S https://help.autodesk.com/cloudhelp/ENU/Fusion-CAM/files/MFG-REF-NC-PROGRAM-SETUP-SHEET.htm
- S https://help.autodesk.com/cloudhelp/ENU/Fusion-CAM/files/MFG-TOOL-LIB-TYPES.htm
- S https://help.autodesk.com/cloudhelp/ENU/Fusion-CAM/files/MFG-MACHINE-MANAGE-COLLISION-CHECKS.htm
- S https://help.autodesk.com/cloudhelp/ENU/Fusion-360-API/files/PythonSpecific_UM.htm
- S https://help.autodesk.com/cloudhelp/ENU/Fusion-Drawing/files/DWG-REF-DRAWING-TAB.htm
- S https://help.autodesk.com/cloudhelp/ENU/Fusion-Drawing/files/DWG-SYMBOLS.htm
- S https://help.autodesk.com/cloudhelp/ENU/Fusion-Assemble/files/ASM-CONTACT-SETS.htm
- S https://help.autodesk.com/cloudhelp/ENU/Fusion-Sketch/files/SKT-SKETCH-CREATE-MIRRORS-PATTERNS.htm
- S https://help.autodesk.com/cloudhelp/ENU/Fusion-Model/files/SLD-RIB.htm
- S https://help.autodesk.com/cloudhelp/ENU/Fusion-Model/files/GUID-EC6CECCD-55C1-4B08-95E4-5B1EEDE78D07.htm
- S https://help.autodesk.com/cloudhelp/ENU/Fusion-GenerativeDesign/files/GD-CREATE-TOOLS.htm
- S https://www.autodesk.com/products/fusion-360/manufacturing-extension
- S https://www.autodesk.com/products/fusion-360/blog/changes-to-fusion-360-for-personal-use/

### Mastercam

- F https://www.mastercam.dk/mastercam/produkter/milling/sammenlign-versioner/ (Mastercam Denmark tier table)
- F https://www.mastercam.com/solutions/products/mill-solutions/
- F https://www.mastercam.com/community/blog/explore-the-latest-milling-enhancements-in-mastercam-2025/
- F https://my.mastercam.com/whats-new-2026/whats-new-2026_surfacetoolpaths/
- F https://www.mastercam.com/solutions/post-processors/
- F https://www.mastercam.com/community/blog/mastercam-probing-top-5-benefits-and-why-they-lead-to-smarter-machining/
- F https://www.mastercam.com/news/blog/5-mastercam-cad-features-you-need-to-know/
- S https://www.mastercam.com/support/technical-support/translators/
- S https://www.mastercam.com/solutions/add-ons/file-translators
- S https://www.mastercam.com/community/blog/what-is-dynamic-motion-and-should-i-be-using-it/
- S https://www.mastercam.com/community/blog/10-mastercam-2023-features-you-need-to-know/
- S https://mastercam.com/news/press-releases/mastercam-2022-released
- S https://www.mastercam.com/news/blog/accelerated-finishing-technology/
- S https://www.mastercam.com/news/blog/whats-new-in-mastercam-2020-model-prep/
- S https://www.mastercam.com/news/blog/3-benefits-of-using-machine-simulation/
- S https://www.mastercam.com/solutions/products/mastercam-2026-r2/
- S https://www.emastercam.com/tags/.net-hooks/ (community forum; API detail)
- S https://www.emastercam.com/tags/active%20reports/ (community forum; setup sheets)

### FreeCAD CAM

- F https://reqrefusion.github.io/FreeCAD-Documentation-html/wiki/CAM_Workbench.html (mirror; wiki.freecad.org blocked
  automated reading)
- S https://wiki.freecad.org/CAM_Post/en
- S https://wiki.freecad.org/CAM_FAQ
