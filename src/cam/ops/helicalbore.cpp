// The "helicalbore" operation type (helicalbore.h, feature gap 10): the plan, the moves and the IOperationType. Every
// rule is stated in helicalbore.h. Deterministic: integer nanometres, dmath for the one trigonometric call, holes from
// recognizeHoles (sorted) and orderHolesShortestPath.
#include "helicalbore.h"
#include "op_params.h"
#include "slot_common.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <limits>
#include <map>
#include <new>
#include <optional>
#include <set>
#include <string>
#include <utility>

namespace ray::cam::ops {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr Nm kMinRadiusNm = 10'000; // 0.01 mm
constexpr Nm kMinPitchNm = 10'000;  // 0.01 mm
constexpr std::int64_t kMaxTurns = 100'000;
constexpr double kHolderClearanceMm = 2.0;
constexpr Nm kRetreatNm = 500'000; // 0.5 mm: the radial move in before a retract without finishing

tl::unexpected<Error> invalid(std::string message)
{
    return tl::unexpected(Error{ErrorCode::InvalidArgument, std::move(message), {}});
}

// A length in mm for messages, to 1 um, trailing zeros dropped; no locale.
std::string mmText(double mm)
{
    if (!std::isfinite(mm) || std::abs(mm) > 1e12)
        return "?";
    const auto um = static_cast<std::int64_t>(std::nearbyint(mm * 1000.0));
    const bool negative = um < 0;
    const std::uint64_t a = negative ? static_cast<std::uint64_t>(-um) : static_cast<std::uint64_t>(um);
    std::string out = (negative ? "-" : "") + std::to_string(a / 1000);
    std::string frac = std::to_string(a % 1000);
    frac.insert(0, 3 - frac.size(), '0');
    while (!frac.empty() && frac.back() == '0')
        frac.pop_back();
    if (!frac.empty())
        out += "." + frac;
    return out == "-0" ? "0" : out;
}
std::string mmText(Nm nm)
{
    return mmText(toMm(nm));
}

// a * k / d rounded half to even (a, k >= 0, d > 0).
Nm fraction(Nm a, std::int64_t k, std::int64_t d)
{
    const std::int64_t num = a * k;
    std::int64_t q = num / d;
    const std::int64_t r = num % d;
    if (2 * r > d || (2 * r == d && (q % 2) != 0))
        ++q;
    return q;
}

std::int32_t feedOf(double mmPerMin, double fallback)
{
    const double f = mmPerMin > 0 ? mmPerMin : fallback;
    const double um = std::nearbyint(f * 1000.0);
    return static_cast<std::int32_t>(
        std::clamp(um, 1.0, static_cast<double>(std::numeric_limits<std::int32_t>::max())));
}

struct Params {
    bool counterbore = false;
    double diameter = 0;
    bool depthFromValue = false;
    double depth = 0, breakthrough = 0, pitch = 0, rampAngle = 0;
    bool climb = true;
    std::string compensation;
    bool finishPass = true;
    double finishAllowance = 0, finishPitch = 0, stockToLeave = 0;
    bool selectionOrder = false;
};

Result<Params> readParams(std::string_view json)
{
    static const std::shared_ptr<const OpSchema> schema = [] {
        auto loaded = OpSchema::load(embeddedOpSchema("helicalbore"));
        return loaded ? *loaded : std::shared_ptr<const OpSchema>();
    }();
    if (!schema)
        return tl::unexpected(Error{ErrorCode::Internal, "The helical boring parameter schema does not load", {}});
    auto p = schema->read(json);
    if (!p)
        return tl::unexpected(p.error());
    Params out;
    out.counterbore = p->text("target") == "counterbore";
    out.diameter = p->number("diameter");
    out.depthFromValue = p->text("depthFrom") == "value";
    out.depth = p->number("depth");
    out.breakthrough = p->number("breakthrough");
    out.pitch = p->number("pitch");
    out.rampAngle = p->number("rampAngle");
    out.climb = p->text("direction") == "climb";
    out.compensation = p->text("compensation");
    out.finishPass = p->flag("finishPass");
    out.finishAllowance = p->number("finishAllowance");
    out.finishPitch = p->number("finishPitch");
    out.stockToLeave = p->number("stockToLeave");
    out.selectionOrder = p->text("holeOrder") == "selection";
    return out;
}

struct Target {
    RecognizedHole hole;
    double diameter = 0; // mm
    Nm top = 0, bottom = 0;
};

class Planner {
public:
    Planner(const GenerateInput& in, JobContext& ctx) : in_(in), ctx_(ctx) {}

