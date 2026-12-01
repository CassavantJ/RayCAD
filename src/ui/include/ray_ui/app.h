// Entry point of the desktop application. apps/raycad calls this and nothing else, so that only src/ui and
// src/render name Qt (PLAN.md 0.4 rule 1). Not one of the contract headers in include/ray/.
#pragma once

namespace ray::ui {

// Runs the Qt Quick application and returns the process exit code. The application session starts right after the
// first frame (the start screen with the recent files); files given on the command line open then.
//   <file>...           a .raycad document, or a STEP (.step, .stp, .p21), IGES (.igs, .iges) or STL (.stl, read in
//                       millimetres) file to open as a new document; further STEP/IGES/STL files are imported into it
//   --select-at X,Y     with --screenshot: click-select at window point X,Y once the file is shown
//   --theme <name>      system (default: follow the OS light/dark setting), dark, light, or a theme id
//   --glass on|off      glass or flat panels (same layout)
//   --gallery           show the controls gallery instead of the shell
//   --size WxH          window size in logical pixels
//   --screenshot <png>  wait for the first frame (and, with a file, until it is shown and refined), let it settle,
//                       save the window as PNG, exit 0
//   --smoke             open the main window, wait for its first rendered frame, then exit with 0
//   --bench-start       print the time from OS process creation to the first frame swapped and the time the session
//                       took to start after it, then exit 0 (also accepted as --bench-startup, the name PLAN.md
//                       section 9 uses)
//   --version           print the version and exit
// Exit codes: 1 bad option or unknown theme, 2 the QML failed to load, 3 no frame within 20 seconds,
// 4 the screenshot could not be saved.
int runApp(int argc, char** argv);

} // namespace ray::ui
