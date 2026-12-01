// The "split_body" feature type (feature gap 7), private to src/doc and its tests.
//
// Props: {"body": <body id>, "plane": {"principal": ...} | {"datum": ...} | {"face": <planar face reference>},
//         "newBody": <body id>}
// Cuts the body in two along the plane: the part on the side the plane's normal points to becomes the new body
// `newBody` (the add command lists it), the rest stays the body. Built as two booleans of the body with a box that
// fills the normal side of the plane well past the body (kernel::extrude of a square on the plane): an intersection
// for the new body, a cut for the body itself. A plane that misses the body fails with a message saying which side
// the body lies on. Naming: each piece keeps the names of the body's elements it holds (split elements as naming's
// split names); the faces on the plane are named from the box's face (role "split").
#pragma once

#include <ray/document.h>

#include <memory>
#include <string_view>

namespace ray::doc::features {

inline constexpr std::string_view kSplitBodyType = "split_body";

std::unique_ptr<IFeatureType> makeSplitBodyFeatureType();
std::string_view splitBodyPropsSchema();

} // namespace ray::doc::features