    Result<HelicalBorePlan> run()
    {
        auto params = readParams(in_.op.paramsJson);
        if (!params)
            return tl::unexpected(params.error());
        p_ = *params;
        const lib::Tool& t = in_.tool;
        if (t.type != lib::ToolType::FlatEndMill && t.type != lib::ToolType::BullEndMill)
            return invalid("Helical boring needs an end mill (flat or bull nose)");
        if (!(t.diameter > 0))
            return invalid("The tool has no diameter");
        if (!in_.op.cutting.clockwise)
            return invalid("The spindle is set to turn counter-clockwise (M4): an end mill does not cut that way");
        if (!(in_.op.cutting.spindleRpm > 0))
            return invalid("Set a spindle speed");
        if (!(in_.op.cutting.feedCut > 0))
            return invalid("Set a cutting feed");
        if (p_.compensation != "computer" && !p_.finishPass)
            return invalid("Cutter compensation in the control needs the finishing pass: its radial moves switch "
                           "G41/G42 on and off");
        if (auto st = findHoles(); !st)
            return tl::unexpected(st.error());
        return build();
    }

private:
    Status findHoles()
    {
        const ResolvedGeometry& g = in_.geom;
        if (g.selected.empty())
            return invalid("Pick the holes to bore: select a face of each hole");
        if (g.selectedShapeIndex.size() != g.selected.size())
            return tl::unexpected(
                Error{ErrorCode::Internal, "The selection and its part indices differ in length", {}});
        std::map<std::size_t, std::vector<RecognizedHole>> recognised;
        std::set<std::pair<std::size_t, std::size_t>> taken;
        for (std::size_t i = 0; i < g.selected.size(); ++i) {
            if (auto st = ctx_.cancel.check(); !st)
                return st;
            const int partIndex = g.selectedShapeIndex[i];
            if (partIndex < 0 || static_cast<std::size_t>(partIndex) >= g.partShapes.size())
                return tl::unexpected(Error{ErrorCode::Internal, "A selection lies on no part body", {}});
            const auto part = static_cast<std::size_t>(partIndex);
            const kernel::SubId sub = g.selected[i];
            if (sub.kind != kernel::SubKind::Face)
                return invalid("Selection " + std::to_string(i + 1) + " is not a face: pick a face of each hole");
            auto it = recognised.find(part);
            if (it == recognised.end()) {
                auto found = recognizeHoles(g.partShapes[part], g.wcsFromModel, ctx_, holeOptionsFor(g, part));
                if (!found)
                    return tl::unexpected(found.error());
                it = recognised.emplace(part, std::move(*found)).first;
            }
            std::optional<std::size_t> hit;
            for (std::size_t k = 0; k < it->second.size() && !hit; ++k) {
                const auto& faces = it->second[k].faces;
                if (std::binary_search(faces.begin(), faces.end(), sub))
                    hit = k;
            }
            if (!hit)
                return tl::unexpected(Error{ErrorCode::ToolpathFailed,
                                            "Selection " + std::to_string(i + 1) +
                                                " is not part of a hole that can be bored from this setup: a hole "
                                                "must run along the setup's Z and be open from above",
                                            {}});
            if (taken.insert({part, *hit}).second)
                holes_.push_back(it->second[*hit]);
        }
        if (!p_.selectionOrder && holes_.size() > 1) {
            std::vector<Vec2> xy;
            for (const RecognizedHole& h : holes_)
                xy.push_back(Vec2{toMm(h.x), toMm(h.y)});
            const std::vector<std::size_t> order = orderHolesShortestPath(xy, Vec2{0, 0});
            std::vector<RecognizedHole> ordered;
            for (const std::size_t k : order)
                ordered.push_back(std::move(holes_[k]));
            holes_ = std::move(ordered);
        }
        return {};
    }

    std::string where(const RecognizedHole& h) const { return "the hole at X" + mmText(h.x) + " Y" + mmText(h.y); }

