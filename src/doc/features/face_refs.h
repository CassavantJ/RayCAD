// Lists of face references as the shell and draft feature types (feature gap 7) store and resolve them, private to
// src/doc and its tests.
#pragma once

#include "feature_props.h"

#include <string>
#include <string_view>
#include <vector>

namespace ray::doc::features {

// The face references under `key`: at least one, all faces, all of one body.
Result<std::vector<naming::TopoRef>> readFaceRefs(const PropsReader& r, std::string_view key);

// The faces the references name where the feature stands. Exact, Split (every piece) and Merged (the whole face that
// holds the picked one) are used, the last two with a warning; Broken, and Repaired not confirmed by the user, fail
// the feature with a message naming each such face. `noun` names the faces in messages ("face to remove").
struct ResolvedFaces {
    std::vector<kernel::SubId> faces; // sorted, unique
    std::vector<std::string> warnings;
};
Result<ResolvedFaces> resolveFaceRefs(RebuildContext& ctx, const std::vector<naming::TopoRef>& refs,
                                      const std::string& where, std::string_view noun);

// The schema fragment of a face list.
std::string faceListSchema(std::string_view description);

} // namespace ray::doc::features
