# RayCAD user documentation

Written for machinists and shop leads. Each page describes what RayCAD does today and says where something has not
been checked.

**No RayCAD post-processor has been run on a real machine control yet.** Prove every program before cutting metal: air
cut, single block through the first tool, soft material, then metal (`getting-started.md`, `post-editing.md`).

| Page | What it covers |
|-|-|
| `getting-started.md` | From a STEP file to a posted drilling program, step by step, with pictures |
| `post-editing.md` | Making your own copy of a post-processor, changing it, checking it; the full `post_api.d.ts` reference |
| `library-sharing.md` | Tools, holders, materials, machines, posts and templates in a shared network folder |
| `files-and-recovery.md` | The `.raycad` file, locking, exports, and getting work back after a crash |
| `drawings.md` | 2D drawings of a part: views on a sheet, the title block, PDF and DXF output |
| `reference-geometry.md` | Datum planes, axes and points: their modes, picking them in the view |
| `end-conditions.md` | Where an extrude or a revolve stops: up to a face, the next material, a vertex, two directions |
| `patterns-and-body-tools.md` | Mirror, linear and circular patterns, shell, draft and split body |
| `rib-sweep-loft.md` | Ribs, sweeps (with a twist or a guide) and lofts (with holes) |
| `fillets.md` | Fillets (constant, variable, between faces) and chamfers |
| `stl-import.md` | STL meshes as reference bodies: importing, moving, using as stock |

The pictures in `images/` are made by `screenshots/make_screenshots.py` from the app and its end-to-end CAM test, so
they can be made again when the window changes. It runs only with `RAY_TEST_SCREEN` naming a secondary screen
(README, "Which tests to run"), never on the primary one:

```bat
set RAY_TEST_SCREEN=DISPLAY3
python docs\user\screenshots\make_screenshots.py
```
