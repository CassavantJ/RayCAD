# Writing an operation type

How an operation type of `src/cam` is built, tested and reviewed. The drilling type (`drill`, task T-035) was the
first one and is the example throughout; the milling types (T-052 to T-056) follow the same pattern. The contract is
`IOperationType` in `include/ray/cam.h`.

## The types

Sixteen types are registered (`registerBuiltinOperationTypes`, `src/cam/ops/builtin_ops.cpp`), each with its schema in
`schemas/ops/<type>.schema.json` (whose top `description` says what the type reads) and its rules in the header
`src/cam/ops/<type>.h`:

| Type | Task | Geometry it picks | What it does |
|-|-|-|-|
| `drill` | T-035 | holes | Spot drilling, drilling, peck drilling, chip breaking, tapping, boring and reaming as canned cycles; fine boring (G76) and back boring (G87, Haas G77) added by feature gap 10 |
| `face` | T-052 | none | Faces the whole top of the stock flat with parallel strokes, zigzag or one way, at one or more depths |
| `contour2d` | T-053 | edges and faces | Runs beside a chain of edges at one or more depths, with leads, roughing, finish and spring passes, tabs and cutter compensation |
| `pocket2d` | T-054 | faces (floors), or edges (an area's outline) | Clears the area above each floor with offset rings, islands left standing, helix, ramp or pre-drilled entry |
| `adaptive2d` | T-061 | faces (floors), or edges (an area's outline) | Roughs the area above each floor with constant-engagement passes (the engine of `src/cam/ops/adaptive2d`), helix, ramp, pre-drilled or open-edge entry, reduced feed where the load rises |
| `slot` | T-055 | faces (floors), or edges (a slot's outline) | Cuts each slot along its centre line with an end mill as wide as the slot, ramping into each depth |
| `chamfer2d` | T-055 | edges | Chamfers or deburrs the top edges of walls with the flank of a chamfer mill or a spot drill |
| `engrave` | T-056 | edges (or none) | Engraves along edges projected onto a plane and text of one or more lines in the RayCAD Single Line font |
| `threadmill` | T-056 | faces | Mills internal and external threads with a helix, single-form or multi-form tool, in one or more radial passes |
| `adaptive3d` | gap B3 | faces (optional) | Roughs the stock round a 3D part level by level with adaptive2d's constant-engagement engine, keeping the radial and axial stock to leave from every part of the part above each level (curved, sloped and overhanging faces included), flat, bull nose or ball end mill, helix, ramp or open-edge entry, extra levels on flat faces, rest machining from earlier operations |
| `parallel3d` | gap B3 | faces (optional) | "3D parallel finishing": straight passes at an angle one stepover apart (zigzag or one way, an optional cross pass at 90 degrees), the tip following the part as a drop-cutter finds it for the tool's true shape (flat, bull nose or ball end mill) with the radial and axial stock to leave, refined where the height changes fast so no move cuts below it; links stay down only where proven clear, else retract |
| `waterline3d` | gap B3 | faces (optional) | "3D waterline finishing": closed contours at Z levels one stepdown apart from the top down, where the tool's true shape touches the part with its stock to leave, kept where the part is steeper than a slope limit (shallow areas are left to `parallel3d`), climb or conventional, every point and move checked with the drop-cutter, arcs fitted where they check free, stepping down from level to level where proven clear |
| `scallop3d` | gap B3 | faces (optional) | "3D scallop finishing": passes one constant 3D stepover apart (given as a distance or as the scallop height a ball or bull nose's corner leaves), offset along the surface the tool's tip follows from the boundary inward, so the scallop stays about the same on flat, sloped and steep areas; flat, bull nose or ball end mill, climb or conventional, every point and move proven with the drop-cutter |
| `pencil3d` | gap B3 | faces (optional) | "3D pencil finishing": passes along the concave corners where a ball or bull nose touches the part at two points at once (internal edges, fillets smaller than its corner, the feet of walls and slopes), found where the drop-cutter's contact face changes in a valley of its surface and the faces meet at the corner angle or more, with optional offset passes either side a stepover apart along the surface; every point and move proven with the drop-cutter |
| `flatarea3d` | gap B3 | faces (optional) | "3D flat-area finishing": only the flat faces looking up, each at its own height with the axial stock, by offset rings (as `pocket2d`'s, with its coverage check and half rings) of a flat or bull nose end mill over the part of each face the tool reaches there with the radial stock from the walls; every ring proven against the drop-cutter with the tool grown by half the sample spacing; parts it cannot reach reported |
| `helicalbore` | feature gap 10 | holes | "Bore (helical)": mills a round hole or its counterbore to size with an end mill on one helix to depth, a flat circle at the bottom and an optional finishing pass (out to the wall, a circle, a helix up), climb or conventional, compensation in the computer, the control or for wear; refused when the clearance height is below the top of the stock, the part or a fixture. `pocket2d` was not used: it picks floors or outlines (a through hole has none) and clears in rings per step-down |

Areas bounded by picked edges (added after T-104, gaps G1 and G2 of `docs/proving/parts.md`): a part's outside cut
down to its bottom, a hole or slot through it, or the rest of a flipped part's outside has no floor face to pick.
`adaptive2d` and `pocket2d` with `area` "outside" ("Bounded by edges"), and `slot` with `slotFrom` "edges", take
instead every edge of a closed outline: each closed chain bounds one area, its floor at the edges' lowest point plus
`bottomOffset` ("Floor from the edges"). With the part inside the chain the area runs from it out past the stock (an
open area, entered from outside the stock); with the part outside it, the area is the chain's inside. Where the
outline is open above the floor (a step down to below it), the roughing area runs on across the chain, as an open
pocket's does past its open edges, so no skin of wall stock is left standing across the opening. The rule, the
side test and the refusals are in `src/cam/ops/edge_areas.h`; the depths and the area at each depth are then the
floors' (`area_depths.h`), and with stock carried from an earlier setup only the material left is cut. The default is
"floors" ("floor"), and both new parameters carry `"x-storeDefault": false` (below), so operations made before them
keep their params, state hashes and toolpaths byte for byte. The benchmark documents (`docs/proving/parts.md`) rough
their outsides and BP3's through slot this way; that page has the times and the sweep checker's figures before and
after.

Rest machining within a setup (gap A2 of `docs/reports/feature-gaps.md`): `adaptive2d` and `pocket2d` have
`restMachining` ("Rest machining"): "off" (the default), "previous" ("Earlier operations": what the operations before
this one in the setup's order leave) or "tool" ("A larger tool": what a tool of `restToolDiameter` and
`restToolCornerRadius` leaves in these areas). With "previous" the CAM engine generates (or takes from its cache) the
toolpaths of every operation before it that is not suppressed, simulates the setup's starting stock (a carried stock
included) through them at 0.25 mm and hands the operation the slices of what is left (`src/cam/stock.h` REST STOCK);
their input hashes are part of the operation's own, so an edit, a reorder or a suppression of one of them makes it
out of date, and its generation makes them first. "tool" is geometry inside the operation and assumes that tool
roughed the same areas to the same floors with no more stock to leave. Every approximation errs toward more material;
material thinner than 0.5 mm is not chased but is still material to linking. `adaptive2d` clears only the zone round
what is left (without its light pass along the walls); `pocket2d` keeps only the stretches of its rings that come near
it. Nothing left: an empty toolpath and a warning. The rules are in `src/cam/ops/rest.h`; the three parameters carry
`"x-storeDefault": false`, so documents made before them keep their params, hashes and toolpaths. `contour2d` has no
such option: a contour makes the wall, the skin it cuts is thinner than the rest model resolves, and a stretch left out
would leave the wall unfinished.

3D roughing (gap B3 of `docs/reports/feature-gaps.md`, the first 3-axis type): `adaptive3d` cuts levels from the top
of the stock down to the lowest point of the picked faces (none picked: of the part) plus the axial stock to leave, one
every stepdown and one on each flat face the tool reaches, and clears each level with adaptive2d's engine and linking.
What the tool must keep out of at a level is the part's SHADOW: the projection along Z of every part of the part above
the level less the axial stock, made from the part's mesh as a union of its clipped triangles' projections (no
heights are sampled, so a dome, a drafted wall or a sphere's equator between two levels is inside it), grown by the
radial stock and a margin for the mesh. The tool is taken as a cylinder of its radius from its tip up, which a ball or
bull nose lies inside. Picked faces bound the area: the tool's centre stays within their outline grown by its radius,
the stock and small allowances; with none picked it runs out past the stock's edge. Fixture bodies are kept clear like
the part. The rules are in `src/cam/ops/adaptive3d/op.h`; the 3D base it stands on, the part as a mesh in the WCS with
a BVH and the shadow of the mesh above a height, is `src/cam/ops/surface3d/` (the finishing types
below add a drop-cutter against the BVH). Its test (`tests/unit/cam/adaptive3d_test.cpp`) runs a part with an overhanging sphere
cap, a drafted boss and a pocket with a flat, a ball and a bull nose end mill through the invariant checker.

3D finishing (gap B3): `parallel3d` ("3D parallel finishing") and `waterline3d` ("3D waterline finishing") stand on a
drop-cutter (`src/cam/ops/surface3d/drop_cutter.h`): for the tool's axis at a point, the highest tip height at which the
TRUE tool (a flat disc, a quarter torus and a cylinder upward without end: flat, bull nose and ball end mills alike)
touches the part's mesh, found exactly against each triangle's vertices, facet (the tool's support point along the
facet's normal) and edges (the corner's contact along a line is a concave function, maximised by bisection on its
slope with an upper bound returned, or in closed form for a ball), over the mesh's BVH with pruning. What they share is
`src/cam/ops/surface3d/finishing.h`: the part and the fixtures meshed at a quarter of the tolerance; the surface D the
tip follows, which is the drop of the tool grown by the radial stock (a wider flat) plus the axial stock, raised by the
mesh's chord and 1 um, never below the part's lowest point plus the axial stock; the boundary (the picked faces'
outline seen from above, or the part's); the reach of the tool's body and holder (the part above the flutes beside the
tool, a shank or neck wider than the cut, the holder: tested along every move, not only at its ends, and the stretches
that reach one are left uncut with a warning); the fixtures (kept off like the part, but a pass is not run where only a
fixture holds the tool up, along its top or its walls: left out with a warning); and linking: rapids
only at or above the stock top (the feed plane or the stock top, whichever is higher), a descent to each pass at the
plunge feed (a vertical move ending at or above D is free, as the tool is a cylinder upward), stay-down links of at most
two tool diameters only where the tool grown by half the sample spacing is clear all along at the link's height (so the
whole link is proven clear, not sampled) and its move across is clear of the body and holder, else a retract to the
retract height (the clearance height when the rapid across is not proven clear there, and above it, with a warning,
when a fixture or the part reaches above the clearance height: never through it). `parallel3d` keeps the tool's centre within the outline grown by its boundary offset,
samples each pass every sample step, inserts mid-points where the chord would cut below D or leave more than half the
tolerance, makes a vertical wall or sharp edge a staircase proven by the grown tool, and merges points only while the
merged move stays within the window at every point checked; its passes stay lines. Its optional slope limits
(`minSlope`, `maxSlope`, added after gap B3, `"x-storeDefault": false`, so documents without them are unchanged) keep
only the stretches of each pass where the part's slope at the contact (the drop's contact triangle) lies between them,
cut at samples, each stretch a pass of its own linked as any. `waterline3d` finds each level's
contours by marching squares on a grid of drop-cutter heights, then places every point exactly on its grid edge with
the drop-cutter, pushes it half the tolerance into the free side, measures the slope across the contour, keeps the
steep points inside the outline (picked faces: grown by the tool's radius; none: the part's own outline, so not round
its outer walls or down its through holes unless the boundary offset grows it), and checks every move (fitted arcs, else the lines between
points, pushed out where a check fails) against the drop-cutter at most a quarter of the sample step apart; levels are
a constant stepdown by default, or (`stepdownMode` "scallop", with `scallopHeight`; added after gap B3, both
`"x-storeDefault": false`) chosen level by level from the slope at each kept contour point so the scallop between
neighbouring contours stays within the height (the step from the tool's corner radius and the slope, the stepdown the
largest; tried again closer when the next level's own points need it). The rules are in `src/cam/ops/parallel3d/op.h` and
`src/cam/ops/waterline3d/op.h`; the test (`tests/unit/cam/finish3d_test.cpp`) checks the drop-cutter against analytic
planes, edges, vertices, a meshed sphere and cylinder and brute force, and runs both types with flat, ball and bull nose
end mills, with and without stock to leave, on adaptive3d's part through the invariant checker and a second analytic
check of every move, with the surface's finish measured on a flat face, the sphere cap and the boss's drafted walls
(those in the slow tier, `ray_cam_finish3d_slow`); and, in the quick tier, a light gouge case, the reach of the flutes,
a neck, a shank and a holder beside a pillar, a fixture above the retract and the clearance heights, the directions and
the cross pass, picked faces with a boundary offset, a through hole, and the waterline's chords pushed out and left
out.

More 3D finishing (gap B3), on the same base, the surface D and `finishing.h`'s checks, reach, fixtures and linking,
plus two shared pieces: `src/cam/ops/surface3d/cl_grid.h` (D on a grid of nodes with the triangle each drop came
from, marching-squares contours of a field on that grid, a shortest-path distance along the surface D, the distance
to a boundary) and `src/cam/ops/surface3d/drape.h` (an XY polyline laid on D: parallel3d's sampling, refinement,
staircases and simplification on each straight edge, every point and chord proven against the exact drop-cutter, cut
where a fixture holds the tool up or its body or holder would reach the part). The grid only says where passes go; no
emitted point or move relies on it. `scallop3d` ("3D scallop finishing") measures the distance along D from the
boundary (the outline grown by the boundary offset, as parallel3d's) with Dijkstra on a 16-neighbour stencil (within
2.7 % on a plane, never short, so passes err closer), contours it every stepover (the stepover from a scallop height
h with corner radius c: 2 sqrt(h (2c - h))), places each contour point where the distance at that point equals the
level and restores the sharp corners where two fronts meet, pushes each convex corner out along its bisector so the
area outside it is no farther from a pass than s / 2, adds half-stepover passes beside ridges of the distance (where
two fronts meet below the next level), drops points where D stands vertical (left to `waterline3d`), and lays each
pass with the drape; climb puts the part not yet finished on the tool's right. Its rules are in
`src/cam/ops/scallop3d/op.h`; the test (`tests/unit/cam/finish3d_more_test.cpp`, `ray_cam_finish3d_more_tests`, the
invariant checker's cases in `ray_cam_finish3d_more_slow`) runs it on a part with a 25 degree ramp, a plateau, a boss
with a fillet smaller than the tools' corner, a sphere cap and a pocket, and measures the scallop square to the ramp
against the flat-face value. `pencil3d` ("3D pencil finishing", a ball or bull nose end mill) labels each grid node
with the part's face its drop came from; on every grid edge between two labels it bisects from the lower node to
where the contact changes, and keeps that point when D bends up there (a valley, not the ridge a convex edge makes)
and the faces meet at the corner angle or more (the larger of the contact triangles' normals and the turn of D's
profile, which covers a cliff of D whose upper contact lies on an edge); the points are joined cell by cell into
chains, moved half the tolerance to the lower face's side (so the chords across a curved corner do not climb the wall
beside it), and laid with the drape; offset passes are contours of the distance along the surface from the chains
(none round a chain's ends). Its rules are in `src/cam/ops/pencil3d/op.h`; its test, in the same file, finds the
boss's fillet all round, the pocket's floor-to-wall corner with a bull nose, and the ramp's 25 degree foot only when
the corner angle is below 25 degrees. `flatarea3d` ("3D flat-area finishing", a flat or bull nose end mill) takes
the part's planes square to Z looking up (picked, or all), groups them by height and cuts each level at exactly the
drop-cutter's height over it (the faces' mesh with the axial stock and the raise); the tool's centre stays in the
faces grown by the tool's flat less the shadow (`shadow.h`) of everything whose mesh rises above the level grown by
the tool's radius, the radial stock and a margin, and rings are that area shrunk a stepover at a time, with
`pocket2d`'s coverage rule (half rings where a band's middle would be left) and a warning for what the tool cannot
reach (under an overhang, narrower than the tool); every ring is sampled every 0.03 mm and proven with the tool grown
by half that, cut where a proof or the reach of the tool's body fails. Its rules are in `src/cam/ops/flatarea3d/op.h`;
its test covers the four flat faces of the same part at their heights, nothing cut off them, picks, and a face under a
bridge reported.

Leads for the 3D finishing types (added after gap B3; `parallel3d`, `waterline3d`, `scallop3d`, `pencil3d` and
`flatarea3d`): `leads` ("none", the default, "arc", "line", "vertical") and `leadRadius`, both
`"x-storeDefault": false`, so documents without them are unchanged. `finishing.h` LEADS adds to each pass a lead-in and
a lead-out tangent in XY to its first and last move: a quarter circle at the pass end's height (to the free side first
where the type knows one, then the other), a straight move along the tangent, or a quarter circle in the vertical plane
along it (down onto the pass, up off it, as straight moves). Every lead move is proven as the links are (samples whose
cutter, grown sideways to cover the gap to the next, is free at the move's lower height, not on a fixture, its body and
holder clear), the samples going out from the pass's end with a growth that halves where the tool is close to the part;
a lead that is not proven is left out and the pass keeps its vertical feed down, with a warning only when no pass end
got one. The tests (`finish3d_test.cpp`, `finish3d_more_test.cpp`) find leads at the dome part's open edges and round
the sphere cap, none where the passes end at the dome's foot or inside the round pocket, every lead clear of the
analytic part, and the invariant checker clean (slow tier).

Known limits of the types as they are: `pocket2d` takes the walls as vertical (the footprint at the floor);
`chamfer2d` and `engrave` take edges only (their generators refuse faces); geometry is picked on model faces and
edges, never on a sketch; and only `adaptive2d`, `adaptive3d` and `pocket2d` with rest machining know the material earlier
operations of the setup removed (without it `adaptive2d` and `adaptive3d` know only stock carried from an earlier setup, and the other
types know neither), so the others may cut air where an earlier operation already cut.

## Files

| File | What it holds |
|-|-|
| `schemas/ops/<type>.schema.json` | The parameters: names, types, ranges, defaults, titles, descriptions, editor annotations. The single source of all of them. |
| `src/cam/ops/<type>.h` | Private to src/cam and its tests: the rules in words (depths, levels, feeds, checks), the plan struct, the pure helpers tests call directly (`pointLengthNm`, `tapFeedMicronPerMin`). |
| `src/cam/ops/<type>_plan.cpp` | Reads the params, checks everything, recognises and orders the geometry, works out every level: `plan<Type>(GenerateInput, JobContext) -> Result<Plan>`. |
| `src/cam/ops/<type>.cpp` | The `IOperationType` and `<type>Toolpath(const Plan&) -> Toolpath`: moves from the plan, no kernel calls. |
| `src/cam/ops/builtin_ops.cpp` | One line per type in `registerBuiltinOperationTypes`, which the app calls (`src/api/cam_wiring.cpp`). |
| `src/cam/CMakeLists.txt` | The sources, and the type's name in `RAY_CAM_OP_SCHEMAS` so its schema is compiled in. |
| `tests/unit/cam/<type>_*_test.cpp` | Rules against hand-computed values, each rejection, goldens, end to end (below). |
| `tests/golden/toolpaths/<type>_*.rctp` and `.txt` | The goldens and their readable dumps. |

## Parameters

The schema file is compiled into the program (`src/cam/CMakeLists.txt` writes it into a generated source, as
`src/lib` does with its schemas). The type returns that text from `paramsSchemaJson()` (the operation panel, T-045,
builds its form from it and the API validates against it), and reads its parameters through the same text:

```cpp
static const std::shared_ptr<const OpSchema> schema = *OpSchema::load(embeddedOpSchema("drill"));
auto p = schema->read(op.paramsJson);   // InvalidArgument naming the parameter by its title
double peck = p->number("peck");        // the value given, or the schema's default
```

`OpSchema` (`src/cam/ops/op_params.h`) gives every property of the schema its value or its `default`, so the
generator never sees a missing key and the defaults cannot differ between the form, the API and the generator. It
checks `type` (number, integer, boolean, string) or `enum` (of strings) and the numeric limits, refuses a key the
schema does not have (a parameter of a newer RayCAD this one cannot honour), and requires a `default` on every
property. Keep parameters flat: one object of scalars.

Every property has a `title`, a `description` and a `default`. The operation panel (T-045, `src/ui/cam/operation_form.h`)
builds its form from the schema alone, with no code of its own for any type, so the schema is the whole contract
between a type and its editor.

### The schema subset the form edits

Top level: `type: "object"`, `properties`, `additionalProperties` (false), `required`, `title`, `description`,
`$schema`, `$id`, `$comment` and the `x-` annotations below. Any other top-level keyword (`allOf`, `anyOf`, `oneOf`,
`if`/`then`/`else`, `patternProperties`, `dependentRequired`, ...) is shown as a row saying the form cannot edit it.

A property is one of:

| Kind | Schema | Field |
|-|-|-|
| number | `"type": "number"`, optional `minimum`, `maximum`, `exclusiveMinimum`, `exclusiveMaximum` | a text field that takes expressions (below) |
| integer | `"type": "integer"`, the same limits | the same; the value must be whole |
| boolean | `"type": "boolean"` | a check box |
| choice | `"enum"` of strings (optionally with `"type": "string"`) | a list |
| text | `"type": "string"`, optional `minLength`, `maxLength`, `pattern` | a text field |
| points | `"type": "string"` with `"x-format": "pointsXY"` | a list of points (below) |

with `title`, `description` (the field's hint), `default`, `$comment` and the property annotations. Anything else
(`object`, `array`, `$ref`, `oneOf`, a type list, `const`, an enum of numbers, an `x-unit` the form does not know) gives
the property a row "cannot edit this parameter here" naming the reason; its stored value is kept unchanged. A property
without a `default` cannot be reset (OpSchema refuses such a schema anyway).

### Property annotations

- `x-unit`: the quantity of a number or integer. Stored values are always in these units, whatever the document's:
  - `length`: mm. The field shows the document's display unit ("10 mm", "0.3937 in") and takes what the feature panels
    take: a bare number in the display unit, a number with a unit (`mm`, `in`), an expression, parameter names
    (`doc::evaluate`, kind Length). Limits are mm and shown converted.
  - `angle`: degrees. A bare number is degrees; `deg` and `rad` and expressions work (kind Angle).
  - `time`: seconds. A bare number is seconds; a trailing `s`, `ms` or `min` is read; the rest is a plain expression.
  - `count`: a plain number or expression without units (kind Unitless); also the meaning of no `x-unit`.
  - `percent` (added after M3): a number in percent, stored as the number of percent (45 for 45 %). The field shows
    "45 %" and takes a bare number, a number with `%`, or a plain expression; its limits (`minimum`, `maximum`, ...)
    are checked and shown in percent ("Must be at least 5 %"). Say in the description what it is a percentage of
    (pocket2d: "of the tool diameter"); the title needs no "(%)".
- `x-enumTitles`: the labels of a choice's `enum` values, an array of strings of the same length and order. A list of
  another length is a schema problem: the form shows the values themselves. Keep them short (a word or two): the
  detail goes in `x-enumDescriptions`.
- `x-enumDescriptions`: optional, a detail line for each of a choice's `enum` values (such as the G codes a cycle is
  written as), an array of strings of the same length and order; `""` for a value without one. The form shows it
  under the title in the open list and in the field's tooltip, never in the field itself. A list of another length is
  ignored.
- `x-format` (added after M3): what a text holds. `pointsXY`: a list of points on the setup's XY plane (work
  coordinates), stored in mm whatever the document's unit as `x y` pairs separated by `;` (`"20 15; 60 15"`; a comma
  between x and y and a leading `+` also read; numbers are fixed-point, no exponent). The form shows it as a list: one
  line per point with X and Y fields that show and take lengths as length fields do (the display unit, units,
  expressions), a remove button per point, an add button (a point at 0, 0 to type over), and a button that makes
  clicks in the view add points (the panel's selection filter takes faces and vertices: a face of a hole recognised
  along the setup's Z gives the hole's centre, a vertex itself, any other face the point clicked; picking geometry
  stops meanwhile). The points of every relevant points parameter are drawn in the view while the panel is open (a
  cross at the stock's top, a dashed line down through it). A text not edited is stored back exactly as it was; once
  a point is edited, added or removed the text is written again as `x y; x y`, the points not edited keeping their
  numbers as written, a point typed or added written with at most six decimals (a nanometre). A stored text that does not read as points
  (a document typed by hand) is shown as a text field with the reason until it does. The type parses the text itself
  (pocket2d: `parsePointList`); the form reads the same grammar. A format the form does not know is edited as plain
  text.
- `x-multiline` (added after M3): `true` on a text makes its field a text area of several lines: Enter is a line
  break (stored as `\n`), Ctrl+Enter accepts the panel as Enter does in other fields, Esc cancels. `maxLength` and
  `pattern` apply to the whole text, line breaks included. The type says in its description what a line break means
  (engrave: the next line of text).
- `x-relevantWhen`: `{ "<property>": [values...], ... }`. The property matters only when every named property is
  relevant itself (so relevance is transitive) and has one of the listed values. Each named property must be a choice
  (values are its enum strings) or a boolean (values are `true` / `false`) of the same schema; a name that is not, or a
  value not in its enum, is a schema problem the form reports. A property that is not relevant is hidden and not
  validated by the form; its value stays as it was (or its default) and is stored, so the type must give it no
  meaning in that case. (The validators of the repository have no `if`/`then`, so this is an annotation.) A name
  starting with `@` is not a property but a fact about the operation that the panel gives the form
  (`SchemaFormModel::setContext`), with string or boolean values: `@sketchCurves` is `true` when the operation has
  sketch curves (chamfer2d's `sketchMaterial` shows only then). A fact the panel does not give hides the property.
- `x-storeDefault` (added after T-104): `false` on a property keeps its default out of the stored params when an
  operation is added or edited without it (`api::schema::fillDefaults`; every other property's default is written into
  the document). For a parameter added to a type after documents exist: operations that do not set it keep their
  params, state hashes and toolpath input hashes; every reader (`OpSchema`, the form) takes its default.

### Top-level annotations

- `x-propertyOrder`: the order of the form, an array of property names; properties it does not list follow in key
  order (canonical JSON sorts keys), names that are not properties are ignored.
- `x-heightsUsed`: the members of `Operation::heights` the type reads, each with the reference it is measured from:
  an object `{ "<height>": "<reference>", ... }` whose keys are a subset of `clearance`, `retract`, `feedPlane`, `top`,
  `bottom` (the older form, an array of those names, still reads, with no reference known). Absent means all five,
  references unknown. Only these are shown, each with its reference as a hint under the field. The references:
  - `stockTop`: the top of the setup's stock box ("from stock top");
  - `partTop`: the highest point of the setup's part bodies ("from part top");
  - `workZero`: absolute WCS Z, the work offset's zero ("from work zero");
  - `eachPick`: each picked element's own height: a hole's top, a chain of edges' height, a face's height ("from each
    hole's top", "from the picked edges", "from the picked faces", "from the picked edges and faces", by
    `x-geometry`'s kind);
  - `highestPick`: the highest of the picked elements ("from the highest hole top", "from the highest pick").
  The commands store all five; the panel gives an unused height the value of the nearest used one before it in the
  order clearance, retract, feedPlane, top, bottom, else of the nearest used one after it (drill: `feedPlane` =
  `retract`, `bottom` = `top`), and the type must not read them.
  Order: the document's commands check no order (the document has no operation registry). The API (and the panel
  before it) refuses, for a registered type, only an order every operation of the type would refuse whatever its
  geometry: of two heights the type uses, the one earlier in that order below the later one when both are measured
  from the same reference, or the earlier from `highestPick` and the later from `eachPick` (the highest pick has both).
  Every other order (heights from different references, such as face's `bottom` from the part top against its `top`
  from the stock top, and the absolute levels against the stock or the part) is the type's own validation's to judge,
  with a message naming the references; every type must make that check (docs above: "heights out of order").
- `x-cuttingUsed`: the members of `Operation::cutting` the type reads, a subset of `rpm`, `clockwise`, `feedCut`,
  `feedPlunge`, `feedRamp`, `feedLeadIn`, `feedLeadOut`, `coolant`; absent means all. Only these are shown; `rpm` and
  `feedCut` are always required by the commands, and an unused feed is stored as the cut feed.
- `x-geometry`: what the geometry picker selects, `{ "kind", "count", "description" }`:
  - `kind`: `hole` (a face of a hole recognised along the setup's Z, `recognizeHoles`; a click on any face of the hole
    picks it and the operation stores the hole's bore wall, one reference per hole), `face`, `edge`, or `none` (the
    type takes no geometry); or a list of kinds when the type takes several (added after M3): `["edge", "face"]`
    (contour2d: chains of edges, or the loops of planar faces). The selection filter then takes every kind listed,
    the picks are stored in the order they were made, and the panel lists them grouped by kind, each kind under a
    heading, with the count by kind ("2 edges, 1 face"). `hole` stands alone (a click on a face of a hole would be
    ambiguous): in a list with other kinds the panel drops it and says so in the geometry prompt, as it does for a
    name it does not know. Declare a kind only when the generator handles it; the generator still names a pick it
    cannot use;
  - `count`: `one`, `oneOrMore` or `any` (zero or more); OK needs at least one for `one` and `oneOrMore`;
  - `description`: the prompt shown above the list.
  Absent means `{ "kind": "none" }`.
- `x-toolTypes`: the tool types (the library's `type` names, `flatEndMill`, `drill`, `tap`, ...) the tool picker
  offers first: an array, or `{ "property": "<choice>", "values": { "<value>": [types], ... }, "default": [types] }`
  when they depend on a choice (drill: by `cycle`). Other tools are listed after a "Show every tool" switch; the type's
  `validate` stays the judge. Absent: every tool.

Lengths are stored in mm, times in seconds; the operation's own `Heights` and `CuttingData` are not params. Say in
the schema's top `description` what the type reads from them and what it ignores (drill ignores `feedPlane` and
`bottom`), and give `x-heightsUsed` the reference of each height it reads.

### Feeds the panel offers

"Use calculated" fills `rpm` and `feedCut` from `computeFeeds` for the tool, the setup's material and its machine.
`computeFeeds` has no rule for plunge, ramp and lead feeds, so the panel offers fractions of the cut feed as editable
defaults and says so: plunge 50 %, ramp 75 %, lead-in and lead-out 100 %. What it wrote is kept with the operation
(`Operation::calculated`, a record in no input hash), so the panel tells calculated values from typed ones.

## validate and generate

`validate` is cheap and runs before every generation; `generate` runs on a worker. Both call the same plan function,
so they cannot disagree:

```cpp
Status validate(const GenerateInput& in) const override {
    JobContext ctx;                       // validate has no job
    auto plan = planDrill(in, ctx);
    return plan ? Status{} : tl::unexpected(plan.error());
}
Result<Toolpath> generate(const GenerateInput& in, JobContext& ctx) const override {
    auto plan = planDrill(in, ctx);       // the same checks, then the moves
    ...
    return drillToolpath(*plan);
}
```

The plan does every check and every piece of geometry work once, and returns the first problem in words a machinist
reads ("The 7 mm drill is larger than the 6.6 mm hole at X15 Y15"; "At the hole at X15 Y15 the tool goes 22.803 mm
deep, but its flutes are 20 mm long"). Name places by WCS coordinates, tools by size and kind, parameters by their
title. Codes: `InvalidArgument` for what the user changes in the operation, `ToolpathFailed` for geometry or a
machine that cannot do it, `Internal` for a bug or out of memory.

Errors and warnings: `Status` cannot carry warnings, so a problem is an error when the toolpath would be wrong or
unsafe (a tool larger than the hole, a tap whose thread does not match the hole's, flutes or stick-out too short for
the depth, heights out of order, a clearance below the stock, a hole not reachable, a spindle speed beyond the
machine), and a warning when the toolpath is right but the user should know (a hole without a thread spec, a drill
point left in a flat floor, a point going below the modelled one, no rigid tapping). The plan collects warnings in a
fixed order and `generate` puts them in `Toolpath::warnings`, which the engine keeps with the toolpath and the UI shows
with it; they are not part of the RCTP bytes.

Rules for the generator:

- read only `GenerateInput`: the reduced tool, holder and machine (`generatorTool` and friends: only what the input
  hash covers; if a type needs another field, add it there and to the hash, with a test that the hash changes), the
  operation (never its name or template), and the resolved geometry. No clock, tier, thread count or locale;
- geometry: match `geom.selected` (with `selectedShapeIndex`) against what the type recognises in `geom.partShapes`
  (holes: `recognizeHoles(shape, geom.wcsFromModel, ctx, holeOptionsFor(geom, part))`, matching a selected face
  against `RecognizedHole::faces`); a selected element that is not usable is an error saying where it is;
- integer nanometres for every coordinate as early as possible; `dmath` for trigonometry; round with a stated rule
  (`toNm`, half to even) once, and say in the header which value is rounded where;
- poll `ctx.cancel` in loops over geometry.

## Tests and goldens

For each type:

1. **Rules against hand-computed values**: every formula of the header with the arithmetic written out in the test,
   to the tolerance the acceptance asks (drill: point length and breakthrough to 1 um, the tapping feed exactly).
2. **Each rejection on its own**: one case per check, asserting the code and the words, and that `generate` refuses
   with the same message (`drill_validate_test.cpp`).
3. **The invariant checker on every toolpath**: `tests/unit/cam/invariants/toolpath_invariants.h` (`checkToolpath`:
   the canned-cycle rules plus rapids over the stock, the floor, machine travel and feeds). Extend it with general
   rules your type needs, written from `cam.h`, never from `src/cam`.
4. **Goldens**: a small kernel-built part and at least one corpus part, one golden per mode. Each golden is
   `tests/golden/toolpaths/<name>.rctp` plus `<name>.txt` (`tests/unit/cam/toolpath_dump.h`: every move on one line,
   lengths exact in mm). The test checks that a fresh toolpath gives both files byte for byte and that the `.txt`
   says what the `.rctp` holds. To make them again after a reviewed change, run the golden cases with
   `RAY_UPDATE_TOOLPATH_GOLDENS=1` and review the `.txt` diff; never edit a golden by hand.
5. **End to end**: a part built by features, the operation added by commands, generated by the engine with
   `registerBuiltinOperationTypes`; an edit makes it Stale and it regenerates; whatever the type reads beyond the
   geometry (drill: the hole's thread) makes it stale when it changes.
6. **The chain** once per type family: the toolpath through `sim::buildBackplot` and the post host with the test post
   (`tests/unit/post/posts/iso-test.post.js`) against a committed G-code golden.

## Sketch curves (gap B7)

contour2d, pocket2d and adaptive2d with `area` "outside" ("Bounded by edges"), engrave, chamfer2d and slot with
`slotFrom` "edges" take the curves of a sketch as well as edges of the model, and drill takes its points and circles
(Operation::sketchGeometry). In the operation panel, the sketch row adds every curve and point of a sketch, or, with
its pick button, draws the sketches in the view: a click on a drawn curve adds or removes it (the curve under the
pointer is drawn stronger and named in the panel), Shift+click every curve joined to it end to end. Markers are the
fallback where a click on the drawing cannot reach: every standalone point, and curves under 16 px long on screen.
Curves are lines, arcs, circles, splines, ellipses and slots (a slot entity is its two sides and two end half circles;
an ellipse is 16 cubic pieces within a few nanometres of it, an elliptical arc as many as its angle needs, each
picked together); construction geometry is left out. The
curves are machined where the sketch is now, on its plane: a sketch edit makes the operation out of date, and a curve
deleted from the sketch makes its reference broken.
- With only sketch curves, the operation does not check the part bodies for gouges (the sketch says what is cut);
  fixtures still are. The operation panel and the setup sheet say so for every such operation.
- A closed chain of sketch curves is cut inside (a pocket, hole or slot drawn in the sketch) down to `bottomOffset`
  below the sketch plane; a slot's outline counts as its walls. A contour needs its tool side set.
- Drilling at sketch points (standalone points) and circle centres takes `depthFrom` "value": the model has no hole
  there to give a depth.
- A setup may have no part body when its stock is a solid body (a plate or soft jaw machined from sketch curves alone).
- chamfer2d on sketch curves has no wall to show the material's side: the outline must close, and its
  `sketchMaterial` says whether the material is inside it (a plate's or boss's outline) or outside it (a hole's or
  pocket's rim). The width is `width`, the depth follows from the tool's angle, as on the model.
- An ellipse's own centre and axis points are not places to drill.
Tests: tests/unit/cam/sketch_geometry_test.cpp (contour2d, pocket2d, adaptive2d, engrave, slot, chamfer2d, drill, a
setup without part bodies, slot entities, ellipses and points), the operation panel's sketch row
(tests/ui/cam/operation_test.cpp) and a setup without a part body in the setup panel (tests/ui/cam/cam_test.cpp).

## Repeating an operation (gap row 2.10)

Any operation can repeat its toolpath (Operation::pattern, cam.h OpPattern; the operation panel's Repeat section; the
commands' "pattern"): on a grid (copies along X and Y with their spacing) or round a centre (copies, the angle between
them, 0 for a whole turn spread evenly, and the centre in the WCS). The type generates the first copy from its geometry
as always; the CAM engine adds the others (src/cam/pattern.h), each linked by a rapid up to the toolpath's highest
point, across and down to the next copy's start. The pattern is in the operation's input hash only when it has one, so
every other operation keeps its hash. The type checks the first copy only, and the toolpath says so in a warning: the
setup's simulation checks the others against the part, the fixtures and the stock. Copies turned about the centre
refuse arcs outside the XY plane (they cannot be turned about Z).

Mirror is not a copy of the toolpath: a reflected toolpath would cut the other way round (climb becomes conventional)
and swap G41 and G42. Instead the engine runs the type a second time on its geometry reflected in a vertical plane of the
WCS (across X at a given X, or across Y at a given Y): the part, fixture and sketch shapes by kernel::mirrored (the picks
keep naming the same faces and edges of the reflected bodies), the stock box, the in-process stock slices and the sketch
holes. The type cuts the reflected feature as its parameters say, and the two toolpaths are linked as copies are. The
second is checked against the reflected part, which is the real part only where the part is symmetric about the plane;
a warning says so, and the simulation checks it against the real part. Tests: tests/unit/cam/pattern_test.cpp, and the
panel in tests/ui/cam/operation_test.cpp ("a pattern of an operation").

## Trimming a toolpath (gap B16)

Any operation but drilling can have passes and regions removed from its generated toolpath (the CAM workspace's
"Edit toolpath..." trim mode; the command `cam.operation.trim`, `{"id", "edits": [...]}`, which replaces the list whole,
`[]` clearing it). The edits are not parameters of the type: they are stored in the operation's `extraJson` under
`"toolpathEdits"` (an array, in the order made), never in `params`, so no schema has them, the form never shows them,
`OpSchema::read` never sees them, and a template made from the operation does not carry them. Each is
`{"kind": "pass", "x", "y", "z", "pass"?, "moves"?}` (remove the pass through that WCS point, mm: the middle of the
picked pass's nearest Cut move; its index and move count when picked) or `{"kind": "region", "polygon": [[x, y], ...],
"zMin"?, "zMax"?}` (remove the cutting moves, or the parts of them, inside the polygon of the WCS XY plane, between the
Z limits when given). The input hash covers them only when an operation has some, so every other operation keeps its
hash; clearing them gives the operation its old bytes and hash back.

The CAM engine applies them after the type (and a pattern) made the toolpath (src/cam/toolpath_edit.h has every rule),
so they apply again after any regeneration. A type does nothing for this, but what it relies on:

- A pass is a run of cutting moves (roles Cut, Plunge, Ramp, LeadIn, LeadOut); a rapid or a Link, Retract or Approach
  move ends it. A type that links through linking (link.h) already makes its toolpaths this way.
- A pass edit removes the pass whose Cut moves pass within 0.05 mm of its point (a quarter of the tool radius for a tool
  under 0.4 mm); when a parameter change moves or removes that pass, the edit is reported in the toolpath's warnings
  and removes nothing.
- Everything before the first removal stays as the type made it. After it, the kept pieces are linked again through
  linking on the stock box, with only the kept cuts counted as cut: entries into material ramp along the piece at the
  type's `rampAngle` (else the steepest of its own ramps, else 2 degrees), or plunge only with a tool that cuts at its
  centre; a piece no entry reaches is left out with a warning. The 3D finishing types (parallel3d, waterline3d,
  scallop3d, pencil3d, flatarea3d), whose linking takes the part alone as material, keep their links where nothing
  was removed between two passes and otherwise go straight up, across at the travel height and straight down over the
  next piece's start.
- Compensation in the control: a compensated pass is kept only whole (its own lead-in and lead-out).
- Canned cycles and dwells are never trimmed: the command refuses edits on a `drill` operation, and the engine leaves
  any toolpath with cycles as it is, with a warning.
- Not checked again: the load of a cut after a removed one (it may meet material the removed cut would have taken; a
  warning says so) and the engagement statistics.
- Patterns (a linear or circular pattern's copies, a mirrored copy): the edits apply to the whole toolpath after the
  pattern, in the setup's WCS. A pass edit holds a point of the pass picked, so it removes that pass of the copy the
  user picked and the same pass of every other copy stays; a region removes what lies inside it, whichever copy that
  is (one drawn over one copy trims that copy only; to trim every copy alike, draw one over each). Several parts in a
  setup (the setup's parts, by work offsets or moved in the program) run the one toolpath, so they all get its edits.
- What the edits did ("Trimmed: 1 pass removed: ... of the ... mm of cut taken out ...") is a note, not a warning:
  it is the one entry of the toolpath's warnings that begins with "Trimmed: " (the toolpath has no list of notes), and
  the CAM tree shows it in the neutral colour under the row, the operation panel not at all. The warnings that call for
  attention stay warnings (an edit that no longer matches, a piece left out, the load not checked again).
- The engine keeps the toolpath before the edits too, under the input hash the operation would have without them (the
  hash it has when they are cleared): a change of the edits alone (Apply in the trim mode, its undo, clearing them)
  applies them to that toolpath and does not generate it again, to the same bytes as a generation from scratch.

Tests: tests/unit/cam/toolpath_edit_test.cpp (pocket2d, contour2d and parallel3d through the invariant checker; a
pass and a region on a linear pattern's and a mirror's copy), tests/unit/cam/trim_document_test.cpp (the command,
undo, save, the hash, the engine, the post; a change of the edits alone not generating again), and the trim mode in
tests/ui/cam/trim_test.cpp (the note under the row; the list following undo and redo while the mode is open).
