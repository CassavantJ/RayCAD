// The CAM commands (task T-032): setups, operations and embedded library items, as document commands, so they are
// saved, journalled, undone and redone with everything else. Each is a pure function of (snapshot, canonical
// arguments); the state after an edit is a new CamState (the old snapshot keeps its own).
//
// Arguments (JSON objects; any other key is refused; ids are lower-case UUIDs, never the nil one; the JSON forms of
// stock, wcs, tool, cutting, heights, geometry and library items are those of cam_json.h):
//   cam.setup.add        {"id", "name", "partBodies": [body...], "fixtureBodies"?: [], "stock"?: Stock (a box with no
//                        offsets), "wcs"?: Wcs (corner 0 of the stock, G54), "machine"?: uuid | null, "post"?: (the
//                        machine's default post), "programNumber"?: 1001, "programComment"?: "", "index"?: <end>,
//                        "library"?: Library}
//   cam.setup.edit       {"id", any of the members above but index}: the given members are replaced whole
//   cam.setup.remove     {"id"}               removes the setup and its operations
//   cam.setup.reorder    {"id", "index"}      moves the setup to `index` of the resulting list
//   cam.operation.add    {"id", "setup", "type", "name", "tool": ToolRef, "cutting": Cutting, "heights": Heights,
//                        "geometry"?: [], "params"?: {}, "template"?: "", "suppressed"?: false, "index"?: <end>,
//                        "library"?: Library}
//                        ToolRef defaults: number = the tool's defaultToolNumber (else 1), lengthOffset and
//                        diameterOffset = number, stickOut = the tool's shoulder length (else its flute length),
//                        holder = none. Cutting defaults: feedRamp, feedLeadIn, feedLeadOut = feedCut, clockwise,
//                        coolant off.
//   cam.operation.edit   {"id", "type"?, "name"?, "tool"?, "cutting"?, "heights"?, "geometry"?, "params"?, "template"?,
//                        "library"?}: tool, cutting and heights change the members given; geometry and params are
//                        replaced whole
//   cam.operation.remove {"id"}
//   cam.operation.reorder {"id", "index", "setup"?}  moves the operation to `index` of its setup's list (or of
//                        `setup`'s, moving it there)
//   cam.operation.suppress {"id", "suppressed"}
//   cam.library.embed    {"tools"?, "holders"?, "machines"?, "materials"?}: embeds the items, or replaces the embedded
//                        copy of the same id (an updated library item: the operations using it go stale)
// T-045: cam.setup.add / edit take "material"?: uuid | null (the stock material, embedded or in "library"), and
// cam.operation.add / edit "calculatedFeeds"?: CalculatedFeeds | null (what "Use calculated" wrote; null forgets it).
// Neither is in an input hash: changing them makes nothing stale.
// cam.operation.add / edit "pattern"?: Pattern | null (gap row 2.10, cam.h OpPattern; cam_json.h readPattern; null
// takes it away): the toolpath repeated on a grid or round a centre. It is in the input hash (when set). Library =
// {"tools"?: [Tool], "holders"?: [Holder], "machines"?: [Machine], "materials"?: [Material]}: library items embedded in
// the same step (PLAN.md 3.1: a document carries a copy of every library item it uses, taken on first use). Checks:
// bodies are bodies of the document (part and fixture bodies distinct, at least one part); a "fromSetup" stock names an
// earlier setup; the machine, tool and holder named are embedded (or come in "library"); an operation's geometry lies
// on its setup's part bodies. Params and the order of the heights are not checked against the operation type's schema
// here (the document has no operation registry: the engine and the API do that). Gap 5 (duplicate, copy and paste):
//   cam.operation.paste  {"setup", "operations": [Operation], "index"?: <end>, "library"?: Library}: adds the
//   operations,
//                        in order, at `index` of the setup's list. Each Operation is the stored form (cam_json.h; "id"
//                        a new one, unknown keys kept). Parameters, tool, cutting data and heights are kept as given.
//                        Their geometry references are kept as they are, never pointed at other geometry: a reference
//                        on a body the setup does not machine stays, and the engine reports the operation's reference
//                        broken
//                        ("not on a part body of setup ...") until it is selected again.
//   cam.setup.paste      {"setup": Setup, "operations": [Operation], "index"?: <end>, "library"?: Library}: adds the
//                        setup (stored form, "id" new, "operations" the new ids in order) and its operations.
// Duplicating is a paste of copies made by the caller (ray_api/cam_clipboard.h makes the arguments). A reference a
// paste carried over onto a body its setup does not machine is not refused by later edits that leave it as it is
// (checkOperation's `kept`, checkSetup's `before`): only a reference or a body change made by the edit is checked.
// Gap 6: cam.setup.add / edit take "parts"?: Parts (cam_json.h readParts; the copies of the part the program runs on);
// {"mode":"offsets","copies":[]} is one part again. Not in an input hash: changing it makes nothing stale.
// Feature gap B16 (toolpath trimming and pass deletion, src/cam/toolpath_edit.h):
//   cam.operation.trim   {"id", "edits": [Edit]}: the operation's toolpath edits, replaced whole; [] clears them (the
//                        operation is then exactly as before it had any). Edit = {"kind": "pass", "x", "y", "z",
//                        "pass"?, "moves"?} (remove the pass through that WCS point, mm; its index and move count when
//                        picked) or {"kind": "region", "polygon": [[x, y], ...] (3 to 1000 points), "zMin"?, "zMax"?}.
//                        Stored as Operation::extraJson's "toolpathEdits" (canonical; other unknown keys kept), which
//                        the input hash covers. Refused for a drilling operation (its canned cycles are not trimmed).
// Every command here changes toolpaths or G-code (changesToolpathsOrGcode() is true), so automation asks the user.
// A state whose CAM state becomes empty stores none (DocState::cam null), so it hashes like one that never had any.
#include "args.h"
#include "cam_json.h"
#include "commands.h"

#include "../features/feature_props.h"
#include "../features/hole_feature.h"
#include "../features/import_feature.h"

#include <ray/cam.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <memory>
#include <new>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ray::doc {

// ---------- The CAM engine's view of a snapshot (document.h) ----------

namespace {

// The thread of every tapped hole feature (T-035): CAM recognises a hole from the solid and reads its thread through
// the feature that made it, since the thread is not modelled. Expressions are evaluated over the document's
// parameters; a feature whose props do not evaluate has no thread here (its rebuild reports the problem).
std::map<FeatureId, cam::HoleThread> holeThreadsOf(const DocState& state)
{
    std::map<FeatureId, cam::HoleThread> out;
    if (!state.cam) {
        return out; // only CAM reads them
    }
    const bool anyHole = std::any_of(state.features.begin(), state.features.end(),
                                     [](const Feature& f) { return f.type == features::kHoleType && !f.suppressed; });
    if (!anyHole) {
        return out;
    }
    auto params = evaluateParameters(state.parameters);
    const std::map<std::string, double> none;
    for (const Feature& f : state.features) {
        if (f.type != features::kHoleType || f.suppressed) {
            continue;
        }
        auto thread = features::holeThreadOf(f, params ? *params : none);
        if (thread && *thread) {
            const features::HoleThread& t = **thread;
            out[f.id] = cam::HoleThread{t.designation, t.pitch, t.nominalDiameter, t.depth.value_or(0.0)};
        }
    }
    // Feature gap 7: the copies a mirror or pattern makes of a tapped hole are named by the mirror or pattern
    // (replicate.h NAMING, role "hole.*"), so they get the thread of the first tapped hole among the features copied.
    for (const Feature& f : state.features) {
        if (f.suppressed || (f.type != "mirror" && f.type != "linear_pattern" && f.type != "circular_pattern")) {
            continue;
        }
        auto props = json::parse(f.propsJson.empty() ? std::string_view("{}") : std::string_view(f.propsJson));
        const json::Value* seeds = props && props->isObject() ? props->find("features") : nullptr;
        if (seeds == nullptr || !seeds->isArray()) {
            continue;
        }
        for (const json::Value& s : seeds->asArray()) {
            if (!s.isString()) {
                continue;
            }
            const auto it = out.find(FeatureId{Uuid::fromString(s.asString())});
            if (it != out.end()) {
                out[f.id] = it->second;
                break;
            }
        }
    }
    return out;
}

} // namespace

