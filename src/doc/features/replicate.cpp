// Copies of features and bodies for the mirror and pattern feature types (replicate.h).
#include "replicate.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace ray::doc::features {
namespace {

using json::Value;

// The context a seed is rebuilt in for one instance: its body is handed out as `shape` (the body carried back by the
// instance's move); everything else, artifacts and the job system included, is the pattern's own context, so the
// rebuilder records the reads as the pattern's.
class SeedContext final : public RebuildContext, public detail::RebuildServices {
public:
    SeedContext(RebuildContext& outer, JobContext& job, BodyId body, kernel::Shape shape, bool nested)
        : RebuildContext(outer.state, outer.paramValues, outer.resolver, job), outer_(outer), body_(body),
          shape_(std::move(shape)), nested_(nested)
    {
    }
    Result<kernel::Shape> shapeOf(BodyId id) const override
    {
        if (id == body_) {
            return shape_;
        }
        return outer_.shapeOf(id);
    }
    const naming::ElementMap& mapOf(BodyId id) const override { return outer_.mapOf(id); }
    Result<std::vector<std::byte>> blob(const Hash256& hash) const override { return outer_.blob(hash); }
    // Inside a parallel loop over the copies the seed runs on the calling worker (no nested parallel loop).
    IJobSystem* jobSystem() const override { return nested_ ? nullptr : detail::jobSystemOf(outer_); }
    detail::ArtifactPtr artifactOf(const FeatureId& producer) const override
    {
        return detail::artifactOf(outer_, producer);
    }
    void publishArtifact(detail::ArtifactPtr) override {} // a copy publishes nothing

private:
    RebuildContext& outer_;
    BodyId body_;
    kernel::Shape shape_;
    bool nested_ = false;
};

// Whether a move kept every SubId of the shape (each element Modified to the element of the same index).
bool keepsSubIds(const kernel::OpResult& moved, const kernel::Shape& input)
{
    for (const kernel::SubKind kind :
         {kernel::SubKind::Vertex, kernel::SubKind::Edge, kernel::SubKind::Face, kernel::SubKind::Solid}) {
        if (moved.shape.count(kind) != input.count(kind)) {
            return false;
        }
    }
    for (const kernel::HistoryEntry& e : moved.history.entries) {
        if (e.relation == kernel::HistoryEntry::Relation::Modified &&
            (e.results.size() != 1 || e.results.front() != e.source)) {
            return false;
        }
    }
    return true;
}

// The history of a move with every element Generated into its image instead of Modified (replicate.h NAMING).
kernel::ShapeHistory generatedHistory(const kernel::ShapeHistory& moved)
{
    kernel::ShapeHistory out;
    for (const kernel::HistoryEntry& e : moved.entries) {
        if (e.relation != kernel::HistoryEntry::Relation::Modified) {
            continue;
        }
        out.entries.push_back({kernel::HistoryEntry::Relation::Deleted, e.inputIndex, e.source, {}});
        out.entries.push_back({kernel::HistoryEntry::Relation::Generated, e.inputIndex, e.source, e.results});
    }
    return out;
}

struct Named {
    kernel::Shape shape;
    naming::ElementMap map;
};

// `shape` carried by `move`, named as copy `role` of `source` (whose map is `sourceMap`).
Result<Named> carry(const Feature& self, const std::string& role, const InstanceMove& move, const kernel::Shape& source,
                    const naming::ElementMap& sourceMap, const std::string& what)
{
    auto image = applyMove(move, source, false);
    if (!image) {
        return failed(image.error().code, what + ": " + image.error().message);
    }
    const kernel::ShapeHistory history = generatedHistory(image->history);
    const std::array<const naming::ElementMap*, 1> maps{&sourceMap};
    const std::array<const kernel::Shape*, 1> shapes{&source};
    naming::NamingInput input{self.id, role, maps, &history, &image->shape, {}, std::span(shapes)};
    auto named = naming::propagate(input);
    if (!named) {
        return failed(ErrorCode::Internal, what + ": naming the copy failed: " + named.error().message);
    }
    return Named{image->shape, std::move(named->map)};
}

bool noChangeMessage(const std::string& message)
{
    return message.find("adds no material") != std::string::npos ||
           message.find("does not remove any material") != std::string::npos ||
           message.find("changes nothing") != std::string::npos;
}

double volumeOf(const kernel::Shape& shape)
{
    auto props = kernel::massProps(shape);
    return props ? props->volume : 0.0;
}

// `shapes` (named by `maps`) joined into one tool with kernel::fuse; the one shape itself when there is one.
Result<Named> joinAll(const Feature& self, const std::string& role, std::vector<Named> parts, JobContext& job,
                      const std::string& where)
{
    if (parts.size() == 1) {
        return std::move(parts.front());
    }
    std::vector<kernel::Shape> shapes;
    std::vector<const naming::ElementMap*> maps;
    std::vector<const kernel::Shape*> inputs;
    for (const Named& p : parts) {
        shapes.push_back(p.shape);
    }
    for (std::size_t i = 0; i < parts.size(); ++i) {
        maps.push_back(&parts[i].map);
        inputs.push_back(&shapes[i]);
    }
    auto fused = kernel::fuse(shapes, job);
    if (!fused) {
        if (fused.error().code == ErrorCode::Cancelled) {
            return tl::unexpected(fused.error());
        }
        return failed(fused.error().code, where + ": joining the copies failed: " + fused.error().message);
    }
    naming::NamingInput input{self.id, role, maps, &fused->history, &fused->shape, {}, std::span(inputs)};
    auto named = naming::propagate(input);
    if (!named) {
        return failed(ErrorCode::Internal, where + ": naming the copies failed: " + named.error().message);
    }
    return Named{fused->shape, std::move(named->map)};
}

std::string ordinalOf(std::size_t k)
{
    return "copy " + std::to_string(k + 1);
}

} // namespace

