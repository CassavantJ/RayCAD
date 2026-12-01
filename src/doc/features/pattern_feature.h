// The "linear_pattern" and "circular_pattern" feature types (feature gap 7), private to src/doc and its tests.
//
// Both copy either earlier features of one body ("features": [<feature id>, ...], "body": <body id>; extrudes and
// revolves that join or cut, and holes, each copy joined or cut as the feature was: replicate.h FEATURES) or whole
// bodies ("bodies": [<body id>, ...]; the copies join their body, as separate solids where they do not touch). Counts
// include the original and are whole numbers or expressions of kind count; lengths and angles are numbers or
// expressions as everywhere.
//
// linear_pattern {"direction": <direction>, "count": <count>, "spacing": <length>, "reverse": <bool>,
//                 "direction2": <direction>, "count2": <count>, "spacing2": <length>, "reverse2": <bool>}
//   A grid of count x count2 places (the second direction optional), `spacing` apart along each direction.
//   <direction>: {"principal": "x" | "y" | "z"} or {"edge": <reference to a straight edge>} (from its start to its
//   end).
// circular_pattern {"axis": <axis>, "count": <count>, "angle": <angle, default 360 deg>, "reverse": <bool>}
//   `count` places about the axis: a full turn spaces them evenly (360 / count apart); a smaller angle spreads them
//   from the original to `angle` (angle / (count - 1) apart). Right-handed about the axis, against it with "reverse".
//   <axis>: {"principal": "x" | "y" | "z"} (through the origin), {"edge": <a straight edge, or a circle or arc: its
//   axis>} or {"face": <a cylindrical or conical face: its axis>}.
// Naming: replicate.h NAMING. A direction or axis reference that is Broken or Repaired fails the pattern with a
// message; Split and Merged ones are used with a warning.
#pragma once

#include <ray/document.h>

#include <memory>
#include <string_view>

namespace ray::doc::features {

inline constexpr std::string_view kLinearPatternType = "linear_pattern";
inline constexpr std::string_view kCircularPatternType = "circular_pattern";

std::unique_ptr<IFeatureType> makeLinearPatternFeatureType();
std::unique_ptr<IFeatureType> makeCircularPatternFeatureType();
std::string_view linearPatternPropsSchema();
std::string_view circularPatternPropsSchema();

} // namespace ray::doc::features
