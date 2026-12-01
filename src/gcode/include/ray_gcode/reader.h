// The product's G-code reader (feature gap 9): reads a 3-axis milling program written outside RayCAD, or by it, into
// straight and arc motions for the backplot, with a summary and a list of what it did not understand.
//
// Kept apart on purpose from the test-only reader of the post tests (tests/unit/post/roundtrip), which checks the
// posts independently of the product: neither uses the other.
//
// SCOPE. The dialects RayCAD's own posts write (Fanuc, Haas classic and NGC, Mazak EIA/ISO, generic ISO):
//   motion        G0 G1 G2 G3 (I J K centres, incremental unless G90.1; R radius, negative for more than 180 deg) in
//                 G17 G18 G19, helical when the axis along the plane normal moves; G90 G91; G20 G21; G93 G94 G95
//   cycles        G73 G74 G76 G81 G82 G83 G84 G84.2 G84.3 G85 G86 G87 G88 G89 (Haas: G77 back bore, G87 and G88 manual
//                 retract) with G98 G99, R, Z, Q, P, K or L repeats, G80; expanded into the rapids and feeds the
//                 control makes (cam.h "Canned cycles"; the G76/G87 shift is drawn along +X, its direction being a
//                 control parameter)
//   positions     G28 and G30 (the intermediate point is drawn, the reference point is not known in work coordinates),
//                 G53 (machine coordinates: not drawn), G52 and G92 (applied), G54-G59, G54.1 P, G110-G129, G154 P
//                 (markers: every offset is drawn in one frame)
//   recognised    T M6, S M3 M4 M5 M19 M29, coolant M7 M8 M9 M83 M84 M88 M89, F, G4 dwell (P ms without a decimal
//                 point, seconds with one; X or U seconds), G40 G41 G42 (the path is drawn as programmed), G43 G44
//                 G49 H, G9 G61 G61.1 G64 G187 G103 G5 G5.1 G8 (no motion), M0 M1 M2 M30, M98 M99 (local subprograms
//                 in the same file are expanded, others reported), M97 (Haas local subroutine by N number), O and N
//                 numbers, comments in ( ) and after ;, block delete (/), "%".
// Anything else is reported per line and never guessed: a line with an unknown G code, a rotary axis word, macro
// syntax (#, [ ], IF, GOTO, WHILE) or a corner word (,R ,C) is not run (it moves nothing); an unknown M code is run
// as moving nothing and reported. Where the position is not known (at the start, after G28 or G53), the drawn
// motion takes the axis's next known value (else its last), and a note says so.
//
// Lengths in the result are mm, in the program's work frame (offsets ignored, G52/G92 applied). Deterministic (dmath;
// PLAN.md 8). Pure: no I/O, no threads.
#pragma once

#include <ray/core.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ray::gcode {

enum class Units : std::uint8_t { Mm, Inch };
enum class MotionKind : std::uint8_t { Rapid, Linear, ArcCW, ArcCCW, Dwell };
// G17, G18 (seen from +Y), G19 (seen from +X): the arc planes of cam.h (ArcPlane XY, XZ, YZ).
enum class Plane : std::uint8_t { XY, ZX, YZ };
enum class Severity : std::uint8_t { Note, Warning, Error };
// What reads G87 and G77 differently: Fanuc, Mazak and generic ISO (G87 back bore) or Haas (G77 back bore, G87
// and G88 bore with a manual retract).
enum class Dialect : std::uint8_t { FanucLike, Haas };

struct Issue {
    std::uint32_t line = 0; // 0-based line of the text
    Severity severity = Severity::Note;
    bool unrecognised = false; // something in the line was not understood (it is in Summary::unrecognisedLines)
    std::string message;       // English
};

struct Motion {
    MotionKind kind = MotionKind::Rapid;
    Plane plane = Plane::XY;
    bool cycle = false;     // a move of an expanded canned cycle
    std::uint32_t line = 0; // 0-based line of the text that made it
    Vec3 from{}, to{};      // mm
    Vec3 centre{};          // arcs: the centre (its coordinate along the plane normal is the start's)
    double feed = 0;        // mm/min (G93 and G95 converted); 0 for rapids and dwells
    double seconds = 0;     // the estimate's time for it
    int tool = -1;          // the tool in the spindle (the T of the last M6), -1 not known
    // Feature B14: cutter compensation in force for the move (0 off, 1 left G41, 2 right G42) and its D register (-1
    // none given). The motion is the programmed path; ray_api/cam_verify_post.h offsets it for simulation.
    std::uint8_t comp = 0;
    int dRegister = -1;
    // Inside a subprogram (M98, M97): the line of the outermost call that ran it; kNoMotion in the main program.
    std::uint32_t callLine = 0xFFFFFFFFu;
};

inline constexpr std::uint32_t kNoMotion = 0xFFFFFFFFu;

struct Summary {
    Units units = Units::Mm; // the program's units: its first G20/G21, else ReadOptions::defaultUnits
    bool unitsGiven = false; // a G20 or G21 came before the first motion
    bool hasMotion = false;
    Box3 limits{};          // every motion's ends and arc extremes, mm (valid when hasMotion)
    std::vector<int> tools; // the T numbers changed to with M6, in the order first used
    int toolChanges = 0;
    std::vector<std::string> workOffsets; // "G54", "G54.1 P3", "G110" in the order first used
    double feedSeconds = 0, rapidSeconds = 0, dwellSeconds = 0, toolChangeSeconds = 0;
    double cutLengthMm = 0, rapidLengthMm = 0;
    std::vector<std::uint32_t> unrecognisedLines; // 0-based, sorted, no repeats
    int errors = 0, warnings = 0, notes = 0;
    double totalSeconds() const { return feedSeconds + rapidSeconds + dwellSeconds + toolChangeSeconds; }
};

struct ReadOptions {
    Units defaultUnits = Units::Mm; // when the program gives no G20/G21 before its first motion
    Dialect dialect = Dialect::FanucLike;
    double rapidMmPerMin = 15000;         // the estimate's rapid rate (the machine's is not known)
    double toolChangeSeconds = 0;         // added per M6 to the estimate
    bool blockDelete = false;             // the block delete switch: true skips lines that start with '/'
    bool integerAsLeastIncrement = false; // X100 without a decimal point = 0.100 mm (0.0100 in), as a Fanuc without
                                          // decimal-point input; false: 100 mm, and a warning per such line
    double peckClearanceMm = 0.5;         // G83 re-entry and G73 back-off (the control's parameter is not known)
    std::size_t maxMotions = 5'000'000;   // more: the read stops with an error
    std::size_t maxBlocks = 20'000'000;   // blocks run (subprograms and repeats included); more: stops with an error
};

struct Program {
    std::vector<Motion> motions;
    std::vector<std::uint32_t> lineFirstMotion; // per text line: the first motion it made, else kNoMotion
    std::vector<Issue> issues;                  // in line order, no repeats
    Summary summary;
};

// Reads `text` (lines end in \n, \r\n or \r). Fails only on cancel (Cancelled); everything the reader does not
// understand is an Issue.
Result<Program> read(std::string_view text, const ReadOptions& options, const CancelToken& cancel = {});

// The 0-based text line of every line start of `text`, as read() counts them (for an editor's line map).
std::vector<std::size_t> lineStarts(std::string_view text);

} // namespace ray::gcode
