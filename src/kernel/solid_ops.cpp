// mirrored(), fuse(), shell() and draft() (feature gap 7: mirror, pattern, shell and draft).
//
// MIRRORED. BRepBuilderAPI_Transform with a mirror gp_Trsf and copied geometry, as transformed() does for rigid moves:
// OCCT reverses the faces of a negative transform (BRepTools_TrsfModification), so the result is a valid solid with
// its material inside; the volume is checked anyway and a solid that came out inside out is reversed. Every sub-shape
// is reported Modified to its mirrored copy, in the same canonical order.
//
// FUSE. One BRepAlgoAPI_BooleanOperation (fuse) of all the shapes at once, on private copies (boolean.cpp IMMUTABLE
// INPUTS), unified like a boolean. Unlike boolean(Union), solids that do not touch stay separate solids of one
// compound: it joins the instances of a pattern of bodies, or a body and its mirror, into one body whether or not they
// overlap.
//
// SHELL. BRepOffsetAPI_MakeThickSolid::MakeThickSolidByJoin (arc joins, skin mode) on a private copy. OCCT fails on
// walls thicker than the smallest concave radius and on faces it cannot offset (B-splines that self-intersect when
// offset); the message says so and nothing is changed.
//
// DRAFT. BRepOffsetAPI_DraftAngle on a private copy: each face turns about its line on the neutral plane, matter taken
// from the side the plane's normal points to for a positive angle. Only planar, cylindrical and conical faces can be
// drafted; OCCT spreads a draft along faces tangent to a given one.
//
// All four check the result like the other modifying functions (boolean_internal.h validateSolids).
#include "boolean_internal.h"

#include <BOPAlgo_Alerts.hxx>
#include <BOPAlgo_Operation.hxx>
#include <BRepAlgoAPI_BooleanOperation.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepOffsetAPI_DraftAngle.hxx>
#include <BRepOffsetAPI_MakeThickSolid.hxx>
#include <NCollection_List.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Ax2.hxx>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <sstream>
#include <string>
#include <vector>