    Result<Target> targetOf(const RecognizedHole& h)
    {
        Target t;
        t.hole = h;
        const HoleSegment& bore = h.segments[h.bore];
        if (p_.counterbore) {
            const HoleSegment* cb = nullptr;
            for (std::size_t k = 0; k < h.bore; ++k) {
                const HoleSegment& s = h.segments[k];
                if (!s.conical && s.diameter > bore.diameter + 1e-3) {
                    cb = &s;
                    break;
                }
            }
            if (cb == nullptr)
                return invalid(where(h) + " has no counterbore");
            t.diameter = cb->diameter;
            t.top = cb->zTop;
            t.bottom = cb->zBottom;
        } else {
            t.diameter = bore.diameter;
            t.top = bore.zTop;
            t.bottom = h.bottom == HoleBottom::Through ? h.zBottom - toNm(p_.breakthrough) : bore.zBottom;
        }
        if (p_.depthFromValue)
            t.bottom = h.zTop - toNm(p_.depth);
        if (p_.diameter > 0) {
            if (p_.diameter < t.diameter - 1e-3)
                warnings_.push_back("At " + where(h) + " the diameter given (" + mmText(p_.diameter) +
                                    " mm) is smaller than the model's (" + mmText(t.diameter) + " mm)");
            t.diameter = p_.diameter;
        }
        return t;
    }

    // The pitch of a helix at radius r, nm.
    Result<Nm> pitchAt(Nm r, double given) const
    {
        double p = given > 0 ? given : p_.pitch;
        if (!(p > 0))
            p = 2.0 * kPi * toMm(r) * dmath::tan(p_.rampAngle * kPi / 180.0);
        const Nm nm = toNm(p);
        if (nm < kMinPitchNm)
            return invalid("The helix's pitch would be " + mmText(p) +
                           " mm: give a pitch, a larger ramp angle or a smaller tool");
        return nm;
    }

    // A helix about (cx, cy) at radius r from z0 to z1 (either way), starting and ending at angle 0.
    Status helix(Nm cx, Nm cy, Nm r, Nm z0, Nm z1, Nm pitch, std::int32_t feed, std::uint8_t comp)
    {
        const Nm h = z0 > z1 ? z0 - z1 : z1 - z0;
        std::int64_t turns = h == 0 ? 1 : (h + pitch - 1) / pitch;
        if (turns > kMaxTurns)
            return invalid("The helix would turn more than " + std::to_string(kMaxTurns) + " times: raise the pitch");
        turns = std::max<std::int64_t>(turns, 1);
        const std::int64_t halves = 2 * turns;
        for (std::int64_t k = 1; k <= halves; ++k) {
            const Nm dz = fraction(h, k, halves);
            arc(cx, cy, r, k % 2 == 1, z0 > z1 ? z0 - dz : z0 + dz, feed, comp);
        }
        return {};
    }

    // A half turn ending at angle pi (half) or 0, at height z.
    void arc(Nm cx, Nm cy, Nm r, bool half, Nm z, std::int32_t feed, std::uint8_t comp)
    {
        Move m{};
        m.kind = p_.climb ? MoveKind::ArcCCW : MoveKind::ArcCW;
        m.role = MoveRole::Cut;
        m.plane = ArcPlane::XY;
        m.compensation = comp;
        m.feedMicronPerMin = feed;
        m.x = half ? cx - r : cx + r;
        m.y = cy;
        m.z = z;
        m.i = cx;
        m.j = cy;
        m.k = pos_.z;
        push(m);
    }

    void straight(MoveKind kind, MoveRole role, Nm x, Nm y, Nm z, std::int32_t feed = 0, std::uint8_t comp = 0)
    {
        Move m{};
        m.kind = kind;
        m.role = role;
        m.compensation = comp;
        m.feedMicronPerMin = kind == MoveKind::Rapid ? 0 : feed;
        m.x = x;
        m.y = y;
        m.z = z;
        if (x == pos_.x && y == pos_.y && z == pos_.z)
            return;
        push(m);
    }

    void push(const Move& m)
    {
        const double dx = static_cast<double>(m.x - pos_.x), dy = static_cast<double>(m.y - pos_.y),
                     dz = static_cast<double>(m.z - pos_.z);
        if (m.kind == MoveKind::Rapid) {
            rapidNm_ += dmath::sqrt(dx * dx + dy * dy + dz * dz);
        } else if (m.kind == MoveKind::Linear) {
            feedNm_ += dmath::sqrt(dx * dx + dy * dy + dz * dz);
        } else {
            const double r = dmath::hypot(static_cast<double>(pos_.x - m.i), static_cast<double>(pos_.y - m.j));
            feedNm_ += dmath::hypot(kPi * r, dz);
        }
        minZ_ = std::min(minZ_, m.z);
        path_.moves.push_back(m);
        pos_ = {m.x, m.y, m.z};
    }

