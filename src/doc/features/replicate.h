// What the mirror and pattern feature types share (feature gap 7), private to src/doc and its tests: copies of features
// or of whole bodies placed by rigid moves or mirrors.
//
// FEATURES. Each instance of a seed feature (an extrude or revolve that joins or cuts, or a hole) is built by the seed
// itself, so it is fused or cut as the seed was: for an instance placed by M, the body B as it stands before the
// pattern is carried back by M's inverse (B' = M^-1 B, whose sub-shapes keep their SubIds), the seed is rebuilt on B'
// in a RebuildContext that hands it B' for its body, and what it added (seed result minus B') or removed (B' minus the
// seed result) is carried forward by M and fused with or cut from B. The seed's references resolve where the pattern
// stands, on B's SubIds, which B' shares. A seed that changes nothing for an instance (a mirror of a boss that lies on
// the mirror plane) is skipped with a warning. Seeds that are defined by picked edges or faces (fillet, chamfer, the
// direct edits) cannot be copied this way and are refused with a message; so is a seed that makes a new body (pattern
// that body instead). The copies of a seed are independent and run in parallel chunks on the rebuilder's job system
// (gathered in copy order, so the result does not depend on the worker count); the seed then gets no job system of its
// own. Cost per copy: one rebuild of the seed and one boolean on the whole body (measured in Release on 4 workers: a
// 10 x 10 pattern of a boss on a filleted plate in 2.8 s, 36 about an axis in 0.3 s;
// tests/unit/doc/gap7_perf_test.cpp). "Changes nothing" is read from kernel::boolean's own words (pinned by
// gap7_robustness_test.cpp).
//
// NAMING. The piece an instance adds or removes is named from the seed's own result map (its faces carry the seed's
// names and B's), then carried by M with a history in which every element of the piece is Generated (not Modified) into
// its image: the image's elements are new names of this feature, role "<role>.s<seed>.i<instance>" (a hole seed's role
// starts with "hole.", so CAM reads the hole's thread for them through this feature: cam_commands holeThreadsOf), whose
// parents are the names of the seed elements they copy. Every instance's names are therefore distinct from the seed's
// and from each other's, and stable across rebuilds; the final boolean or fuse is propagated like any other.
//
// BODIES. Every instance is the body carried by M, named in the same way (Generated from the body's elements). With
// `merge` they are joined to the body with kernel::fuse (overlapping solids fused, others kept as separate solids of
// the body); otherwise each goes to its own new body.
#pragma once

#include "feature_props.h"

#include <ray/naming.h>

#include <string>
#include <vector>

namespace ray::doc::features {

// How one instance is placed: a rigid move, or a mirror in a plane.
struct InstanceMove {
    bool mirror = false;
    kernel::Plane plane{};           // mirror
    Xform xform = Xform::identity(); // rigid move
};

// The move applied to `shape` (inverse: its inverse; a mirror is its own inverse).
Result<kernel::OpResult> applyMove(const InstanceMove& move, const kernel::Shape& shape, bool inverse);
Xform inverseRigid(const Xform& xform);

// Copies of the seed features `seeds` (feature ids, in any order: they are applied in history order) of body `body`,
// one per move. `role` is the feature's naming role ("mirror", "pattern").
Result<FeatureOutput> replicateFeatures(const Feature& self, std::string_view role, const std::vector<FeatureId>& seeds,
                                        const BodyId& body, const std::vector<InstanceMove>& moves,
                                        RebuildContext& ctx);

// Copies of whole bodies. `merge`: the copies join each source body; otherwise copy k of body i goes to
// newBodies[i * moves.size() + k].
Result<FeatureOutput> replicateBodies(const Feature& self, std::string_view role, const std::vector<BodyId>& bodies,
                                      const std::vector<InstanceMove>& moves, bool merge,
                                      const std::vector<BodyId>& newBodies, RebuildContext& ctx);

// Checks for validate(): the seeds come earlier, are not suppressed, are of a type that can be copied, and write
// exactly `body`.
Status checkSeeds(const DocState& state, const Feature& self, const std::vector<FeatureId>& seeds, const BodyId& body);

// A list of ids under `key` (features or bodies), at least one, no repeats.
Result<std::vector<Uuid>> readIdList(const PropsReader& r, std::string_view key);

// The seeds' types that can be copied.
bool replicableType(std::string_view type);

// The schema fragment of a list of ids.
std::string idListSchema(std::string_view description);

} // namespace ray::doc::features
