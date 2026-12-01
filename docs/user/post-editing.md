# Editing a post processor

This guide is for the person who looks after the programs a shop sends to its machines. It says how to make your own
copy of a RayCAD post processor ("post"), change it for your control, and check it. The second half is the full
reference of what a post script can see and call.

## Read this first: no post has been proven on a machine

**No program from any RayCAD post has been run on a real machine control yet.** Every shipped post declares an empty
`verifiedOn` list (`resources/library/posts/*.post.js`), and `docs/post_review/README.md` records "not yet: open" for
all six. The shipped posts have only been checked by the project's own G-code reader and against the control
documentation cited in `docs/post_review`. A post you edit yourself is proven by nobody until you prove it.

Prove every program before you cut, in this order:

1. **Air cut** above the part: the whole program, with the tool clear of the part and the vice.
2. **Single block** through the first tool: the start of the program, the first tool change and the first tool's
   moves, one block at a time, feed hold in reach.
3. **First article in soft material** (wax, foam or similar).
4. **Then metal.**

Do this again after every change to the post, and for every new program until you trust the post on that machine.

## What a post is in RayCAD

A post is one plain-text JavaScript file whose name ends in `.post.js`. RayCAD hands it the toolpaths of one setup,
move by move, and the post writes the G-code lines. The post decides every word that goes into the program; RayCAD
looks after the arithmetic (unit conversion, arc splitting, number rounding) and the safety gate (it refuses to post an
operation that is stale, failed or has a broken reference).

The file name without `.post.js` is the post's id. That id is what the post dialog lists and what a setup or a machine
definition names. For example `fanuc.post.js` has the id `fanuc`.

A post is a pure function of the program, the machine definition and the post's properties. It gets no clock, no
random numbers, no files and no network. The same document, post and properties give the same program, byte for byte,
on every PC. (The one exception is the date, which a post only sees when you turn on its `includeDate` property.)

The six shipped posts are:

| Id | Title |
|-|-|
| `generic-iso` | Generic ISO / RS-274 milling |
| `fanuc` | FANUC machining centre (0i-MF / 30i-MB class) |
| `haas-ngc` | Haas NGC |
| `haas-classic` | Haas classic control |
| `mazak-smooth` | Mazak MAZATROL Smooth, EIA/ISO programs |
| `mazak-matrix` | Mazak MAZATROL Matrix, EIA/ISO programs |

Each one starts with a long comment: the sources it was written from, what it assumes about the machine, the safety
rules it enforces, and every G and M word it can write. Read that comment before you change anything.

## Where posts live

RayCAD reads posts from the `posts` folder of each library root:

| Library | Where | Can you change it? |
|-|-|-|
| Built-in | `resources\library\posts` in the RayCAD program folder | No. It is read-only to RayCAD and an update replaces it. |
| Shared | `posts` in each shared library folder (for example on a network drive) | Yes, if you can write to the folder. |
| User | `posts` in your user library folder. By default that is `%LOCALAPPDATA%\RayCAD\library\posts`. | Yes. |

When two libraries have a post with the same file name, the user library wins, then the last shared folder, then the
others, and the built-in library last.

The user library folder and the shared folders are user settings (`library.userFolder` and `library.sharedFolders`).
The Settings panel has no page for them yet. You can set them with the command-line tool, for example:

```
raycad-cli invoke settings.set "{\"key\":\"library.userFolder\",\"value\":\"D:/CAM/library\"}"
```

RayCAD makes the default user library folder when it is missing, but not the `posts` folder inside it: make that
yourself.

## Making your own copy of a post

1. Find the shipped post closest to your control in `resources\library\posts` in the RayCAD program folder.
2. Copy it into the `posts` folder of your user library (or a shared library) **under a new file name** that ends in
   `.post.js`, for example `shop-mill-2.post.js`.
3. Open the copy in a plain-text editor (Notepad is enough). Save it as plain text, UTF-8.
4. In the `definePost({ ... })` block, change `title` so you can tell it from the original. Leave `verifiedOn: []`
   until the post has been proven (see "Recording that a post has been proven" below).
5. Make your change. Keep it small, and write a comment beside it saying why.
6. Open the post dialog for a setup (the Post button on the setup's row in the CAM tree, or Ctrl+P in the CAM
   workspace) and choose your post's id in "Post processor".

Why a new file name: a copy with the same name as a shipped post (say `fanuc.post.js` in your user library) replaces
the shipped one for every setup that uses that id. The post dialog then says so at the top of its notice ("The post
fanuc used here is the file …, not the post fanuc that comes with RayCAD"). Your copy inherits nothing from the shipped
post: like every post, it is called unproven until its own file names a control in `verifiedOn`.

### How RayCAD picks up your changes

No restart is needed.

- The post dialog lists the posts it finds in every library's `posts` folder each time it opens. A new file shows up
  the next time you open the dialog.
- The dialog reads the post's declaration (title, properties) when you choose the post. After you change the
  declaration, close and open the dialog again, or choose another post and then yours again, to see the new
  properties.
- Every press of Post reads the file from disk again, so the program is always written by the file as it is saved at
  that moment.

If the file has a syntax error, or its `definePost` block is wrong, the dialog shows the error in place of the post's
title and the Post button stays off. The message names the file and, where it can, the line.

The file may be at most 8 MB.

## The life of a post run

Each time you press Post, RayCAD starts a fresh script engine for the run and throws it away afterwards. Nothing a
post stores carries over from one run to the next. In order:

1. **The file is loaded.** Its top-level code runs once. It must call `definePost({ ... })` exactly once. (The dialog
   also loads the file this way to read its declaration, so keep top-level code to helper functions and the
   `definePost` call.)
2. **The declaration is read and checked:** title, dialect, file extension, API version, capabilities, properties,
   `verifiedOn` and the handler functions.
3. **The properties are worked out.** Each property starts at the default the post declares. A machine definition can
   give its own default (the `postProperties` of the machine definition the document holds). The values chosen in the
   post dialog come last and win. A value the dialog sends for a property the post does not declare is ignored with a
   warning.
4. **`onProgramStart(ctx, out)`** is called once.
5. For each operation of the setup, in the setup's order (suppressed operations are left out), one **section**:
   - **`onSectionStart(section, ctx, out)`**;
   - one call per move: **`onRapid`**, **`onLinear`**, **`onArc`**, **`onCycle`**, **`onCycleEnd`** or **`onDwell`**;
   - **`onSectionEnd(section, ctx, out)`**.
6. **`onProgramEnd(ctx, out)`** is called once.
7. If nothing failed, the dialog writes the file (the bytes the post wrote, nothing added) and lists the post's
   warnings. If anything failed, no file is written.

In every handler `this` is the object you passed to `definePost`. The shipped posts keep their state on it (for example
`this.pos`, `this.spindle`, `this.cycleActive`) and add their own helper functions to it (for example `retract` and
`coolantOn` in `fanuc.post.js`). RayCAD ignores any member it does not know.

What RayCAD does between the toolpath and your handlers:

- **Units.** Every length and feed reaches the post already in the program's output units (millimetres or inches, as
  chosen in the post dialog). Your post never converts units for numbers RayCAD gives it.
