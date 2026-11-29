// The Part builder of bench_part.h: actions only, through the headless app.
#include "bench_part.h"

#include <catch2/catch_test_macros.hpp>

#include <charconv>
#include <cmath>
#include <cstdio>

namespace ray::bench {

std::string num(double v)
{
    if (v == 0) {
        return "0"; // never "-0"
    }
    char buf[64];
    const auto r = std::to_chars(buf, buf + sizeof buf, v);
    return std::string(buf, r.ptr);
}

std::string jsonString(const std::string& s)
{
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') {
            out += '\\';
        }
        out += c;
    }
    return out + "\"";
}

// ---------- Sketch ----------

std::string Sketch::point(double x, double y)
{
    const std::string id = part_->nextEntity();
    entities_.push_back(R"({"id":")" + id + R"(","type":"point","x":)" + num(x) + R"(,"y":)" + num(y) + "}");
    return id;
}

std::string Sketch::line(const std::string& a, const std::string& b)
{
    const std::string id = part_->nextEntity();
    entities_.push_back(R"({"id":")" + id + R"(","type":"line","a":")" + a + R"(","b":")" + b + R"("})");
    return id;
}

std::string Sketch::arc(const std::string& centre, const std::string& start, const std::string& end, bool ccw)
{
    const std::string id = part_->nextEntity();
    entities_.push_back(R"({"id":")" + id + R"(","type":"arc","center":")" + centre + R"(","start":")" + start +
                        R"(","end":")" + end + R"(","ccw":)" + (ccw ? "true" : "false") + "}");
    return id;
}

void Sketch::circle(double cx, double cy, double r)
{
    const std::string c = point(cx, cy);
    const std::string id = part_->nextEntity();
    entities_.push_back(R"({"id":")" + id + R"(","type":"circle","center":")" + c + R"(","radius":)" + num(r) + "}");
}

void Sketch::slot(double ax, double ay, double bx, double by, double width)
{
    const std::string a = point(ax, ay);
    const std::string b = point(bx, by);
    const std::string id = part_->nextEntity();
    entities_.push_back(R"({"id":")" + id + R"(","type":"slot","a":")" + a + R"(","b":")" + b + R"(","width":)" +
                        num(width) + "}");
}

void Sketch::rect(double x0, double y0, double x1, double y1)
{
    outline({{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}});
}

void Sketch::roundedRect(double x0, double y0, double x1, double y1, double r)
{
    outline({{x0 + r, y0},
             {x1 - r, y0, Vec2{x1 - r, y0 + r}},
             {x1, y0 + r},
             {x1, y1 - r, Vec2{x1 - r, y1 - r}},
             {x1 - r, y1},
             {x0 + r, y1, Vec2{x0 + r, y1 - r}},
             {x0, y1 - r},
             {x0, y0 + r, Vec2{x0 + r, y0 + r}}});
}

void Sketch::outline(const std::vector<Corner>& corners)
{
    std::vector<std::string> pts;
    for (const Corner& c : corners) {
        pts.push_back(point(c.x, c.y));
    }
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const std::string& a = pts[i];
        const std::string& b = pts[(i + 1) % pts.size()];
        if (corners[i].arc) {
            const std::string c = point(corners[i].arc->x, corners[i].arc->y);
            arc(c, a, b, corners[i].ccw);
        } else {
            line(a, b);
        }
    }
}

std::string Sketch::json() const
{
    std::string e;
    for (const std::string& x : entities_) {
        e += (e.empty() ? "" : ",") + x;
    }
    return R"({"schema":1,"entities":[)" + e + R"(],"constraints":[]})";
}

// ---------- Part ----------

Part::Part(api::HeadlessApp& app, int number, std::string name) : app_(&app), number_(number), name_(std::move(name)) {}

std::string Part::id(char kind, std::uint64_t n) const
{
    static const char* const hex = "0123456789abcdef";
    std::string tail(12, '0');
    for (int i = 11; i >= 0; --i) {
        tail[static_cast<std::size_t>(i)] = hex[n % 16];
        n /= 16;
    }
    return std::string(1, kind) + static_cast<char>('0' + number_) + "000000-0000-4000-8000-" + tail;
}

