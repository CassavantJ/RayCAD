# Smoothing and high-speed options of the posts

Most controls have a mode that looks ahead through the program and keeps the feed up on short moves and through
corners. It does this by rounding corners within a tolerance. Each shipped post has a property that turns its
control's form of this mode on for the whole program. All of them are off by default. With the option off, nothing is
written, and the control stays in whatever mode its own settings give.

**None of these codes has been run on a real control from RayCAD.** The option itself must also be on the control:
AI contour control, for example, is a paid option on many FANUC machines. Every post gives a warning in the post
dialog when its option is used. Check the code in your control's programming manual before running the program.

| Post | Property | Values | What is written |
|-|-|-|-|
| `fanuc` | High-speed / smoothing mode (`highSpeedMode`) | off, G05.1Q1, G08P1 | `G05.1 Q1` after the safe start and `G05.1 Q0` before `M30` (AI contour control); or `G08 P1` / `G08 P0` (the older AI advanced preview control) |
| `haas-ngc` | G187 smoothing (`smoothing`) and G187 corner rounding (`smoothingCorner`, mm) | off, rough, medium, finish; 0 to 6.35 mm | `G187 P1`, `P2` or `P3` at the start of the program, with `E` the corner rounding when it is set (in the program's units) |
| `haas-classic` | the same two properties | the same | `G187 E..` only: the classic control documents G187 with E alone, so a level gives a warning and is not written |
| `mazak-smooth`, `mazak-matrix` | High-speed / smoothing mode (`highSpeedMode`) | off, G61.1, G05P2 | `G61.1` after the safe start and `G64` before `M30`; or `G05 P2` / `G05 P0` |
| `generic-iso` | Path control mode (`pathMode`) and G64 path tolerance (`pathTolerance`, mm) | off, G64, G61; 0 to 1 mm | `G64` (continuous) or `G61` (exact path) after the safe start, not cancelled; with a tolerance, `G64 P..` in the program's units |

Notes:

- The shipped Haas NGC machine definition sets `smoothing` to medium for that machine. A machine definition can set a
  default for any post property in its `postProperties`.
- `G64 P` is not in RS274/NGC. Some controls read it, others raise an alarm. The `generic-iso` post warns when it
  writes it.
- Smoothing rounds corners. For a tight tolerance on a sharp corner, use a finer level or leave smoothing off for
  that program.

## Choosing a level

On the Haas, rough smoothing gives the most speed and the largest corner rounding, and finish the least. A common
start is rough for roughing programs and finish for finishing programs. You can set this per setup in the post dialog:
the dialog remembers the properties per setup.

## Checking it

**Verify Posted Program** reads these codes and checks the rest of the program as usual. It does not model the
rounding the control does: the comparison is against the programmed path. See `verify-posted-program.md`.