Xform inverseRigid(const Xform& x)
{
    Xform out{};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            out.m[i * 4 + j] = x.m[j * 4 + i];
        }
    }
    for (int i = 0; i < 3; ++i) {
        out.m[i * 4 + 3] = -(out.m[i * 4 + 0] * x.m[3] + out.m[i * 4 + 1] * x.m[7] + out.m[i * 4 + 2] * x.m[11]);
    }
    return out;
}

Result<kernel::OpResult> applyMove(const InstanceMove& move, const kernel::Shape& shape, bool inverse)
{
    if (move.mirror) {
        return kernel::mirrored(shape, move.plane);
    }
    return kernel::transformed(shape, inverse ? inverseRigid(move.xform) : move.xform);
}

bool replicableType(std::string_view type)
{
    return type == "extrude" || type == "revolve" || type == "hole";
}

std::string idListSchema(std::string_view description)
{
    return R"({"type":"array","minItems":1,"items":)" + uuidSchema() + R"(,"description":")" +
           std::string(description) + R"("})";
}

Result<std::vector<Uuid>> readIdList(const PropsReader& r, std::string_view key)
{
    const Value* v = r.find(key);
    if (v == nullptr || !v->isArray() || v->asArray().empty()) {
        return r.error(key, "must list at least one id");
    }
    std::vector<Uuid> out;
    for (std::size_t i = 0; i < v->asArray().size(); ++i) {
        const Value& item = v->asArray()[i];
        const std::string field = std::string(key) + "[" + std::to_string(i) + "]";
        if (!item.isString()) {
            return r.error(field, "must be an id");
        }
        const Uuid id = Uuid::fromString(item.asString());
        if (id.toString() != item.asString() || id == Uuid{}) {
            return r.error(field, "must be a lower-case UUID other than the nil one");
        }
        if (std::find(out.begin(), out.end(), id) != out.end()) {
            return r.error(field, "is listed twice");
        }
        out.push_back(id);
    }
    return out;
}

Status checkSeeds(const DocState& state, const Feature& self, const std::vector<FeatureId>& seeds, const BodyId& body)
{
    const std::string me = featureLabel(self);
    const auto registry = builtinFeatureRegistry();
    for (const FeatureId& id : seeds) {
        bool before = true;
        const Feature* found = nullptr;
        for (const Feature& f : state.features) {
            if (f.id == self.id) {
                before = false;
            } else if (f.id == id) {
                found = &f;
                break;
            }
        }
        if (found == nullptr) {
            return invalid(me + ": the feature to copy (" + id.value.toString() + ") is not in the document.");
        }
        const std::string label = "'" + featureLabel(*found) + "'";
        if (!before) {
            return invalid(me + ": " + label + " comes after it in the history; only earlier features can be copied.");
        }
        if (found->suppressed) {
            return invalid(me + ": " + label + " is suppressed; unsuppress it or leave it out.");
        }
        if (!replicableType(found->type)) {
            return invalid(me + ": " + label + " (a " + found->type +
                           ") cannot be copied: only extrudes and revolves that join or cut, and holes, can be. Copy "
                           "the whole body instead.");
        }
        const IFeatureType* type = registry ? registry->find(found->type) : nullptr;
        const auto* declared = dynamic_cast<const detail::BodyDeclaration*>(type);
        const auto* parametric = dynamic_cast<const ParametricType*>(type);
        if (declared == nullptr || parametric == nullptr) {
            return invalid(me + ": " + label + " cannot be copied.");
        }
        if (!parametric->createdBodies(*found).empty()) {
            return invalid(me + ": " + label + " makes a new body; copy that body instead of the feature.");
        }
        const std::vector<BodyId> written = declared->bodiesWritten(*found);
        if (written.size() != 1 || written.front() != body) {
            return invalid(me + ": " + label +
                           " does not change the body the copies go into; every feature copied must change that body.");
        }
    }
    return {};
}