cam::CamSnapshot camSnapshot(const DocStatePtr& state, const BuildResultPtr& build)
{
    cam::CamSnapshot out;
    if (state) {
        out.cam = state->cam;
        out.holeThreads = holeThreadsOf(*state);
        // T-077: the fixtures, which src/cam never machines whatever a setup lists.
        for (const Body& b : state->bodies) {
            if (b.role == Body::Role::Fixture) {
                out.documentFixtures.push_back(b.id);
            }
        }
        std::sort(out.documentFixtures.begin(), out.documentFixtures.end());
    }
    if (build) {
        out.built = true;
        out.bodies.reserve(build->bodies.size());
        for (const auto& [id, body] : build->bodies) { // std::map: sorted by id
            out.bodies.push_back(naming::ResolverBody{id, body.map, body.shape});
        }
    }
    return out;
}

namespace commands {
namespace {

using camjson::Source;
using json::Value;

#define RAY_CAM_TRY(var, expr)                                                                                         \
    auto var = (expr);                                                                                                 \
    if (!var) {                                                                                                        \
        return tl::unexpected(var.error());                                                                            \
    }
#define RAY_CAM_CHECK(expr)                                                                                            \
    do {                                                                                                               \
        if (auto ray_cam_status_ = (expr); !ray_cam_status_) {                                                         \
            return tl::unexpected(ray_cam_status_.error());                                                            \
        }                                                                                                              \
    } while (false)

using ApplyFn = Result<DocStatePtr> (*)(const DocState& before, std::string_view argsJson);

class CamCommand final : public ICommandHandler {
public:
    CamCommand(std::string_view name, std::string schema, ApplyFn fn) : name_(name), schema_(std::move(schema)), fn_(fn)
    {
    }
    std::string_view name() const override { return name_; }
    std::string_view argsSchemaJson() const override { return schema_; }
    bool changesToolpathsOrGcode() const override { return true; }
    Result<DocStatePtr> apply(DocStatePtr before, std::string_view argsJson) const override
    {
        if (!before) {
            return invalidArgument(std::string(name_) + ": there is no document snapshot to apply it to");
        }
        try {
            return fn_(*before, argsJson);
        } catch (const std::bad_alloc&) {
            return tl::unexpected(Error{ErrorCode::Internal, std::string(name_) + ": out of memory", {}});
        } catch (...) {
            return tl::unexpected(Error{ErrorCode::Internal, std::string(name_) + ": unexpected failure", {}});
        }
    }

private:
    std::string_view name_;
    std::string schema_;
    ApplyFn fn_;
};

constexpr std::string_view kSetupAdd = "cam.setup.add";
constexpr std::string_view kSetupEdit = "cam.setup.edit";
constexpr std::string_view kSetupRemove = "cam.setup.remove";
constexpr std::string_view kSetupReorder = "cam.setup.reorder";
constexpr std::string_view kOpAdd = "cam.operation.add";
constexpr std::string_view kOpEdit = "cam.operation.edit";
constexpr std::string_view kOpRemove = "cam.operation.remove";
constexpr std::string_view kOpReorder = "cam.operation.reorder";
constexpr std::string_view kOpSuppress = "cam.operation.suppress";
constexpr std::string_view kLibraryEmbed = "cam.library.embed";
constexpr std::string_view kOpPaste = "cam.operation.paste"; // gap 5
constexpr std::string_view kSetupPaste = "cam.setup.paste";
constexpr std::string_view kOpTrim = "cam.operation.trim"; // gap B16
constexpr std::string_view kEditsKey = "toolpathEdits";    // src/cam/toolpath_edit.h kEditsKey
constexpr std::size_t kMaxEdits = 1000, kMaxRegionPoints = 1000;

Source argsSource(const Args& args)
{
    return Source{Source::Kind::Args, args.command()};
}

// The state being edited: a copy of the snapshot with its own copy of the CAM state.
struct Edit {
    std::shared_ptr<DocState> doc;
    std::shared_ptr<cam::CamState> cam;
    DocStatePtr finish()
    {
        doc->cam = cam->empty() ? nullptr : std::shared_ptr<const cam::CamState>(cam);
        return doc;
    }
};

Edit edit(const DocState& before)
{
    Edit e;
    e.doc = std::make_shared<DocState>(before);
    e.cam = before.cam ? std::make_shared<cam::CamState>(*before.cam) : std::make_shared<cam::CamState>();
    return e;
}

std::ptrdiff_t setupIndex(const cam::CamState& cam, const SetupId& id)
{
    for (std::size_t i = 0; i < cam.setups.size(); ++i) {
        if (cam.setups[i].id == id) {
            return static_cast<std::ptrdiff_t>(i);
        }
    }
    return -1;
}

// The setup listing `op`, and the index there; -1 when none.
std::ptrdiff_t setupOfOp(const cam::CamState& cam, const OperationId& op, std::size_t* at = nullptr)
{
    for (std::size_t i = 0; i < cam.setups.size(); ++i) {
        const auto& ops = cam.setups[i].operations;
        const auto it = std::find(ops.begin(), ops.end(), op);
        if (it != ops.end()) {
            if (at != nullptr) {
                *at = static_cast<std::size_t>(it - ops.begin());
            }
            return static_cast<std::ptrdiff_t>(i);
        }
    }
    return -1;
}

Result<std::size_t> existingSetup(const Args& args, const cam::CamState& cam, std::string_view key = "id")
{
    RAY_CAM_TRY(id, args.id(key));
    const std::ptrdiff_t index = setupIndex(cam, SetupId{*id});
    if (index < 0) {
        return args.error(key, "names no setup of this document (" + id->toString() + ")");
    }
    return static_cast<std::size_t>(index);
}

Result<OperationId> existingOperation(const Args& args, const cam::CamState& cam)
{
    RAY_CAM_TRY(id, args.id("id"));
    if (cam.operations.count(OperationId{*id}) == 0) {
        return args.error("id", "names no operation of this document (" + id->toString() + ")");
    }
    return OperationId{*id};
}

bool validTypeName(std::string_view type)
{
    if (type.empty() || type.size() > 64) {
        return false;
    }
    return std::all_of(type.begin(), type.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' ||
               c == '-';
    });
}

// "library": embeds the items it lists into `cam` (replacing a copy of the same id).
Status embedLibrary(const Args& args, const Value& library, cam::CamState& cam, std::string_view field)
{
    const Source source = argsSource(args);
    if (!library.isObject()) {
        return args.error(field, "must be a JSON object");
    }
    for (const json::Member& m : library.asObject()) {
        if (m.key != "tools" && m.key != "holders" && m.key != "machines" && m.key != "materials") {
            return args.error(std::string(field) + "." + m.key, "is not a kind of library item");
        }
        if (!m.value.isArray()) {
            return args.error(std::string(field) + "." + m.key, "must be an array");
        }
    }
    const auto each = [&](const char* kind, auto read, auto& into) -> Status {
        const Value* items = library.find(kind);
        if (items == nullptr) {
            return {};
        }
        for (std::size_t i = 0; i < items->asArray().size(); ++i) {
            const std::string where =
                (field.empty() ? std::string() : std::string(field) + ".") + kind + "[" + std::to_string(i) + "]";
            auto item = read(items->asArray()[i], source, where);
            if (!item) {
                return tl::unexpected(item.error());
            }
            const auto id = item->item.id;
            into[id] = std::move(*item);
        }
        return {};
    };
    RAY_CAM_CHECK(each("tools", camjson::readTool, cam.tools));
    RAY_CAM_CHECK(each("holders", camjson::readHolder, cam.holders));
    RAY_CAM_CHECK(each("machines", camjson::readMachine, cam.machines));
    RAY_CAM_CHECK(each("materials", camjson::readMaterial, cam.materials));
    return {};
}

Status embedFromArgs(const Args& args, cam::CamState& cam)
{
    RAY_CAM_TRY(library, args.optValue("library"));
    if (*library != nullptr) {
        return embedLibrary(args, **library, cam, "library");
    }
    return {};
}

bool hasBody(const DocState& doc, const BodyId& id)
{
    return std::any_of(doc.bodies.begin(), doc.bodies.end(), [&](const Body& b) { return b.id == id; });
}

const Body* bodyOf(const DocState& doc, const BodyId& id)
{
    const auto it = std::find_if(doc.bodies.begin(), doc.bodies.end(), [&](const Body& b) { return b.id == id; });
    return it == doc.bodies.end() ? nullptr : &*it;
}

// The checks every setup must pass after an edit (index: where it is in cam.setups). `before`: the setup's part bodies
// before the edit (gap 5): a body an operation machines may not be dropped from them; an operation reference on a body
// that was not among them (carried over by a paste) is left to the engine to report. Null: every reference is checked.
Status checkSetup(const Args& args, const DocState& doc, const cam::CamState& cam, std::size_t index,
                  const std::vector<BodyId>* before = nullptr)
{
    const cam::Setup& s = cam.setups[index];
    // Gap B7: a setup machined from sketch curves alone may have no part body; its stock is then a body of its own.
    if (s.partBodies.empty() && !std::holds_alternative<cam::SolidStock>(s.stock)) {
        return args.error("partBodies", "must list at least one body (or the stock must be a body: a solid stock)");
    }
    for (const auto& [key, list] :
         {std::pair<const char*, const std::vector<BodyId>*>{"partBodies", &s.partBodies},
          std::pair<const char*, const std::vector<BodyId>*>{"fixtureBodies", &s.fixtureBodies}}) {
        for (const BodyId& b : *list) {
            if (!hasBody(doc, b)) {
                return args.error(key, "names body " + b.value.toString() + ", which is not in the document");
            }
        }
    }
    for (const BodyId& b : s.fixtureBodies) {
        if (std::find(s.partBodies.begin(), s.partBodies.end(), b) != s.partBodies.end()) {
            return args.error("fixtureBodies", "lists body " + b.value.toString() + ", which is a part body");
        }
    }
    // T-077: a fixture is never machined.
    for (const BodyId& b : s.partBodies) {
        if (const Body* body = bodyOf(doc, b); body != nullptr && body->role == Body::Role::Fixture) {
            return args.error("partBodies", "lists '" + body->name +
                                                "', which is a fixture: fixtures are never machined; list it under "
                                                "fixtureBodies");
        }
    }
    if (const auto* solid = std::get_if<cam::SolidStock>(&s.stock); solid && !hasBody(doc, solid->body)) {
        return args.error("stock.body",
                          "names body " + solid->body.value.toString() + ", which is not in the document");
    }
    if (const auto* solid = std::get_if<cam::SolidStock>(&s.stock)) {
        // B17: an STL mesh that did not close into a solid has no inside to be material.
        if (const Body* body = bodyOf(doc, solid->body); body != nullptr && features::isOpenMeshBody(*body)) {
            return args.error("stock.body", "names '" + body->name +
                                                "', an open mesh (not a closed solid): it has no inside to be stock. "
                                                "Close the mesh in a mesh tool and import it again, or use a box or "
                                                "cylinder stock");
        }
    }
    if (const auto* from = std::get_if<cam::FromSetupStock>(&s.stock)) {
        const std::ptrdiff_t previous = setupIndex(cam, from->previous);
        if (previous < 0 || static_cast<std::size_t>(previous) >= index) {
            return args.error("stock.setup", "must name an earlier setup");
        }
    }
    for (const auto& [key, ref] :
         {std::pair<const char*, const std::optional<naming::TopoRef>*>{"wcs.zFace", &s.wcs.zFace},
          std::pair<const char*, const std::optional<naming::TopoRef>*>{"wcs.xEdge", &s.wcs.xEdge},
          std::pair<const char*, const std::optional<naming::TopoRef>*>{"wcs.originVertex", &s.wcs.originVertex}}) {
        if (*ref && !hasBody(doc, (*ref)->body)) {
            return args.error(key, "is on body " + (*ref)->body.value.toString() + ", which is not in the document");
        }
    }
    if (s.machine.value != Uuid{} && cam.machines.count(s.machine) == 0) {
        return args.error("machine", "names machine " + s.machine.value.toString() +
                                         ", which is not embedded: give it in 'library'");
    }
    if (s.material.value != Uuid{} && cam.materials.count(s.material) == 0) {
        return args.error("material", "names material " + s.material.value.toString() +
                                          ", which is not embedded: give it in 'library'");
    }
    for (const OperationId& opId : s.operations) {
        const cam::Operation& op = cam.operations.at(opId);
        for (std::size_t i = 0; i < op.geometry.size(); ++i) {
            if (before != nullptr && std::find(before->begin(), before->end(), op.geometry[i].body) == before->end()) {
                continue; // not machined before the edit either: a pasted reference to select again
            }
            if (std::find(s.partBodies.begin(), s.partBodies.end(), op.geometry[i].body) == s.partBodies.end()) {
                return args.error("partBodies", "must keep body " + op.geometry[i].body.value.toString() +
                                                    ", which operation '" + op.name + "' machines");
            }
        }
    }
    return {};
}

// Every later setup whose stock comes from setup `index` still finds it earlier in the list.
Status checkStockChain(const Args& args, const cam::CamState& cam)
{
    for (std::size_t i = 0; i < cam.setups.size(); ++i) {
        if (const auto* from = std::get_if<cam::FromSetupStock>(&cam.setups[i].stock)) {
            const std::ptrdiff_t previous = setupIndex(cam, from->previous);
            if (previous < 0 || static_cast<std::size_t>(previous) >= i) {
                return args.error("the stock of setup '" + cam.setups[i].name +
                                  "' comes from a setup that would not come before it");
            }
        }
    }
    return {};
}

// The JSON of each reference, to tell the ones an edit kept from those it made.
std::set<std::string> refTexts(const std::vector<naming::TopoRef>& refs)
{
    std::set<std::string> out;
    for (const naming::TopoRef& r : refs) {
        out.insert(naming::toJson(r));
    }
    return out;
}

// `kept` (gap 5): references (refTexts) the operation had before the edit or that a paste carries over; those are not
// checked against the setup's bodies (the engine reports one that is not on a part body as a broken reference).
Status checkOperation(const Args& args, const DocState& doc, const cam::CamState& cam, const cam::Operation& op,
                      const cam::Setup& setup, const std::set<std::string>* kept = nullptr)
{
    if (cam.tools.count(op.tool.tool) == 0) {
        return args.error("tool.tool", "names tool " + op.tool.tool.value.toString() +
                                           ", which is not embedded: give it in 'library'");
    }
    if (op.tool.holder.value != Uuid{} && cam.holders.count(op.tool.holder) == 0) {
        return args.error("tool.holder", "names holder " + op.tool.holder.value.toString() +
                                             ", which is not embedded: give it in 'library'");
    }
    // Gap B7: sketch curves name sketches of the document (their curves are checked when they resolve: a sketch edit
    // may take one away later anyway).
    for (std::size_t i = 0; i < op.sketchGeometry.size(); ++i) {
        const FeatureId& sketch = op.sketchGeometry[i].sketch;
        const bool known = std::any_of(doc.features.begin(), doc.features.end(),
                                       [&](const Feature& f) { return f.id == sketch && f.type == "sketch"; });
        if (!known) {
            return args.error("sketchGeometry[" + std::to_string(i) + "].sketch",
                              "names " + sketch.value.toString() + ", which is not a sketch of the document");
        }
    }
    for (std::size_t i = 0; i < op.geometry.size(); ++i) {
        // T-077: a fixture is never machining geometry (the setup's fixture bodies and the document's fixtures).
        const Body* body = bodyOf(doc, op.geometry[i].body);
        if ((body != nullptr && body->role == Body::Role::Fixture) ||
            std::find(setup.fixtureBodies.begin(), setup.fixtureBodies.end(), op.geometry[i].body) !=
                setup.fixtureBodies.end()) {
            return args.error("geometry[" + std::to_string(i) + "]",
                              "is on the fixture '" +
                                  (body != nullptr ? body->name : op.geometry[i].body.value.toString()) +
                                  "': fixtures are never machining geometry; pick on the part");
        }
        if (std::find(setup.partBodies.begin(), setup.partBodies.end(), op.geometry[i].body) ==
                setup.partBodies.end() &&
            (kept == nullptr || kept->count(naming::toJson(op.geometry[i])) == 0)) {
            return args.error("geometry[" + std::to_string(i) + "]",
                              "is on body " + op.geometry[i].body.value.toString() +
                                  ", which is not a part body of setup '" + setup.name + "'");
        }
    }
    return {};
}

// The setup members of add and edit, read onto `s`.
Status readSetupMembers(const Args& args, cam::Setup& s, bool adding, const cam::CamState& cam)
{
    const Source source = argsSource(args);
    RAY_CAM_TRY(name, adding ? args.text("name").map([](std::string v) { return std::optional<std::string>(v); })
                             : args.optText("name"));
    if (*name) {
        s.name = std::move(**name);
    }
    for (const auto& [key, list] : {std::pair<const char*, std::vector<BodyId>*>{"partBodies", &s.partBodies},
                                    std::pair<const char*, std::vector<BodyId>*>{"fixtureBodies", &s.fixtureBodies}}) {
        RAY_CAM_TRY(value, args.optValue(key));
        if (*value != nullptr) {
            RAY_CAM_TRY(bodies, camjson::readBodies(**value, source, key));
            *list = std::move(*bodies);
        } else if (adding && std::string_view(key) == "partBodies") {
            return args.error(key, "is required");
        }
    }
    RAY_CAM_TRY(stock, args.optValue("stock"));
    if (*stock != nullptr) {
        RAY_CAM_TRY(read, camjson::readStock(**stock, source, "stock"));
        s.stock = std::move(*read);
    }
    RAY_CAM_TRY(wcs, args.optValue("wcs"));
    if (*wcs != nullptr) {
        RAY_CAM_TRY(read, camjson::readWcs(**wcs, source, "wcs"));
        s.wcs = std::move(*read);
    }
    RAY_CAM_TRY(machine, args.optValue("machine"));
    if (*machine != nullptr) {
        if ((*machine)->isNull()) {
            s.machine = MachineId{};
        } else {
            RAY_CAM_TRY(id, args.id("machine"));
            s.machine = MachineId{*id};
        }
    }
    RAY_CAM_TRY(material, args.optValue("material")); // T-045
    if (*material != nullptr) {
        if ((*material)->isNull()) {
            s.material = MaterialId{};
        } else {
            RAY_CAM_TRY(id, args.id("material"));
            s.material = MaterialId{*id};
        }
    }
    RAY_CAM_TRY(post, args.optString("post"));
    if (*post) {
        s.postId = std::move(**post);
    } else if (adding) {
        const auto m = cam.machines.find(s.machine);
        s.postId = m != cam.machines.end() ? m->second.item.defaultPost : std::string();
    }
    RAY_CAM_TRY(number, args.optValue("programNumber"));
    if (*number != nullptr) {
        const Value& v = **number;
        if (!v.isNumber() || !(v.asNumber() >= 0 && v.asNumber() <= 99999999) ||
            static_cast<double>(static_cast<int>(v.asNumber())) != v.asNumber()) {
            return args.error("programNumber", "must be a whole number from 0 to 99999999");
        }
        s.programNumber = static_cast<int>(v.asNumber());
    }
    RAY_CAM_TRY(comment, args.optString("programComment"));
    if (*comment) {
        s.programComment = std::move(**comment);
    }
    RAY_CAM_TRY(parts, args.optValue("parts")); // gap 6
    if (*parts != nullptr) {
        RAY_CAM_TRY(read, camjson::readParts(**parts, source, "parts"));
        s.parts = std::move(*read);
    }
    return {};
}

// ---------- cam.setup.* ----------

Result<DocStatePtr> setupAdd(const DocState& before, std::string_view argsJson)
{
    RAY_CAM_TRY(args, Args::parse(kSetupAdd, argsJson,
                                  {"fixtureBodies", "id", "index", "library", "machine", "material", "name",
                                   "partBodies", "parts", "post", "programComment", "programNumber", "stock", "wcs"}));
    RAY_CAM_TRY(id, args->id("id"));
    Edit e = edit(before);
    if (setupIndex(*e.cam, SetupId{*id}) >= 0) {
        return args->error("id", "is already used by a setup (" + id->toString() + ")");
    }
    RAY_CAM_TRY(index, args->optIndex("index", e.cam->setups.size()));
    RAY_CAM_CHECK(embedFromArgs(*args, *e.cam));
    cam::Setup s;
    s.id = SetupId{*id};
    s.stock = cam::BoxStock{0, 0, 0, 0, 0, 0};
    s.wcs.originMode = cam::Wcs::OriginMode::StockCorner;
    RAY_CAM_CHECK(readSetupMembers(*args, s, true, *e.cam));
    const std::size_t at = index->value_or(e.cam->setups.size());
    e.cam->setups.insert(e.cam->setups.begin() + static_cast<std::ptrdiff_t>(at), std::move(s));
    RAY_CAM_CHECK(checkSetup(*args, *e.doc, *e.cam, at));
    RAY_CAM_CHECK(checkStockChain(*args, *e.cam));
    return e.finish();
}

Result<DocStatePtr> setupEdit(const DocState& before, std::string_view argsJson)
{
    RAY_CAM_TRY(args, Args::parse(kSetupEdit, argsJson,
                                  {"fixtureBodies", "id", "library", "machine", "material", "name", "partBodies",
                                   "parts", "post", "programComment", "programNumber", "stock", "wcs"}));
    Edit e = edit(before);
    RAY_CAM_TRY(index, existingSetup(*args, *e.cam));
    if (!args->has("fixtureBodies") && !args->has("library") && !args->has("machine") && !args->has("material") &&
        !args->has("name") && !args->has("partBodies") && !args->has("post") && !args->has("programComment") &&
        !args->has("programNumber") && !args->has("stock") && !args->has("wcs") && !args->has("parts")) {
        return args->error("nothing to change: give at least one member of the setup");
    }
    RAY_CAM_CHECK(embedFromArgs(*args, *e.cam));
    const std::vector<BodyId> partsBefore = e.cam->setups[*index].partBodies;
    RAY_CAM_CHECK(readSetupMembers(*args, e.cam->setups[*index], false, *e.cam));
    RAY_CAM_CHECK(checkSetup(*args, *e.doc, *e.cam, *index, &partsBefore));
    RAY_CAM_CHECK(checkStockChain(*args, *e.cam));
    return e.finish();
}

Result<DocStatePtr> setupRemove(const DocState& before, std::string_view argsJson)
{
    RAY_CAM_TRY(args, Args::parse(kSetupRemove, argsJson, {"id"}));
    Edit e = edit(before);
    RAY_CAM_TRY(index, existingSetup(*args, *e.cam));
    const cam::Setup& s = e.cam->setups[*index];
    for (const cam::Setup& other : e.cam->setups) {
        if (const auto* from = std::get_if<cam::FromSetupStock>(&other.stock); from && from->previous == s.id) {
            return args->error("id", "names setup '" + s.name + "', whose stock setup '" + other.name +
                                         "' starts from; change that setup's stock first");
        }
    }
    for (const OperationId& op : s.operations) {
        e.cam->operations.erase(op);
    }
    e.cam->setups.erase(e.cam->setups.begin() + static_cast<std::ptrdiff_t>(*index));
    return e.finish();
}

Result<DocStatePtr> setupReorder(const DocState& before, std::string_view argsJson)
{
    RAY_CAM_TRY(args, Args::parse(kSetupReorder, argsJson, {"id", "index"}));
    Edit e = edit(before);
    RAY_CAM_TRY(from, existingSetup(*args, *e.cam));
    RAY_CAM_TRY(to, args->optIndex("index", e.cam->setups.size() - 1));
    if (!*to) {
        return args->error("index", "is required");
    }
    auto& setups = e.cam->setups;
    cam::Setup moved = std::move(setups[*from]);
    setups.erase(setups.begin() + static_cast<std::ptrdiff_t>(*from));
    setups.insert(setups.begin() + static_cast<std::ptrdiff_t>(**to), std::move(moved));
    RAY_CAM_CHECK(checkStockChain(*args, *e.cam));
    return e.finish();
}

// ---------- cam.operation.* ----------

// The operation members of add and edit, read onto `op` (`base` for edits).
Status readOperationMembers(const Args& args, cam::Operation& op, bool adding, const cam::CamState& cam)
{
    const Source source = argsSource(args);
    RAY_CAM_TRY(type, adding ? args.text("type").map([](std::string v) { return std::optional<std::string>(v); })
                             : args.optText("type"));
    if (*type) {
        if (!validTypeName(**type)) {
            return args.error("type", "must be 1 to 64 of the characters A-Z a-z 0-9 _ . -");
        }
        op.type = std::move(**type);
    }
    RAY_CAM_TRY(name, adding ? args.text("name").map([](std::string v) { return std::optional<std::string>(v); })
                             : args.optText("name"));
    if (*name) {
        op.name = std::move(**name);
    }
    RAY_CAM_TRY(tool, args.optValue("tool"));
    if (*tool != nullptr) {
        RAY_CAM_TRY(read, camjson::readToolRef(**tool, source, "tool", adding ? nullptr : &op.tool, &cam));
        op.tool = *read;
    } else if (adding) {
        return args.error("tool", "is required");
    }
    RAY_CAM_TRY(cutting, args.optValue("cutting"));
    if (*cutting != nullptr) {
        RAY_CAM_TRY(read, camjson::readCutting(**cutting, source, "cutting", adding ? nullptr : &op.cutting));
        op.cutting = *read;
    } else if (adding) {
        return args.error("cutting", "is required");
    }
    RAY_CAM_TRY(heights, args.optValue("heights"));
    if (*heights != nullptr) {
        RAY_CAM_TRY(read, camjson::readHeights(**heights, source, "heights", adding ? nullptr : &op.heights));
        op.heights = *read;
    } else if (adding) {
        return args.error("heights", "is required");
    }
    RAY_CAM_TRY(geometry, args.optValue("geometry"));
    if (*geometry != nullptr) {
        RAY_CAM_TRY(refs, camjson::readGeometry(**geometry, source, "geometry"));
        op.geometry = std::move(*refs);
    }
    RAY_CAM_TRY(sketches, args.optValue("sketchGeometry")); // gap B7: replaced whole, like geometry
    if (*sketches != nullptr) {
        RAY_CAM_TRY(read, camjson::readSketchGeometry(**sketches, source, "sketchGeometry"));
        op.sketchGeometry = std::move(*read);
    }
    RAY_CAM_TRY(params, args.optObject("params"));
    if (*params) {
        op.paramsJson = std::move(**params);
    } else if (adding) {
        op.paramsJson = "{}";
    }
    RAY_CAM_TRY(templ, args.optString("template"));
    if (*templ) {
        op.templateId = std::move(**templ);
    }
    // T-045: what "Use calculated" wrote; null forgets it (the values are the user's own then).
    RAY_CAM_TRY(calculated, args.optValue("calculatedFeeds"));
    if (*calculated != nullptr) {
        if ((*calculated)->isNull()) {
            op.calculated.reset();
        } else {
            RAY_CAM_TRY(read, camjson::readCalculatedFeeds(**calculated, source, "calculatedFeeds"));
            op.calculated = std::move(*read);
        }
    }
    // Gap row 2.10: the pattern of copies; null takes it away.
    RAY_CAM_TRY(pattern, args.optValue("pattern"));
    if (*pattern != nullptr) {
        if ((*pattern)->isNull()) {
            op.pattern.reset();
        } else {
            RAY_CAM_TRY(read, camjson::readPattern(**pattern, source, "pattern"));
            op.pattern = *read;
        }
    }
    return {};
}

Result<DocStatePtr> operationAdd(const DocState& before, std::string_view argsJson)
{
    RAY_CAM_TRY(
        args, Args::parse(kOpAdd, argsJson,
                          {"calculatedFeeds", "cutting", "geometry", "heights", "id", "index", "library", "name",
                           "params", "pattern", "setup", "sketchGeometry", "suppressed", "template", "tool", "type"}));
    RAY_CAM_TRY(id, args->id("id"));
    Edit e = edit(before);
    if (e.cam->operations.count(OperationId{*id}) != 0) {
        return args->error("id", "is already used by an operation (" + id->toString() + ")");
    }
    RAY_CAM_TRY(setup, existingSetup(*args, *e.cam, "setup"));
    RAY_CAM_TRY(index, args->optIndex("index", e.cam->setups[*setup].operations.size()));
    RAY_CAM_TRY(suppressed, args->optBool("suppressed"));
    RAY_CAM_CHECK(embedFromArgs(*args, *e.cam));
    cam::Operation op;
    op.id = OperationId{*id};
    op.suppressed = suppressed->value_or(false);
    RAY_CAM_CHECK(readOperationMembers(*args, op, true, *e.cam));
    cam::Setup& s = e.cam->setups[*setup];
    RAY_CAM_CHECK(checkOperation(*args, *e.doc, *e.cam, op, s));
    const std::size_t at = index->value_or(s.operations.size());
    s.operations.insert(s.operations.begin() + static_cast<std::ptrdiff_t>(at), op.id);
    e.cam->operations.emplace(op.id, std::move(op));
    return e.finish();
}

Result<DocStatePtr> operationEdit(const DocState& before, std::string_view argsJson)
{
    RAY_CAM_TRY(args, Args::parse(kOpEdit, argsJson,
                                  {"calculatedFeeds", "cutting", "geometry", "heights", "id", "library", "name",
                                   "params", "pattern", "sketchGeometry", "template", "tool", "type"}));
    Edit e = edit(before);
    RAY_CAM_TRY(id, existingOperation(*args, *e.cam));
    if (!args->has("calculatedFeeds") && !args->has("cutting") && !args->has("geometry") && !args->has("heights") &&
        !args->has("library") && !args->has("name") && !args->has("params") && !args->has("template") &&
        !args->has("tool") && !args->has("type") && !args->has("sketchGeometry") && !args->has("pattern")) {
        return args->error("nothing to change: give at least one member of the operation");
    }
    RAY_CAM_CHECK(embedFromArgs(*args, *e.cam));
    cam::Operation& op = e.cam->operations.at(*id);
    const std::set<std::string> kept = refTexts(op.geometry); // gap 5: only references the edit makes are checked
    RAY_CAM_CHECK(readOperationMembers(*args, op, false, *e.cam));
    const std::ptrdiff_t setup = setupOfOp(*e.cam, *id);
    if (setup < 0) {
        return args->error("id", "names an operation that no setup lists");
    }
    RAY_CAM_CHECK(checkOperation(*args, *e.doc, *e.cam, op, e.cam->setups[static_cast<std::size_t>(setup)], &kept));
    return e.finish();
}

Result<DocStatePtr> operationRemove(const DocState& before, std::string_view argsJson)
{
    RAY_CAM_TRY(args, Args::parse(kOpRemove, argsJson, {"id"}));
    Edit e = edit(before);
    RAY_CAM_TRY(id, existingOperation(*args, *e.cam));
    for (cam::Setup& s : e.cam->setups) {
        s.operations.erase(std::remove(s.operations.begin(), s.operations.end(), *id), s.operations.end());
    }
    e.cam->operations.erase(*id);
    return e.finish();
}

Result<DocStatePtr> operationReorder(const DocState& before, std::string_view argsJson)
{
    RAY_CAM_TRY(args, Args::parse(kOpReorder, argsJson, {"id", "index", "setup"}));
    Edit e = edit(before);
    RAY_CAM_TRY(id, existingOperation(*args, *e.cam));
    std::size_t at = 0;
    const std::ptrdiff_t from = setupOfOp(*e.cam, *id, &at);
    if (from < 0) {
        return args->error("id", "names an operation that no setup lists");
    }
    std::size_t target = static_cast<std::size_t>(from);
    if (args->has("setup")) {
        RAY_CAM_TRY(to, existingSetup(*args, *e.cam, "setup"));
        target = *to;
    }
    auto& source = e.cam->setups[static_cast<std::size_t>(from)].operations;
    source.erase(source.begin() + static_cast<std::ptrdiff_t>(at));
    auto& list = e.cam->setups[target].operations;
    RAY_CAM_TRY(index, args->optIndex("index", list.size()));
    if (!*index) {
        return args->error("index", "is required");
    }
    list.insert(list.begin() + static_cast<std::ptrdiff_t>(**index), *id);
    if (target != static_cast<std::size_t>(from)) {
        RAY_CAM_CHECK(checkOperation(*args, *e.doc, *e.cam, e.cam->operations.at(*id), e.cam->setups[target]));
    }
    return e.finish();
}

Result<DocStatePtr> operationSuppress(const DocState& before, std::string_view argsJson)
{
    RAY_CAM_TRY(args, Args::parse(kOpSuppress, argsJson, {"id", "suppressed"}));
    Edit e = edit(before);
    RAY_CAM_TRY(id, existingOperation(*args, *e.cam));
    RAY_CAM_TRY(suppressed, args->boolean("suppressed"));
    e.cam->operations.at(*id).suppressed = *suppressed;
    return e.finish();
}

// ---------- cam.operation.trim (gap B16) ----------

// One toolpath edit, checked, in its stored form (only its known keys).
Result<Value> readToolpathEdit(const Args& args, const Value& v, const std::string& field)
{
    if (!v.isObject()) {
        return args.error(field, "must be an object");
    }
    const Value* kind = v.find("kind");
    if (kind == nullptr || !kind->isString() || (kind->asString() != "pass" && kind->asString() != "region")) {
        return args.error(field + ".kind", "must be \"pass\" or \"region\"");
    }
    const bool pass = kind->asString() == "pass";
    for (const json::Member& m : v.asObject()) {
        const bool known = m.key == "kind" ||
                           (pass ? (m.key == "x" || m.key == "y" || m.key == "z" || m.key == "pass" || m.key == "moves")
                                 : (m.key == "polygon" || m.key == "zMin" || m.key == "zMax"));
        if (!known) {
            return args.error(field + "." + m.key, "is not a member of a " + kind->asString() + " edit");
        }
    }
    const auto length = [](const Value* n) {
        return n != nullptr && n->isNumber() && std::isfinite(n->asNumber()) && std::abs(n->asNumber()) <= 1e5;
    };
    json::Value::Object out{{"kind", Value::string(kind->asString())}};
    if (pass) {
        for (const char* key : {"x", "y", "z"}) {
            const Value* n = v.find(key);
            if (!length(n)) {
                return args.error(field + "." + key, "must be a number of millimetres within 100 m");
            }
            out.push_back({key, Value::number(n->asNumber())});
        }
        for (const char* key : {"pass", "moves"}) {
            const Value* n = v.find(key);
            if (n == nullptr) {
                continue;
            }
            if (!n->isNumber() || n->asNumber() < 0 || n->asNumber() > 1e9 ||
                n->asNumber() != std::floor(n->asNumber())) {
                return args.error(field + "." + key, "must be a whole number of at least 0");
            }
            out.push_back({key, Value::number(n->asNumber())});
        }
        return Value::object(std::move(out));
    }
    const Value* polygon = v.find("polygon");
    if (polygon == nullptr || !polygon->isArray() || polygon->asArray().size() < 3 ||
        polygon->asArray().size() > kMaxRegionPoints) {
        return args.error(field + ".polygon", "must be an array of 3 to 1000 points [x, y]");
    }
    Value::Array points;
    for (std::size_t i = 0; i < polygon->asArray().size(); ++i) {
        const Value& p = polygon->asArray()[i];
        if (!p.isArray() || p.asArray().size() != 2 || !length(&p.asArray()[0]) || !length(&p.asArray()[1])) {
            return args.error(field + ".polygon[" + std::to_string(i) + "]",
                              "must be [x, y], numbers of millimetres within 100 m");
        }
        points.push_back(
            Value::array({Value::number(p.asArray()[0].asNumber()), Value::number(p.asArray()[1].asNumber())}));
    }
    out.push_back({"polygon", Value::array(std::move(points))});
    std::optional<double> lo, hi;
    for (const char* key : {"zMin", "zMax"}) {
        const Value* n = v.find(key);
        if (n == nullptr) {
            continue;
        }
        if (!length(n)) {
            return args.error(field + "." + key, "must be a number of millimetres within 100 m");
        }
        (std::string(key) == "zMin" ? lo : hi) = n->asNumber();
        out.push_back({key, Value::number(n->asNumber())});
    }
    if (lo && hi && *lo > *hi) {
        return args.error(field + ".zMin", "must not be above zMax");
    }
    return Value::object(std::move(out));
}

Result<DocStatePtr> operationTrim(const DocState& before, std::string_view argsJson)
{
    RAY_CAM_TRY(args, Args::parse(kOpTrim, argsJson, {"edits", "id"}));
    Edit e = edit(before);
    RAY_CAM_TRY(id, existingOperation(*args, *e.cam));
    cam::Operation& op = e.cam->operations.at(*id);
    RAY_CAM_TRY(given, args->optValue("edits"));
    if (*given == nullptr || !(*given)->isArray()) {
        return args->error("edits", "must be an array of toolpath edits ([] clears them)");
    }
    const Value::Array& list = (*given)->asArray();
    if (list.size() > kMaxEdits) {
        return args->error("edits", "has more than " + std::to_string(kMaxEdits) + " edits");
    }
    if (!list.empty() && op.type == "drill") {
        return args->error("id", "names a drilling operation: its canned cycles cannot be trimmed (leave holes out of "
                                 "its picks, or suppress it, instead)");
    }
    Value::Array edits;
    for (std::size_t i = 0; i < list.size(); ++i) {
        RAY_CAM_TRY(read, readToolpathEdit(*args, list[i], "edits[" + std::to_string(i) + "]"));
        edits.push_back(std::move(*read));
    }
    // Into the operation's unknown keys, the others kept.
    Value::Object extra;
    if (!op.extraJson.empty()) {
        auto parsed = json::parse(op.extraJson);
        if (parsed && parsed->isObject()) {
            for (const json::Member& m : parsed->asObject()) {
                if (m.key != kEditsKey) {
                    extra.push_back(m);
                }
            }
        }
    }
    if (!edits.empty()) {
        extra.push_back({std::string(kEditsKey), Value::array(std::move(edits))});
    }
    op.extraJson = extra.empty() ? std::string() : json::write(Value::object(std::move(extra)));
    return e.finish();
}

// ---------- cam.operation.paste, cam.setup.paste (gap 5) ----------

// Reads `key` of the arguments: an array of operations in the stored form, each with an id no operation has yet.
Result<std::vector<cam::Operation>> readPastedOperations(const Args& args, const cam::CamState& cam)
{
    RAY_CAM_TRY(value, args.optValue("operations"));
    if (*value == nullptr || !(*value)->isArray() || (*value)->asArray().empty()) {
        return args.error("operations", "must be a non-empty array of operations");
    }
    std::vector<cam::Operation> out;
    std::set<OperationId> ids;
    for (std::size_t i = 0; i < (*value)->asArray().size(); ++i) {
        const std::string field = "operations[" + std::to_string(i) + "]";
        auto op = camjson::readOperation((*value)->asArray()[i], Source{Source::Kind::Stored, field});
        if (!op) {
            std::string message = op.error().message;
            if (const std::string prefix = "Invalid document: "; message.rfind(prefix, 0) == 0) {
                message = message.substr(prefix.size());
            }
            return invalidArgument(args.command() + ": " + message);
        }
        if (op->id.value == Uuid{} || cam.operations.count(op->id) != 0 || !ids.insert(op->id).second) {
            return args.error(field + ".id", "must be a new operation id (" + op->id.value.toString() + ")");
        }
        if (!validTypeName(op->type)) {
            return args.error(field + ".type", "must be 1 to 64 of the characters A-Z a-z 0-9 _ . -");
        }
        if (op->name.empty()) {
            return args.error(field + ".name", "must not be empty");
        }
        out.push_back(std::move(*op));
    }
    return out;
}

// Adds `ops` to setup `setupIndex` at `at`, each checked with its pasted references kept as they are.
Status insertPasted(const Args& args, Edit& e, std::size_t setupIndex, std::size_t at, std::vector<cam::Operation> ops)
{
    cam::Setup& s = e.cam->setups[setupIndex];
    for (std::size_t i = 0; i < ops.size(); ++i) {
        const std::set<std::string> kept = refTexts(ops[i].geometry);
        RAY_CAM_CHECK(checkOperation(args, *e.doc, *e.cam, ops[i], s, &kept));
    }
    for (std::size_t i = 0; i < ops.size(); ++i) {
        s.operations.insert(s.operations.begin() + static_cast<std::ptrdiff_t>(at + i), ops[i].id);
        const OperationId id = ops[i].id;
        e.cam->operations.emplace(id, std::move(ops[i]));
    }
    return {};
}

Result<DocStatePtr> operationPaste(const DocState& before, std::string_view argsJson)
{
    RAY_CAM_TRY(args, Args::parse(kOpPaste, argsJson, {"index", "library", "operations", "setup"}));
    Edit e = edit(before);
    RAY_CAM_TRY(setup, existingSetup(*args, *e.cam, "setup"));
    RAY_CAM_TRY(index, args->optIndex("index", e.cam->setups[*setup].operations.size()));
    RAY_CAM_CHECK(embedFromArgs(*args, *e.cam));
    RAY_CAM_TRY(ops, readPastedOperations(*args, *e.cam));
    const std::size_t at = index->value_or(e.cam->setups[*setup].operations.size());
    RAY_CAM_CHECK(insertPasted(*args, e, *setup, at, std::move(*ops)));
    return e.finish();
}

Result<DocStatePtr> setupPaste(const DocState& before, std::string_view argsJson)
{
    RAY_CAM_TRY(args, Args::parse(kSetupPaste, argsJson, {"index", "library", "operations", "setup"}));
    Edit e = edit(before);
    RAY_CAM_TRY(index, args->optIndex("index", e.cam->setups.size()));
    RAY_CAM_CHECK(embedFromArgs(*args, *e.cam));
    RAY_CAM_TRY(value, args->optValue("setup"));
    if (*value == nullptr) {
        return args->error("setup", "is required");
    }
    auto s = camjson::readSetup(**value, Source{Source::Kind::Stored, "setup"});
    if (!s) {
        std::string message = s.error().message;
        if (const std::string prefix = "Invalid document: "; message.rfind(prefix, 0) == 0) {
            message = message.substr(prefix.size());
        }
        return invalidArgument(args->command() + ": " + message);
    }
    if (s->id.value == Uuid{} || setupIndex(*e.cam, s->id) >= 0) {
        return args->error("setup.id", "must be a new setup id (" + s->id.value.toString() + ")");
    }
    if (s->name.empty()) {
        return args->error("setup.name", "must not be empty");
    }
    std::vector<cam::Operation> ops;
    if (args->has("operations")) {
        RAY_CAM_TRY(read, readPastedOperations(*args, *e.cam));
        ops = std::move(*read);
    }
    // The setup lists exactly the pasted operations, in their order.
    std::vector<OperationId> listed = s->operations;
    if (listed.size() != ops.size() ||
        !std::equal(listed.begin(), listed.end(), ops.begin(),
                    [](const OperationId& id, const cam::Operation& op) { return id == op.id; })) {
        return args->error("setup.operations", "must list the ids of 'operations', in their order");
    }
    s->operations.clear();
    const std::size_t at = index->value_or(e.cam->setups.size());
    e.cam->setups.insert(e.cam->setups.begin() + static_cast<std::ptrdiff_t>(at), std::move(*s));
    RAY_CAM_CHECK(checkSetup(*args, *e.doc, *e.cam, at));
    RAY_CAM_CHECK(checkStockChain(*args, *e.cam));
    RAY_CAM_CHECK(insertPasted(*args, e, at, 0, std::move(ops)));
    return e.finish();
}

// ---------- cam.library.embed ----------

Result<DocStatePtr> libraryEmbed(const DocState& before, std::string_view argsJson)
{
    RAY_CAM_TRY(args, Args::parse(kLibraryEmbed, argsJson, {"holders", "machines", "materials", "tools"}));
    Edit e = edit(before);
    auto parsed = json::parse(argsJson);
    if (!parsed || parsed->asObject().empty()) {
        return args->error("nothing to embed: give tools, holders, machines or materials");
    }
    RAY_CAM_CHECK(embedLibrary(*args, *parsed, *e.cam, ""));
    return e.finish();
}

#undef RAY_CAM_TRY
#undef RAY_CAM_CHECK

// ---------- Argument schemas (JSON Schema 2020-12, the subset src/api/schema.h validates) ----------

std::string uuid()
{
    return features::uuidSchema();
}

std::string nullableUuid()
{
    return R"({"anyOf":[)" + uuid() + R"(,{"type":"null"}]})";
}

std::string number(std::string_view description, std::string_view unit = "length")
{
    return R"({"type":"number","description":")" + std::string(description) + R"(","x-unit":")" + std::string(unit) +
           R"("})";
}

