// The "mirror" feature type (feature gap 7), private to src/doc and its tests.
//
// Props: {"plane": {"principal": "xy" | "yz" | "xz"} | {"datum": <datum plane id>} | {"face": <planar face reference>},
//         and either
//           "features": [<feature id>, ...], "body": <body id>      mirrored copies of earlier features of that body
//         or
//           "bodies": [<body id>, ...], "merge": <bool, default true>, "newBodies": [<body id>, ...]
//                                                                   mirrored copies of whole bodies
// Features: each feature (an extrude or revolve that joins or cuts, or a hole) is built again on the far side of the
// plane and joined to or cut from the body as it was (replicate.h FEATURES). Bodies: with "merge" the mirror image
// joins its body (fused where they overlap, else a second solid of the same body); without it, image i is the new body
// newBodies[i] (the add command lists them). Naming: replicate.h NAMING.
#pragma once

#include <ray/document.h>

#include <memory>
#include <string_view>

namespace ray::doc::features {

inline constexpr std::string_view kMirrorType = "mirror";

std::unique_ptr<IFeatureType> makeMirrorFeatureType();
std::string_view mirrorPropsSchema();

} // namespace ray::doc::features
