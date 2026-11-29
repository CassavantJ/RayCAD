# Proving checklist: benchmark parts BP1 to BP3

For the machinist who runs a benchmark program for the first time (task T-105). Read [README.md](README.md) first:
**no program has been run on any control, and the posts and machine definitions are unverified.** This checklist
does not make a program safe; it is the order in which to find out whether it is, with the least at stake at each
step. Stop at the first thing you do not understand or that does not match, and report it (below).

The programs: `tests/golden/benchmarks/BPn/<post>/BPn_OPk.nc` (OP1 the first setup, OP2 the second, turned over). The
setup sheets beside them (`setupsheet/BPn_OPk.html`, open in a browser) list the tools, holders, stick-outs, offsets,
work offset, stock and every operation with its deepest Z, speeds and feeds. `program.md` has the same with the
reasons for the cutting values; `codes.md` lists every G and M code each program uses. Run only the program made for
your machine: BP1 `haas-ngc`, BP2 `mazak-smooth`, BP3 `fanuc` (README, "Which programs are meant for which machine").

## 1. At the desk, before the machine

- [ ] Read the whole program once. Check the header: program number (`O1001`, `O2001`, `O3001` and `...2` for OP2), the
      tool list, units `G20` (inch).
- [ ] Take your post's section below and the codes in `codes.md` for your program to the control's programming
      manual. Every code must mean on your control what the section says the post assumes. Mark anything the manual
      does not confirm.
- [ ] Compare the shipped machine definition (named in the program header and on the setup sheet) with your machine:
      travels, maximum spindle speed, rigid tapping (installed or not), tool changer capacity, and how the control
      returns Z for a tool change. The definitions are generic and unverified.
- [ ] Check the tools against what you have. Every tool is listed with diameter, flutes, stick-out and holder on the
      setup sheet; BP2 uses two tools defined only in its document (31/64 in drill, 1/2 in reamer). Substitute only
      with the same diameter and type, and say so in your report.
- [ ] Check every spindle speed against your machine's maximum and every feed against what your shop would run (the
      values are the app's calculator on the library's generic presets, unreviewed: `program.md`, last table). Lower
      them in the program if in doubt and note it; RayCAD's goal is no hand edits, but proving comes first.
- [ ] Tool length offsets are `H` = tool number on every post (`G43 H1` for T1 ...). Cutter compensation (BP3 OP1
      only, the "Finish profile" operation): `G41 D2`; register D2 must hold the radius of T2 (0.250 in) or, if your
      control is set to take diameters, its diameter (0.500 in). The toolpath is programmed on the contour itself:
      with D2 empty the tool centre runs on the part's edge and cuts 0.25 in into the part all round.
- [ ] The work offsets: OP1 uses G54, OP2 uses G55 (both in the same program set, so they can stay set together).

## 2. Setting up

- [ ] Vise and parallels. The stock sits in a 6 in vise on parallels (12.3: "held in a 6-inch vise"); X along the
      stock's long side. **BP1 and BP3 OP1 drill and tap through the bottom of the stock** (the program comment says
      "PARALLELS CLEAR OF HOLES"): place the parallels so no hole is over them. The holes' X and Y are in the programs
      (`G81`/`G83`/`G84` blocks) and on the setup sheet's drawing of the part in RayCAD.
- [ ] OP1 work zero (G54): X0 Y0 at the front left corner of the saw-cut blank, Z0 on the blank's top (stock corner 0
      in RayCAD). The program faces 0.03 in (BP1, BP3) or 0.05 in (BP2) off the top first.
- [ ] OP2 work zero (G55): the part is turned over about the X axis (its back edge comes to the front, left stays
      left), on its machined top face. X0 Y0 is the machined corner that is now front left; Z0 is the **finished**
      face, which is below the top of the part as it sits by the bottom skin left in OP1: 0.095 in for BP1 and BP3,
      0.05 in for BP2. Measure the part's height after OP1 and set Z0 = top of part - skin. The facing operation of
      OP2 takes the skin off down to Z0.
- [ ] Tool lengths measured or set as your shop does; stick-outs as on the setup sheet (each holder's gauge length is on
      the sheet: the stick-out is from it).

## 3. Air cut above the part

Run the whole program (OP1, then OP2 separately) with the work offset's Z raised so that nothing reaches the part.

- [ ] Raise Z by at least 2.0 in more than the deepest Z on the setup sheet (OP1 deepest Z: BP1 -0.848, BP2 -1.304,
      BP3 -1.076 in), by your control's work-offset or Z-shift method. Remove the stock, or leave it and raise Z more.
- [ ] Rapid override low (25 % or less), feed override at 100 % unless you want to slow it, coolant off if you like.
      Spindle on (it checks the S and M3 words).