    Result<HelicalBorePlan> build()
    {
        const lib::Tool& t = in_.tool;
        const Nm toolD = toNm(t.diameter);
        const CuttingData& c = in_.op.cutting;
        const std::int32_t cut = feedOf(c.feedCut, c.feedCut);
        const std::int32_t ramp = feedOf(c.feedRamp, c.feedCut);
        const std::int32_t leadIn = feedOf(c.feedLeadIn, c.feedCut);
        const std::int32_t leadOut = feedOf(c.feedLeadOut, c.feedCut);
        const Heights& hts = in_.op.heights;

        Nm highest = std::numeric_limits<Nm>::min();
        for (const RecognizedHole& h : holes_)
            highest = std::max(highest, h.zTop);
        const Nm clearance = highest + toNm(hts.clearance);
        // The tool travels between holes at the clearance height: above the stock, the parts and the fixtures.
        bool anyShape = false;
        for (const std::vector<kernel::Shape>* shapes : {&in_.geom.partShapes, &in_.geom.fixtureShapes})
            for (const kernel::Shape& s : *shapes)
                anyShape = anyShape || !s.isNull();
        if (std::isfinite(in_.geom.stockBounds.max.z) || anyShape) {
            const Nm safe = mill::highestNm(in_.geom);
            if (clearance < safe)
                return invalid("The clearance height ends at Z" + mmText(toMm(clearance)) +
                               ", below the top of the stock, the part or a fixture (Z" + mmText(toMm(safe)) +
                               "): raise it so the tool can travel between the holes");
        }
        if (hts.retract < hts.feedPlane)
            return invalid("The retract height must not be below the feed plane");

        const std::uint8_t compFlag = p_.compensation == "computer" ? 0 : (p_.climb ? 1 : 2);
        bool first = true;
        for (const RecognizedHole& h : holes_) {
            if (auto st = ctx_.cancel.check(); !st)
                return tl::unexpected(st.error());
            auto target = targetOf(h);
            if (!target)
                return tl::unexpected(target.error());
            const std::string at = where(h);
            const Nm wall = toNm(target->diameter / 2);
            if (toolD >= toNm(target->diameter))
                return invalid("The " + mmText(t.diameter) + " mm tool is not smaller than the " +
                               mmText(target->diameter) + " mm bore of " + at);
            const Nm rf = wall - toolD / 2 - toNm(p_.stockToLeave);
            const Nm rr = p_.finishPass ? rf - toNm(p_.finishAllowance) : rf;
            if (rr < kMinRadiusNm || rf < kMinRadiusNm)
                return invalid("At " + at +
                               " the tool centre's circle would be under 0.01 mm: use a smaller tool, "
                               "less stock to leave or a smaller finish allowance");
            if (rr > toolD / 2)
                warnings_.push_back("At " + at + " the tool does not reach the centre: a core of " +
                                    mmText(2 * rr - toolD) + " mm is left unless the hole was drilled first");
            const Nm feedPlane = h.zTop + toNm(hts.feedPlane);
            const Nm retract = h.zTop + toNm(hts.retract);
            if (target->bottom >= feedPlane)
                return invalid("At " + at + " the bottom is not below the feed plane");
            const Nm belowTop = h.zTop - target->bottom;
            if (t.fluteLength > 0 && belowTop > toNm(t.fluteLength))
                return invalid("At " + at + " the bore is " + mmText(belowTop) +
                               " mm deep, but the tool's flutes are " + mmText(t.fluteLength) + " mm long");
            const double stickOut = in_.op.tool.stickOut;
            if (stickOut > 0 && toNm(stickOut) < belowTop + toNm(kHolderClearanceMm))
                return invalid("At " + at + " the tool goes " + mmText(belowTop) + " mm deep, but it sticks out only " +
                               mmText(stickOut) + " mm");
            auto roughPitch = pitchAt(rr, 0);
            if (!roughPitch)
                return tl::unexpected(roughPitch.error());

            const Nm cx = h.x, cy = h.y;
            if (first) {
                path_.startX = cx + rr;
                path_.startY = cy;
                path_.startZ = clearance;
                pos_ = {cx + rr, cy, clearance};
                first = false;
            } else {
                straight(MoveKind::Rapid, MoveRole::Retract, pos_.x, pos_.y, clearance);
                straight(MoveKind::Rapid, MoveRole::Link, cx + rr, cy, clearance);
            }
            straight(MoveKind::Rapid, MoveRole::Approach, cx + rr, cy, retract);
            straight(MoveKind::Rapid, MoveRole::Approach, cx + rr, cy, feedPlane);
            if (auto st = helix(cx, cy, rr, feedPlane, target->bottom, *roughPitch, ramp, 0); !st)
                return tl::unexpected(st.error());
            arc(cx, cy, rr, true, target->bottom, cut, 0); // the flat circle at the bottom
            arc(cx, cy, rr, false, target->bottom, cut, 0);
            if (p_.finishPass) {
                const Nm rp = p_.compensation == "control" ? rf + toolD / 2 : rf; // the path the control offsets
                auto finishPitch = pitchAt(rf, p_.finishPitch);
                if (!finishPitch)
                    return tl::unexpected(finishPitch.error());
                straight(MoveKind::Linear, MoveRole::LeadIn, cx + rp, cy, target->bottom, leadIn, compFlag);
                arc(cx, cy, rp, true, target->bottom, cut, compFlag);
                arc(cx, cy, rp, false, target->bottom, cut, compFlag);
                if (auto st = helix(cx, cy, rp, target->bottom, feedPlane, *finishPitch, cut, compFlag); !st)
                    return tl::unexpected(st.error());
                straight(MoveKind::Linear, MoveRole::LeadOut, cx + rr, cy, feedPlane, leadOut, 0);
            } else {
                straight(MoveKind::Linear, MoveRole::LeadOut, cx + rr - std::min(kRetreatNm, rr), cy, target->bottom,
                         leadOut, 0);
            }
            straight(MoveKind::Rapid, MoveRole::Retract, pos_.x, pos_.y, clearance);
        }
        if (compFlag != 0)
            warnings_.push_back(p_.compensation == "control"
                                    ? "The finishing pass is programmed on the wall: the control offsets it by the "
                                      "full tool radius in its offset register (G41/G42)"
                                    : "The finishing pass uses G41/G42 for wear: the offset register holds only the "
                                      "wear");
        HelicalBorePlan plan;
        plan.path = std::move(path_);
        plan.path.stats.cutLengthMm = feedNm_ / kNmPerMm;
        plan.path.stats.rapidLengthMm = rapidNm_ / kNmPerMm;
        plan.path.stats.minZ = toMm(minZ_);
        plan.path.stats.maxZ = toMm(clearance);
        plan.path.warnings = std::move(warnings_);
        return plan;
    }