std::string Part::nextEntity()
{
    return id('e', ++entity_);
}

std::string Part::invoke(const std::string& action, const std::string& args)
{
    auto done = app_->wait(app_->actions().invoke(action, args, api::Caller::User), kWait);
    if (!done) {
        FAIL(name_ << ": " << action << " failed: " << done.error().message << "\n  arguments: " << args);
    }
    return done->resultJson;
}

api::OpenDocument& Part::document() const
{
    api::OpenDocument* od = app_->active();
    REQUIRE(od != nullptr);
    return *od;
}

std::string Part::sketch(const std::string& planeJson, const Sketch& s)
{
    const std::string f = id('f', ++feature_);
    invoke("feature.sketch.add",
           R"({"id":")" + f + R"(","props":{"plane":)" + planeJson + R"(,"sketch":)" + s.json() + "}}");
    return f;
}

std::string Part::datum(double zMm)
{
    const std::string f = id('f', ++feature_);
    invoke("feature.datum_plane.add",
           R"({"id":")" + f + R"(","props":{"base":{"principal":"xy"},"offset":)" + num(zMm) + "}}");
    return f;
}

std::string Part::extrude(const std::string& sketchId, std::optional<double> distanceMm, const std::string& operation,
                          bool reverse)
{
    const std::string f = id('f', ++feature_);
    std::string props =
        R"({"sketch":")" + sketchId + R"(","operation":")" + operation + R"(","target":")" + body() + "\"";
    props += distanceMm ? R"(,"distance":)" + num(*distanceMm) : std::string(R"(,"extent":"through_all")");
    if (reverse) {
        props += R"(,"direction":"reverse")";
    }
    props += "}";
    std::string extra;
    if (operation == "new") {
        extra = R"(,"bodyName":)" + jsonString(name_);
    }
    invoke("feature.extrude.add", R"({"id":")" + f + R"(","props":)" + props + extra + "}");
    return f;
}

std::string Part::hole(const std::string& propsJson)
{
    const std::string f = id('f', ++feature_);
    invoke("feature.hole.add", R"({"id":")" + f + R"(","props":)" + propsJson + "}");
    return f;
}

void Part::build()
{
    api::OpenDocument& od = document();
    REQUIRE(app_->waitForBuild(od, kWait));
    const auto b = od.document->build();
    REQUIRE(b != nullptr);
    for (const auto& r : b->reports) {
        INFO(name_ << ": " << r.message);
        REQUIRE(r.status == doc::FeatureStatus::Ok);
    }
}

const kernel::Shape& Part::shape() const
{
    const auto b = document().document->build();
    REQUIRE(b != nullptr);
    const auto it = b->bodies.find(BodyId{Uuid::fromString(body())});
    REQUIRE(it != b->bodies.end());
    return it->second.shape;
}

std::vector<std::uint32_t> Part::faces(const std::function<bool(const kernel::SurfaceInfo&)>& pred) const
{
    const kernel::Shape& s = shape();
    std::vector<std::uint32_t> out;
    for (std::uint32_t i = 0; i < s.count(kernel::SubKind::Face); ++i) {
        auto info = kernel::surfaceInfo(s, kernel::SubId{kernel::SubKind::Face, i});
        if (info && pred(*info)) {
            out.push_back(i);
        }
    }
    return out;
}

std::uint32_t Part::face(const std::function<bool(const kernel::SurfaceInfo&)>& pred, const char* what) const
{
    const auto found = faces(pred);
    INFO(name_ << ": " << what);
    REQUIRE(found.size() == 1);
    return found.front();
}

std::vector<std::uint32_t> Part::edges(const std::function<bool(const kernel::CurveInfo&)>& pred) const
{
    const kernel::Shape& s = shape();
    std::vector<std::uint32_t> out;
    for (std::uint32_t i = 0; i < s.count(kernel::SubKind::Edge); ++i) {
        auto info = kernel::curveInfo(s, kernel::SubId{kernel::SubKind::Edge, i});
        if (info && pred(*info)) {
            out.push_back(i);
        }
    }
    return out;
}