std::string bodies(std::string_view description)
{
    return R"({"type":"array","items":)" + uuid() + R"(,"description":")" + std::string(description) + R"("})";
}

std::string refs()
{
    return R"({"type":"array","items":)" + features::topoRefSchema() +
           R"(,"description":"Faces, edges or hole cylinders the operation machines; model.reference makes them"})";
}

// Gap B7: Operation::sketchGeometry.
std::string sketchRefs()
{
    return R"({"type":"array","description":"Sketch curves machined like picked edges: each a sketch and the ids of )"
           R"(its curve entities, in order","items":{"type":"object","additionalProperties":false,"required":[)"
           R"("sketch","entities"],"properties":{"sketch":)" +
           uuid() + R"(,"entities":{"type":"array","minItems":1,"items":)" + uuid() + "}}}}";
}

std::string stockSchema()
{
    return R"({"type":"object","required":["type"],"description":"Stock: a box grown from the part's bounding box )"
           R"(by offsets, a cylinder, a solid body, or the stock an earlier setup leaves","properties":{"type":)"
           R"({"enum":["box","cylinder","solid","fromSetup"]},"xNeg":)" +
           number("mm") + R"(,"xPos":)" + number("mm") + R"(,"yNeg":)" + number("mm") + R"(,"yPos":)" + number("mm") +
           R"(,"zNeg":)" + number("mm") + R"(,"zPos":)" + number("mm") + R"(,"diameter":)" + number("mm") +
           R"(,"length":)" + number("mm") + R"(,"endOffset":)" + number("mm") +
           R"(,"axis":{"enum":["x","y","z"]},"body":)" + uuid() + R"(,"setup":)" + uuid() + "}}";
}