    struct Pos {
        Nm x = 0, y = 0, z = 0;
    };

    const GenerateInput& in_;
    JobContext& ctx_;
    Params p_;
    std::vector<RecognizedHole> holes_;
    std::vector<std::string> warnings_;
    Toolpath path_;
    Pos pos_;
    double feedNm_ = 0, rapidNm_ = 0;
    Nm minZ_ = std::numeric_limits<Nm>::max();
};

class HelicalBoreOperation final : public IOperationType {
public:
    std::string_view typeName() const override { return "helicalbore"; }
    std::string_view paramsSchemaJson() const override { return embeddedOpSchema("helicalbore"); }

    Status validate(const GenerateInput& in) const override
    {
        JobContext ctx;
        auto plan = planHelicalBore(in, ctx);
        if (!plan)
            return tl::unexpected(plan.error());
        return {};
    }

    Result<std::vector<std::string>> check(const GenerateInput& in) const override
    {
        JobContext ctx;
        auto plan = planHelicalBore(in, ctx);
        if (!plan)
            return tl::unexpected(plan.error());
        return std::move(plan->path.warnings);
    }

    Result<Toolpath> generate(const GenerateInput& in, JobContext& ctx) const override
    {
        auto plan = planHelicalBore(in, ctx);
        if (!plan)
            return tl::unexpected(plan.error());
        Toolpath path = std::move(plan->path);
        path.operation = in.op.id;
        ctx.progress.set(1.0);
        return path;
    }
};

} // namespace

Result<HelicalBorePlan> planHelicalBore(const GenerateInput& in, JobContext& ctx)
{
    try {
        return Planner(in, ctx).run();
    } catch (const std::bad_alloc&) {
        return tl::unexpected(Error{ErrorCode::Internal, "Out of memory while planning the helical bore", {}});
    }
}

std::unique_ptr<IOperationType> makeHelicalBoreOperationType()
{
    return std::make_unique<HelicalBoreOperation>();
}

} // namespace ray::cam::ops
