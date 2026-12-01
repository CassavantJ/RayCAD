// Verifying a posted program (feature B14): the G-code a post produced, read back by the product's G-code reader
// (src/gcode, ray_gcode/reader.h, in the post's dialect), compared with the toolpaths it was posted from, and run
// through the simulator's checks. The only check that sees what the post itself does wrong. Not one of the contract
// headers in include/ray/.
//
// COMPARISON, per posted section and toolpath move, through PostOutput::lineMap (each line's section and move):
//   - every move but a dwell or cycle cancel must be reached: the nearest end point among the motions read from its
//     lines (a section's start and end lines map to its first and last move, so retracts and tool changes add motions
//     there) against the move's end (a cycle: its return level over the hole);
//   - a feed move's shape: points along every feed motion read from its lines (a quarter, a half, three quarters and
//     the end), each against the move's own path (a line, or the arc with its centre, sweep and helix);
//   - a cycle: the lowest point the read motions reach against the cycle's bottom (z), over the hole;
//   - rapids: the end only (a control's rapid is not a straight line).
//   The deviation of a move is the largest of these; the first differing block is the first line (in program order)
//   of the first move whose deviation passes the tolerance. A move with no line at all counts as its length.
// SIMULATION, of the part-1 sections (a pattern's other parts are moved copies, other work offsets are physical
//   shifts the program does not state): the read motions of each section become a toolpath in place of the posted
//   one, with cutter compensation G41/G42 applied by the tool's radius (a section whose operation compensates for wear
//   only: 0), and the simulator's checks (sim.h verifyFast) run on both the read program and the posted toolpaths; an
//   event of the read program whose kind and operation the posted toolpaths do not have is new: the post made it.
// Positions the program does not state (after G28 or G53) are filled by the reader (its next known value); such
// motions are rapids, compared by their ends.
#pragma once

#include <ray/api.h>
#include <ray/sim.h>
#include <ray_api/cam_post.h>
#include <ray_gcode/reader.h>

#include <string>
#include <vector>

namespace ray::api::cam_verify_post {

struct Options {
    double toleranceMm = 0.01; // a deviation past this differs (the program's rounding is 0.0005 mm or 0.0001 in)
    bool simulate = true;      // run the checks (needs the document built)
    // The stock a setup that starts from an earlier setup's stock starts from (ICamEngine::carriedStock); required to
    // simulate such a setup.
    std::shared_ptr<const cam::CarriedStock> startStock;
};

struct SectionResult {
    std::string name;
    double maxDeviationMm = 0;
    int firstDifferingLine = -1; // 0-based line of the program, -1 none
    std::size_t moves = 0, motionsRead = 0;
};

struct Event {
    sim::SimEvent event;
    std::string section; // the section's name
    bool isNew = false;  // not among the posted toolpaths' events of that kind and operation
};

struct Report {
    gcode::Dialect dialect = gcode::Dialect::FanucLike;
    std::vector<SectionResult> sections;
    double maxDeviationMm = 0;
    int firstDifferingLine = -1;
    std::string firstDifferingText, firstDifferingSection;
    std::size_t motionsRead = 0;
    int readerErrors = 0;
    std::vector<std::uint32_t> unrecognisedLines;
    std::vector<std::string> readerIssues; // "line N: message" for errors and warnings
    bool simulated = false;
    std::vector<Event> events; // of the read program
    int newEvents = 0;
    std::vector<std::string> notes;
    bool matches(double toleranceMm) const { return maxDeviationMm <= toleranceMm && readerErrors == 0; }
};

// The reader's dialect for a post's dialect name ("haas-ngc", "haas-classic": Haas; anything else FANUC-like).
gcode::Dialect dialectOf(std::string_view postDialect);

// Reads and compares `posted` (cam_post::run's result, with its section toolpaths) and, with Options::simulate,
// simulates it on the document `state` / `build`. `jobs` runs the simulator. Errors: Cancelled, and the simulation
// program's (cam_sim::buildSimProgram). A worker.
Result<Report> verify(const cam_post::Posted& posted, const doc::DocStatePtr& state, const doc::BuildResultPtr& build,
                      const Options& options, IJobSystem& jobs, JobContext& ctx);

// The read motions of one section with cutter compensation G41/G42 applied by `radius` (XY moves: a straight move
// shifts by the radius beside it, an arc changes its radius, the move that switches it on starts at its programmed
// point, the gaps at corners are joined by straight moves). Moves without compensation are kept as they are.
std::vector<gcode::Motion> compensated(const std::vector<gcode::Motion>& motions, double radius);

// A report as text for people: one line per finding, the summary first.
std::string reportText(const Report& report, double toleranceMm);

} // namespace ray::api::cam_verify_post