std::string wcsSchema()
{
    return R"({"type":"object","additionalProperties":false,"description":"Work coordinate system","properties":{)"
           R"("origin":{"type":"object","required":["mode"],"properties":{"mode":{"enum":["stockCorner",)"
           R"("stockTopCenter","modelPoint"]},"corner":{"type":"integer","minimum":0,"maximum":7}}},)"
           R"("workOffset":{"type":"integer","minimum":1,"maximum":99,"description":"1 is G54"},)"
           R"("flipX":{"type":"boolean","description":"Reverses X (and Y): X follows the X edge's curve direction"},)"
           R"("flipZ":{"type":"boolean","description":"Reverses Z (into the material); X follows its rule for it"},)"
           R"("zFace":)" +
           features::topoRefSchema() + R"(,"xEdge":)" + features::topoRefSchema() + R"(,"originVertex":)" +
           features::topoRefSchema() + "}}";
}

std::string toolRefSchema()
{
    return R"({"type":"object","additionalProperties":false,"properties":{"tool":)" + uuid() + R"(,"holder":)" +
           nullableUuid() +
           R"(,"number":{"type":"integer","minimum":0},"lengthOffset":{"type":"integer","minimum":0},)"
           R"("diameterOffset":{"type":"integer","minimum":0},"stickOut":)" +
           number("Tool stick-out from the holder, mm") + "}}";
}

