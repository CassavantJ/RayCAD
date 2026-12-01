# Files, saving and crash recovery

This page says what a `.raycad` file holds, how RayCAD saves it, what happens when two people open the same file, and
how work is recovered after RayCAD stops unexpectedly. It describes the program as it is today.

## The .raycad file

A RayCAD document is one file with the extension `.raycad`. Inside it is an SQLite database (a common single-file
database format). You do not need SQLite to use it; it is mentioned so that your IT people know what the file is.

The file holds:

- the model: sketches, features and their parameters, and the geometry of every imported STEP or IGES file, so the
  original STEP file is not needed afterwards;
- the CAM program: setups, stock, work offsets and operations;
- a copy of every tool, holder, machine and material the program uses (see
  [Sharing the library](library-sharing.md));
- the document's units, the version of RayCAD that created it, and an id that identifies the file.

It does not hold toolpaths, rebuilt shapes or a preview picture today. RayCAD rebuilds the shapes after the file is
opened, so a large part may take a moment before everything is shown. Toolpaths are not made again by themselves: in a
new session each operation shows "Not generated" until you generate it, and posting waits for that (see
[Getting started](getting-started.md), step 7).

**Every save is kept.** Each save adds a new version inside the file and keeps the earlier ones. Parts that did not
change between saves (an imported model, for example) are stored only once. RayCAD has no way yet to look at or go
back to an earlier version, and it does not yet clear out old versions, so the file grows a little with every save
that changes something.

## Files you will see beside a document

| File | When it is there | What to do with it |
|-|-|-|
| `part.raycad` | Always | The document |
| `part.raycad.lock` | While someone has the file open for editing, and after RayCAD stopped unexpectedly | Leave it; see "One person edits at a time" |
| `part.raycad-journal` | While the file is open for editing, and after RayCAD stopped unexpectedly | Never delete, rename or move it, and never copy the `.raycad` file without it while it exists |

The `-journal` file is SQLite's own safety file. If RayCAD stopped in the middle of a save, the next open uses it to put
the file back as it was at the last good save. Without it that file can be left damaged. Backup and sync programs must
keep it with the document. When RayCAD closes the file normally, the `-journal` file goes away.

## Opening files from other versions of RayCAD

The file format has a number. This version of RayCAD writes and reads format 1, the first and so far only one.

- **A file from a newer RayCAD** is refused with a message such as "This document was saved by a newer version of
  RayCAD (file format 2). This version reads format 1; update RayCAD to open it." The file is not changed.
- **A file in an older format** would be upgraded when it is opened for editing, after a backup copy named
  `part.v<N>.bak` is made beside it. No older format exists yet, so this has not happened to any real file.
- **A file that is not a RayCAD document**, or is damaged beyond use, is refused with "The document file is damaged
  or is not a RayCAD document".

Every piece of the document is checked against a fingerprint of its contents when it is read, so damage inside the
file is reported rather than used. When the last session did not close the file cleanly, RayCAD also runs SQLite's
full check of the database before opening it.

## Saving

Save (Ctrl+S) writes the new version in one step: either all of it lands in the file or none of it does. If RayCAD
or the PC stops in the middle of a save, the file opens at the previous save. In the project's tests a program saving
in a loop was killed 50 times (500 in a longer run) in the middle of saves, on a local disk, and the file was never
left unreadable. A power cut has not been tested.

There is no timed autosave. Instead every change you make is written to a recovery journal on your own PC as you make
it (see "After a crash" below).

**Save As** writes a new file. RayCAD will not replace a file that someone else has open. Save As onto an existing
file writes the new document beside it first (a file named like the old one with `.saving-` and a code added), flushes
it to the disk, and only then puts it in the old file's place in one step. If anything fails before that step, the
old file is left exactly as it was and the extra file is removed. A power cut at the moment of the swap leaves either
the old file or the new one under the name, never a mix; a leftover `.saving-` file after a power cut can be deleted.
(Until 2026-11-29 RayCAD deleted the old file first.)

## One person edits at a time

Only one RayCAD at a time can open a document for editing. The first one to open it creates `part.raycad.lock` beside
it. The lock file records the user name, the computer's name, the process, when it was opened, and a time it rewrites
every 30 seconds while the file is open. RayCAD deletes the lock file when it closes the document.

**When someone else has the file open**, RayCAD opens it read-only and says so over the 3D view: "Read-only: *user*
has had this file open since *time*." What you see is a checked copy of the file as it was last saved, taken into your
own temporary folder (`%TEMP%\raycad-snapshots`). It does not follow saves the other person makes later; close and open
the file again to see them. If the other person is saving at that moment, RayCAD waits for the save to finish, for up
to 30 seconds, and otherwise says "The document is being saved by *user*; try again in a moment".

You can change a read-only document, but the only way to keep the changes is **Save as…** to a new file. Changes to a
read-only document are not kept in the recovery journal.

**A lock left behind.** If RayCAD stops unexpectedly, its lock file stays. A lock is treated as stale when it has not
been rewritten for 2 minutes, or when the RayCAD that made it is known to have ended. The read-only message then adds
"The lock looks stale."

- If the crashed session left changes to recover, recovering them (below) removes the stale lock for you.
- Otherwise RayCAD does not offer to remove the lock today; the file keeps opening read-only. When you are sure nobody
  has the file open, close RayCAD and delete `part.raycad.lock` by hand (never the `-journal` file). The file then
  opens normally. A RayCAD that still has the file open keeps the lock file open, which on Windows should stop it from
  being deleted; this has been worked out from the code and not tried over a network.

## After a crash

Between saves, every change to an open document is written to a recovery journal and flushed to disk before RayCAD
goes on. The journals live on your own PC, never beside the document:

