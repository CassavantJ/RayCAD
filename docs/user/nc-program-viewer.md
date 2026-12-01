# The NC program viewer: open, backplot and edit any G-code file

RayCAD can open a G-code program it did not write: an old job, a program edited at the control, one from another CAM
system. It reads the program, draws its toolpath in the 3D view, and lets you edit and save it. No document or CAM
setup is needed, and it works in every workspace.

**The backplot is RayCAD's reading of the program, not a guarantee of what a control will do.** Parameters on the
machine can change how a canned cycle, a G28 or a rapid moves. The viewer says so at the top of its panel.

## Opening a program

**File > Open NC Program...** (also in the command palette). The file dialog lists `.nc`, `.tap`, `.txt`, `.eia`,
`.min`, `.ngc`, `.cnc`, `.gcode`, `.mpf` and `.ptp` files; choose "All files" for any other name.

The file is read as text. RayCAD keeps what it found and writes it back the same way when you save:

- its encoding: UTF-8, UTF-8 with a byte order mark, or Latin-1;
- its line endings: CRLF, LF or CR.

A file with mixed line endings is saved with the most common one, and the viewer says so. The panel's header shows
the file name, the number of lines and the format, for example "214 lines, UTF-8, CRLF".

## How it is read

The program is read by RayCAD's own G-code reader. It is the same reader Verify Posted Program uses on posted programs
(`verify-posted-program.md`). Set how it reads in the panel:

- **Control**: "Fanuc, Mazak or ISO", or "Haas". They differ in a few codes: Haas G187, M97 local subprograms, and
  its canned-cycle and work-offset words.
- **Inch if the program does not say**: the units when there is no G20 or G21 before the first move.
- **Block delete on**: lines starting with `/` are skipped, as with the control's block delete switch on.
- **No decimal point = least increment**: `X1000` means 1.000 mm (or 0.1000 in), as on most FANUC-style controls
  with that parameter. Off: `X1000` means 1000 mm, and each such line gets a warning.

Changing any of these reads the program again.

The reader understands:

- rapids, feeds and arcs (I J K or R) in G17, G18 and G19;
- G90/G91 and G20/G21;
- work offsets G54 to G59 and the extended ones;
- G28 and G53;
- tool changes and length offsets;
- cutter compensation G41/G42;
- dwells;
- the drilling, tapping and boring cycles, including G76 and G87;
- subprograms: M98, M97 on Haas, and M99.

A line it cannot run is listed as an error, and the rest of the program is still read. Words it recognises but does
not need are passed over: smoothing and look-ahead codes, exact stop and similar.

Reading runs on a worker thread, again 0.4 s after each edit, so typing is never held up.

## The backplot

The program's moves are drawn in the 3D view by type: rapids, feeds, arcs and cycles. The view frames them when the
program opens; the frame button frames them again.

- **The editor and the view are linked.** Put the cursor on a line and its move is highlighted in the view. Click a
  move in the view and its line becomes current in the editor.
- **The timeline** scrubs through the program. Moves up to the current one are drawn, a marker stands at its end, and
  its line is shown. **Previous move** and **Next move** step one move at a time. **Play** runs through the program.
  **Show the whole program** goes back to drawing everything.

## The summary and the issues

Under the editor the panel shows:

- the travel in X, Y and Z;
- the tools used and the work offsets;
- an estimated run time from the feeds. Rapids are timed at an assumed rate, and it says so.

Below that is every issue the reader found: errors, then warnings, by line. The count of lines it did not understand
is given apart. Click an issue to go to its line.

## Editing and saving

Edit the text in the panel. **Undo** and **Redo** (Ctrl+Z, Ctrl+Y) work as usual. **Save** (Ctrl+S) writes the program
back in its own encoding and line endings. **Save As...** writes a copy and leaves the original as it was.

Characters are kept as they are, no-break spaces included. Closing a program you changed asks whether to discard
your changes.

**Large files.** A file over 512 KB opens read-only in a fast line list: the text editor would hold up the window for
seconds while it lays out a long program. Reading, the backplot, the timeline and the line links all work as usual.
**Edit anyway** puts the program into the editor when you need to change it. Expect a pause of a few seconds for a
program of several megabytes.

## Compared with the posted-program viewer

Posting a setup shows its program in the G-code viewer of the CAM workspace. That viewer is linked to the toolpaths
the program came from. The NC program viewer reads any file and knows nothing of toolpaths. To check that a posted
program does what its toolpaths say, use Verify Posted Program.