namespace ray::kernel {

namespace {

using detail::kernelFailure;

std::optional<gp_Dir> unitDir(Vec3 v)
{
    const double n = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (!std::isfinite(n) || n < 1e-12)
        return std::nullopt;
    return gp_Dir(v.x / n, v.y / n, v.z / n);
}

bool finite(Vec3 v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

// The faces of the private copy `copy` of `input` that the input's `faces` name. InvalidArgument for a SubId that is
// not a face of the input. May throw.
Result<std::vector<TopoDS_Face>> copyFaces(const Shape& input, const detail::PrivateCopy& copy,
                                           std::span<const SubId> faces, std::string_view where)
{
    const std::uint32_t count = input.count(SubKind::Face);
    std::vector<std::uint32_t> toCopy(count, detail::kNoInputIndex);
    const std::vector<std::uint32_t>& map = copy.toInput[detail::kindSlot(SubKind::Face)];
    for (std::uint32_t i = 0; i < map.size(); ++i)
        if (map[i] < count)
            toCopy[map[i]] = i;
    std::vector<TopoDS_Face> out;
    for (const SubId& id : faces) {
        if (id.kind != SubKind::Face || id.index >= count)
            return tl::unexpected(detail::makeError(ErrorCode::InvalidArgument,
                                                    "Every element given must be a face of the body.", where));
        const std::uint32_t c = copy.identity ? id.index : toCopy[id.index];
        if (c == detail::kNoInputIndex)
            return tl::unexpected(kernelFailure("A face of the body was not found in its copy.", where));
        auto sub = detail::resolve(copy.shape, SubId{SubKind::Face, c}, where);
        if (!sub)
            return tl::unexpected(sub.error());
        out.push_back(TopoDS::Face(*sub));
    }
    return out;
}

// The checks shared by shell and draft on the shape a one-input maker built from `copy`; fills `out`. May throw.
Status finish(BRepBuilderAPI_MakeShape& maker, const Shape& input, const detail::PrivateCopy& copy, const char* subject,
              std::string_view where, OpResult& out)
{
    const TopoDS_Shape solids = detail::normaliseSolids(maker.Shape());
    if (solids.IsNull())
        return tl::unexpected(kernelFailure(std::string(subject) + " produced no solid. Nothing was changed.", where));
    auto checked = detail::validateSolids(solids, subject, where);
    if (!checked) {
        Error error = kernelFailure(std::string(subject) +
                                        " would give an invalid solid (faces that cross or do not close). Nothing "
                                        "was changed.",
                                    where);
        error.context.insert(error.context.begin(), checked.error().message);
        return tl::unexpected(std::move(error));
    }
    out.shape = detail::wrap(solids);
    detail::markValidated(out.shape, *checked);
    if (out.shape.count(SubKind::Solid) != input.count(SubKind::Solid))
        out.warnings.push_back(std::string(subject) + " changed the number of solids from " +
                               std::to_string(input.count(SubKind::Solid)) + " to " +
                               std::to_string(out.shape.count(SubKind::Solid)) + ".");
    const std::array<const Shape*, 1> inputs{&copy.shape};
    out.history = detail::buildHistory(maker, inputs, out.shape);
    if (auto mapped = detail::remapSources(out.history, 0, copy, where); !mapped)
        return tl::unexpected(mapped.error());
    const std::vector<SubId> orphans = detail::orphanFaces(out.history, out.shape);
    if (!orphans.empty())
        out.warnings.push_back(detail::orphanWarning(orphans));
    return {};
}

} // namespace

Result<OpResult> mirrored(const Shape& shape, Plane plane)
{
    constexpr std::string_view where = "kernel::mirrored";
    if (auto ok = detail::requireShape(shape, where); !ok)
        return tl::unexpected(ok.error());
    const auto normal = unitDir(plane.normal);
    if (!normal || !finite(plane.origin))
        return tl::unexpected(detail::makeError(ErrorCode::InvalidArgument,
                                                "The mirror plane needs a finite origin and a normal.", where));
    return detail::guarded(where, [&]() -> Result<OpResult> {
        gp_Trsf trsf;
        trsf.SetMirror(gp_Ax2(gp_Pnt(plane.origin.x, plane.origin.y, plane.origin.z), *normal));
        BRepBuilderAPI_Transform maker(detail::occt(shape), trsf, true);
        if (!maker.IsDone() || maker.Shape().IsNull())
            return tl::unexpected(kernelFailure("The body could not be mirrored.", where));
        TopoDS_Shape result = maker.Shape();
        OpResult out;
        if (shape.count(SubKind::Solid) > 0) {
            const double before = detail::solidVolume(detail::occt(shape));
            double after = detail::solidVolume(result);
            if (after < 0) {
                result.Reverse(); // inside out: OCCT kept the faces' orientation
                after = -after;
            }
            if (std::abs(after - std::abs(before)) > 1e-7 * std::max(1.0, std::abs(before)))
                return tl::unexpected(kernelFailure("Mirroring the body changed its volume.", where));
        }
        out.shape = detail::wrap(result);
        for (const SubKind kind : {SubKind::Vertex, SubKind::Edge, SubKind::Face, SubKind::Solid})
            if (out.shape.count(kind) != shape.count(kind))
                return tl::unexpected(kernelFailure("Mirroring the body changed its topology.", where));
        if (!detail::checkedValid(result)) {
            if (detail::checkedValid(detail::occt(shape)))
                return tl::unexpected(kernelFailure("Mirroring the body made it invalid.", where));
            out.warnings.push_back("The body was already invalid before the mirror.");
        }
        const std::array<const Shape*, 1> inputs{&shape};
        out.history = detail::buildHistory(maker, inputs, out.shape);
        const std::vector<SubId> orphans = detail::orphanFaces(out.history, out.shape);
        if (!orphans.empty())
            out.warnings.push_back(detail::orphanWarning(orphans));
        return out;
    });
}

Result<OpResult> fuse(std::span<const Shape> shapes, JobContext& ctx)
{
    constexpr std::string_view where = "kernel::fuse";
    if (shapes.size() < 2)
        return tl::unexpected(
            detail::makeError(ErrorCode::InvalidArgument, "At least two bodies are needed to join them.", where));
    for (const Shape& s : shapes)
        if (s.isNull() || s.count(SubKind::Solid) == 0)
            return tl::unexpected(
                detail::makeError(ErrorCode::InvalidArgument, "Every body to join must be a solid.", where));
    if (auto ok = ctx.cancel.check(); !ok)
        return tl::unexpected(detail::cancelledError(where));
    return detail::guarded(where, [&]() -> Result<OpResult> {
        std::vector<detail::PrivateCopy> copies;
        double sum = 0, largest = 0;
        for (const Shape& s : shapes) {
            auto copy = detail::privateCopy(s, true, where);
            if (!copy)
                return tl::unexpected(copy.error());
            copies.push_back(std::move(*copy));
            const double v = detail::volumeOf(s);
            sum += v;
            largest = std::max(largest, v);
        }
        BRepAlgoAPI_BooleanOperation maker;
        NCollection_List<TopoDS_Shape> arguments, tools;
        arguments.Append(detail::occt(copies.front().shape));
        for (std::size_t i = 1; i < copies.size(); ++i)
            tools.Append(detail::occt(copies[i].shape));
        maker.SetArguments(arguments);
        maker.SetTools(tools);
        maker.SetOperation(BOPAlgo_FUSE);
        maker.SetRunParallel(false);
        maker.SetNonDestructive(true);
        occ::handle<detail::JobIndicator> indicator = new detail::JobIndicator(ctx, 0.0, 0.8, "Joining bodies");
        maker.Build(indicator->Start());
        if (ctx.cancel.cancelled() || maker.HasError(STANDARD_TYPE(BOPAlgo_AlertUserBreak)))
            return tl::unexpected(detail::cancelledError(where));
        if (!maker.IsDone() || maker.HasErrors()) {
            std::ostringstream dump;
            maker.DumpErrors(dump);
            Error error = kernelFailure("The bodies could not be joined: the geometry kernel could not intersect them. "
                                        "This usually happens where faces only touch or are tangent.",
                                        where);
            if (!dump.str().empty())
                error.context.insert(error.context.begin(), "OCCT: " + dump.str());
            return tl::unexpected(std::move(error));
        }
        maker.SimplifyResult();
        ctx.progress.set(0.85, "Checking the result");
        const TopoDS_Shape solids = detail::normaliseSolids(maker.Shape());
        if (solids.IsNull())
            return tl::unexpected(kernelFailure("Joining the bodies produced no solid.", where));
        auto checked = detail::validateSolids(solids, "The join", where);
        if (!checked) {
            Error error = kernelFailure("Joining the bodies would give an invalid solid. This usually happens where "
                                        "they exactly touch along an edge or a tangent surface.",
                                        where);
            error.context.insert(error.context.begin(), checked.error().message);
            return tl::unexpected(std::move(error));
        }
        const double slack = 1e-6 * std::max(sum, 1.0);
        if (*checked < largest - slack || *checked > sum + slack)
            return tl::unexpected(kernelFailure("Joining the bodies gave a volume outside the expected range (" +
                                                    std::to_string(*checked) + " against " + std::to_string(largest) +
                                                    " to " + std::to_string(sum) + ").",
                                                where));
        OpResult out;
        out.shape = detail::wrap(solids);
        detail::markValidated(out.shape, *checked);
        std::vector<const Shape*> inputs;
        for (const detail::PrivateCopy& c : copies)
            inputs.push_back(&c.shape);
        out.history = detail::buildHistory(maker, inputs, out.shape);
        for (std::size_t i = 0; i < copies.size(); ++i)
            if (auto mapped = detail::remapSources(out.history, static_cast<int>(i), copies[i], where); !mapped)
                return tl::unexpected(mapped.error());
        const std::vector<SubId> orphans = detail::orphanFaces(out.history, out.shape);
        if (!orphans.empty())
            out.warnings.push_back(detail::orphanWarning(orphans));
        ctx.progress.set(1.0, "Done");
        return out;
    });
}

Result<OpResult> shell(const Shape& shape, std::span<const SubId> openFaces, double thickness, JobContext& ctx)
{
    constexpr std::string_view where = "kernel::shell";
    if (auto ok = detail::requireShape(shape, where); !ok)
        return tl::unexpected(ok.error());
    if (shape.count(SubKind::Solid) == 0)
        return tl::unexpected(detail::makeError(ErrorCode::InvalidArgument, "Only a solid can be shelled.", where));
    if (!std::isfinite(thickness) || std::abs(thickness) < 1e-6)
        return tl::unexpected(
            detail::makeError(ErrorCode::InvalidArgument, "The wall thickness must be more than 0.000001 mm.", where));
    if (openFaces.empty())
        return tl::unexpected(detail::makeError(ErrorCode::InvalidArgument,
                                                "Pick at least one face to remove: it opens the shell.", where));
    if (auto ok = ctx.cancel.check(); !ok)
        return tl::unexpected(detail::cancelledError(where));
    return detail::guarded(where, [&]() -> Result<OpResult> {
        auto copy = detail::privateCopy(shape, true, where);
        if (!copy)
            return tl::unexpected(copy.error());
        auto faces = copyFaces(shape, *copy, openFaces, where);
        if (!faces)
            return tl::unexpected(faces.error());
        NCollection_List<TopoDS_Shape> closing;
        for (const TopoDS_Face& f : *faces)
            closing.Append(f);
        BRepOffsetAPI_MakeThickSolid maker;
        occ::handle<detail::JobIndicator> indicator = new detail::JobIndicator(ctx, 0.0, 0.8, "Shelling");
        // Inward (thickness > 0): the walls grow into the material, so the offset of the faces is negative.
        maker.MakeThickSolidByJoin(detail::occt(copy->shape), closing, -thickness, 1e-3, BRepOffset_Skin, false, false,
                                   GeomAbs_Arc, false, indicator->Start());
        if (ctx.cancel.cancelled())
            return tl::unexpected(detail::cancelledError(where));
        if (!maker.IsDone() || maker.Shape().IsNull())
            return tl::unexpected(kernelFailure(
                "The shell could not be built: the wall may be thicker than a curved face's radius or a narrow part "
                "of the body allows, or a face cannot be offset. Try a thinner wall or other faces to remove. Nothing "
                "was changed.",
                where));
        OpResult out;
        if (auto ok = finish(maker, shape, *copy, "The shell", where, out); !ok)
            return tl::unexpected(ok.error());
        const double before = detail::volumeOf(shape);
        const double after = detail::volumeOf(out.shape);
        // Inward the walls are cut from the body; outward the body's volume becomes the hollow, so the walls may weigh
        // more or less than it did.
        if (thickness > 0 && !(after < before))
            return tl::unexpected(kernelFailure("The shell changed the volume the wrong way (" +
                                                    std::to_string(before) + " -> " + std::to_string(after) +
                                                    "). Nothing was changed.",
                                                where));
        ctx.progress.set(1.0, "Done");
        return out;
    });
}

Result<OpResult> draft(const Shape& shape, std::span<const SubId> faces, Plane neutral, double angle, JobContext& ctx)
{
    constexpr std::string_view where = "kernel::draft";
    if (auto ok = detail::requireShape(shape, where); !ok)
        return tl::unexpected(ok.error());
    if (shape.count(SubKind::Solid) == 0)
        return tl::unexpected(detail::makeError(ErrorCode::InvalidArgument, "Only a solid can be drafted.", where));
    if (faces.empty())
        return tl::unexpected(detail::makeError(ErrorCode::InvalidArgument, "Pick at least one face to draft.", where));
    constexpr double kMaxAngle = 1.5533430342749532; // 89 degrees
    if (!std::isfinite(angle) || std::abs(angle) < 1e-9 || std::abs(angle) > kMaxAngle)
        return tl::unexpected(detail::makeError(
            ErrorCode::InvalidArgument, "The draft angle must be more than 0 and less than 89 degrees.", where));
    const auto pull = unitDir(neutral.normal);
    if (!pull || !finite(neutral.origin))
        return tl::unexpected(detail::makeError(ErrorCode::InvalidArgument,
                                                "The neutral plane needs a finite origin and a normal.", where));
    if (auto ok = ctx.cancel.check(); !ok)
        return tl::unexpected(detail::cancelledError(where));
    return detail::guarded(where, [&]() -> Result<OpResult> {
        auto copy = detail::privateCopy(shape, true, where);
        if (!copy)
            return tl::unexpected(copy.error());
        auto picked = copyFaces(shape, *copy, faces, where);
        if (!picked)
            return tl::unexpected(picked.error());
        const gp_Pln plane(gp_Pnt(neutral.origin.x, neutral.origin.y, neutral.origin.z), *pull);
        BRepOffsetAPI_DraftAngle maker(detail::occt(copy->shape));
        for (std::size_t i = 0; i < picked->size(); ++i) {
            maker.Add((*picked)[i], *pull, angle, plane, true);
            if (!maker.AddDone()) {
                std::string which = picked->size() == 1 ? "the face" : "face " + std::to_string(i + 1);
                return tl::unexpected(kernelFailure(
                    "The draft cannot be applied to " + which +
                        ": only planar, cylindrical and conical faces can be drafted, and the face must cross or "
                        "meet the neutral plane at an angle to the pull direction. Nothing was changed.",
                    where));
            }
        }
        occ::handle<detail::JobIndicator> indicator = new detail::JobIndicator(ctx, 0.0, 0.8, "Drafting");
        maker.Build(indicator->Start());
        if (ctx.cancel.cancelled())
            return tl::unexpected(detail::cancelledError(where));
        if (!maker.IsDone() || maker.Shape().IsNull())
            return tl::unexpected(kernelFailure(
                "The draft could not be built: the drafted faces could not be joined to their neighbours (a "
                "neighbour may be a fillet or a face the drafted ones would cross). Try a smaller angle or draft the "
                "faces before filleting. Nothing was changed.",
                where));
        OpResult out;
        if (auto ok = finish(maker, shape, *copy, "The draft", where, out); !ok)
            return tl::unexpected(ok.error());
        if (std::abs(detail::volumeOf(out.shape) - detail::volumeOf(shape)) <=
            1e-12 * std::max(1.0, detail::volumeOf(shape)))
            return tl::unexpected(kernelFailure("The draft changed nothing. Nothing was changed.", where));
        ctx.progress.set(1.0, "Done");
        return out;
    });
}

} // namespace ray::kernel
