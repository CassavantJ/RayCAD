// The "draft" feature type (feature gap 7), private to src/doc and its tests.
//
// Props: {"faces": [<face reference>, ...], "neutral": {"principal": ...} | {"datum": ...} | {"face": ...},
//         "angle": <angle>, "reverse": <bool, default false>}
// Tilts the faces (planar, cylindrical or conical, all on one body) by `angle` about their lines on the neutral plane.
// The pull direction is the neutral plane's normal ("reverse" turns it round); a positive angle takes material from
// the side the pull direction points to, so the part narrows that way (kernel::draft, BRepOffsetAPI_DraftAngle). A
// face that cannot be drafted, or a draft OpenCASCADE cannot join to its neighbours, fails with a message and leaves
// the body as it was. Faces resolve as for the shell (face_refs.h). Naming: the kernel's history (each drafted face
// Modified to its tilted self).
#pragma once

#include <ray/document.h>

#include <memory>
#include <string_view>

namespace ray::doc::features {

inline constexpr std::string_view kDraftType = "draft";

std::unique_ptr<IFeatureType> makeDraftFeatureType();
std::string_view draftPropsSchema();

} // namespace ray::doc::features
