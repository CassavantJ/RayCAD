// Sorting a setup's operations by tool (ray_api/cam_sort.h, gap B6).
#include <ray_api/cam_sort.h>

#include "json.h"

#include <ray/cam.h>

#include <algorithm>
#include <cmath>
#include <set>

namespace ray::api::cam_sort {
namespace {

bool isHole(const std::string& type)
{
    return type == "drill" || type == "threadmill" || type == "helicalbore";
}

bool isWholePart(const cam::Operation& op)
{
    if (op.type == "face" || op.type == "adaptive3d" || op.type == "parallel3d" || op.type == "waterline3d" ||
        op.type == "scallop3d" || op.type == "pencil3d" || op.type == "flatarea3d")
        return true;
    // Gap B7: sketch curves are picks too (an operation on them works those curves, not the whole part).
    return op.geometry.empty() && op.sketchGeometry.empty() && !isHole(op.type);
}

bool isRoughing(const std::string& type)
{
    return type == "adaptive2d" || type == "pocket2d" || type == "slot";
}

bool restFromPrevious(const cam::Operation& op)
{
    auto params = json::parse(op.paramsJson);
    return params && params->isObject() && params->stringOr("restMachining", "off") == "previous";
}

// Whether a (before b in the setup) must stay before b.
bool keep(const cam::Operation& a, const cam::Operation& b, const std::set<std::string>& refsA,
          const std::set<std::string>& refsB, bool restA, bool restB)
{
    if (a.tool.toolNumber == b.tool.toolNumber)
        return true;
    if (isWholePart(a) || isWholePart(b))
        return true;
    if (isHole(a.type) && isHole(b.type))
        return true;
    if (restA || restB)
        return true;
    if (isRoughing(a.type) && !isRoughing(b.type))
        return true;
    if (b.type == "chamfer2d")
        return true;
    for (const std::string& r : refsA) {
        if (refsB.count(r) != 0)
            return true;
    }
    return false;
}

int changesOf(const std::vector<const cam::Operation*>& ops)
{
    int changes = 0;
    std::optional<int> loaded;
    for (const cam::Operation* op : ops) {
        if (op->suppressed)
            continue;
        if (!loaded || *loaded != op->tool.toolNumber)
            ++changes;
        loaded = op->tool.toolNumber;
    }
    return changes;
}

const cam::Setup* findSetup(const cam::CamState& cam, const SetupId& id)
{
    for (const cam::Setup& s : cam.setups) {
        if (s.id == id)
            return &s;
    }
    return nullptr;
}

} // namespace

Result<Sorted> sortByTool(const cam::CamState& cam, const SetupId& setupId)
{
    const cam::Setup* setup = findSetup(cam, setupId);
    if (setup == nullptr)
        return tl::unexpected(Error{ErrorCode::NotFound, "The document has no such setup", {}});
    std::vector<const cam::Operation*> ops;
    for (const OperationId& id : setup->operations) {
        const auto it = cam.operations.find(id);
        if (it != cam.operations.end())
            ops.push_back(&it->second);
    }
    const std::size_t n = ops.size();
    std::vector<std::set<std::string>> refs(n);
    std::vector<bool> rest(n);
    for (std::size_t i = 0; i < n; ++i) {
        for (const naming::TopoRef& r : ops[i]->geometry)
            refs[i].insert(naming::toJson(r));
        // Gap B7: the sketch curves and points it machines, each a reference of its own.
        for (const cam::SketchChainRef& r : ops[i]->sketchGeometry) {
            for (const Uuid& e : r.entities)
                refs[i].insert("sketch:" + r.sketch.value.toString() + ":" + e.toString());
        }
        rest[i] = restFromPrevious(*ops[i]);
    }
    // before[j]: the operations that must come before j.
    std::vector<std::vector<std::size_t>> before(n);
    for (std::size_t j = 0; j < n; ++j) {
        for (std::size_t i = 0; i < j; ++i) {
            if (keep(*ops[i], *ops[j], refs[i], refs[j], rest[i], rest[j]))
                before[j].push_back(i);
        }
    }
    std::vector<bool> placed(n, false);
    std::vector<const cam::Operation*> sorted;
    std::optional<int> loaded;
    for (std::size_t step = 0; step < n; ++step) {
        std::optional<std::size_t> pick, first;
        for (std::size_t j = 0; j < n; ++j) {
            if (placed[j])
                continue;
            const bool free = std::all_of(before[j].begin(), before[j].end(), [&](std::size_t i) { return placed[i]; });
            if (!free)
                continue;
            if (!first)
                first = j;
            if (!pick && loaded && ops[j]->tool.toolNumber == *loaded)
                pick = j;
        }
        const std::size_t j = pick ? *pick : *first; // the earliest is always free (it has nothing before it left)
        placed[j] = true;
        sorted.push_back(ops[j]);
        if (!ops[j]->suppressed)
            loaded = ops[j]->tool.toolNumber;
    }
    Sorted out;
    for (const cam::Operation* op : sorted)
        out.order.push_back(op->id);
    out.changesBefore = changesOf(ops);
    out.changesAfter = changesOf(sorted);
    if (out.changesAfter >= out.changesBefore) {
        // Nothing to gain: the setup's own order.
        out.order.clear();
        for (const cam::Operation* op : ops)
            out.order.push_back(op->id);
        out.changesAfter = out.changesBefore;
    }
    return out;
}

std::string reorderBatchJson(const std::vector<OperationId>& order)
{
    json::Array commands;
    for (std::size_t k = 0; k < order.size(); ++k) {
        json::Value args = json::Value::object();
        args.set("id", json::Value::string(order[k].value.toString()));
        args.set("index", json::Value::integer(static_cast<std::int64_t>(k)));
        json::Value c = json::Value::object();
        c.set("name", json::Value::string("cam.operation.reorder"));
        c.set("args", std::move(args));
        commands.push_back(std::move(c));
    }
    json::Value root = json::Value::object();
    root.set("commands", json::Value::array(std::move(commands)));
    return json::write(root);
}

std::optional<std::string> toolChangeAdvice(const cam::CamState& cam, const SetupId& setupId)
{
    auto sorted = sortByTool(cam, setupId);
    if (!sorted || !sorted->changed())
        return std::nullopt;
    const cam::Setup* setup = findSetup(cam, setupId);
    const auto m = cam.machines.find(setup->machine);
    const bool known = m != cam.machines.end() && m->second.item.toolChangeSec > 0;
    const double each = known ? m->second.item.toolChangeSec : cam::kCycleTimeDefaultToolChangeSec;
    const std::size_t parts = cam::partInstances(*setup).size();
    const int times =
        parts > 1 && setup->parts.order == cam::PartInstances::Order::ByPart ? static_cast<int>(parts) : 1;
    const int saved = (sorted->changesBefore - sorted->changesAfter) * times;
    const long long total = std::llround(saved * each);
    const auto two = [](long long v) {
        return (v < 10 ? "0" : "") + std::to_string(v);
    };
    const std::string hms = std::to_string(total / 3600) + ":" + two((total / 60) % 60) + ":" + two(total % 60);
    std::string eachText = std::to_string(std::llround(each)) + " s";
    return "Sorting by tool would save " + std::to_string(saved) + " tool change" + (saved == 1 ? "" : "s") +
           ", about " + hms + " (each " + eachText +
           (known ? ": the machine's tool change time)" : ": the estimate's default; the machine gives none)");
}

} // namespace ray::api::cam_sort
