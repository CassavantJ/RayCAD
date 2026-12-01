// The benchmark parts of PLAN.md section 12.3 (task T-104), modelled and programmed through the application's own
// actions in a headless app, exactly as the desktop's tools would: file.new, the feature.* and sketch actions, the
// cam.library.embed, cam.setup.add and cam.operation.add commands, model.reference for every geometry pick. Nothing
// here builds geometry or toolpaths itself: a Part only sends actions and reads the built model to find which face or
// edge to pick.
//
// Feeds and speeds come from the application's calculator (cam::computeFeeds) with the shipped tools' presets for the
// setup's material and machine, written into each operation as the operation panel's "Use calculated" writes them
// (plunge half and ramp three quarters of the cutting feed; cam/templates.cpp says the same rule). Every call is kept
// with the reason for its width and depth of cut, for the program summary (program.md) and docs/proving.
#pragma once

#include <ray/api.h>
#include <ray/cam.h>
#include <ray/kernel.h>
#include <ray/libraries.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ray::bench {

inline constexpr double kIn = 25.4;
constexpr double in(double inches)
{
    return inches * kIn;
}
// Shorter than the CTest timeout of the benchmark entries (300 s), so that a wait that never ends names itself.
inline constexpr std::chrono::milliseconds kWait = std::chrono::seconds(240);

// A number as JSON with enough digits to round-trip.
std::string num(double v);
std::string jsonString(const std::string& s);

// ---------- Sketches ----------
class Part;
class Sketch {
public:
    explicit Sketch(Part& part) : part_(&part) {}
    std::string point(double x, double y);
    std::string line(const std::string& a, const std::string& b);
    std::string arc(const std::string& centre, const std::string& start, const std::string& end, bool ccw);
    void circle(double cx, double cy, double r);
    void slot(double ax, double ay, double bx, double by, double width);
    void rect(double x0, double y0, double x1, double y1);
    // A rectangle with every corner rounded to r (r > 0), counter-clockwise.
    void roundedRect(double x0, double y0, double x1, double y1, double r);
    // A closed outline: corners in order; a corner with `arc` set is joined to the next one by an arc about that
    // centre (ccw as given), otherwise by a line.
    struct Corner {
        double x, y;
        std::optional<Vec2> arc = std::nullopt;
        bool ccw = true;
    };
    void outline(const std::vector<Corner>& corners);
    std::string json() const;

private:
    Part* part_;
    std::vector<std::string> entities_;
};

// ---------- What a part records for its summary ----------
struct FeedsRecord {
    std::string op;   // the operation's name
    std::string tool; // the tool's name
    int toolNumber = 0;
    std::string opClass; // the preset used
    double aeMm = 0, apMm = 0;
    std::string why; // why that width and depth of cut (machinist judgment, unreviewed)
    cam::FeedsResult result;
};

struct ToolUse {
    lib::Tool tool;
    int number = 0;
    std::string holder;  // holder id, "" for none
    bool custom = false; // not in the shipped library: defined in this document
    std::string note;    // why a custom tool, where its presets come from
    double stickOut = 0; // mm from the holder's gauge line; 0: the command's default (shoulder, else flute length)
};

struct OpRecord {
    std::string id, setup, name, type;
    int toolNumber = 0;
};

struct SetupRecord {
    std::string id, name, machineName, post, comment;
    int programNumber = 0;
    int workOffset = 1;
};

// ---------- One part, built through actions ----------
class Part {
public:
    // `number` 1..3 (BP1..BP3) makes the ids of this part's objects distinct from the other parts'.
    Part(api::HeadlessApp& app, int number, std::string name);

    api::HeadlessApp& app() { return *app_; }
    const std::string& name() const { return name_; }
    int number() const { return number_; }
    // A fixed id: kind (a hex letter), the part's number, then n.
    std::string id(char kind, std::uint64_t n) const;
    std::string nextEntity();

    // Invokes an action as the user would (Caller::User), or fails the test naming it.
    std::string invoke(const std::string& action, const std::string& args);