Result<FeatureOutput> replicateFeatures(const Feature& self, std::string_view roleBase,
                                        const std::vector<FeatureId>& seedIds, const BodyId& body,
                                        const std::vector<InstanceMove>& moves, RebuildContext& ctx)
{
    const std::string where = featureLabel(self);
    if (auto ok = checkSeeds(ctx.state, self, seedIds, body); !ok) {
        return tl::unexpected(ok.error());
    }
    auto start = ctx.shapeOf(body);
    if (!start) {
        return failed(start.error().code, where + ": " + start.error().message);
    }
    if (start->isNull() || start->count(kernel::SubKind::Solid) == 0) {
        return failed(ErrorCode::ReferenceBroken, where + ": the body the copies go into is not built.");
    }
    const kernel::Shape before = *start;
    const naming::ElementMap& beforeMap = ctx.mapOf(body);
    const auto registry = builtinFeatureRegistry();
    // The seeds in history order.
    std::vector<const Feature*> seeds;
    for (const Feature& f : ctx.state.features) {
        if (std::find(seedIds.begin(), seedIds.end(), f.id) != seedIds.end()) {
            seeds.push_back(&f);
        }
    }
    FeatureOutput out;
    kernel::Shape shape = before;
    naming::ElementMap map = beforeMap;
    std::vector<naming::LineageEvent> lineage;
    // The copies of a seed are independent of each other: they run in parallel chunks of one when the rebuilder offers
    // a job system (each writes only its own slot, gathered in copy order, so the result never depends on the worker
    // count), else one after another. Each costs a rebuild of the seed and a boolean on the whole body.
    IJobSystem* jobs = detail::jobSystemOf(ctx);
    const double share = 1.0 / static_cast<double>(seeds.size() + 1);
    struct Copy {
        std::optional<kernel::BoolOp> op; // empty: the copy changes nothing (warning)
        Named image;
        std::string warning;
    };
    for (std::size_t s = 0; s < seeds.size(); ++s) {
        const Feature& seed = *seeds[s];
        const std::string seedLabel = "'" + featureLabel(seed) + "'";
        const IFeatureType* type = registry ? registry->find(seed.type) : nullptr;
        if (type == nullptr) {
            return failed(ErrorCode::Internal, where + ": the type of " + seedLabel + " is not registered.");
        }
        const std::string role =
            (seed.type == "hole" ? "hole." : "") + std::string(roleBase) + ".s" + std::to_string(s);
        std::vector<std::optional<Copy>> copies(moves.size());
        const auto copyOne = [&](std::size_t k) -> Status {
            if (auto ok = ctx.job.cancel.check(); !ok) {
                return tl::unexpected(ok.error());
            }
            const std::string what = where + ": " + ordinalOf(k) + " of " + seedLabel;
            // The body carried back by the copy's move: the seed is rebuilt on it where it stands.
            auto moved = applyMove(moves[k], before, true);
            if (!moved) {
                return failed(moved.error().code, what + ": " + moved.error().message);
            }
            if (!keepsSubIds(*moved, before)) {
                return failed(ErrorCode::KernelFailure,
                              what + ": the body's elements could not be followed through the move.");
            }
            const kernel::Shape back = moved->shape;
            JobContext job{ctx.job.cancel, Progress()};
            SeedContext seedCtx(ctx, job, body, back, jobs != nullptr);
            Result<FeatureOutput> built = type->rebuild(seed, seedCtx);
            if (!built) {
                if (built.error().code == ErrorCode::Cancelled) {
                    return tl::unexpected(built.error());
                }
                if (noChangeMessage(built.error().message)) {
                    copies[k] = Copy{std::nullopt, {}, what + " changes nothing where it lands and is left out."};
                    return {};
                }
                return failed(built.error().code, what + ": " + built.error().message);
            }
            const auto update = std::find_if(built->bodies.begin(), built->bodies.end(),
                                             [&](const BodyUpdate& u) { return u.body == body; });
            if (update == built->bodies.end()) {
                return failed(ErrorCode::Internal, what + ": the feature did not change the body.");
            }
            const double vBack = volumeOf(back);
            const double vSeed = volumeOf(update->shape);
            if (std::abs(vSeed - vBack) <= 1e-9 * std::max(1.0, vBack)) {
                copies[k] = Copy{std::nullopt, {}, what + " changes nothing where it lands and is left out."};
                return {};
            }
            const kernel::BoolOp op = vSeed > vBack ? kernel::BoolOp::Union : kernel::BoolOp::Cut;
            // What the seed added or removed, in the frame it was rebuilt in.
            auto piece = op == kernel::BoolOp::Union ? kernel::boolean(kernel::BoolOp::Cut, update->shape, back, job)
                                                     : kernel::boolean(kernel::BoolOp::Cut, back, update->shape, job);
            if (!piece) {
                if (piece.error().code == ErrorCode::Cancelled) {
                    return tl::unexpected(piece.error());
                }
                return failed(piece.error().code, what + ": what it " +
                                                      (op == kernel::BoolOp::Union ? "adds" : "removes") +
                                                      " could not be found: " + piece.error().message);
            }
            const naming::ElementMap& seedMap = update->map;
            const std::array<const naming::ElementMap*, 2> pieceMaps =
                op == kernel::BoolOp::Union ? std::array<const naming::ElementMap*, 2>{&seedMap, &beforeMap}
                                            : std::array<const naming::ElementMap*, 2>{&beforeMap, &seedMap};
            const std::array<const kernel::Shape*, 2> pieceShapes =
                op == kernel::BoolOp::Union ? std::array<const kernel::Shape*, 2>{&update->shape, &back}
                                            : std::array<const kernel::Shape*, 2>{&back, &update->shape};
            naming::NamingInput pieceInput{
                self.id, role, pieceMaps, &piece->history, &piece->shape, {}, std::span(pieceShapes)};
            auto pieceNamed = naming::propagate(pieceInput);
            if (!pieceNamed) {
                return failed(ErrorCode::Internal, what + ": naming the copy failed: " + pieceNamed.error().message);
            }
            auto image = carry(self, role + ".i" + std::to_string(k), moves[k], piece->shape, pieceNamed->map, what);
            if (!image) {
                return tl::unexpected(image.error());
            }
            copies[k] = Copy{op, std::move(*image), {}};
            return {};
        };
        if (jobs != nullptr) {
            JobContext loop{ctx.job.cancel, ctx.job.progress.sub(share)};
            auto ran = jobs->parallelChunks(moves.size(), 1, loop,
                                            [&](std::size_t, std::size_t begin, std::size_t end) -> Status {
                                                for (std::size_t k = begin; k < end; ++k) {
                                                    if (auto ok = copyOne(k); !ok) {
                                                        return ok;
                                                    }
                                                }
                                                return {};
                                            });
            if (!ran) {
                return tl::unexpected(ran.error());
            }
        } else {
            for (std::size_t k = 0; k < moves.size(); ++k) {
                if (auto ok = copyOne(k); !ok) {
                    return tl::unexpected(ok.error());
                }
            }
        }
        std::map<kernel::BoolOp, std::vector<Named>> pieces;
        for (std::optional<Copy>& c : copies) {
            if (!c) {
                continue;
            }
            if (!c->op) {
                out.warnings.push_back(std::move(c->warning));
                continue;
            }
            pieces[*c->op].push_back(std::move(c->image));
        }
        // Joins first, then cuts (a seed does one or the other).
        for (const kernel::BoolOp op : {kernel::BoolOp::Union, kernel::BoolOp::Cut}) {
            auto it = pieces.find(op);
            if (it == pieces.end() || it->second.empty()) {
                continue;
            }
            JobContext job{ctx.job.cancel, ctx.job.progress.sub(share / 2)};
            auto tool = joinAll(self, role, std::move(it->second), job, where);
            if (!tool) {
                return tl::unexpected(tool.error());
            }
            auto combined = kernel::boolean(op, shape, tool->shape, job);
            if (!combined) {
                if (combined.error().code == ErrorCode::Cancelled) {
                    return tl::unexpected(combined.error());
                }
                return failed(combined.error().code, where + ": the copies of " + seedLabel + " could not be " +
                                                         (op == kernel::BoolOp::Union ? "joined to" : "cut from") +
                                                         " the body: " + combined.error().message);
            }
            for (const std::string& w : combined->warnings) {
                out.warnings.push_back(where + ": " + w);
            }
            const std::array<const naming::ElementMap*, 2> maps{&map, &tool->map};
            const std::array<const kernel::Shape*, 2> shapes{&shape, &tool->shape};
            naming::NamingInput input{self.id, std::string(roleBase), maps, &combined->history, &combined->shape,
                                      {},      std::span(shapes)};
            auto named = naming::propagate(input);
            if (!named) {
                return failed(ErrorCode::Internal, where + ": naming the result failed: " + named.error().message);
            }
            shape = combined->shape;
            map = std::move(named->map);
            lineage.insert(lineage.end(), named->lineage.begin(), named->lineage.end());
        }
    }
    if (shape.impl == before.impl) {
        return failed(ErrorCode::KernelFailure, where + ": no copy changes the body. Nothing was changed.");
    }
    ctx.job.progress.set(1.0);
    out.bodies.push_back(BodyUpdate{body, shape, std::move(map), std::move(lineage)});
    return out;
}

