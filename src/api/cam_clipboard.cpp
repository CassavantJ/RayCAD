// Duplicate, copy and paste of CAM operations and setups (ray_api/cam_clipboard.h, gap 5).
#include <ray_api/cam_clipboard.h>

#include "../doc/commands/cam_json.h"

#include <ray/cam.h>
#include <ray/document.h>

#include <algorithm>
#include <cctype>
#include <utility>

namespace ray::api::cam_clipboard {
namespace {

namespace dj = doc::json;
namespace camjson = doc::camjson;

tl::unexpected<Error> invalid(std::string message)
{
    return tl::unexpected(Error{ErrorCode::InvalidArgument, std::move(message), {}});
}

// The library items `op` uses, from `cam`, into `clip`.
void addItems(Clip& clip, const cam::CamState& cam, const cam::Operation& op)
{
    if (const auto t = cam.tools.find(op.tool.tool); t != cam.tools.end()) {
        clip.library["tools"][t->first.value.toString()] = cam::embeddedJson(t->second);
    }
    if (const auto h = cam.holders.find(op.tool.holder); h != cam.holders.end()) {
        clip.library["holders"][h->first.value.toString()] = cam::embeddedJson(h->second);
    }
}

// The items of the clip that `target` does not embed yet, as the commands' "library" member; nullopt when none.
std::optional<dj::Value> libraryFor(const doc::DocState& target, const Clip& clip)
{
    const cam::CamState empty;
    const cam::CamState& cam = target.cam ? *target.cam : empty;
    const auto has = [&](const std::string& kind, const std::string& id) {
        const Uuid u = Uuid::fromString(id);
        if (kind == "tools") {
            return cam.tools.count(ToolId{u}) != 0;
        }
        if (kind == "holders") {
            return cam.holders.count(HolderId{u}) != 0;
        }
        if (kind == "machines") {
            return cam.machines.count(MachineId{u}) != 0;
        }
        return cam.materials.count(MaterialId{u}) != 0;
    };
    dj::Value::Object kinds;
    for (const auto& [kind, items] : clip.library) {
        dj::Value::Array list;
        for (const auto& [id, json] : items) {
            if (has(kind, id)) {
                continue; // the target's own copy stays (an updated one is not replaced by a paste)
            }
            if (auto parsed = dj::parse(json); parsed) {
                list.push_back(std::move(*parsed));
            }
        }
        if (!list.empty()) {
            kinds.push_back({kind, dj::Value::array(std::move(list))});
        }
    }
    if (kinds.empty()) {
        return std::nullopt;
    }
    return dj::Value::object(std::move(kinds));
}

Result<cam::Operation> readOp(const std::string& json)
{
    auto parsed = dj::parse(json);
    if (!parsed) {
        return tl::unexpected(parsed.error());
    }
    return camjson::readOperation(*parsed, camjson::Source{camjson::Source::Kind::Stored, "clipboard operation"});
}

std::set<std::string> operationNames(const doc::DocState& state)
{
    std::set<std::string> out;
    if (state.cam) {
        for (const auto& [id, op] : state.cam->operations) {
            out.insert(op.name);
        }
    }
    return out;
}

// The copies of the clip's operations: new ids, names unique in `taken` (which they are added to).
Result<std::vector<cam::Operation>> copiesOf(const Clip& clip, std::set<std::string>& taken,
                                             const std::function<Uuid()>& newId)
{
    std::vector<cam::Operation> out;
    for (const std::string& json : clip.operations) {
        auto op = readOp(json);
        if (!op) {
            return tl::unexpected(op.error());
        }
        op->id = OperationId{newId()};
        if (taken.count(op->name) != 0) { // a cut operation pasted back keeps its name
            op->name = copyName(op->name, taken);
        }
        taken.insert(op->name);
        out.push_back(std::move(*op));
    }
    return out;
}

} // namespace

std::string copyName(std::string_view name, const std::set<std::string>& taken)
{
    // "Pocket (2)" copies as "Pocket (3)": the number is counted on, not added again.
    std::string base(name);
    if (base.size() >= 4 && base.back() == ')') {
        const std::size_t open = base.rfind(" (");
        if (open != std::string::npos && open + 2 < base.size() - 1) {
            const std::string digits = base.substr(open + 2, base.size() - open - 3);
            if (!digits.empty() && digits.size() < 6 &&
                std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; })) {
                base = base.substr(0, open);
            }
        }
    }
    for (int n = 2;; ++n) {
        std::string candidate = base + " (" + std::to_string(n) + ")";
        if (taken.count(candidate) == 0) {
            return candidate;
        }
    }
}

Result<Clip> copyOperations(const doc::DocState& state, std::span<const OperationId> ids)
{
    if (ids.empty()) {
        return invalid("Select one or more operations to copy");
    }
    if (!state.cam) {
        return invalid("The document has no CAM setups");
    }
    const cam::CamState& cam = *state.cam;
    for (const OperationId& id : ids) {
        if (cam.operations.count(id) == 0) {
            return invalid("The operation " + id.value.toString() + " is not in the document");
        }
    }
    Clip clip;
    clip.kind = Clip::Kind::Operations;
    // In program order.
    for (const cam::Setup& s : cam.setups) {
        for (const OperationId& id : s.operations) {
            if (std::find(ids.begin(), ids.end(), id) == ids.end()) {
                continue;
            }
            const cam::Operation& op = cam.operations.at(id);
            clip.operations.push_back(dj::write(camjson::toJson(op)));
            clip.names.push_back(op.name);
            addItems(clip, cam, op);
        }
    }
    if (clip.operations.empty()) {
        return invalid("The operations selected are not listed by any setup");
    }
    return clip;
}

