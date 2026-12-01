// The "shell" feature type (feature gap 7), private to src/doc and its tests.
//
// Props: {"faces": [<face reference>, ...], "thickness": <length>, "outward": <bool, default false>}
// Hollows the body the faces are on, leaving walls `thickness` thick; the faces are removed, so the shell is open
// there. Inward (the default) the walls lie inside the body's outer surface; outward, outside it
// (kernel::shell: arc joins). The faces resolve like a fillet's edges (face_refs.h); Split and Merged faces are used
// whole with a warning, Broken ones fail the feature with a message. A shell OpenCASCADE cannot build (a wall thicker
// than a concave radius or a narrow part allows) fails with the kernel's message and leaves the body as it was.
// Naming: the kernel's history; the inner walls are Generated from the faces they offset.
#pragma once

#include <ray/document.h>

#include <memory>
#include <string_view>

namespace ray::doc::features {

inline constexpr std::string_view kShellType = "shell";

std::unique_ptr<IFeatureType> makeShellFeatureType();
std::string_view shellPropsSchema();

} // namespace ray::doc::features
