// The "rib", "sweep" and "loft" feature types, private to src/doc and its tests.
//
// rib  {"sketch": "<sketch id>", "entities"?: ["<line id>", ...], "thickness": <length>,
//       "sides"?: "both" (default) | "first" | "second", "flip"?: false, "target": "<body id>"}
//   Each line of the sketch (the ones listed; every line that is not construction when absent) grows in the sketch
//   plane, square to itself, toward the body until it meets it, as a wall `thickness` thick: centred on the sketch
//   plane ("both"), or on the side its normal points to ("first") or the other ("second"). "flip" grows it the other
//   way (it grows toward the centre of the body's box by default). Built as a long slab cut by the body, keeping the
//   piece that touches the line (kernel::selectSolids), joined to the body. A rib that never meets the body, or whose
//   line lies in the material, fails with a message.
//   (additive) "direction": "normal" grows each line square to the sketch plane instead (toward the body along the
//   normal, or against it), as a wall `thickness` wide across the line in the plane: centred on the line ("both"), or
//   to its left seen down the normal ("first") or its right ("second"). "parallel" (the default) is the above.
// sweep {"sketch", "regions"?, "operation", "target" (as extrude), "path": {"sketch": "<sketch id>",
//        "entities"?: [ids]} | {"edges": [<edge reference>, ...]}}
//   The profile regions moved along the path (kernel::sweep): the path sketch's lines, arcs and splines (the listed
//   ones; all that are not construction when absent), or model edges (lines and arcs), as one chain.
//   (additive) "twist": <angle>: the profile turns that much about a straight path from its start to its end;
//   "guide": {as "path"}: a guide curve the profile's outline follows, scaled as it goes (it starts on the outline;
//   run from its end nearer the path's start); not both, and a profile with holes takes no guide (kernel::sweep with
//   SweepOptions).
// loft {"sections": [{"sketch": "<sketch id>", "region"?: ["<entity id>", ...]}, ...] (two or more), "ruled"?: false,
//       "operation", "target"}
//   Through each section's region (the one its entities pick; the sketch's only region when absent), in order. A
//   region with holes is lofted with them when every section has as many (kernel::loft pairs them).
// Sweep and loft join, cut, intersect or make a body as extrude does (buildSweep), their faces named from their sweep
// origins (profile curves and caps).
#pragma once

#include <ray/document.h>

#include <memory>
#include <string_view>

namespace ray::doc::features {

inline constexpr std::string_view kRibType = "rib";
inline constexpr std::string_view kSweepType = "sweep";
inline constexpr std::string_view kLoftType = "loft";

std::unique_ptr<IFeatureType> makeRibFeatureType();
std::unique_ptr<IFeatureType> makeSweepFeatureType();
std::unique_ptr<IFeatureType> makeLoftFeatureType();
std::string_view ribPropsSchema();
std::string_view sweepPropsSchema();
std::string_view loftPropsSchema();

} // namespace ray::doc::features
