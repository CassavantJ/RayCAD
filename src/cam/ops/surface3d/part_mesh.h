// Private to src/cam (3D operations, first used by adaptive3d): the part as a triangle mesh in the setup's WCS, with a
// bounding-volume hierarchy over its triangles. The shared 3D base of the surface operations: 3D roughing reads the
// mesh (shadow.h); 3D finishing (parallel3d, waterline3d) runs a drop-cutter (drop_cutter.h: flat, bull nose, ball)
// against the BVH.
//
// THE MESH (meshShapes). kernel::tessellate of each shape with the operation's own chord tolerance and kMeshAngleRad
// (never the tier's: the options are the caller's), so every triangle keeps the face it lies on (a face's kind tells
// a caller whether the mesh is exact there: planes mesh exactly, curved faces to about the chord). A face the kernel
// leaves without triangles is an error (KernelFailure naming it): CAM must not run on a mesh with holes in it, which is
// the rule of kernel::triangulateExact. Positions come as the kernel's floats in the model frame and are moved into the
// WCS by ResolvedGeometry::wcsFromModel in double arithmetic (src/cam is built with strict floating point), so the
// mesh is a pure function of the shapes, the frame and the tolerances; the floats are within 0.6e-7 of their value
// relatively (60 nm at 1 m). Vertices are mm and not welded across faces (each face has its own; shared edges have the
// same points). Triangles with two equal vertex indices are dropped. The mesh lies within about the chord tolerance of
// a curved face, on either side: a caller that needs the material, not its mesh, grows what it derives by a margin
// (adaptive3d: twice the chord).
// classifyFaces gives each face's kind in the frame: Level (a plane square to Z, geom2d::faceBoundary: its height and
// whether it looks up, with its outline), Planar (any other plane), Curved (every other surface, B-spline planes
// included: taken as curved, which is the safe side).
//
// THE BVH (Bvh). A binary tree of axis-aligned boxes over the triangles: each leaf holds at most kBvhLeafSize
// triangles; a node is split at the median of its triangles' box centres along the longest axis of those centres'
// box, ties broken by triangle index, so the tree is deterministic. visit() calls back every triangle whose box meets
// a query box (boxes touching count); nodes(), order() and boxes() give the tree itself to a walk that prunes by more
// than a box (the drop-cutter). Built once, read-only afterwards: any number of threads may query it at once.
//
// DETERMINISM. Integer indices, std::sort with total orders; no clock, no unordered containers. CANCEL: ctx.cancel is
// polled per shape, per face and while the tree is built.
#pragma once

#include "../../geom2d.h"

#include <ray/cam.h>
#include <ray/kernel.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace ray::cam::surface3d {

inline constexpr double kMeshAngleRad = 0.5; // the kernel's angular deflection (kernel/mesh.cpp's for CAM)

struct Triangle {
    std::array<std::uint32_t, 3> v{}; // indices into TriMesh::vertices
    std::uint32_t shape = 0;          // which of the meshed shapes it came from
    std::uint32_t face = 0;           // the face (kernel::SubId index) of that shape it lies on
};

struct TriMesh {
    std::vector<Vec3> vertices; // WCS, mm
    std::vector<Triangle> triangles;
    Box3 bounds{}; // of every vertex; all zero for an empty mesh
    bool empty() const { return triangles.empty(); }
    Box3 boxOf(std::size_t t) const; // the axis-aligned box of triangle t
};

// The shapes meshed at `chordMm` and moved by `frame` (a rigid move: ResolvedGeometry::wcsFromModel). The kernel's
// errors, KernelFailure for a face without triangles, Cancelled.
Result<TriMesh> meshShapes(std::span<const kernel::Shape> shapes, const Xform& frame, double chordMm, JobContext& ctx);

// `p` moved by the row-major 3 x 4 rigid transform `f`.
Vec3 applyXform(const Xform& f, Vec3 p);

enum class FaceKind : std::uint8_t { Curved, Planar, Level };
struct FaceClass {
    FaceKind kind = FaceKind::Curved;
    Nm level = 0;          // Level: its height
    bool facesUp = false;  // Level: it looks up (+Z)
    geom2d::Region region; // Level: its outline
};
// Per shape, per face (in kernel::SubId order). Cancelled; a face the kernel cannot read is Curved.
Result<std::vector<std::vector<FaceClass>>> classifyFaces(std::span<const kernel::Shape> shapes, const Xform& frame,
                                                          JobContext& ctx);

inline constexpr std::size_t kBvhLeafSize = 8;

class Bvh {
public:
    // Empty tree for an empty mesh. Cancelled.
    static Result<Bvh> build(const TriMesh& mesh, JobContext& ctx);

    // Calls f(triangle index) for every triangle whose box meets `box` (closed boxes), in tree order.
    template <class F>
    void visit(const Box3& box, F&& f) const
    {
        if (nodes_.empty()) {
            return;
        }
        std::vector<std::uint32_t> stack{0};
        while (!stack.empty()) {
            const Node& n = nodes_[stack.back()];
            stack.pop_back();
            if (!meets(n.box, box)) {
                continue;
            }
            if (n.count > 0) {
                for (std::uint32_t i = 0; i < n.count; ++i) {
                    const std::uint32_t t = order_[n.first + i];
                    if (meets(boxes_[t], box)) {
                        f(t);
                    }
                }
                continue;
            }
            stack.push_back(n.first + 1); // right child
            stack.push_back(n.first);     // left child, visited first
        }
    }
    std::size_t nodeCount() const { return nodes_.size(); }

    static bool meets(const Box3& a, const Box3& b)
    {
        return a.min.x <= b.max.x && b.min.x <= a.max.x && a.min.y <= b.max.y && b.min.y <= a.max.y &&
               a.min.z <= b.max.z && b.min.z <= a.max.z;
    }

    // The tree as it is (for walks that prune by more than a box, drop_cutter.h): node 0 is the root.
    struct Node {
        Box3 box{};
        std::uint32_t first = 0; // leaf: first index into order(); inner: index of the left child (right = first + 1)
        std::uint32_t count = 0; // leaf: number of triangles; inner: 0
    };
    const std::vector<Node>& nodes() const { return nodes_; }
    const std::vector<std::uint32_t>& order() const { return order_; }
    const std::vector<Box3>& boxes() const { return boxes_; }

private:
    std::vector<Node> nodes_;
    std::vector<std::uint32_t> order_; // triangle indices, leaves' ranges
    std::vector<Box3> boxes_;          // per triangle (by index)
};

} // namespace ray::cam::surface3d