std::string cuttingSchema()
{
    return R"({"type":"object","additionalProperties":false,"properties":{"rpm":{"type":"number","exclusiveMinimum":0},)"
           R"("clockwise":{"type":"boolean"},"feedCut":{"type":"number","exclusiveMinimum":0,"description":"mm/min"},)"
           R"("feedPlunge":{"type":"number","exclusiveMinimum":0},"feedRamp":{"type":"number","exclusiveMinimum":0},)"
           R"("feedLeadIn":{"type":"number","exclusiveMinimum":0},"feedLeadOut":{"type":"number","exclusiveMinimum":0},)"
           R"("coolant":{"enum":["off","flood","mist","throughTool","air"]}}})";
}

std::string heightsSchema()
{
    return R"({"type":"object","additionalProperties":false,"properties":{"clearance":)" + number("mm") +
           R"(,"retract":)" + number("mm") + R"(,"feedPlane":)" + number("mm") + R"(,"top":)" + number("mm") +
           R"(,"bottom":)" + number("mm") + "}}";
}

std::string librarySchema()
{
    const std::string item = R"({"type":"array","items":{"type":"object","required":["id","name"]}})";
    return R"({"type":"object","additionalProperties":false,"description":"Library items to embed in the )"
           R"(document: a copy of every tool, holder, machine and material it uses","properties":{"tools":)" +
           item + R"(,"holders":)" + item + R"(,"machines":)" + item + R"(,"materials":)" + item + "}}";
}

