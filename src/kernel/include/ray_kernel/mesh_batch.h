// Display meshes of several shapes in one BRepMesh call (task T-100). Not one of the contract headers in include/ray:
// a seam for src/api's viewer (api::viewer::meshBodies), which meshes the first view of an import. mesh.cpp, BATCH,
// says how it runs.
#pragma once

#include <ray/kernel.h>

#include <span>
#include <vector>

namespace ray::kernel {

// The display mesh of each shape, in order: each equal, field by field, to tessellate(shapes[i], options, ...), but
// meshed in one call, so the faces of all of them share the mesh team. The call as a whole fails (InvalidArgument for
// a bad tolerance, KernelFailure for a null shape or a failed mesh call, Cancelled); a shape whose own extraction
// fails has that error in its slot. Unlike tessellate(), BRepMesh polls ctx.cancel between faces. Holds the process's
// mesh lock for the whole call: use it for a first view, not for background work other mesh calls may wait behind.
Result<std::vector<Result<Mesh>>> tessellateMany(std::span<const Shape> shapes, const MeshOptions& options,
                                                 JobContext& ctx);

} // namespace ray::kernel