std::uint32_t Part::vertex(const std::function<bool(const Vec3&)>& pred, const char* what) const
{
    const kernel::Shape& s = shape();
    std::vector<std::uint32_t> out;
    for (std::uint32_t i = 0; i < s.count(kernel::SubKind::Vertex); ++i) {
        auto p = kernel::vertexPoint(s, kernel::SubId{kernel::SubKind::Vertex, i});
        if (p && pred(*p)) {
            out.push_back(i);
        }
    }
    INFO(name_ << ": " << what);
    REQUIRE(out.size() == 1);
    return out.front();
}

std::string Part::ref(kernel::SubKind kind, std::uint32_t index)
{
    const char* k = kind == kernel::SubKind::Face ? "face" : kind == kernel::SubKind::Edge ? "edge" : "vertex";
    const std::string r = invoke("model.reference", R"({"body":")" + body() + R"(","kind":")" + k + R"(","index":)" +
                                                        std::to_string(index) + "}");
    // {"ref": {...}}: the object after the key.
    const std::string key = "\"ref\":";
    const auto at = r.find(key);
    REQUIRE(at != std::string::npos);
    int depth = 0;
    std::size_t end = at + key.size();
    for (; end < r.size(); ++end) {
        if (r[end] == '{') {
            ++depth;
        } else if (r[end] == '}') {
            if (--depth == 0) {
                ++end;
                break;
            }
        }
    }
    return r.substr(at + key.size(), end - at - key.size());
}

std::string Part::refs(kernel::SubKind kind, const std::vector<std::uint32_t>& indices)
{
    std::string out;
    for (const std::uint32_t i : indices) {
        out += (out.empty() ? "" : ",") + ref(kind, i);
    }
    return out;
}

std::uint32_t Part::planeFace(Vec3 n, Vec3 c, double tol, const char* what) const
{
    return face(
        [&](const kernel::SurfaceInfo& s) {
            Vec3 normal = s.axis;
            if (s.reversed) {
                normal = Vec3{-normal.x, -normal.y, -normal.z};
            }
            return s.type == kernel::SurfaceType::Plane && std::abs(normal.x - n.x) < 1e-9 &&
                   std::abs(normal.y - n.y) < 1e-9 && std::abs(normal.z - n.z) < 1e-9 &&
                   std::abs(s.centroid.x - c.x) < tol && std::abs(s.centroid.y - c.y) < tol &&
                   std::abs(s.centroid.z - c.z) < 1e-3;
        },
        what);
}

std::vector<std::uint32_t> Part::cylindersAt(double x, double y) const
{
    return faces([&](const kernel::SurfaceInfo& s) {
        return s.type == kernel::SurfaceType::Cylinder && std::abs(s.origin.x - x) < 1e-3 &&
               std::abs(s.origin.y - y) < 1e-3;
    });
}

// ---------- Library ----------

const lib::Material& Part::material(const std::string& name) const
{
    static std::map<std::string, lib::Material> cache;
    if (const auto it = cache.find(name); it != cache.end()) {
        return it->second;
    }
    for (const lib::Material& m : app_->libraries()->materials()) {
        if (m.name == name) {
            return cache.emplace(name, m).first->second;
        }
    }
    FAIL("no material " << name << " in the shipped library");
    throw std::logic_error("unreachable");
}

const lib::MachineDef& Part::machine(const std::string& dialect) const
{
    static std::map<std::string, lib::MachineDef> cache;
    if (const auto it = cache.find(dialect); it != cache.end()) {
        return it->second;
    }
    for (const lib::MachineDef& m : app_->libraries()->machines()) {
        if (m.controlDialect == dialect) {
            return cache.emplace(dialect, m).first->second;
        }
    }
    FAIL("no machine for " << dialect << " in the shipped library");
    throw std::logic_error("unreachable");
}