- `%LOCALAPPDATA%\RayCAD\recovery\<file id>.journal`, one for each document open for editing;
- `%LOCALAPPDATA%\RayCAD\unsaved\`, which holds a stand-in file for each document that has never been saved, so its
  changes are protected too.

When you close a document, saved or not, its journal is deleted.

**At the next start** RayCAD lists the documents whose changes can be recovered: "Recover unsaved changes?", with the
document's name, folder, the number of changes and the time of the last one. For each you can choose **Recover**,
which opens the document with the changes put back, or **Discard**, which throws them away. **Decide later** keeps
them and asks again at the next start. A document that was never saved comes back as an untitled document marked
"(recovered)". Until
you recover or discard its changes, RayCAD will not open that document normally; it says that it "has unsaved
changes from a session that ended unexpectedly".

How recovery behaves:

- The changes are replayed one by one and each result is checked against what was recorded. If one does not come out
  the same, recovery stops there and says how many of the changes it recovered.
- If the very last change was only half written when RayCAD stopped, it is dropped and the changes before it are
  recovered.
- Recovery is refused when the document was saved again after the journal began (by you elsewhere, or by someone
  else), or when the file is an older copy. The changes are then left in the journal; Discard removes them.
- Recovery is refused while another RayCAD still has the file open, and the message names who has it.
- Recovery happens only on the PC where RayCAD stopped, because that is where the journal is.
- A recovered document is shown as changed. Save it to keep the changes in the file.
- If the journal cannot be written, RayCAD warns "Crash recovery is off for *document*" and asks you to save the
  document to keep your changes safe.

The recovery dialog and its texts are taken from the program; how they look on screen has not been checked for this
page.

**Recovering from the command line.** `raycad-cli` can do the same without the desktop app. With nothing to recover,
the list is empty:

```
> raycad-cli recover --list
[]
```

`raycad-cli recover <file>` replays the changes and saves them into the file (or into another file with
`-o other.raycad`; a document that was never saved needs `-o`), and `raycad-cli recover --discard <file>` throws them
away. Run `raycad-cli --help` for the details. Of these, only the list and the "nothing to recover" answer were run
while writing this page; the project's own tests cover recovering and discarding.

## Documents on a network drive

RayCAD opens and saves a document on a network drive in the same way as on a local disk: the lock file and the
`-journal` file are created beside the document on the share, and the recovery journal stays on your own PC.

Advice:

- Let one person edit a file at a time and let the lock file do its job. Do not open the same file from two PCs and
  then delete the lock file to get write access.
- Make sure backup and sync tools copy `.raycad` files only when they are closed, and never separate a file from its
  `-journal` file.
- Do not keep documents in a folder that a cloud sync program rewrites behind RayCAD's back. This has not been tested.

**What has been tested.** The design was tried in spike S10 on the PC's own disk reached as a network path
(`\\localhost\C$`), with 1,000 kills during saves and no damaged file. That was a test program, not RayCAD itself, and
not a real network. RayCAD's own document code has been tested on a local disk only. A real file server or NAS, a
dropped connection or pulled cable, a power cut, clocks that disagree between PCs, and two PCs trying to take over a
stale lock at the same moment have not been tested. Until they are, keep backups of documents on a share.

## Importing STL meshes

File menu, Import… (or Open, or dropping the file on the window) also takes **STL** files, ASCII or binary. An STL
file does not say what unit its numbers are in, so RayCAD asks: **Millimetres** or **Inches**. Opened on its own, the
new document takes that unit.

The mesh becomes one body made of flat triangles (flat areas of a small mesh are merged into one face). It is a
reference, not editable geometry: you can move it into place (Move Body), measure it and snap to its corners, and use
it as the stock of a CAM setup, but a fillet, hole, extrude or direct edit on it is refused. Only a closed mesh is a
solid and can be stock; an open one is kept as surfaces, with a warning. Meshes of more than 100,000 triangles import
with a warning (they are slow to show and to machine); more than 2,000,000 are refused. More in
[STL meshes](stl-import.md).

## Exporting

RayCAD exports the document's built bodies (the solids in the model) as:

- **STEP** (AP214, in millimetres): File menu, Export STEP…
- **IGES**: File menu, Export IGES…
- **STL** (binary, in millimetres): File menu, Export STL…, with a chord tolerance (how far the triangles may stray from
  the true surface) of 0.01 mm unless you give another.

An export holds geometry only, not the CAM program, and it does not change the document. With `raycad-cli`:

```
raycad-cli export part.raycad part.step
raycad-cli export part.raycad part.stl --chord-tol 0.01
```

The command line writes over an existing file of the same name without asking. Whether the desktop app asks first
has not been checked for this page.

## Where your own files are

Each Windows user has a RayCAD folder of their own, `%LOCALAPPDATA%\RayCAD`. Setting the environment variable
`RAYCAD_USER_DATA_DIR` to another folder makes RayCAD and `raycad-cli` use that folder instead.

| In `%LOCALAPPDATA%\RayCAD` | What it is |
|-|-|
| `settings.json` | Your settings, including the library folders. Only what you changed is in it. |
| `shortcuts.json` | Keyboard shortcuts you changed |
| `recent-files.json` | The recent files list |
| `post-settings.json` | The post settings remembered for each setup |
| `library\` | "My library", your own tools and holders (unless `library.userFolder` names another folder) |
| `recovery\` | Recovery journals; see "After a crash" |
| `unsaved\` | Stand-in files for documents that were never saved |

Nothing in this folder needs administrator rights. Back up `library\` and `settings.json` if you have built up your
own tools. Leave `recovery\` and `unsaved\` to RayCAD: deleting them throws away changes that could have been
recovered.
