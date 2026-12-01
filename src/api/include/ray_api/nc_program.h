// An outside NC program read for the backplot (feature gap 9): the product's G-code reader (src/gcode, ray_gcode/
// reader.h) and the toolpath IR and backplot made from what it read, for the NC program viewer (src/ui/cam/
// nc_program.h). Needs no document and no CAM setup.
#pragma once

#include <ray/cam.h>
#include <ray/sim.h>
#include <ray_gcode/reader.h>

#include <memory>
#include <string>

namespace ray::api::nc_program {

struct Reading {
    gcode::Program program;
    // One IR move per program motion, at the same index (Rapid, Linear, ArcCW, ArcCCW, Dwell; canned cycles arrive
    // already expanded), in the program's work frame, nanometres.
    std::shared_ptr<const cam::Toolpath> toolpath;
    // sim::buildBackplot of the toolpath with the identity frame (the program's frame is the view's), arcs within
    // 0.01 mm: its move m is motion m.
    std::shared_ptr<const sim::Backplot> backplot;
};

// The IR of a reading (no frame change). Feeds above what the record holds are clamped.
cam::Toolpath toolpathOf(const gcode::Program& program);

// Reads `text`, then builds the toolpath and its backplot. Cancelled when ctx is. Run it on a worker: a long program
// takes a while.
Result<std::shared_ptr<const Reading>> read(const std::string& text, const gcode::ReadOptions& options,
                                            JobContext& ctx);

} // namespace ray::api::nc_program
