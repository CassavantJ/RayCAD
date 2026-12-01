# Mazak Matrix post: review notes

**Status: not yet run on a control.** Every golden is read back by the project's round-trip interpreter (T-043), in
both of the readings it knows for a Mazak control, and the words are checked against RS274/NGC; no Mazak manual could
be read, so every Mazak-specific rule is [unverified]. No program from this post has been run on a real MAZATROL
Matrix control, and nobody who runs one has reviewed it yet. Review is wanted from people who run a Mazak mill with a
Matrix control: see [Reporting a result](README.md#reporting-a-result).

Post: `resources/library/posts/mazak-matrix.post.js` (dialect `mazak-matrix`).
Goldens: `tests/golden/gcode/mazak-matrix/`. See [README.md](README.md).

For Mazak vertical machining centres with a MAZATROL Matrix control (Matrix, Matrix Nexus, Matrix 2), EIA/ISO G-code
text only, 3 axes. The post is generated from the Smooth post (`mazak-smooth.post.js`) and writes the same words:
read [mazak-smooth.md](mazak-smooth.md) for the sources, the block-by-block table, the feature matrix, every
[unverified] item and the G/M word list; all of it applies here.

**No Mazak manual of the Matrix generation was read either** (they are not openly published), so the two posts
cannot honestly differ in any rule yet: both are the same conservative ISO / FANUC-compatible subset. They are two
posts so that each control generation has its own machine, properties and goldens, and one can be changed without the
other once its manual is read.

## Differences from the Smooth post

| | Smooth post | Matrix post |
|---|---|---|
| dialect, title, control name in comments and messages | `mazak-smooth`, MAZATROL Smooth | `mazak-matrix`, MAZATROL Matrix |
| everything else | | identical |

## Goldens

The same matrix as the Smooth post (`01`-`16`, `20`, `30`, `31`), plus:

| Golden | Shows | Check |
|---|---|---|
| 32-high-speed-g05-p2 | highSpeedMode = G05P2 | `G05 P2` after the safe start, `G05 P0` before M30; the warning |
| 33-preselect-separate-t | toolPreselect = separateT | the next tool's `T` alone after `M6` |

As for the Smooth post (T-043 findings M1 and M2): the one-block pre-select form `T<this> T<next> M6` is not offered, and
before a G28 or G53 retract the tool rapids up to the operation's clearance plane, a Z in work coordinates, when it is
below it, or to the next operation's plane before a tool change when that is higher (06-coolant; mazak-smooth.md,
note 8).

## Starter machine

`Generic Mazak VMC, MAZATROL Matrix, EIA/ISO programs (VCN-530C class)`: Mazak no longer lists Matrix-generation
machines, so its values come from a used-machine dealer listing (Surplus Record 1058083, a 2014 Nexus 530C-II TT with
MAZATROL Matrix Nexus 2), not from Mazak; the machine file says so. Not verified.

## Questions for people who run this control

1. Which Matrix generation and software version? Its EIA/ISO programming manual settles every [unverified] item of
   mazak-smooth.md for this post.
2. Does a Matrix control read any word of this post differently from a Smooth control?

## Review record

(empty: no program from this post has been run on a control yet)

## Fine boring and back boring (feature gap 10, not reviewed)

Added after the review above; no machinist has checked these blocks. The drilling operation's cycles "Fine bore" and
"Back bore" reach the post as the cycle kinds `fineBore` and `backBore` (post_api.d.ts). The shift Q is a positive
amount; its direction is set on the control, not in the program, so the boring bar must be set to match and the first
hole proved single block. The backplot and the simulation leave the shift out; the simulation does not check a back
bore's passes through the hole.
| Cycle | Output (first hole of a run) | Source |
|---|---|---|
| Fine bore | `G17 G99 G76 X.. Y.. Z<bottom> R<R plane> Q<shift> P<dwell> F..` (P in dwellUnits) | FANUC-compatible EIA/ISO form; the Mazak EIA/ISO manual was not read: unverified |
| Back bore | `G17 G98 G87 X.. Y.. Z<top of the cut> R<start below the part> Q<shift> P<dwell> F..` | as above, unverified |
