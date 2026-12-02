# Sharing the library on a network drive

This page is for the person who sets RayCAD up for a shop. It says what the library is, where RayCAD reads it from,
how to point every seat at one shared folder, and what RayCAD does and does not protect you from when several people
use that folder. It describes the program as it is today.

## What the library holds

A library is an ordinary folder. Each item is one small file, so two people working on different tools never touch
the same file.

| Folder in the library | Files | What they are | Changed in RayCAD with |
|-|-|-|-|
| `tools` | `<id>.tool.json` | Cutting tools, with cutting data per material | The tool library (Shift+T in the CAM workspace) |
| `holders` | `<id>.holder.json` | Tool holders, as stacked segments from the gauge line down | The tool library |
| `materials` | `<id>.material.json` | Work materials (hardness, specific cutting force) | Nothing yet: edit the file |
| `machines` | `<id>.machine.json` | Machine definitions (travels, spindle, tool changer, default post) | Nothing yet: edit the file |
| `templates` | `<id>.optemplate.json` | Operation templates (a saved operation with its tool rule and cutting data) | The templates panel in the CAM workspace |
| `posts` | `<name>.post.js` | Post processors | A text editor |
| `fixtures` | `*.step` or `*.stp`, each with an optional `.json` beside it | Vices, parallels and other workholding, used as collision bodies | Copy the files in |
| `titleblocks` | `<id>.titleblock.json` | Title block templates for 2D drawings ([drawings.md](drawings.md), "Make your own template"); a logo is kept inside the file (at most 512 KB) | The drawing's title block panel or its template editor saves one; edit it there or in a text editor |
| (top level) | `library.json` | The library's name and format number | A text editor |

`<id>` is the item's id, a long code of letters and numbers such as `08bc976f-3640-4b04-a389-eda6ba3e659b`. RayCAD
makes a new id for every new tool or holder, and for every copy made with "Duplicate".

Every folder is optional. A library with only a `tools` folder is fine.

`library.json` is optional too. When it is there it must look like this, and the name is what the tool library shows
for the folder:

```json
{
  "schema": 1,
  "name": "Shop library"
}
```

Without it RayCAD shows the folder's own name.

The JSON files are plain text: sorted keys, two-space indents, lengths in millimetres. RayCAD writes them that way
itself. If a file has keys this version of RayCAD does not know (written by a newer version), RayCAD keeps them when
it saves the item again.

Files whose names start with a full stop (`.`) are ignored. RayCAD uses such names for its own temporary files while
it saves.

## Where RayCAD reads the library from

RayCAD reads several library folders and lays them over each other, lowest first:

1. **The built-in library.** It comes with RayCAD, in `resources\library` in the program folder. RayCAD never writes
   to it. Its machine definitions are generic and have not been checked against real machines.
2. **The shared folders**, in the order you list them in the settings (below). These are for the shop.
3. **Your own library**, "My library". By default this is the `library` folder in your user data folder,
   `%LOCALAPPDATA%\RayCAD\library`. RayCAD makes that folder if it is missing.

**Which copy wins.** When two folders hold an item with the same id, RayCAD uses the copy from the folder that is
higher in this list. Your own library beats the shared folders, a later shared folder beats an earlier one, and any
of them beats the built-in library. RayCAD does not warn you when this happens. The tool library shows, for each item,
which library it comes from.

The same order decides which post is used: RayCAD looks for `posts\<name>.post.js` in your own library first, then in
the shared folders from the last to the first, then in the built-in library. So a shop can override a shipped post by
putting a file with the same name in the shared folder, and a single user can override the shop's post in "My library".

Fixtures are not overridden: the fixtures panel lists the STEP files of every library.