Result<Clip> copySetup(const doc::DocState& state, const SetupId& id)
{
    if (!state.cam) {
        return invalid("The document has no CAM setups");
    }
    const cam::CamState& cam = *state.cam;
    const auto s = std::find_if(cam.setups.begin(), cam.setups.end(), [&](const cam::Setup& x) { return x.id == id; });
    if (s == cam.setups.end()) {
        return invalid("The setup " + id.value.toString() + " is not in the document");
    }
    Clip clip;
    clip.kind = Clip::Kind::Setup;
    clip.setup = dj::write(camjson::toJson(*s));
    clip.setupName = s->name;
    for (const OperationId& op : s->operations) {
        const auto it = cam.operations.find(op);
        if (it == cam.operations.end()) {
            continue;
        }
        clip.operations.push_back(dj::write(camjson::toJson(it->second)));
        clip.names.push_back(it->second.name);
        addItems(clip, cam, it->second);
    }
    if (const auto m = cam.machines.find(s->machine); m != cam.machines.end()) {
        clip.library["machines"][m->first.value.toString()] = cam::embeddedJson(m->second);
    }
    if (const auto m = cam.materials.find(s->material); m != cam.materials.end()) {
        clip.library["materials"][m->first.value.toString()] = cam::embeddedJson(m->second);
    }
    return clip;
}

Result<Paste> pasteOperations(const doc::DocState& target, const Clip& clip, const SetupId& setup,
                              std::optional<std::size_t> index, const std::function<Uuid()>& newId)
{
    if (clip.operations.empty()) {
        return invalid("There are no operations to paste: copy one first");
    }
    if (!target.cam || std::none_of(target.cam->setups.begin(), target.cam->setups.end(),
                                    [&](const cam::Setup& s) { return s.id == setup; })) {
        return invalid("Select a setup to paste the operations into");
    }
    std::set<std::string> taken = operationNames(target);
    auto copies = copiesOf(clip, taken, newId);
    if (!copies) {
        return tl::unexpected(copies.error());
    }
    Paste out;
    out.command = "cam.operation.paste";
    dj::Value::Array ops;
    for (const cam::Operation& op : *copies) {
        ops.push_back(camjson::toJson(op));
        out.newIds.push_back(op.id.value.toString());
    }
    dj::Value::Object args{{"operations", dj::Value::array(std::move(ops))},
                           {"setup", dj::Value::string(setup.value.toString())}};
    if (index) {
        args.push_back({"index", dj::Value::number(static_cast<double>(*index))});
    }
    if (auto library = libraryFor(target, clip)) {
        args.push_back({"library", std::move(*library)});
    }
    out.argsJson = dj::write(dj::Value::object(std::move(args)));
    return out;
}

Result<Paste> pasteSetup(const doc::DocState& target, const Clip& clip, std::optional<std::size_t> index,
                         const std::function<Uuid()>& newId)
{
    if (clip.kind != Clip::Kind::Setup) {
        return invalid("There is no setup to paste: copy one first");
    }
    auto parsed = dj::parse(clip.setup);
    if (!parsed) {
        return tl::unexpected(parsed.error());
    }
    auto s = camjson::readSetup(*parsed, camjson::Source{camjson::Source::Kind::Stored, "clipboard setup"});
    if (!s) {
        return tl::unexpected(s.error());
    }
    std::set<std::string> setupNames;
    if (target.cam) {
        for (const cam::Setup& x : target.cam->setups) {
            setupNames.insert(x.name);
        }
    }
    std::set<std::string> taken = operationNames(target);
    auto copies = copiesOf(clip, taken, newId);
    if (!copies) {
        return tl::unexpected(copies.error());
    }
    s->id = SetupId{newId()};
    if (setupNames.count(s->name) != 0) {
        s->name = copyName(s->name, setupNames);
    }
    s->operations.clear();
    Paste out;
    out.command = "cam.setup.paste";
    out.newIds.push_back(s->id.value.toString());
    dj::Value::Array ops;
    for (const cam::Operation& op : *copies) {
        s->operations.push_back(op.id);
        ops.push_back(camjson::toJson(op));
        out.newIds.push_back(op.id.value.toString());
    }
    dj::Value::Object args{{"setup", camjson::toJson(*s)}};
    if (!ops.empty()) {
        args.push_back({"operations", dj::Value::array(std::move(ops))});
    }
    if (index) {
        args.push_back({"index", dj::Value::number(static_cast<double>(*index))});
    }
    if (auto library = libraryFor(target, clip)) {
        args.push_back({"library", std::move(*library)});
    }
    out.argsJson = dj::write(dj::Value::object(std::move(args)));
    return out;
}

} // namespace ray::api::cam_clipboard