// T-045: Operation::calculated (cam_json.h readCalculatedFeeds); null forgets it.
std::string calculatedFeedsSchema()
{
    const std::string nonNegative = R"({"type":"number","minimum":0})";
    const std::string optional = R"({"type":["number","null"],"exclusiveMinimum":0})";
    return R"({"type":["object","null"],"additionalProperties":false,"required":["tool"],"description":"What 'Use )"
           R"(calculated' (computeFeeds) last wrote into the cutting data; a record for the panel, not in the input )"
           R"(hash","properties":{"tool":)" +
           uuid() + R"(,"material":)" + nullableUuid() + R"(,"machine":)" + nullableUuid() +
           R"(,"opClass":{"type":"string"},"surfaceSpeed":)" + optional + R"(,"chipLoad":)" + optional + R"(,"rpm":)" +
           nonNegative + R"(,"feedCut":)" + nonNegative + R"(,"feedPlunge":)" + nonNegative + R"(,"feedRamp":)" +
           nonNegative + "}}";
}

// Gap 6: Setup::parts (cam_json.h readParts).
std::string partsSchema()
{
    return R"({"type":"object","additionalProperties":false,"description":"Copies of the part the setup's program runs )"
           R"(on: each at a work offset of its own, mode offsets, or on a grid from the first part, mode pattern",)"
           R"("properties":{"mode":{"enum":["offsets","pattern"]},"order":{"enum":["byPart","byTool"],)"
           R"("description":"byPart: the whole program on each part in turn; byTool: each tool on every part"},)"
           R"("copies":{"type":"array","items":{"type":"object","additionalProperties":false,"required":[)"
           R"("workOffset"],"properties":{"workOffset":{"type":"integer","minimum":1,"maximum":999,"description":)"
           R"("1 is G54"},"x":)" +
           number("Where this offset's zero is from the first part's along WCS X, for the view only (mm)") +
           R"(,"y":)" + number("The same along WCS Y (mm)") +
           R"(}}},"countX":{"type":"integer","minimum":1},"countY":{"type":"integer","minimum":1},"pitchX":)" +
           number("Distance between parts along WCS X (mm)") + R"(,"pitchY":)" +
           number("Distance between parts along WCS Y (mm)") + "}}";
}