- **Arcs.** RayCAD splits arcs into equal pieces no larger than `capabilities.maxArcDegrees`, and turns arcs the
  control cannot cut into straight lines within 0.001 mm (see "Capabilities" below). A post never fits lines to arcs.
- **Canned cycles.** Cycles the post declares reach `onCycle`, one call per hole. Cycles it does not declare are turned
  into plain rapid, linear and dwell moves, the same motion the backplot shows. Tapping is never turned into plain
  moves: a tapping cycle the post does not declare stops posting.
- **Refusals.** RayCAD stops posting, naming the operation and the move, for a feed move without a feed, cutter
  compensation in the control when the post does not declare `cutterComp`, a cycle whose heights are out of order, and
  a cycle run whose first hole starts with the tool below the run's clearance.

## Formatting numbers

Always print numbers with the `out` functions: `out.axis`, `out.feed` and `out.word`. Do not use JavaScript's
`toFixed` or string conversion for G-code numbers. The `out` functions round with whole-number arithmetic, ties to the
even digit, the same on every PC, and never write `-0`.

Defaults: in millimetres, 3 decimals for axis words and 1 for feeds; in inches, 4 and 2. A decimal point is always
written. Leading zeros are kept (`Z-0.25`, not `Z-.25`). The trailing-zero style is "trim" by default: `X12.`
and `X12.5`.

`out.setFormat` changes the defaults for the rest of the run. Every shipped post calls it in `onProgramStart`:

```js
out.setFormat({ axisDecimals: this.inch ? 4 : 3, feedDecimals: this.inch ? 2 : 1, trailingZeros: p.decimalStyle,
  commentMaxLength: p.commentMaxLength });
```

The three trailing-zero styles: `"trim"` gives `X12.` and `X12.5`; `"one"` gives `X12.0` and `X12.5`; `"all"` gives
`X12.000` and `X12.500`.

For a word that needs its own format, give `out.word` a format. The shipped posts write a dwell in whole milliseconds
like this (`forceDecimalPoint: false` is needed; without it the word would be `P1500.`):

```js
out.word("P", Math.round(seconds * 1000), { decimals: 0, forceDecimalPoint: false })
```

A tapping feed often needs more decimals than other feeds. `out.feed` takes the decimals for one word:

```js
out.feed(c.feed, this.inch ? 4 : 3)
```

Numbers in a program header can be printed the same way: `out.word("", t.diameter)` gives the tool diameter with the
axis format and no letter.

## Modal state

Most G-code words stay in force until changed. RayCAD keeps track of what the program last wrote so the post can leave
repeated words out:

- `out.axis("X", value)` returns `"X12.5"`, or `null` when X would be written the same as last time. Values are
  compared after rounding to the format, so 12.3561 and 12.3564 at 3 decimals count as the same.
- `out.feed(value)` returns `"F800."`, or `null` when the feed has not changed.
- `out.modal(group, word)` returns `word` when it differs from the last word given for that group, else `null`. The
  group is any name you choose: the shipped posts use `"motion"`, `"plane"`, `"distance"`, `"units"`, `"wcs"`,
  `"cycle"` and `"return"`.
- `out.block(...)` leaves out every `null` word, and writes nothing at all when every word is `null`.

So a rapid move in the shipped posts is:

```js
const words = [out.axis("X", m.x), out.axis("Y", m.y), out.axis("Z", m.z)];
if (words.every((w) => w === null)) return;
out.block(out.modal("motion", "G0"), ...words);
```

`out.modal` also records a word without writing it. After `G0 G53 Z0.` the shipped posts call
`out.modal("motion", "G0")` so the next rapid does not repeat `G0`.

When the machine's state is no longer what the program last wrote, make RayCAD forget it with `out.resetModal`:

- `out.resetModal()` forgets everything: every modal group, every axis and the feed. The shipped posts call it right
  after every tool change, so every word is written again.
- `out.resetModal("motion", "Z", "feed", "return")` forgets just those: modal groups by name, `"feed"`, `"axes"` (every
  axis), or one capital letter A to Z (that axis). The shipped posts do this in `onCycleEnd`, because after a canned
  cycle the control's Z and motion mode have changed.

A modal group whose name is a single capital letter cannot be reset by name (the letter means the axis), so give
groups longer names.

## Tool changes

RayCAD does not write a tool change. It tells the post when one is due:

- `section.toolChanged` is `true` for the first section and for every section whose tool number differs from the
  section before it.
- `section.nextTool` is the next section's tool with a different number, or `null` (for pre-selecting the next tool).
- `ctx.tools` lists every tool of the program once, in the order they are first used (for a tool list in the header).

The comparison is by tool number only. Two operations with different tools under the same number count as no tool
change. The setup sheet warns about this case.

Everything else is the post's: the retract before the change, `T.. M6`, the pre-select, restating the modes, starting
the spindle and applying the length offset. In `fanuc.post.js` the sequence in `onSectionStart` is: `retract` (on the
first tool change only, as later ones are retracted at the end of the section before), the optional `M1`, a comment
naming the tool, `T.. M6`, the next tool's `T`, `out.resetModal()`, units, `G0 G90 G54 G17 X.. Y..`, `S.. M3`, then
`G43 Z.. H..`. `onSectionEnd` retracts Z and stops spindle and coolant when the next section changes the tool or the
program ends.

