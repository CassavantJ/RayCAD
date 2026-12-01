// RayCAD interface contract: post-processing
// Module: src/post   Depends on: core, cam, lib, QuickJS-NG (private)
// Status: PLAN DRAFT. The script-side API is docs/interfaces/post_api.d.ts.
//
// A post is ONE plain-text JavaScript file. It is a pure function of (program, machine, properties):
// the host gives it no clock, no random numbers, no file system and no locale. The host stamps the
// date into the header only if the `includeDate` property is on (off in golden tests).
// All number formatting is done by host functions so output is identical on every platform.
// M3 closeout: PostInfo::verifiedOn added (definePost's optional `verifiedOn`, post_api.d.ts), so the post dialog can
// say whether a shipped post has been run on a real control. Additive; nothing else changed.
// T-076: SetupSheetInput's optional members and renderSetupSheetsHtml (the setup sheet section below). Additive.
// Gap 6 (several parts per setup): PostSection::workOffset, part and partCount, defaulted (a job of one part is posted
// exactly as before). Additive.
// Gap B6: SetupSheetInput::notes (defaulted, empty: a sheet as before). Additive.
#pragma once
#include "core.h"
#include "cam.h"
#include "libraries.h"
#include <map>
#include <span>

namespace ray::post {

struct PostProperty {
    std::string key, title, description, group;
    enum class Type { Bool, Int, Number, Enum, String } type;
    std::string defaultValue;
    std::vector<std::string> enumValues;
};
struct PostInfo {
    std::string id;                 // file stem
    std::string title, vendor, dialect, fileExtension;   // ".nc", ".eia", ".tap"
    int apiVersion;                 // host refuses scripts needing a newer API
    std::vector<PostProperty> properties;
    struct Caps { bool arcsIJK, arcsR, helical, cannedCycles, rigidTap, cutterComp, toolLengthProbe; int maxArcDeg; } caps;
    // The real controls a program from this post has been run on, one entry each (control model and software
    // version), as recorded in docs/post_review. Empty: not proven on any machine (the default).
    std::vector<std::string> verifiedOn;
};

struct PostSection {                // one operation as the post sees it
    const cam::Operation* op;
    const cam::Toolpath* toolpath;
    const lib::Tool* tool;
    const lib::Holder* holder;
    // Gap 6 (several parts per setup, cam.h Setup::parts): the work offset this section runs at (0: the setup's,
    // Wcs::workOffset), and which part of how many it machines (0, 0: the setup has one part). The toolpath is the one
    // for that part (moved there for a pattern of parts).
    int workOffset = 0;
    int part = 0, partCount = 0;
};
struct PostJob {
    const cam::Setup* setup;
    std::vector<PostSection> sections;
    const lib::MachineDef* machine;
    UnitSystem outputUnits;
    std::map<std::string, std::string> properties;    // user overrides; unset keys take defaults
    std::string documentName, userName;
    std::optional<std::string> fixedDate;             // ISO date; tests leave empty
};

// line: 0-based index into text. moveIndex: into that section's Toolpath::moves (an arc split in pieces or an expanded
// cycle maps every line to its one IR move). Lines of onSectionStart map to the section's first move, of onSectionEnd
// to its last; program start and end lines have no entry. One entry per mapped line, in line order (T-039).
struct GcodeLineMap { std::uint32_t line; std::uint32_t sectionIndex; std::uint32_t moveIndex; };
struct PostOutput {
    std::string text;                        // line endings per property (CRLF default)
    std::vector<GcodeLineMap> lineMap;       // G-code line -> move; drives timeline "jump to line" and highlighting
    std::vector<std::string> warnings;
    Hash256 hash() const;
};

class IPostEngine {
public:
    virtual ~IPostEngine() = default;
    virtual Result<PostInfo> inspect(const std::string& scriptPath) = 0;        // runs only the declaration block
    // Refuses (ErrorCode::PostFailed) if any section's toolpath is missing, or if the caller flags it stale.
    // Sandbox and limits (spike S8, spikes/s8-quickjs/REPORT.md):
    //  - Scripts are compiled in a second throwaway context and moved across as bytecode; the script context
    //    has no Eval intrinsic, no Date, no Math.random, no module loader, no I/O. Promise exists but jobs are
    //    never run; a handler returning a promise is an error.
    //  - Heap: hard limit 64 MB, soft limit at 7/8 of it checked in the interrupt handler (the hard limit alone
    //    can end a run with no message and no line).
    //  - CPU: 10 s + 20 microseconds per move of thread CPU time. Output: 1 MB + 256 bytes per move. Warnings: 1,000.
    //  - Exceeding a limit aborts with a script error; the line number is included when the engine has one
    //    (not for a thrown non-Error value; top-level interrupts may report line 1).
    //  - Cancel and the CPU limit act through the engine's interrupt poll (every 100 back-edges, vendor patch)
    //    and can lag by the length of one native call such as a very large sort.
    virtual Result<PostOutput> run(const std::string& scriptPath, const PostJob&, JobContext&) = 0;
};
std::unique_ptr<IPostEngine> makeQuickJsPostEngine();

// Host-side helpers exposed to scripts (documented in post_api.d.ts) and reused by tests.
struct NumberFormat { int decimals; bool trimTrailingZeros; bool forceDecimalPoint; bool leadingZero; double scale; };
// Snaps the double back to integer nanometres (llround(value * 1e6) for mm), then rounds half-even with integer
// arithmetic; "-0" never emitted. Matched an integer-only reference byte for byte in S8. scale 0 means 1; a value that
// is not finite or beyond 1e10 gives an empty string. Inch output in a post run snaps to a 25.4e6-per-inch grid
// instead (src/post/format.h), so inch words round integer nanometres exactly (T-039).
std::string formatNumber(double value, const NumberFormat&);
// Fits lines to arcs is NOT done in posts; arcs come from the IR. Posts may only LINEARISE arcs the control cannot do.

// ---------- Send to machine (v1 basic) ----------
struct OutputRule { std::string directory; std::string fileNamePattern; bool overwrite; };   // pattern: "O{program:04}", "{doc}_{setup}"
Result<std::string> writeProgram(const PostOutput&, const PostInfo&, const PostJob&, const OutputRule&);   // returns final path; atomic write

// ---------- Setup sheet ----------
// Amended by T-076: SetupSheetInput gains the four members after `stock` (the post that writes the program, whether it
// is one shipped with RayCAD, the stock material and the part's name: a PostJob carries none of them), all optional
// with defaults; and renderSetupSheetsHtml, one document for several setups. `time`: cam::estimateCycleTime of the job's
// sections in order, so time.operations[i] is job->sections[i] (fewer entries: those operations show no time). `stock`:
// the stock box in the WCS (cam::ResolvedSetup::stockBounds). The HTML is deterministic (no clock: the date is
// job->fixedDate, none when empty), uses only what Qt's QTextDocument renders as well as a browser does, prints black
// on white, embeds the picture as a data: URL and HTML-escapes every text that comes from the user or a library.
struct SetupSheetInput {
    const PostJob* job; cam::CycleTime time; std::vector<std::byte> fixtureImagePng; Box3 stock;
    const PostInfo* post = nullptr;           // the post writing the program (title; verifiedOn); null: none chosen
    bool postShipped = true;                  // a post shipped with RayCAD: an empty verifiedOn gets the "not proven" notice
    const lib::Material* material = nullptr;  // the setup's stock material (cam::Setup::material); null: none chosen
    std::string partName;                     // the part bodies' names; job->documentName is the file's
    // Gap B6: advice shown in the sheet's notice box after its own notices (e.g. tool changes sorting would save).
    std::vector<std::string> notes = {};
};
Result<std::string> renderSetupSheetHtml(const SetupSheetInput&);   // self-contained HTML; PDF is produced by the UI layer from this HTML
// Several setups (a whole job) in one document, in the order given, each starting on a new page. InvalidArgument when
// the list is empty or an input has no job.
Result<std::string> renderSetupSheetsHtml(std::span<const SetupSheetInput>);

} // namespace ray::post