// Gap row 2.10: Operation::pattern (cam_json.h readPattern); null takes it away.
std::string patternSchema()
{
    return R"({"type":["object","null"],"additionalProperties":false,"description":"Copies of the toolpath: on a )"
           R"(grid, mode linear, or round a centre, mode circular; the first is the toolpath as generated. Mode )"
           R"(mirror: a second toolpath the type generates on the geometry reflected in the plane across axis at at",)"
           R"("properties":{"mode":{"enum":["linear","circular","mirror"]},"axis":{"enum":["x","y"],)"
           R"("description":"mirror: the WCS coordinate the reflection changes"},"at":)" +
           number("mirror: where the plane crosses that axis in the WCS (mm)") +
           R"(,"countX":{"type":"integer","minimum":1},)"
           R"("countY":{"type":"integer","minimum":1},"pitchX":)" +
           number("Distance between copies along WCS X (mm)") + R"(,"pitchY":)" +
           number("Distance between copies along WCS Y (mm)") + R"(,"count":{"type":"integer","minimum":1},"angle":)" +
           number("Degrees between copies, counter-clockwise; 0 spreads them over a whole turn") + R"(,"centerX":)" +
           number("The centre's WCS X (mm)") + R"(,"centerY":)" + number("The centre's WCS Y (mm)") + "}}";
}