## Canned cycles

A post lists the cycles its control runs in `capabilities.cannedCycles`. The kinds are `drill`, `peck`, `chipBreak`,
`tap`, `bore` and `ream`. Spot drilling is a `drill` cycle.

For each declared cycle RayCAD calls `onCycle` once per hole. Holes in a row with the same kind, left-hand flag and
clearance form a **run**. When the run ends (another move, a new run, or the end of the section), RayCAD calls
`onCycleEnd`, where the post cancels the cycle (`G80` in the shipped posts).

What RayCAD guarantees about a run:

- At the run's first hole the tool is at the run's `clearance` height. If it was higher, RayCAD first calls `onRapid`
  to take it over the hole and then down to the clearance, so that the control's initial level is the clearance.
- After each hole the tool is over that hole at its return level: the R plane (`returnLevel` `"retract"`, G99) or the
  clearance (`"clearance"`, G98). The return level may change from hole to hole.
- `first` is `true` at the run's first hole and at any hole whose cycle values changed (anything but its position and
  its return level), so the post knows when to write the whole cycle block again.

A cycle the post does not declare is turned into plain moves: rapids, `onLinear` calls with `role` `"plunge"` (and
`"retract"` for the feed out of a bore or ream), and an `onDwell` for a dwell at the bottom. For pecking it uses the
move's peck clearance, else the machine's, else 0.5 mm. `generic-iso.post.js` declares no `chipBreak`, so chip-break
holes reach it as plain moves.

Things the post must decide itself, because only it knows the control: whether a dwell or a peck clearance can be
written for that cycle on that control (the shipped posts warn once when they cannot), rigid or floating tapping, and
the spindle direction a tap needs. The shipped posts also check that a tapping feed equals pitch times rpm and stop if
it does not.

## Comments and the setup sheet

`out.comment(text)` writes `(TEXT)`. RayCAD cleans the text so the control can read it: it keeps letters, digits, space
and `. , - + / * = : # _`; every other character (brackets, `;`, `%`, accented letters) becomes a space; runs of spaces
become one; the text is made upper case, except for the dialects `haas-ngc` and `haas-classic`, which keep lower case.
`out.setFormat({ commentMaxLength })` cuts comments to a length. A comment that is empty after cleaning is not written.

`out.raw(line)` writes text exactly as given, with no cleaning and no sequence number. The shipped posts use it for
`%` and for the `O` line, after cleaning the program name with a helper of their own (`cleanText`).

The setup sheet is not written by the post. RayCAD makes it from the setup. It names the post, and for a shipped post
whose `verifiedOn` is empty it carries the same "not been proven on a real machine" notice as the post dialog. When a
post's `verifiedOn` names controls, the setup sheet lists them under "Post proven on".

## Limits

A post runs in a closed box. It has:

- no file, network, clock or random numbers: no `Date`, no `Math.random`, no `console`, no `print`, no timers;
- no `eval`, no `new Function("...")`, no `import` (each post is one self-contained file);
- standard JavaScript objects, regular expressions, `JSON`, `Map` and `Set`. Handlers must not be `async`.