Result<FeatureOutput> replicateBodies(const Feature& self, std::string_view roleBase, const std::vector<BodyId>& bodies,
                                      const std::vector<InstanceMove>& moves, bool merge,
                                      const std::vector<BodyId>& newBodies, RebuildContext& ctx)
{
    const std::string where = featureLabel(self);
    if (!merge && newBodies.size() != bodies.size() * moves.size()) {
        return failed(ErrorCode::InvalidArgument, where + ": 'newBodies' must name one new body for every copy (" +
                                                      std::to_string(bodies.size() * moves.size()) + ").");
    }
    FeatureOutput out;
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        auto shape = ctx.shapeOf(bodies[i]);
        if (!shape) {
            return failed(shape.error().code, where + ": " + shape.error().message);
        }
        if (shape->isNull() || shape->count(kernel::SubKind::Solid) == 0) {
            return failed(ErrorCode::ReferenceBroken, where + ": a body to copy is not built.");
        }
        const naming::ElementMap& map = ctx.mapOf(bodies[i]);
        std::vector<Named> images;
        for (std::size_t k = 0; k < moves.size(); ++k) {
            if (auto ok = ctx.job.cancel.check(); !ok) {
                return tl::unexpected(ok.error());
            }
            const std::string role = std::string(roleBase) + ".b" + std::to_string(i) + ".i" + std::to_string(k);
            auto image = carry(self, role, moves[k], *shape, map, where + ": " + ordinalOf(k));
            if (!image) {
                return tl::unexpected(image.error());
            }
            images.push_back(std::move(*image));
        }
        if (!merge) {
            for (std::size_t k = 0; k < images.size(); ++k) {
                out.bodies.push_back(
                    BodyUpdate{newBodies[i * moves.size() + k], images[k].shape, std::move(images[k].map), {}});
            }
            continue;
        }
        std::vector<kernel::Shape> shapes{*shape};
        for (const Named& n : images) {
            shapes.push_back(n.shape);
        }
        std::vector<const naming::ElementMap*> maps{&map};
        std::vector<const kernel::Shape*> inputs{&shapes[0]};
        for (std::size_t k = 0; k < images.size(); ++k) {
            maps.push_back(&images[k].map);
            inputs.push_back(&shapes[k + 1]);
        }
        JobContext job{ctx.job.cancel, ctx.job.progress.sub(1.0 / static_cast<double>(bodies.size()))};
        auto fused = kernel::fuse(shapes, job);
        if (!fused) {
            if (fused.error().code == ErrorCode::Cancelled) {
                return tl::unexpected(fused.error());
            }
            return failed(fused.error().code, where + ": " + fused.error().message);
        }
        for (const std::string& w : fused->warnings) {
            out.warnings.push_back(where + ": " + w);
        }
        naming::NamingInput input{self.id, std::string(roleBase), maps, &fused->history, &fused->shape,
                                  {},      std::span(inputs)};
        auto named = naming::propagate(input);
        if (!named) {
            return failed(ErrorCode::Internal, where + ": naming the result failed: " + named.error().message);
        }
        if (fused->shape.count(kernel::SubKind::Solid) > shape->count(kernel::SubKind::Solid)) {
            out.warnings.push_back(where + ": the copies do not all touch the body; the body now has " +
                                   std::to_string(fused->shape.count(kernel::SubKind::Solid)) + " separate solids.");
        }
        out.bodies.push_back(BodyUpdate{bodies[i], fused->shape, std::move(named->map), std::move(named->lineage)});
    }
    ctx.job.progress.set(1.0);
    return out;
}

} // namespace ray::doc::features