std::string setupProperties(bool withIndex)
{
    return R"("id":)" + uuid() + R"(,"name":{"type":"string","minLength":1},"partBodies":)" +
           bodies("The bodies this setup machines") + R"(,"fixtureBodies":)" +
           bodies("Vises, clamps and plates: collision bodies, never cut") + R"(,"stock":)" + stockSchema() +
           R"(,"wcs":)" + wcsSchema() + R"(,"machine":)" + nullableUuid() + R"(,"material":)" + nullableUuid() +
           R"(,"post":{"type":"string"},)" +
           R"("programNumber":{"type":"integer","minimum":0,"maximum":99999999},"programComment":{"type":"string"},)" +
           R"("library":)" + librarySchema() + R"(,"parts":)" + partsSchema() +
           (withIndex ? R"(,"index":{"type":"integer","minimum":0})" : "");
}

std::string operationProperties()
{
    return R"("id":)" + uuid() + R"(,"type":{"type":"string","pattern":"^[A-Za-z0-9_.-]{1,64}$"},)" +
           R"("name":{"type":"string","minLength":1},"tool":)" + toolRefSchema() + R"(,"cutting":)" + cuttingSchema() +
           R"(,"heights":)" + heightsSchema() + R"(,"geometry":)" + refs() + R"(,"sketchGeometry":)" + sketchRefs() +
           R"(,"params":{"type":"object","description":"Type-specific; the operation type's schema"},)" +
           R"("template":{"type":"string"},"library":)" + librarySchema() + R"(,"calculatedFeeds":)" +
           calculatedFeedsSchema() + R"(,"pattern":)" + patternSchema();
}

std::string head(std::string_view required, std::string_view properties, bool minTwo = false)
{
    return R"({"$schema":"https://json-schema.org/draft/2020-12/schema","type":"object","additionalProperties":false,)" +
           std::string(R"("required":[)") + std::string(required) + "]," + (minTwo ? R"("minProperties":2,)" : "") +
           R"("properties":{)" + std::string(properties) + "}}";
}

} // namespace

std::vector<std::unique_ptr<ICommandHandler>> makeCamCommandHandlers()
{
    std::vector<std::unique_ptr<ICommandHandler>> out;
    const std::string id = R"("id":)" + uuid();
    const std::string index = R"("index":{"type":"integer","minimum":0})";
    out.push_back(
        std::make_unique<CamCommand>(kSetupAdd, head(R"("id","name","partBodies")", setupProperties(true)), &setupAdd));
    out.push_back(std::make_unique<CamCommand>(kSetupEdit, head(R"("id")", setupProperties(false), true), &setupEdit));
    out.push_back(std::make_unique<CamCommand>(kSetupRemove, head(R"("id")", id), &setupRemove));
    out.push_back(
        std::make_unique<CamCommand>(kSetupReorder, head(R"("id","index")", id + "," + index), &setupReorder));
    out.push_back(std::make_unique<CamCommand>(
        kOpAdd,
        head(R"("id","setup","type","name","tool","cutting","heights")",
             operationProperties() + R"(,"setup":)" + uuid() + R"(,"suppressed":{"type":"boolean"},)" + index),
        &operationAdd));
    out.push_back(std::make_unique<CamCommand>(kOpEdit, head(R"("id")", operationProperties(), true), &operationEdit));
    out.push_back(std::make_unique<CamCommand>(kOpRemove, head(R"("id")", id), &operationRemove));
    out.push_back(std::make_unique<CamCommand>(
        kOpReorder, head(R"("id","index")", id + "," + index + R"(,"setup":)" + uuid()), &operationReorder));
    out.push_back(std::make_unique<CamCommand>(
        kOpSuppress, head(R"("id","suppressed")", id + R"(,"suppressed":{"type":"boolean"})"), &operationSuppress));
    // Gap B16: the toolpath edits of an operation, replaced whole.
    const std::string mm = R"({"type":"number","x-unit":"length"})";
    out.push_back(std::make_unique<CamCommand>(
        kOpTrim,
        head(R"("id","edits")",
             id +
                 R"(,"edits":{"type":"array","maxItems":1000,"description":"The toolpath edits, in order; [] clears )"
                 R"(them. pass: remove the pass through the WCS point x, y, z (mm); region: remove the cutting )"
                 R"(moves inside the polygon (WCS XY, mm), between zMin and zMax when given","items":{"type":)"
                 R"("object","required":["kind"],"properties":{"kind":{"enum":["pass","region"]},"x":)" +
                 mm + R"(,"y":)" + mm + R"(,"z":)" + mm +
                 R"(,"pass":{"type":"integer","minimum":0},"moves":{"type":"integer","minimum":0},"polygon":{)"
                 R"("type":"array","minItems":3,"maxItems":1000,"items":{"type":"array","minItems":2,"maxItems":2,)"
                 R"("items":{"type":"number"}}},"zMin":)" +
                 mm + R"(,"zMax":)" + mm + "}}}"),
        &operationTrim));
    // Gap 5: paste (and duplicate) of operations and setups, in their stored form.
    const std::string pasted =
        R"("operations":{"type":"array","minItems":1,"items":{"type":"object","required":["id","name","type","tool",)"
        R"("cutting","heights"]},"description":"Operations in the document's stored form, each with a new id"})";
    out.push_back(
        std::make_unique<CamCommand>(kOpPaste,
                                     head(R"("setup","operations")", R"("setup":)" + uuid() + "," + pasted + "," +
                                                                         index + R"(,"library":)" + librarySchema()),
                                     &operationPaste));
    out.push_back(std::make_unique<CamCommand>(
        kSetupPaste,
        head(R"("setup")",
             R"("setup":{"type":"object","required":["id","name","partBodies"],"description":"A setup in the )"
             R"(document's stored form, with a new id; 'operations' lists the new ids of the pasted operations"},)" +
                 pasted + "," + index + R"(,"library":)" + librarySchema()),
        &setupPaste));
    const std::string item = R"({"type":"array","items":{"type":"object","required":["id","name"]}})";
    out.push_back(std::make_unique<CamCommand>(
        kLibraryEmbed,
        R"({"$schema":"https://json-schema.org/draft/2020-12/schema","type":"object","additionalProperties":false,)"
        R"("minProperties":1,"properties":{"tools":)" +
            item + R"(,"holders":)" + item + R"(,"machines":)" + item + R"(,"materials":)" + item + "}}",
        &libraryEmbed));
    return out;
}

} // namespace commands
} // namespace ray::doc