Title block templates go by the `id` inside the file: a template in a higher folder replaces one with the same id in
a lower folder (RayCAD's own included), the same way. A template file that cannot be read is listed as one that cannot
be used, with the reason.

**Two files with the same id in one folder.** RayCAD uses the one whose file name is the id and reports the other as a
problem.

## Pointing RayCAD at a shared folder

The setting is called `library.sharedFolders`. It is a list of folders, lowest first, of up to 32 entries. Your own
library has a setting of its own, `library.userFolder`; leave it unset to use the default folder.

The Settings window does not have a page for these two settings yet. There are two ways to set them.

**With raycad-cli.** `raycad-cli.exe` is installed beside `raycad.exe`. Close RayCAD first, then in a Command Prompt:

```
raycad-cli invoke settings.set "{\"key\":\"library.sharedFolders\",\"value\":[\"S:/CAM/RayCAD library\"]}"
```

Use forward slashes in the folder name, as above; backslashes need doubling inside the quotes and are easy to get
wrong. To go back to no shared folders:

```
raycad-cli invoke settings.reset "{\"key\":\"library.sharedFolders\"}"
```

The "Change Setting" command in RayCAD's command palette runs the same action. Whether a list of folders can be typed
into it has not been checked.

**By editing `settings.json`.** Close RayCAD, then open `%LOCALAPPDATA%\RayCAD\settings.json` in a text editor. After
the command above it reads:

```json
{"format":"raycad.settings","library":{"sharedFolders":["S:/CAM/RayCAD library"]},"version":1}
```

A path written with backslashes needs each one doubled, as JSON requires: `"\\\\fileserver\\cam\\RayCAD library"` for
`\\fileserver\cam\RayCAD library`. If the file is not valid JSON when RayCAD starts, RayCAD moves it aside as
`settings.corrupt-<number>.json` and starts with the default settings; a single value it does not accept is ignored
and that setting keeps its default.

Change the settings with RayCAD closed: a running RayCAD does not notice changes made to the file by another program,
and may write over them.

A mapped drive letter and a UNC path (`\\server\share\...`) are both accepted by the setting. Neither has been tried
against a real file server.

Each seat has its own settings, so the setting has to be made on every PC.

## When the share is slow or not there

- **Start-up does not wait for it.** RayCAD reads the built-in library at once and reads the shared folders and your
  own library in the background. It waits at most half a second for them. A folder that takes longer joins the
  library when it has been read; until then the tool library shows it as "(reading…)".
- **A folder that cannot be read** is shown as "(cannot be opened)" in the tool library, and its items are missing.
  RayCAD tries it again when you open the tool library, when you press its refresh button, when you open an
  operation's panel, and when the library settings change. It does not keep retrying on its own.
- **A share that goes away while RayCAD runs** does not empty the library: RayCAD keeps the items it read last and
  reports the folder as a problem.
- **A file that cannot be read** (bad JSON, a value the format does not allow, a newer format number) is skipped and
  counted in the tool library's "file(s) could not be read" line. The other files still load.

Documents do not need the share once their tools are in them (see "Documents keep their own copies" below).

## How changes on the share reach each seat

Every library folder is checked again every 5 seconds, in the background. A file is read again when its size or time
stamp has changed. Because time stamps on some network drives are as coarse as 2 seconds, a file is also read twice
one check apart before RayCAD trusts it, and every 12th check (about once a minute) reads every file again. A change
made on one PC therefore shows on the others within a few seconds, and at worst within about a minute.

The refresh button in the tool library reads the folders at once.

## Saving into a shared library

**Who can write.** RayCAD treats the built-in library as read-only and every other library folder as writable. It
has no setting to make a shared folder read-only. To stop most people changing the shop library, use the file
server's permissions: give most users read access only and a few people write access. A user without write access who
tries to save a tool there gets "The tool could not be saved" with their changes kept, and can save a copy to "My
library" instead. This has been worked out from the code; it has not been tried on a share with such permissions.

**Where a save goes.** The tool library saves an item back into the library it came from. A new tool, a new holder or
a duplicate goes into "My library". To put a new tool into the shop library, someone with write access copies its file
from their own library's `tools` folder into the shared `tools` folder.

**Two people saving at once.** RayCAD takes no file locks on library files. Instead, just before it saves, it reads
the file again and compares it with what it read when you started editing. If someone else has changed, created or
deleted it since, RayCAD does not save and says "Someone else changed this tool". Your changes are kept and you can
choose to save over the other version, save a copy to "My library", or discard your changes and see theirs. If another
program has the file open (an editor, a virus scanner) RayCAD tries for about two seconds and then says "The library
file is in use".

There is a gap of a few milliseconds between that check and the save. If two people save the same item inside that
gap, the later save wins whole and the earlier one is lost without a message. Neither save can leave a half-written
file: each save writes a temporary file beside the old one, flushes it to disk and then swaps it in.

Templates are renamed and deleted with the same check.

**If "My library" cannot be opened.** If you set `library.userFolder` to a folder that does not exist, RayCAD does not
make it, and the tool library then treats the last shared folder as "My library": new tools would be saved there. Check
that the folder exists.

## Documents keep their own copies

A `.raycad` document holds its own copy of every tool, holder, machine and material it uses. The copy is made the
first time the item is used: when you pick a tool for an operation, or a machine or material for a setup. Applying a
template copies the tools (and the material) it uses in the same way. So a document opens, shows its toolpaths and keeps its cutting data on a PC that cannot
reach the share, and a change to the shop library never changes a finished job by itself.

When the library's copy of a tool later gets a different shape, the tool library marks the document's copy "changed in
library". "Update from library" replaces the document's copy (the `cam.library.embed` action); the operations that use
it are then generated again. Until you do that the document keeps its own copy.

What a document does **not** carry:

- **Posts.** Posting looks the post up in the library folders by name, as above. A PC that cannot reach the share can
  post only if the post is also in its built-in or own library. If two PCs have different post files of the same
  name, they write different programs.
- **Templates.** A template is used only when it is applied; the operations it made are ordinary operations in the
  document.
- **Fixture files.** A fixture added from the library is imported into the document, so the document no longer needs
  the STEP file.

A drawing does carry its title block template: it keeps a copy of the one chosen (its logo too), so it looks the same
on a PC without the file, and a later change to the file reaches the drawing only when someone chooses the template
again. A template with a logo or wrapping cells is written as `"schema": 2`: an older RayCAD lists it as needing a
newer version rather than drawing it without them.

## Advice for a shop

- Keep one shared library folder on the file server, and point every seat at it with `library.sharedFolders`.
- Give most users read-only access to it through the server's permissions. Let one or two people edit it.
- Let people try new tools in "My library" first, then copy the checked files into the shared folder.
- Do not edit the built-in library in the program folder. An update of RayCAD replaces it. Put your own versions in the
  shared folder with the same id or post name instead, and they win.
- Back the shared folder up like any other shop data. It is plain files, so any file backup works, and an old version
  of a tool is restored by copying its file back.
- Do not copy RayCAD's temporary files (names starting with `.` and ending in `.tmp`). RayCAD deletes ones older than an
  hour when it opens the folder.
- Materials and machines have no editor in RayCAD yet. Edit their JSON files with care, keep a copy first, and check
  the tool library's problem count afterwards.

## What has and has not been tested

- The library code is tested on a local disk: layering and which copy wins, files that cannot be read, duplicate ids,
  unknown keys kept on save, a change on disk detected when saving, edits found when size and time stamp do not
  change, and a writer killed 50 times (500 in a longer run) in the middle of saves without leaving a torn file.
- A slow shared folder is simulated in the tests by holding up the read. It has not been tried with a real slow or
  unreachable server.
- **No part of the library has been tested on a real network share.** The project's network test (spike S10) used
  the PC's own disk reached as a network path (`\\localhost\C$`), and it tested the document file, not the library.
  A real file server or NAS, a dropped connection, and two PCs saving the same item have not been tried.