The script engine is QuickJS-NG, built without its system library (`quickjs-libc` is not built; see
`THIRD_PARTY.md`). `Math.sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `atan2` and `hypot` are RayCAD's own, so they give
the same result on every PC.

Every run has limits. Going over one stops posting with an error and no file is written:

| Limit | Value |
|-|-|
| CPU time | 10 s plus 20 microseconds per toolpath move |
| Memory | 64 MB |
| Program size | 1 MB plus 256 bytes per toolpath move |
| Warnings | 1,000 |
| Script file | 8 MB |

The post dialog's Cancel button stops a run at once; nothing is written. The engine checks for cancel and the CPU
limit every 100 steps of the script (a RayCAD change to QuickJS-NG, recorded in `THIRD_PARTY.md`), so a stop can lag
only by one long built-in call such as a very large sort.

## Errors and warnings

A post reports a problem in one of two ways:

- `out.warn(message)`: posting goes on. The warning is listed in the post dialog after posting, and the file is still
  written.
- `out.fail(message)`: posting stops. No file is written. The shipped posts fail rather than write something doubtful,
  for example a spindle speed above the machine's maximum or a coolant mode with no M code.

A mistake in the script itself (a misspelt name, a call on `undefined`) also stops posting. The dialog shows each
error with the post file and line it came from, as "(shop-mill-2.post.js, line 215)". A `throw` of something that is
not an `Error` has no line.

Put `"section " + section.index + " (" + section.name + ")"` in your messages, as the shipped posts do. The dialog finds
"section N" in a message and shows the operation's name in front of it.

RayCAD's own refusals (a feed move without a feed, compensation the post does not support, a tapping cycle the post
does not declare) are shown the same way and name the operation and the move.

## Checking your edited post before you use it

The project's golden files and its G-code reader (`tests/golden/gcode`, `tests/unit/post/roundtrip`) are developer
tools. They run in the project's test suite, not in the app. What you can do in the app:

1. **Post a program you know.** Use a document whose program you have already read line by line. Post it with the
   shipped post and with your copy, to two files, with the same properties.
2. **Compare the two files** line by line, for example with `fc /n first.nc second.nc` in a Windows command prompt.
   Every difference must be one you meant to make. Anything else is a mistake.
3. **Read every warning** the dialog lists.
4. **Look at the program in the G-code viewer** (Show G-code in the post dialog). Each line is linked to the toolpath
   move it came from.
5. Post once in millimetres and once in inches if your shop uses both.
6. Then prove it on the machine: air cut, single block through the first tool, soft material, then metal.

The same post can also be run from the command line with the `cam.post` action of `raycad-cli` (`raycad-cli actions
--search post` lists its arguments), which is handy for posting the same document again after each edit. It refuses
to overwrite an existing file unless told to.

## Recording that a post has been proven

A post records the controls it has been proven on in `verifiedOn`: one entry per control, naming the machine, the
control model and its software version, as `"<machine and control>, software <version>"`. It changes nothing in the
program.

- For **your own post**, add the control to `verifiedOn` once a program from it has gone through the proving steps on
  that control, and keep your own note of what was proven (the program, the date, who ran it). From then on the post
  dialog no longer calls that post unproven, and the setup sheet lists the controls under "Post proven on". Only the
  file's own `verifiedOn` counts: a copy of a post is unproven until its own list names a control.
- For a **shipped post**, report what you found as `docs/post_review/README.md` describes ("Reporting a result"): the
  machine and control with its software version, the post and properties, the program, and what you did and what
  happened. A maintainer adds the control to the post's `verifiedOn` and records the result in the post's file in
  `docs/post_review`; a project test checks that every `verifiedOn` entry is recorded there. Only then does the post
  dialog stop calling that post unproven.

A proof covers the post as it was and the control it ran on. Your copy being proven does not prove the shipped post,
and a later edit needs proving again.

---

# Reference: `post_api.d.ts`

This is every name in `include/ray/post_api.d.ts` (the TypeScript description of what a post sees; version 1), with
what RayCAD actually does. "Output units" means millimetres or inches, as chosen in the post dialog
(`ctx.units`). All positions are in the setup's work coordinates.

## `definePost(post: PostDefinition): void`

The one function a post calls at its top level, exactly once, with an object. Calling it twice, or not at all, is an
error. The object is the post: its declaration and its handlers. Every shipped post ends with `definePost({ ... });`.

## `PostDefinition`

| Member | Type | Meaning |
|-|-|-|
| `title` | string | The name the post dialog shows. Required. |
| `vendor` | string | Who wrote the post. RayCAD shows it nowhere today; it may be left out. The shipped posts say `"RayCAD"`. |
| `dialect` | string | The control family. The listed names are `"haas-ngc"`, `"haas-classic"`, `"fanuc"`, `"mazak-smooth"`, `"mazak-matrix"` and `"generic-iso"`; any other text is allowed. Its only effect today: comments keep lower case for `haas-ngc` and `haas-classic`, and are upper case for every other dialect. Required. |
| `fileExtension` | string | The program file's extension, starting with a dot, for example `".nc"`. Required. |
| `apiVersion` | `1` | The script API version. RayCAD refuses a post that asks for a later version. Required. |
| `verifiedOn` | string[], optional | The controls a program from this post has been run on (see "Recording that a post has been proven"). Absent or empty: not proven. Each entry must be non-empty text. |
| `capabilities` | object | What the control can do; RayCAD shapes the moves to fit (next table). Required. |
| `properties` | `Record<string, PropertySpec>` | The post's settings, shown in the post dialog under "Post properties", in the order written. May be left out. |
| `onProgramStart` ... `onProgramEnd` | functions | The handlers (see "Handlers" below). |

Example, from `fanuc.post.js`:

```js
definePost({
  title: "FANUC machining centre (0i-MF / 30i-MB class)",
  vendor: "RayCAD",
  dialect: "fanuc",
  fileExtension: ".nc",
  apiVersion: 1,
  verifiedOn: [],
  ...
```

### `capabilities`

| Member | Type | Meaning |
|-|-|-|
| `arcs` | `"IJK"`, `"R"` or `"none"` | How the control takes arcs. With `"none"` every arc reaches `onLinear` as lines within 0.001 mm. With `"R"` RayCAD also splits every arc so each piece is under 180 degrees. The post writes the I, J, K or R words itself from the `ArcMove`. Required. |
| `helical` | boolean | Whether the control cuts helical arcs (an arc that also moves along the plane's normal axis). `false`: helices reach `onLinear` as lines. Required. |
| `maxArcDegrees` | whole number, 1 to 360 (degrees) | The largest arc in one block. 360 allows full circles; 180 or 90 makes RayCAD split arcs into equal pieces. Required. |
| `cannedCycles` | `CycleKind[]` | The cycles the post writes as canned cycles. The others are turned into plain moves, except `tap`, which stops posting. Required (may be `[]`). |
| `toolLengthProbe` | boolean, optional | Default `false`. RayCAD reports it with the post and changes nothing in the program for it. |
| `cutterComp` | boolean | Whether the post writes cutter compensation (G41/G42). `false`: a toolpath that uses compensation in the control stops posting. Required. |
| `arcPlanes` | array of `"XY"`, `"XZ"`, `"YZ"`, optional | The planes the control cuts arcs in. Default: all three. An arc in another plane reaches `onLinear` as lines within 0.001 mm. |
| (`rigidTap`) | boolean, not declared | Removed from `post_api.d.ts` on 2026-11-29: RayCAD never acted on it. The shipped posts still set it; that is accepted and changes nothing. Rigid or floating tapping is the post's choice (the FANUC post decides from its `tapping` property and `ctx.machine.rigidTapping`). |
| `helicalPlanes` | array of `"XY"`, `"XZ"`, `"YZ"`, optional | The planes the control cuts helical arcs in. Default: all three. |

Example, from `fanuc.post.js` (helices only in G17, so helices in other planes come as lines):

```js
capabilities: {
  arcs: "IJK",
  helical: true,
  maxArcDegrees: 360,
  cannedCycles: ["drill", "peck", "chipBreak", "tap", "bore", "ream"],
  rigidTap: true,
  cutterComp: true,
  arcPlanes: ["XY", "XZ", "YZ"],
  helicalPlanes: ["XY"],
},
```

`generic-iso.post.js` uses `maxArcDegrees: 180` and leaves `chipBreak` out of `cannedCycles`.

### `properties` and `PropertySpec`

Each property is a setting the user can change in the post dialog. The key is its name in the script
(`ctx.properties.<key>`).

```
type PropertySpec =
  | { type: "bool"; title; default: boolean; group?; description? }
  | { type: "int" | "number"; title; default: number; min?; max?; group?; description? }
  | { type: "enum"; title; default: string; values: string[]; group?; description? }
  | { type: "string"; title; default: string; group?; description? };
```

| Member | Meaning |
|-|-|
| `type` | `"bool"` (a tick box), `"int"` (a whole number), `"number"`, `"enum"` (one of `values`) or `"string"` (free text). |
| `title` | The label in the dialog. Required. |
| `default` | The value when nobody changes it. It must suit the type: whole numbers for `int`, one of `values` for `enum`, and inside `min` and `max`. |
| `min`, `max` | For `int` and `number`: the allowed range. A value outside it is refused when posting. |
| `values` | For `enum`: the choices, at least one. |
| `group` | A heading word. The dialog puts it in front of the description ("Tool change: ..."). |
| `description` | The help text under the field. |

Properties have no units. A number property means whatever the post makes of it; RayCAD does not convert it between
millimetres and inches.

RayCAD adds three properties to every post that does not declare them itself:

- `lineEnding`: enum `"crlf"` (the default) or `"lf"`. RayCAD writes every line, the last one included, with it.
- `includeDate`: bool, default `false`. When on, the post dialog gives the post today's date in `ctx.date`.
- `subprograms`: bool, default `false`. When on, RayCAD writes repeated work once: the moves of an operation that
  come out the same text on several parts (a setup on several work offsets) go into one subprogram after the end of
  the main program (`M30`), ending in `M99`, and each part calls it. FANUC, Mazak and generic ISO dialects call
  `M98 P<number>` with the subprogram as `O<number>` (the program number plus 1, 2 ...); the Haas dialects call a
  local subprogram, `M97 P<label>` with the subprogram at `N<label>` (90001, 90002 ...). RayCAD resets the post's
  modal state before each operation's moves while it is on, so that the moves of every part come out the same. A
  pattern's parts are moved copies, so their moves differ and are not made subprograms. A warning says how many
  subprograms were made. The post itself does nothing for this; it only sees the property in `ctx.properties`.

A post may declare them with its own default, but with the same type (and only `"crlf"` and `"lf"` as values).

Example, from `fanuc.post.js`:

```js
toolChangeRetract: { type: "enum", title: "Retract before tool change", default: "G28", values: ["G28", "G53", "none"],
  group: "Tool change", description: "G91 G28 Z0. (reference position, then G90), G0 G53 Z0. (machine zero), or " +
    "nothing when the builder's M6 macro retracts Z itself." },
```

### Handlers

Each handler is a function member of the `PostDefinition`. `this` in every handler is that object. Every handler
gets the `Writer` (`out`) as its last argument. A handler must not return a promise.

| Handler | Called | Needed? |
|-|-|-|
| `onProgramStart(ctx, out)` | Once, before the first section. Program leader, number, header comments, safe start. | No: skipped when absent. |
| `onSectionStart(section, ctx, out)` | At the start of each section (operation): tool change, work offset, spindle, coolant, the move to the start point. | No. |
| `onRapid(m, out)` | For each rapid move. `m` is a `MoveXYZ`. | When the program has a rapid. |
| `onLinear(m, out)` | For each feed move in a straight line, and for each line RayCAD makes from an arc or an undeclared cycle. `m` is a `MoveXYZ` with `feed`, `role` and `comp`. | When the program has one. |
| `onArc(m, out)` | For each arc, or each piece of a split arc. `m` is an `ArcMove`. | When the program has an arc the post's capabilities allow. |
| `onCycle(c, out)` | For each hole of a declared canned cycle. `c` is a `CycleMove`. | When the program has a declared cycle. |
| `onCycleEnd(out)` | When a run of declared cycles ends. | No: skipped when absent. |
| `onDwell(seconds, out)` | For a dwell: a dwell move of the toolpath, or the dwell at the bottom of an undeclared cycle. `seconds` is a number of seconds. | When the program has one. |
| `onSectionEnd(section, ctx, out)` | At the end of each section. | No. |
| `onProgramEnd(ctx, out)` | Once, after the last section. | No. |

A post without a handler the program needs stops with "the post has no onLinear handler, and the program needs one"
(for example). A member with one of these names that is not a function is an error in the declaration.

Example, `onDwell` from `fanuc.post.js`:

```js
onDwell(seconds, out) {
  if (this.dwellUnits === "X-seconds") {
    out.block("G4", out.word("X", seconds, { decimals: 3 }));
  } else {
    out.block("G4", out.word("P", Math.round(seconds * 1000), { decimals: 0, forceDecimalPoint: false }));
  }
},
```

## `CycleKind`

`"drill" | "peck" | "chipBreak" | "tap" | "bore" | "ream"`: the kind of a canned cycle, as listed in
`capabilities.cannedCycles` and given in `CycleMove.kind`. In ISO terms: drill is G81 (G82 with a dwell; spot drilling
too), peck G83, chipBreak G73, tap G84 (G74 when left-hand), bore and ream G85 (G89 with a dwell). Which code is written
is the post's choice.

## `MoveRole`

`"cut" | "plunge" | "ramp" | "leadIn" | "leadOut" | "link" | "retract" | "approach"`: what a feed move is for, as the
toolpath says. It is given in `onLinear`'s `m.role`. Lines RayCAD makes from an undeclared cycle are `"plunge"` going
down and `"retract"` feeding out of a bore or ream. No shipped post uses it; the host's test post
(`tests/unit/post/posts/plain-test.post.js`) writes a comment after a feed-out:

```js
out.block(out.modal("motion", "G1"), ...w, out.feed(m.feed), m.role === "retract" ? "(OUT)" : null);
```

## `MoveXYZ`

| Member | Units | Meaning |
|-|-|-|
| `x`, `y`, `z` | output units | The end point of the move, in the setup's work coordinates. |

This is `onRapid`'s argument. `onLinear` gets the same with three more members:

| Member | Units | Meaning |
|-|-|-|
| `feed` | output units per minute (mm/min or in/min) | The feed. Always more than 0. |
| `role` | `MoveRole` | What the move is for. |
| `comp` | `0`, `1` or `2` | Cutter compensation in the control: 0 off (G40), 1 left (G41), 2 right (G42). Only non-zero when the post declares `cutterComp`. |

Example, the end of `onLinear` in `fanuc.post.js`:

```js
out.block(compWord !== null ? out.modal("plane", "G17") : null, compWord, out.modal("motion", "G1"), x, y, z,
  compWord !== null && m.comp !== 0 ? "D" + this.d : null, out.feed(m.feed));
```

## `ArcMove`

An arc, or one piece of an arc RayCAD has split. It has `x`, `y`, `z` (the end point) and:

| Member | Units | Meaning |
|-|-|-|
| `cw` | boolean | `true` for G2, `false` for G3, seen from the positive end of the plane's normal axis: from +Z for XY, from +Y for XZ, from +X for YZ. |
| `plane` | `"XY"`, `"XZ"`, `"YZ"` | The arc's plane (G17, G18, G19). |
| `cx`, `cy`, `cz` | output units | The centre, absolute. The coordinate along the plane's normal is the piece's start. |
| `i`, `j`, `k` | output units | The centre minus the piece's start point (0 along the plane's normal). |
| `radius` | output units | The distance from the start to the centre. Always positive. |
| `sweepDegrees` | degrees, more than 0, up to 360 | How far this piece turns. 360 is a full circle (end point equal to start point). |
| `feed` | output units per minute | The feed. |
| `comp` | `0`, `1` or `2` | Cutter compensation, as for `onLinear`. |

The start point is not given: it is where the previous move ended, so the post keeps it (the shipped posts keep
`this.pos`). An `ArcMove` has no `role`.

Example, the centre words in `fanuc.post.js`:

```js
const centre = { XY: [out.word("I", m.i), out.word("J", m.j)], XZ: [out.word("I", m.i), out.word("K", m.k)],
  YZ: [out.word("J", m.j), out.word("K", m.k)] }[m.plane];
out.block(plane, out.modal("motion", m.cw ? "G2" : "G3"), ...this.arcAxes(m.plane, m, out), ...centre,
  out.feed(m.feed));
```

For R output the shipped posts split each arc into pieces of at most 90 degrees themselves (`arcPieces`, using `cx`,
`cy`, `cz`, `radius` and `sweepDegrees`) and write `out.word("R", m.radius)`.

## `CycleMove`

One hole of a declared canned cycle, given to `onCycle`.

| Member | Units | Meaning |
|-|-|-|
| `kind` | `CycleKind` | The cycle. |
| `x`, `y` | output units | The hole. |
| `top` | output units, a Z | The top of the hole. |
| `bottom` | output units, a Z | The bottom of the hole (the cycle's Z word). |
| `retract` | output units, a Z | The R plane: the tool rapids down to it and feeds from it. |
| `clearance` | output units, a Z | The initial level: where the tool is at the run's first hole, and where G98 returns. |
| `returnLevel` | `"retract"` or `"clearance"` | Where the tool goes after this hole: the R plane (G99) or the clearance (G98). It may change from hole to hole. |
| `feed` | output units per minute | The feed into the hole (and out of it for tap, bore and ream). For a tap it is pitch times rpm. |
| `peck` | output units | The peck depth (Q), a positive step, the first peck measured from the R plane. 0: drill in one feed. |
| `peckClearance` | output units | The G83 re-entry clearance or G73 back-off. 0: the control's own setting; write nothing. |
| `dwellSeconds` | seconds | The dwell at the bottom. 0: none. |
| `pitch` | output units per revolution | For a tap, the thread pitch. 0 for the other kinds. |
| `leftHand` | boolean | For a tap, a left-hand thread (G74 instead of G84). |
| `first` | boolean | The run's first hole, or a hole whose cycle values (all but its position and its return level) changed. |

The heights are in order: `bottom` < `top` <= `retract` <= `clearance`. RayCAD refuses a cycle that is not.

Example, from `fanuc.post.js` (the first hole of a run):

```js
out.block(out.modal("plane", "G17"), out.modal("return", c.returnLevel === "clearance" ? "G98" : "G99"),
  out.modal("cycle", code), out.axis("X", c.x) || out.word("X", c.x), out.axis("Y", c.y) || out.word("Y", c.y),
  words.Z, words.R, words.Q, words.P, c.kind === "tap" ? tapFeed() : out.feed(c.feed));
```

with `words.Z = out.word("Z", c.bottom)` and `words.R = out.word("R", c.retract)`. It writes, in a golden test
program, `G99 G83 X28.75 Y16.5 Z-2.983 R17. Q3. F180.`. `top` is not used by any shipped post; the host's test post
writes it in a comment.

## `ToolInfo`

A tool as the post sees it, in `section.tool`, `section.nextTool` and `ctx.tools`.

| Member | Units | Meaning |
|-|-|-|
| `number` | whole number | The tool number (T). |
| `lengthOffset` | whole number | The length offset number (H). |
| `diameterOffset` | whole number | The diameter offset number (D). |
| `type` | string | One of `flatEndMill`, `ballEndMill`, `bullEndMill`, `chamferMill`, `faceMill`, `spotDrill`, `drill`, `tap`, `reamer`, `boringBar`, `threadMill`, `engraveCutter`. |
| `diameter` | output units | The tool diameter. |
| `cornerRadius` | output units | The corner radius. |
| `fluteLength` | output units | The flute length. |
| `flutes` | whole number | The number of flutes. |
| `description` | string | The tool's name in the library. |
| `holderDescription` | string | The holder's name, or `""` when the operation has no holder. |
| `stickOut` | output units | The tool's stick-out from the holder, as the operation sets it. |
| `threadSpec` | string | For a tap or thread mill, its thread as the library gives it. |

Example, the tool list in the header of `fanuc.post.js`:

```js
for (const t of ctx.tools) {
  out.comment("T" + t.number + " D" + out.word("", t.diameter) + " " + t.type + " " + t.description);
}
```

which writes, for example, `(T1 D50. FACEMILL 50 MM FACE MILL)`. The shipped posts also use `lengthOffset`
(`"H" + t.lengthOffset`), `diameterOffset` (the D word with G41/G42) and `holderDescription` (in the tool change
comment). `cornerRadius`, `fluteLength`, `flutes`, `stickOut` and `threadSpec` are not used by any shipped post.

## `Section`

One operation of the setup, in `onSectionStart`, `onSectionEnd` and `ctx.sections`.

| Member | Units | Meaning |
|-|-|-|
| `index` | whole number | Its place in `ctx.sections`, counting from 0. Suppressed operations are not counted. |
| `name` | string | The operation's name. |
| `opType` | string | The operation type: `face`, `contour2d`, `pocket2d`, `adaptive2d`, `slot`, `chamfer2d`, `engrave`, `threadmill` or `drill`. |
| `tool` | `ToolInfo` | The operation's tool. |
| `toolChanged` | boolean | The first section, or a different tool number from the section before. |
| `nextTool` | `ToolInfo` or `null` | The next section's tool with a different number; `null` when none follows. |
| `rpm` | revolutions per minute | The spindle speed as the operation sets it (it may have decimals; the shipped posts round it). |
| `clockwise` | boolean | Spindle direction: `true` for M3, `false` for M4. |
| `coolant` | `"off"`, `"flood"`, `"mist"`, `"through"`, `"air"` | The operation's coolant. `"through"` is through-spindle coolant. |
| `start` | `MoveXYZ`, output units | Where the toolpath starts: the point the post moves to in `onSectionStart`. |
| `clearanceZ` | output units, a Z | The operation's clearance plane, a Z in the setup's work coordinates: where the operation's toolpath starts. The plane to go up to before a reference return or a tool change. |
| `minZ`, `maxZ` | output units | The lowest and highest Z of the section's moves and start point (a cycle counts its R plane and clearance). |
| `cutDistance` | output units | The length of the feed moves. |
| `estimatedSeconds` | seconds | A rough time: feed moves at their feed, rapids at the machine's slowest rapid rate (left out when the machine gives none), and dwells; no acceleration. It is not the cycle-time estimate the CAM tree shows. |

**Note on `clearanceZ`.** It is a Z in the setup's work coordinates, wherever work zero is. The clearance height you
enter in the operation panel is measured from a reference (the stock top for most types, the highest hole top for
drilling, work zero for engraving; the panel shows which); RayCAD adds the reference and gives the post the result,
the same plane the toolpath starts at. The shipped posts use it in `retract` to move the tool straight up in Z before
a G28 or G53 retract, when the tool is below it; before a tool change they take the higher of this section's and the
next section's `clearanceZ`, since a reference return may move X and Y on some controls. Until 2026-11-29 RayCAD gave the height as entered, which was the
plane only when work zero was at the reference; a post written against that older value needs no change.

Example, `onSectionEnd` in `fanuc.post.js` (retract and stop only when the tool changes next or the program ends):

```js
const next = ctx.sections[section.index + 1];
const last = next === undefined;
if (!last && !next.toolChanged) return;
```

and from `onSectionStart`: `out.block("S" + rpm, section.clockwise ? "M3" : "M4")`, `this.coolantOn(section.coolant,
out)`, and `out.axis("X", section.start.x)`. `opType`, `minZ`, `maxZ`, `cutDistance` and `estimatedSeconds` are not
used by any shipped post; the host's test post (`tests/unit/post/posts/iso-test.post.js`) prints them in comments.

## `ProgramContext`

The whole program, given as `ctx` to `onProgramStart`, `onSectionStart`, `onSectionEnd` and `onProgramEnd`.

| Member | Units | Meaning |
|-|-|-|
| `programNumber` | whole number | The setup's program number, or the one entered in the post dialog. |
| `programComment` | string | The setup's program comment (the post dialog's "Program comment"); `""` when none. |
| `documentName` | string | The document's name without `.raycad`. |
| `setupName` | string | The setup's name. |
| `userName` | string | Always `""` in this version: the app does not fill it. |
| `units` | `"inch"` or `"mm"` | The output units chosen in the post dialog. |
| `workOffset` | whole number | The setup's work offset: 1 is G54, 2 is G55, and so on. The post decides the code. |
| `date` | string or `null` | The date as `YYYY-MM-DD` when `includeDate` is on and a date was given (the post dialog gives today's); otherwise `null`. With `includeDate` on and no date (the command-line `cam.post` gives none) it is `null` and a warning says so. |
| `machine` | object | The machine definition the document holds for the setup (next table). |
| `properties` | `Record<string, boolean \| number \| string>` | The value of every property, after the machine's defaults and the dialog's choices. `bool` gives a boolean, `int` and `number` a number, `enum` and `string` a string. |
| `tools` | `ToolInfo[]` | Every tool in the program once, in first-use order. |
| `sections` | `Section[]` | Every section, in program order. |

`ctx.machine`:

| Member | Units | Meaning |
|-|-|-|
| `name` | string | The machine definition's name. |
| `model` | string | Its model; may be `""`. |
| `maxRpm` | revolutions per minute | The spindle's highest speed; 0 when not known. |
| `rigidTapping` | boolean | Whether the machine definition says rigid tapping. |
| `hasToolSetter` | boolean | Whether it says a tool setter is fitted. |
| `travel` | `Record<string, [number, number]>`, output units | Each axis's travel, `[min, max]`, keyed by its letter (`travel.X`). |
| `controlDialect` | string | The dialect the machine definition gives for its control. |
| `maxBlockNumber` | whole number | The highest N number the control takes; 0 = not known. |
| `maxProgramNameLength` | whole number, characters | The longest program name the control takes; 0 = not known. |

Example, from `onProgramStart` in `fanuc.post.js`:

```js
const name = "O" + String(number).padStart(digits, "0");
if (ctx.machine.maxProgramNameLength > 0 && name.length > ctx.machine.maxProgramNameLength) {
  out.fail("program name " + name + " is longer than the machine's limit of " + ctx.machine.maxProgramNameLength +
    " characters (machine definition maxProgramNameLength)");
}
```

and `if (ctx.date !== null) out.comment("Posted " + ctx.date);`. The shipped posts also use `units`, `workOffset`,
`programComment`, `documentName`, `setupName`, `machine.name`, `machine.maxRpm` and `machine.rigidTapping`.
`userName`, `model`, `hasToolSetter`, `travel`, `controlDialect` and `maxBlockNumber` are not used by any shipped post
(`maxBlockNumber` reaches them through `out.sequence.max`).

## `Writer`

The `out` object: everything a post writes goes through it. One `out` serves the whole run.

### `block(...words)`

Joins the words that are not `null`, `undefined` or `""` with one space and writes them as one line. Writes nothing
when there are none. With sequence numbers on, the line starts with `N<number>`. Returns nothing.

```js
out.block("T" + t.number, "M6");            // T1 M6
out.block(out.modal("motion", "G0"), out.axis("Z", section.start.z));
```

### `comment(text)`

Writes `(TEXT)`, cleaned as described in "Comments and the setup sheet", cut to `commentMaxLength`. Writes nothing
when nothing is left. Comments never take a sequence number.

```js
out.comment(section.name);
```

### `raw(line)`

Writes the text exactly as given, one line for each line of text (split at line breaks). No cleaning, no sequence
number. An empty string writes an empty line.

```js
out.raw("%");
```

### `modal(group, word)`

Returns `word` when it differs from the last word given for `group` (or the group was reset), else `null`. Either way
`word` becomes the group's last word. See "Modal state".

```js
out.modal("plane", { XY: "G17", XZ: "G18", YZ: "G19" }[m.plane])
```

### `axis(letter, value)`

`letter` is one letter A to Z (lower case is made upper case); `value` is in output units. Returns the word, for
example `"X12.5"`, formatted with the axis format (the output units' decimals and `out.setFormat`), or `null` when the
rounded value equals the last one written for that letter. The value must be a finite number within 1e10.

```js
out.axis("X", m.x)
```

To write an axis even when it has not changed, the shipped posts fall back to `out.word`:
`out.axis("X", c.x) || out.word("X", c.x)`.

### `word(letter, value, fmt?)`

Always returns the word: `letter` (up to 8 characters, no spaces; may be `""`) followed by the number. Without `fmt`,
the number has the axis format. With a `FormatSpec`, it has that format (see `FormatSpec`).

```js
out.word("Z", 0)                                   // "Z0."
out.word("Q", c.peck)                              // "Q3."
out.word("X", seconds, { decimals: 3 })            // "X1.5"
```

### `feed(value, decimals?)`

`value` in output units per minute. Returns `"F..."` with the feed format, or `null` when it rounds the same as the last
feed written. `decimals` (0 to 6) gives this one word its own number of decimals; a feed written with other decimals
than the last one counts as changed.

```js
out.feed(m.feed)
out.feed(c.feed, this.inch ? 4 : 3)      // a tapping feed
```

### `resetModal(...groups)`

With no arguments, forgets every modal group, every axis and the feed, so the next word of each is written. With
names, forgets just those: a modal group's name, `"feed"`, `"axes"` (every axis) or one capital letter A to Z (that
axis). It does not touch sequence numbers.

```js
out.resetModal();                                       // after a tool change
out.resetModal("motion", "Z", "feed", "return");        // after G80
```

### `setFormat(f: OutputFormat)`

Changes the output format for the rest of the run. Members left out keep their value. It also forgets every axis and
the feed, so they are written again in the new format.

```js
out.setFormat({ axisDecimals: 3, feedDecimals: 1, trailingZeros: "trim", commentMaxLength: 0 });
```

### `sequence`

The sequence number (N word) settings. Read and set them like plain values:

| Member | Default | Meaning |
|-|-|-|
| `enabled` | `false` | Number blocks. |
| `start` | 10 | The first number. Setting it also starts the count again. 0 or more. |
| `increment` | 10 | The step. 1 or more. |
| `onlyOnToolChange` | `false` | Number only the first block written in `onSectionStart` of a section that changes the tool. |
| `max` | the machine definition's `maxBlockNumber` | Past this number the numbers start again from `start`. 0: no limit. |

Only `block` lines are numbered, never `comment` or `raw` lines. Example, from `fanuc.post.js`:

```js
out.sequence.enabled = p.sequenceNumbers !== "off";
out.sequence.onlyOnToolChange = p.sequenceNumbers === "toolChange";
out.sequence.start = p.sequenceStart;
out.sequence.increment = p.sequenceIncrement;
if (out.sequence.max === 0) out.sequence.max = 99999;
```

### `warn(message)`

Records a warning; posting goes on. The post dialog lists it after posting. A warning longer than 1,000 bytes is cut
and ends in `...`. More than 1,000 warnings in one run stops posting. The shipped posts warn once per program, not once
per hole, with a small helper (`warnOnce`).

```js
out.warn("program number " + name + ": numbers 8000-9999 are often edit-protected on FANUC controls " +
  "(parameter 3202) and used for builder macros [F1, unverified]");
```

### `fail(message)`

Stops posting with `message`, prefixed with the post file and line. No file is written. `try` and `catch` in the
script cannot stop it.

```js
if (!(section.rpm > 0)) out.fail("section " + section.index + " (" + section.name + ") has no spindle speed");
```

## `FormatSpec`

The format of one `out.word`:

| Member | Meaning |
|-|-|
| `decimals` | Digits after the decimal point, 0 to 6. Required. |
| `trimZeros` | Drop trailing zeros of the fraction. |
| `forceDecimalPoint` | Write a decimal point even when no digit follows it (`12.`). |
| `leadingZero` | Write `0.5`, not `.5`. |
| `scale` | Multiply the value by this before rounding, for example 1000 for seconds to milliseconds. |

Members left out take the axis format's value: `trimZeros` on (off with the trailing-zero style `"all"`),
`forceDecimalPoint` on, `leadingZero` on, `scale` 1. That is why `{ decimals: 0 }` alone still writes `P1500.`, and the
shipped posts add `forceDecimalPoint: false` for a whole-number P word. The trailing-zero style `"one"` does not apply
to a word with its own format.

## `OutputFormat`

The argument of `out.setFormat`. Every member is optional.

| Member | Default | Meaning |
|-|-|-|
| `axisDecimals` | 3 (mm), 4 (inch) | Decimals of `out.axis`, and of `out.word` without a format. 0 to 6. |
| `feedDecimals` | 1 (mm), 2 (inch) | Decimals of `out.feed`. 0 to 6. |
| `trailingZeros` | `"trim"` | `"trim"`: `X12.` `X12.5`; `"one"`: `X12.0` `X12.5`; `"all"`: `X12.000` `X12.500`. It applies to `out.axis`, `out.feed` and `out.word` without a format. A decimal point is always written. |
| `commentMaxLength` | 0 | Comments are cut to this many characters (0 to 1000); 0 = no limit. |