const lib::Holder& Part::holder(const std::string& name) const
{
    static std::map<std::string, lib::Holder> cache;
    if (const auto it = cache.find(name); it != cache.end()) {
        return it->second;
    }
    for (const lib::Holder& h : app_->libraries()->holders()) {
        if (h.name == name) {
            return cache.emplace(name, h).first->second;
        }
    }
    FAIL("no holder " << name << " in the shipped library");
    throw std::logic_error("unreachable");
}

lib::Tool Part::shippedTool(const std::string& name) const
{
    for (const lib::Tool& t : app_->libraries()->tools()) {
        if (t.name == name) {
            return t;
        }
    }
    FAIL("no tool " << name << " in the shipped library");
    throw std::logic_error("unreachable");
}

void Part::useTool(int number, lib::Tool tool, const std::string& holderName, bool custom, const std::string& note)
{
    REQUIRE(tools_.count(number) == 0);
    ToolUse use;
    use.number = number;
    use.holder = holderName.empty() ? std::string() : holder(holderName).id.value.toString();
    use.custom = custom;
    use.note = note;
    use.tool = std::move(tool);
    tools_.emplace(number, std::move(use));
}

const ToolUse& Part::toolUse(int number) const
{
    const auto it = tools_.find(number);
    REQUIRE(it != tools_.end());
    return it->second;
}

void Part::embedLibrary(const std::vector<std::string>& machineDialects, const std::vector<std::string>& materials)
{
    std::string tools, holders, machines, mats;
    std::map<std::string, bool> holderDone, toolDone;
    for (const auto& [number, use] : tools_) {
        const std::string tid = use.tool.id.value.toString();
        if (!toolDone[tid]) {
            toolDone[tid] = true;
            tools += (tools.empty() ? "" : ",") + lib::toJson(use.tool);
        }
        if (!use.holder.empty() && !holderDone[use.holder]) {
            holderDone[use.holder] = true;
            for (const lib::Holder& h : app_->libraries()->holders()) {
                if (h.id.value.toString() == use.holder) {
                    holders += (holders.empty() ? "" : ",") + lib::toJson(h);
                }
            }
        }
    }
    for (const std::string& d : machineDialects) {
        machines += (machines.empty() ? "" : ",") + lib::toJson(machine(d));
    }
    for (const std::string& m : materials) {
        mats += (mats.empty() ? "" : ",") + lib::toJson(material(m));
    }
    invoke("cam.library.embed", R"({"tools":[)" + tools + R"(],"holders":[)" + holders + R"(],"machines":[)" +
                                    machines + R"(],"materials":[)" + mats + "]}");
}

// ---------- CAM ----------

std::string Part::setup(const std::string& name, const std::string& machineDialect, const std::string& materialName,
                        int programNumber, const std::string& comment, const std::string& stockJson,
                        const std::string& wcsJson)
{
    const std::string sid = id('a', ++setup_);
    const lib::MachineDef& m = machine(machineDialect);
    invoke("cam.setup.add", R"({"id":")" + sid + R"(","name":)" + jsonString(name) + R"(,"partBodies":[")" + body() +
                                R"("],"machine":")" + m.id.value.toString() + R"(","material":")" +
                                material(materialName).id.value.toString() + R"(","post":)" +
                                jsonString(m.defaultPost) + R"(,"programNumber":)" + std::to_string(programNumber) +
                                R"(,"programComment":)" + jsonString(comment) + R"(,"stock":)" + stockJson +
                                R"(,"wcs":)" + wcsJson + "}");
    setupCtx_[sid] = SetupCtx{machineDialect, materialName};
    SetupRecord rec;
    rec.id = sid;
    rec.name = name;
    rec.machineName = m.name;
    rec.post = m.defaultPost;
    rec.comment = comment;
    rec.programNumber = programNumber;
    const auto wo = wcsJson.find("\"workOffset\":");
    rec.workOffset = wo == std::string::npos ? 1 : std::atoi(wcsJson.c_str() + wo + 13);
    setups_.push_back(rec);
    return sid;
}