    // ---- Model (each returns the new feature's id) ----
    std::string body() const { return id('b', 1); }
    std::string sketch(const std::string& planeJson, const Sketch& s);
    std::string sketchOnXY(const Sketch& s) { return sketch(R"({"principal":"xy"})", s); }
    std::string sketchOn(const std::string& datum, const Sketch& s)
    {
        return sketch(R"({"datum":")" + datum + "\"}", s);
    }
    std::string datum(double zMm);
    // operation "new" or "cut"; distance in mm, or nullopt for through all; reverse: against the sketch normal.
    std::string extrude(const std::string& sketchId, std::optional<double> distanceMm, const std::string& operation,
                        bool reverse);
    std::string hole(const std::string& propsJson);
    // Waits for the rebuild; every feature must build.
    void build();
    const kernel::Shape& shape() const;

    // ---- Picking geometry on the built body (the indices of the latest build) ----
    std::uint32_t face(const std::function<bool(const kernel::SurfaceInfo&)>& pred, const char* what) const;
    std::vector<std::uint32_t> faces(const std::function<bool(const kernel::SurfaceInfo&)>& pred) const;
    std::vector<std::uint32_t> edges(const std::function<bool(const kernel::CurveInfo&)>& pred) const;
    std::uint32_t vertex(const std::function<bool(const Vec3&)>& pred, const char* what) const;
    // model.reference of an element of the body, as JSON.
    std::string ref(kernel::SubKind kind, std::uint32_t index);
    std::string faceRef(std::uint32_t index) { return ref(kernel::SubKind::Face, index); }
    std::string refs(kernel::SubKind kind, const std::vector<std::uint32_t>& indices);
    // Conveniences on the body: the planar face with outward normal n whose centroid is within tol of c in X and Y
    // and within 1 um in Z.
    std::uint32_t planeFace(Vec3 n, Vec3 c, double tol, const char* what) const;
    // The cylindrical faces whose axis passes through (x, y) (within 1 um).
    std::vector<std::uint32_t> cylindersAt(double x, double y) const;

    // ---- Library ----
    const lib::Material& material(const std::string& name) const;
    const lib::MachineDef& machine(const std::string& dialect) const;
    const lib::Holder& holder(const std::string& name) const;
    lib::Tool shippedTool(const std::string& name) const;
    // A tool used by this part's programs with its tool number and holder (by name; "" for none).
    void useTool(int number, lib::Tool tool, const std::string& holderName, bool custom = false,
                 const std::string& note = {});
    void useShippedTool(int number, const std::string& toolName, const std::string& holderName)
    {
        useTool(number, shippedTool(toolName), holderName);
    }
    const ToolUse& toolUse(int number) const;
    void setStickOut(int number, double mm) { tools_.at(number).stickOut = mm; }
    // Embeds every tool and holder given to useTool, and the machine and material, in one command.
    void embedLibrary(const std::vector<std::string>& machineDialects, const std::vector<std::string>& materials);

    // ---- CAM ----
    // cam.setup.add; returns the setup id. stockJson / wcsJson as cam_json.h reads them.
    std::string setup(const std::string& name, const std::string& machineDialect, const std::string& materialName,
                      int programNumber, const std::string& comment, const std::string& stockJson,
                      const std::string& wcsJson);
    // The setup's material and machine, for feeds.
    struct Cutting {
        double rpm = 0, feed = 0, plunge = 0, ramp = 0;
        std::string coolant = "flood";
    };
    // cam::computeFeeds of the tool for the setup's material and machine, recorded under `opName`.
    Cutting feeds(const std::string& setupId, const std::string& opName, int toolNumber, const std::string& opType,
                  const std::string& opClass, double aeMm, double apMm, const std::string& why);
    // cam.operation.add; returns the operation id.
    std::string op(const std::string& setupId, const std::string& name, const std::string& type, int toolNumber,
                   const Cutting& cutting, const std::string& heightsJson, const std::string& geometryJson,
                   const std::string& paramsJson);

    const std::vector<OpRecord>& ops() const { return ops_; }
    const std::vector<SetupRecord>& setups() const { return setups_; }
    const std::vector<FeedsRecord>& feedsRecords() const { return feeds_; }
    const std::map<int, ToolUse>& tools() const { return tools_; }
    // Notes of the part's modelling and programming choices, for the summary.
    void note(const std::string& text) { notes_.push_back(text); }
    const std::vector<std::string>& notes() const { return notes_; }

    api::OpenDocument& document() const;

private:
    struct SetupCtx {
        std::string machineDialect, material;
    };
    api::HeadlessApp* app_;
    int number_;
    std::string name_;
    std::uint64_t entity_ = 0, feature_ = 0, setup_ = 0, op_ = 0;
    std::map<int, ToolUse> tools_;
    std::map<std::string, SetupCtx> setupCtx_;
    std::vector<OpRecord> ops_;
    std::vector<SetupRecord> setups_;
    std::vector<FeedsRecord> feeds_;
    std::vector<std::string> notes_;
};

// The three parts (tests/benchmarks/parts/BPn/bpN.cpp).
void buildBp1(Part& part);
void buildBp2(Part& part);
void buildBp3(Part& part);
// The posted-program sweep's part (SW/sweep.cpp): every operation type on one small block, four setups.
void buildSweep(Part& part);
// One back bore (G87) in a 20 mm hole: the quick check of the posted-program comparison of a shifted cycle.
void buildBackBore(Part& part);

} // namespace ray::bench
