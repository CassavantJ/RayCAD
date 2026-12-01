// The part as a triangle mesh in the WCS, and its BVH (part_mesh.h).
#include "part_mesh.h"

#include <algorithm>
#include <string>
#include <utility>

namespace ray::cam::surface3d {

namespace {

Box3 emptyBox()
{
    return Box3{Vec3{1e300, 1e300, 1e300}, Vec3{-1e300, -1e300, -1e300}};
}
void grow(Box3& b, const Vec3& p)
{
    b.min.x = std::min(b.min.x, p.x);
    b.min.y = std::min(b.min.y, p.y);
    b.min.z = std::min(b.min.z, p.z);
    b.max.x = std::max(b.max.x, p.x);
    b.max.y = std::max(b.max.y, p.y);
    b.max.z = std::max(b.max.z, p.z);
}
void grow(Box3& b, const Box3& o)
{
    grow(b, o.min);
    grow(b, o.max);
}

} // namespace

Vec3 applyXform(const Xform& f, Vec3 p)
{
    const double* m = f.m;
    return Vec3{m[0] * p.x + m[1] * p.y + m[2] * p.z + m[3], m[4] * p.x + m[5] * p.y + m[6] * p.z + m[7],
                m[8] * p.x + m[9] * p.y + m[10] * p.z + m[11]};
}

Box3 TriMesh::boxOf(std::size_t t) const
{
    Box3 b = emptyBox();
    for (const std::uint32_t i : triangles[t].v) {
        grow(b, vertices[i]);
    }
    return b;
}

Result<TriMesh> meshShapes(std::span<const kernel::Shape> shapes, const Xform& frame, double chordMm, JobContext& ctx)
{
    TriMesh out;
    Box3 all = emptyBox();
    for (std::size_t s = 0; s < shapes.size(); ++s) {
        if (auto st = ctx.cancel.check(); !st) {
            return tl::unexpected(st.error());
        }
        if (shapes[s].isNull()) {
            continue;
        }
        auto mesh = kernel::tessellate(shapes[s], kernel::MeshOptions{chordMm, kMeshAngleRad}, ctx);
        if (!mesh) {
            return tl::unexpected(mesh.error());
        }
        if (!mesh->failedFaces.empty()) {
            return tl::unexpected(Error{ErrorCode::KernelFailure,
                                        "Face " + std::to_string(mesh->failedFaces.front().index + 1) + " of body " +
                                            std::to_string(s + 1) +
                                            " could not be meshed: the 3D operation cannot run on a part with a hole "
                                            "in its mesh",
                                        {}});
        }
        const std::size_t base = out.vertices.size();
        const std::size_t n = mesh->positions.size() / 3;
        out.vertices.reserve(base + n);
        for (std::size_t i = 0; i < n; ++i) {
            const Vec3 p = applyXform(frame, Vec3{static_cast<double>(mesh->positions[3 * i]),
                                                  static_cast<double>(mesh->positions[3 * i + 1]),
                                                  static_cast<double>(mesh->positions[3 * i + 2])});
            out.vertices.push_back(p);
            grow(all, p);
        }
        for (const kernel::FaceRange& f : mesh->faces) {
            const std::uint32_t end = f.firstIndex + f.indexCount;
            if (end > mesh->indices.size()) {
                return tl::unexpected(
                    Error{ErrorCode::Internal, "The kernel's mesh has a face beyond its indices", {}});
            }
            for (std::uint32_t k = f.firstIndex; k + 2 < end; k += 3) {
                const std::uint32_t a = mesh->indices[k], b = mesh->indices[k + 1], c = mesh->indices[k + 2];
                if (a == b || b == c || a == c || a >= n || b >= n || c >= n) {
                    continue;
                }
                Triangle tri;
                tri.v = {static_cast<std::uint32_t>(base + a), static_cast<std::uint32_t>(base + b),
                         static_cast<std::uint32_t>(base + c)};
                tri.shape = static_cast<std::uint32_t>(s);
                tri.face = f.face.index;
                out.triangles.push_back(tri);
            }
        }
    }
    out.bounds = out.vertices.empty() ? Box3{} : all;
    return out;
}

Result<std::vector<std::vector<FaceClass>>> classifyFaces(std::span<const kernel::Shape> shapes, const Xform& frame,
                                                          JobContext& ctx)
{
    std::vector<std::vector<FaceClass>> out(shapes.size());
    for (std::size_t s = 0; s < shapes.size(); ++s) {
        if (shapes[s].isNull()) {
            continue;
        }
        const std::uint32_t n = shapes[s].count(kernel::SubKind::Face);
        out[s].resize(n);
        for (std::uint32_t i = 0; i < n; ++i) {
            if (auto st = ctx.cancel.check(); !st) {
                return tl::unexpected(st.error());
            }
            const kernel::SubId face{kernel::SubKind::Face, i};
            const auto info = kernel::surfaceInfo(shapes[s], face);
            if (!info || info->type != kernel::SurfaceType::Plane) {
                continue; // Curved
            }
            FaceClass& c = out[s][i];
            c.kind = FaceKind::Planar;
            auto fb = geom2d::faceBoundary(shapes[s], face, frame);
            if (fb) {
                c.kind = FaceKind::Level;
                c.level = fb->z;
                c.facesUp = fb->facesUp;
                c.region = std::move(fb->region);
            } else if (fb.error().code == ErrorCode::Cancelled) {
                return tl::unexpected(fb.error());
            }
        }
    }
    return out;
}

Result<Bvh> Bvh::build(const TriMesh& mesh, JobContext& ctx)
{
    Bvh out;
    const std::size_t n = mesh.triangles.size();
    if (n == 0) {
        return out;
    }
    std::vector<Box3> boxes(n);
    std::vector<Vec3> centres(n);
    for (std::size_t t = 0; t < n; ++t) {
        boxes[t] = mesh.boxOf(t);
        centres[t] = Vec3{(boxes[t].min.x + boxes[t].max.x) / 2, (boxes[t].min.y + boxes[t].max.y) / 2,
                          (boxes[t].min.z + boxes[t].max.z) / 2};
    }
    out.order_.resize(n);
    for (std::size_t t = 0; t < n; ++t) {
        out.order_[t] = static_cast<std::uint32_t>(t);
    }
    struct Job {
        std::uint32_t node, begin, end;
    };
    std::vector<Job> jobs;
    out.nodes_.push_back(Node{});
    jobs.push_back(Job{0, 0, static_cast<std::uint32_t>(n)});
    std::size_t step = 0;
    while (!jobs.empty()) {
        if (++step % 256 == 0) {
            if (auto st = ctx.cancel.check(); !st) {
                return tl::unexpected(st.error());
            }
        }
        const Job job = jobs.back();
        jobs.pop_back();
        Box3 box = emptyBox();
        Box3 cbox = emptyBox();
        for (std::uint32_t i = job.begin; i < job.end; ++i) {
            grow(box, boxes[out.order_[i]]);
            grow(cbox, centres[out.order_[i]]);
        }
        out.nodes_[job.node].box = box;
        const std::uint32_t count = job.end - job.begin;
        if (count <= kBvhLeafSize) {
            out.nodes_[job.node].first = job.begin;
            out.nodes_[job.node].count = count;
            continue;
        }
        const double ex = cbox.max.x - cbox.min.x, ey = cbox.max.y - cbox.min.y, ez = cbox.max.z - cbox.min.z;
        const int axis = ex >= ey && ex >= ez ? 0 : (ey >= ez ? 1 : 2);
        const auto key = [&](std::uint32_t t) {
            return axis == 0 ? centres[t].x : (axis == 1 ? centres[t].y : centres[t].z);
        };
        std::sort(out.order_.begin() + job.begin, out.order_.begin() + job.end, [&](std::uint32_t a, std::uint32_t b) {
            const double ka = key(a), kb = key(b);
            return ka < kb || (ka == kb && a < b);
        });
        const std::uint32_t mid = job.begin + count / 2;
        const std::uint32_t left = static_cast<std::uint32_t>(out.nodes_.size());
        out.nodes_.push_back(Node{});
        out.nodes_.push_back(Node{});
        out.nodes_[job.node].first = left;
        out.nodes_[job.node].count = 0;
        jobs.push_back(Job{left, job.begin, mid});
        jobs.push_back(Job{left + 1, mid, job.end});
    }
    out.boxes_ = std::move(boxes);
    return out;
}

} // namespace ray::cam::surface3d