Part::Cutting Part::feeds(const std::string& setupId, const std::string& opName, int toolNumber,
                          const std::string& opType, const std::string& opClass, double aeMm, double apMm,
                          const std::string& why)
{
    const auto ctx = setupCtx_.find(setupId);
    REQUIRE(ctx != setupCtx_.end());
    const ToolUse& use = toolUse(toolNumber);
    const cam::FeedsInput in{
        use.tool, material(ctx->second.material), machine(ctx->second.machineDialect), aeMm, apMm, opType, opClass};
    auto r = cam::computeFeeds(in);
    if (!r) {
        FAIL(name_ << ": the feeds of " << opName << " (" << use.tool.name
                   << ") cannot be calculated: " << r.error().message);
    }
    FeedsRecord rec;
    rec.op = opName;
    rec.tool = use.tool.name;
    rec.toolNumber = toolNumber;
    rec.opClass = r->opClass;
    rec.aeMm = aeMm;
    rec.apMm = apMm;
    rec.why = why;
    rec.result = *r;
    feeds_.push_back(rec);
    Cutting c;
    c.rpm = r->rpm;
    c.feed = r->feedMmMin;
    c.plunge = r->feedMmMin * 0.5; // the operation panel's "Use calculated" (cam/templates.cpp)
    c.ramp = r->feedMmMin * 0.75;
    return c;
}

std::string Part::op(const std::string& setupId, const std::string& name, const std::string& type, int toolNumber,
                     const Cutting& cutting, const std::string& heightsJson, const std::string& geometryJson,
                     const std::string& paramsJson)
{
    const std::string oid = id('c', ++op_);
    const ToolUse& use = toolUse(toolNumber);
    const auto ctx = setupCtx_.find(setupId);
    REQUIRE(ctx != setupCtx_.end());
    std::string tool = R"({"tool":")" + use.tool.id.value.toString() + R"(","number":)" + std::to_string(toolNumber) +
                       R"(,"lengthOffset":)" + std::to_string(toolNumber) + R"(,"diameterOffset":)" +
                       std::to_string(toolNumber);
    if (!use.holder.empty()) {
        tool += R"(,"holder":")" + use.holder + "\"";
    }
    if (use.stickOut > 0) {
        tool += R"(,"stickOut":)" + num(use.stickOut);
    }
    tool += "}";
    const std::string cut = R"({"rpm":)" + num(cutting.rpm) + R"(,"feedCut":)" + num(cutting.feed) +
                            R"(,"feedPlunge":)" + num(cutting.plunge) + R"(,"feedRamp":)" + num(cutting.ramp) +
                            R"(,"feedLeadIn":)" + num(cutting.feed) + R"(,"feedLeadOut":)" + num(cutting.feed) +
                            R"(,"coolant":")" + cutting.coolant + R"(","clockwise":true})";
    std::string calculated;
    if (!feeds_.empty() && feeds_.back().op == name) {
        const FeedsRecord& f = feeds_.back();
        calculated = R"(,"calculatedFeeds":{"tool":")" + use.tool.id.value.toString() + R"(","material":")" +
                     material(ctx->second.material).id.value.toString() + R"(","machine":")" +
                     machine(ctx->second.machineDialect).id.value.toString() + R"(","opClass":)" +
                     jsonString(f.opClass) + R"(,"rpm":)" + num(cutting.rpm) + R"(,"feedCut":)" + num(cutting.feed) +
                     R"(,"feedPlunge":)" + num(cutting.plunge) + R"(,"feedRamp":)" + num(cutting.ramp) + "}";
    }
    invoke("cam.operation.add", R"({"id":")" + oid + R"(","setup":")" + setupId + R"(","type":")" + type +
                                    R"(","name":)" + jsonString(name) + R"(,"tool":)" + tool + R"(,"cutting":)" + cut +
                                    R"(,"heights":)" + heightsJson + R"(,"geometry":[)" + geometryJson +
                                    R"(],"params":)" + paramsJson + calculated + "}");
    ops_.push_back(OpRecord{oid, setupId, name, type, toolNumber});
    return oid;
}

} // namespace ray::bench
