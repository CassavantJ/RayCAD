// Private to src/cam (3D operations, first used by adaptive3d): the SHADOW of a triangle mesh above a height, the
// projection along WCS Z of every part of the mesh at or above it, built level by level going down.
//
// WHY A PROJECTION OF TRIANGLES. A tool whose tip is at height z must keep out of the XY footprint of ALL the material
// at or above z (less the axial stock), not just the section at z: on a dome, a drafted wall or a sphere's equator the
// material between two sampled heights reaches farther out than either section, so a union of sections would let the
// tool in. The shadow of a closed mesh above h is the union of the projections of its triangles clipped to Z >= h
// (every vertical line through the clipped solid leaves it through one of them), so this is exact for the mesh: no
// heights are sampled.
//
// WHERE THE MESH IS NOT THE SURFACE. Each triangle has a kind (part_mesh.h FaceKind of its face) and is counted by it:
//   Level   (a plane square to Z: material exactly at its height) whole, when its height is ABOVE h (strictly), so a
//           tool at axial stock above a flat floor is not kept off the floor itself;
//   Planar  (any other plane, which meshes exactly) clipped at h + planarSlack (the kernel's float positions: a wall
//           meeting a flat top at h must not leave a sliver at h);
//   Curved  clipped at h - curvedMargin: the mesh lies within about its chord of the surface, so material above h can
//           be meshed a chord lower (the caller also grows the shadow sideways by that margin).
//
// HOW (ShadowBuilder::lower). Triangles are sorted by their highest Z less their own clip offset (Level ones by
// height). Each call adds the triangles that rise above their clip height, clipped (Sutherland-Hodgman against the
// plane; the crossing point of an edge computed from its two end points in lexicographic order, so two faces sharing
// the edge get the same point), and again every triangle that was only partly above its last clip height (its
// clipped part grew). The projections, each made counter-clockwise and rounded to the nanometre (half to even), are
// united with the shadow so far in one Clipper2 union (fill rule Positive). Heights must not rise from one call to the
// next (InvalidArgument).
//
// DETERMINISM. Integer nanometres after rounding, sorted inputs with index tie-breaks, Clipper2 (RayCAD's port with a
// stable intersection sort). CANCEL: polled every 256 triangles and before the union.
#pragma once

#include "../../geom2d.h"
#include "part_mesh.h"

#include <ray/cam.h>

#include <memory>
#include <vector>

namespace ray::cam::surface3d {

struct TriangleKind {
    FaceKind kind = FaceKind::Curved;
    Nm level = 0; // Level: the face's height
};

class ShadowBuilder {
public:
    // `kinds`: one per triangle of `mesh` (empty: every triangle Curved). The mesh must outlive the builder.
    ShadowBuilder(const TriMesh& mesh, std::vector<TriangleKind> kinds, Nm curvedMargin, Nm planarSlack);
    ~ShadowBuilder();
    ShadowBuilder(const ShadowBuilder&) = delete;
    ShadowBuilder& operator=(const ShadowBuilder&) = delete;

    // The shadow of the mesh above `h` (WHERE THE MESH IS NOT THE SURFACE), as canonical regions in nanometres. `h`
    // must be at most the last call's.
    Result<geom2d::Regions> lower(Nm h, JobContext& ctx);

    std::size_t trianglesAdded() const { return added_; }

private:
    struct State;
    const TriMesh& mesh_;
    std::unique_ptr<State> s_;
    std::size_t added_ = 0;
};

// The kind of every triangle of `mesh` from its face's class (classifyFaces of the same shapes, in the same order).
std::vector<TriangleKind> triangleKinds(const TriMesh& mesh, const std::vector<std::vector<FaceClass>>& faces);

} // namespace ray::cam::surface3d
