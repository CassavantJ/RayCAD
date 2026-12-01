// Several parts per setup (ray_api/cam_parts.h, gap 6).
#include <ray_api/cam_parts.h>

#include <ray/cam.h>

#include <map>
#include <utility>

namespace ray::api::cam_parts {

std::vector<Laid> layout(const cam::Setup& setup, std::span<const std::shared_ptr<const cam::Toolpath>> toolpaths,
                         std::span<const int> toolNumbers, bool display)
{
    const std::vector<cam::PartInstance> parts = cam::partInstances(setup);
    std::vector<int> numbers(toolpaths.size(), 0);
    for (std::size_t i = 0; i < numbers.size() && i < toolNumbers.size(); ++i) {
        numbers[i] = toolNumbers[i];
    }
    std::vector<Laid> out;
    // One moved copy per (toolpath, part), shared by every place it is laid.
    std::map<std::pair<std::size_t, std::size_t>, std::shared_ptr<const cam::Toolpath>> moved;
    for (const auto& [op, part] : cam::programOrder(setup.parts.order, numbers, parts.size())) {
        Laid l;
        l.op = op;
        l.part = part;
        l.workOffset = parts[part].workOffset;
        l.toolpath = toolpaths[op];
        const cam::PartInstance& p = parts[part];
        if (l.toolpath && (p.translated || display) && (p.dx != 0 || p.dy != 0)) {
            auto& copy = moved[{op, part}];
            if (!copy) {
                copy = std::make_shared<const cam::Toolpath>(cam::translatedToolpath(*l.toolpath, p.dx, p.dy));
            }
            l.toolpath = copy;
        }
        out.push_back(std::move(l));
    }
    return out;
}

std::size_t partCount(const cam::Setup& setup)
{
    return cam::partInstances(setup).size();
}

std::string partSuffix(const cam::Setup& setup, std::size_t part)
{
    const std::size_t n = partCount(setup);
    if (n <= 1) {
        return {};
    }
    return " - part " + std::to_string(part + 1) + " of " + std::to_string(n);
}

namespace {
void add(cam::CycleTimePart& to, const cam::CycleTimePart& p)
{
    to.cutSec += p.cutSec;
    to.rapidSec += p.rapidSec;
    to.toolChangeSec += p.toolChangeSec;
    to.totalSec += p.totalSec;
    to.dwellSec += p.dwellSec;
    to.cutMm += p.cutMm;
    to.rapidMm += p.rapidMm;
}
} // namespace

cam::CycleTime foldCycleTime(const cam::CycleTime& time, std::span<const Laid> laid, std::size_t operations)
{
    cam::CycleTime out = time;
    out.operations.assign(operations, cam::CycleTimePart{});
    for (std::size_t i = 0; i < laid.size() && i < time.operations.size(); ++i) {
        if (laid[i].op < operations) {
            add(out.operations[laid[i].op], time.operations[i]);
        }
    }
    return out;
}

bool sameParts(const cam::PartInstances& a, const cam::PartInstances& b)
{
    if (a.single() && b.single()) {
        return true;
    }
    if (a.mode != b.mode || a.order != b.order || a.countX != b.countX || a.countY != b.countY ||
        a.pitchX != b.pitchX || a.pitchY != b.pitchY || a.copies.size() != b.copies.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.copies.size(); ++i) {
        if (a.copies[i].workOffset != b.copies[i].workOffset || a.copies[i].x != b.copies[i].x ||
            a.copies[i].y != b.copies[i].y) {
            return false;
        }
    }
    return true;
}

} // namespace ray::api::cam_parts