- [ ] Watch at every tool change: the tool goes up first (your post's section says how), the right tool comes in, the
      length offset with the matching H is applied before the first Z move down, X and Y are reached at clearance
      height before Z comes down.
- [ ] Watch every canned cycle: it starts at the initial level, goes to the R plane, the depth is where the setup sheet
      says (shifted), and it returns as G98/G99 say. Taps: the spindle reverses at the bottom.
- [ ] Watch the helical moves (helix entries of the pockets and counterbores; BP2's thread milling) and BP3's `G41`
      lead-in: compensation must switch on on the straight lead before the contour and off (`G40`) on the straight
      lead after it, with no alarm.
- [ ] Note the run time against the setup sheet's estimate (the estimate assumes slow accelerations).

## 4. Single block through the first tool, at the real height

- [ ] Restore the work offset Z. Single block on, rapid override 5 to 25 %, feed override low, hand on feed hold.
- [ ] Step through the start of the program and the whole of the first tool's operation (facing, for every part),
      checking the distance to go before each move down. Stop after the second tool change has positioned the second
      tool above the part.
- [ ] Then run the rest at reduced feed override with single block off, or keep single block through each new tool's
      first plunge, as your shop does.

## 5. A first article in wax or foam

- [ ] Machinable wax or tooling foam blanks of the stock size (BP1 6.25 x 4.25 x 0.75 in, BP2 3.25 x 3.25 x 2.1 in,
      BP3 4.25 x 2.25 x 1.0 in). The programs are as for metal; run them at a lower feed override if the wax tears,
      with coolant off if the wax or the machine needs it. Taps and the reamer can be run but say nothing about thread
      or bore quality in wax.
- [ ] Turn the part over for OP2 exactly as in section 2 and run OP2.
- [ ] Measure the wax part against the model (the `.raycad` document, or `parts.md`): outline, pocket sizes and depths,
      hole positions, step, slot, chamfers. A wrong position here is a work-offset or post problem, not a cutting one.

## 6. Metal

- [ ] The material of section 12.3: 6061-T6 (BP1, BP2), 4140 pre-hard 28-32 HRC (BP3).
- [ ] First roughing tool at 50 % feed override, raised as chips and sound allow. Watch the adaptive roughing's load
      and the steel contouring of BP3.
- [ ] BP1: the perimeter leaves four small tabs on the walls at the plate's bottom (see `parts.md`); remove them before
      OP2, whose perimeter chamfer runs over that edge.
- [ ] Measure against the 12.3 tolerances: general +/-0.005 in; the reamed 0.500 hole (BP2) +0.0005/-0; pocket depths
      +/-0.002 in; threads with go/no-go gauges (1/4-20 UNC 2B, M6x1 6H, 3/8-16 UNC 2B, #10-32 UNF 2B).

## 7. Reporting

Report every step's result, the good and the bad, as `docs/post_review/README.md` "Reporting a result" asks: machine,
control and software version, the post, the program and RayCAD commit, what you changed, and each line that was
wrong with what the control did. A result goes into `docs/proving/results.md` (T-105) and the post's "Review record";
only then may a maintainer add the control to the post's `verifiedOn`.

---

# The posts, as the benchmark programs use them

Each section lists what the post writes in these programs (from `codes.md`; all parts, all setups) and what to watch
for. The post's own review page in `docs/post_review/` cites the documentation behind each block and lists every
point that could not be confirmed: read it with this. Common to every post: inch (`G20`), absolute (`G90`), feed per
minute (`G94`), XY plane (`G17`), `G43 H<tool>` lengths, flood coolant `M8`/`M9`, spindle `M3`/`M5`, `T<n> M6` tool
changes, `M30` end, `%` at both ends, comments in parentheses. Arcs are `G2`/`G3` with `I J` (centre minus start);
helices are `G2`/`G3` with `Z`. Cycles: spot and plain drilling `G81`, peck drilling `G83 Q`, tapping `G84`, reaming
`G85` (feeds out), each ended by `G80`, with `G98`/`G99` returns.

## Haas NGC (`haas-ngc`): BP1 is assigned here

Writes: G00 G01 G02 G03 G17 G20 G40 G41 G43 G49 G53 G54 G55 G80 G81 G83 G84 G85 G90 G94 G98 G99 G187; M03 M05 M06 M08
M09 M30; words D F H I J O P Q R S T X Y Z. Source: `docs/post_review/haas-ngc.md` (Haas workbook 2015; NGC unverified).

- [ ] `G187 P2` after the safe start (the machine definition's smoothing "medium"); `G187` alone before `M30`. Is
      medium right for these parts, and does your control take `P`?
- [ ] Tool change: `G00 G53 G49 Z0.` (machine Z zero, length offset cancelled) before every `T.. M06`; the next tool is
      pre-selected with `T..` alone after the change.
- [ ] BP1's taps: `G84` with no `M29`; Haas G84 is rigid tapping. The spindle is started with `M03` before the cycle
      although G84 starts it itself (post note 5). The machine must have rigid tapping (the definition says it has).
- [ ] Canned cycles: later holes give only X/Y; `G98` on the last hole of a run after `G99` holes is written as Haas
      documents it (no restart). Setting 22 (peck clearance) and Setting 28 (cycle without X/Y) as your shop has them.
- [ ] Program end: `G00 G53 Y0.` brings the table forward before `M30`.
- [ ] BP3 on this post (not assigned) uses `G41 D2`: Setting 40 (radius or diameter) decides what D2 holds.

## Haas classic (`haas-classic`)

Writes the same as the NGC post without `G187` (the post warns that the definition's smoothing is not posted on a
classic control; `.warnings.txt`). Source: `docs/post_review/haas-classic.md`. Watch the same points as for the NGC.

## FANUC (`fanuc`): BP3 is assigned here

Writes: G0 G1 G2 G3 G17 G20 G28 G40 G41 G43 G49 G54 G55 G80 G81 G83 G84 G85 G90 G91 G94 G98 G99; M3 M5 M6 M8 M9 M29
M30; words D F H I J O Q R S T X Y Z. Source: `docs/post_review/fanuc.md`. FANUC's manuals were not read: every
FANUC-specific rule is [F1, unverified] there.

- [ ] Retract before each tool change and at the end: `G91 G28 Z0.` then `G90`. Check that your machine's reference
      return moves Z alone and that M6 needs no other position (the builder's M6 macro, fanuc.md question 2).
- [ ] Tool change `T<n> M6` then `T<next>` alone (pre-select). Check your machine pre-selects that way.
- [ ] BP3's taps: plain `G84` after `M3`, no `M29`: the FANUC definition does not say rigid tapping, so the post writes
      floating tapping and warns (`.warnings.txt`). Use a tension-compression tap holder, or set the post's `tapping`
      property to rigid if your machine has it (then `M29 S..` comes before `G84`). BP1 on this post writes `M29 S751`
      because the Haas definition says rigid.
- [ ] BP3's `G41`: `G41 G1 X.. Y.. D2` on the straight lead-in, `G40 G1 X.. Y..` on the straight lead-out, with the
      spring pass repeating the contour. Check the lead-in is long enough for your control's start-up of compensation
      (0.1 in straight, then a 0.5 in radius arc; the post's lead arc is the tool's grown by its radius).
- [ ] `G83` writes `Q` (peck depth) on the first hole of a run and relies on it being modal for the next holes; the
      retract amount is the control's parameter (5114).
- [ ] A `G98` hole after `G99` holes is written as a cycle restart: `G80`, rapid up, a full cycle block with `G98`.

## Mazak MAZATROL Smooth, EIA/ISO (`mazak-smooth`): BP2 is assigned here

Writes: G0 G1 G2 G3 G17 G20 G28 G40 G41 G43 G49 G54 G55 G80 G81 G83 G84 G85 G90 G91 G94 G98 G99; M3 M5 M6 M8 M9 M29
M30; words D F H I J O Q R S T X Y Z. Source: `docs/post_review/mazak-smooth.md`. Mazak's manuals were not read: every
Mazak-specific rule is [unverified] there; the post writes the common ISO subset.

- [ ] The control must be in EIA/ISO mode with a FANUC-compatible G-code system (mazak-smooth.md, unsure item 1).
- [ ] Retract before each tool change and at the end: `G91 G28 Z0.` then `G90`, after a rapid straight up to the
      clearance height. The post does not assume M6 retracts Z.
- [ ] Tool change `T<n> M6` with no pre-select (the one-block two-T form is not used: mazak-smooth.md unsure item 6).
      Are your T numbers pockets or tool numbers?
- [ ] Tool length: `G43 H`. If your control applies the tool data length itself, check it is not applied twice
      (unsure item 7).
- [ ] BP2's taps: plain `G84` after `M3`, no `M29`, for a floating holder (the Mazak definition does not say rigid;
      the post warns). For rigid tapping set the post's `tapping` property (M29 or G84.2/G84.3, unsure item 5).
- [ ] `G83` writes `Q` on every hole block (not assumed modal). `G84` and `G85` (BP2's ream) never return with
      `G98`: the post uses `G99`, then `G80` and a rapid up (unsure item 3). The reamer feeds out of the hole (`G85`).
- [ ] BP2 OP2's thread milling: helical `G2`/`G3` with `Z`, single-profile tool, two radial passes, each entering from
      the hole's centre by a half-circle arc. Check helical interpolation is available and reads `I J` with `Z`.

## Mazak MAZATROL Matrix, EIA/ISO (`mazak-matrix`)

Writes the same codes as the Smooth post for these programs. Source: `docs/post_review/mazak-matrix.md`, which lists
its differences from the Smooth post; watch the same points.

## Generic ISO / RS-274 (`generic-iso`)

Writes: G0 G1 G2 G3 G17 G20 G40 G41 G43 G49 G53 G54 G55 G80 G81 G83 G84 G85 G90 G94 G98 G99; M3 M5 M6 M8 M9 M30; words D
F H I J O Q R S T X Y Z. Source: `docs/post_review/generic-iso.md` (RS274/NGC). Not meant for a particular machine: no
benchmark part is assigned to it.

- [ ] Retract: `G0 G53 Z0.` (machine Z zero). Taps: plain `G84` after `M3` whatever the machine definition says (the
      post has no rigid form).
