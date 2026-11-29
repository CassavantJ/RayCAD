# Accessibility, high-DPI and contrast audit (T-103)

The three requirements of PLAN.md T-103, each made an automated test that stays in the tree so it cannot rot. Windows
only; every window test runs on the second monitor (`RAY_TEST_SCREEN=DISPLAY1`), never on the primary one.

| Requirement | How it is checked | Result | Not verified |
|-|-|-|-|
| Every control reachable by keyboard | `ray_ui_a11y_tests` (`tests/ui/a11y/`, audit in `tests/ui/a11y_audit.h`): in 41 states of the real application window, Tab is pressed round the window (Shift+Tab too in dialogs) and every shown control must be a Tab stop, hold one, or sit in a keyboard-navigable list whose current row holds one. Modal dialogs and menus must keep Tab inside them. | Passes in all 41 states after the fixes below (slice 1). | The states not reached (list below); the 3D view's picking (by pointer only, by design). |
| Every control labelled for screen readers | Same test: each control's accessible interface (`QAccessible`) has a role that acts and a non-empty name; a combo box's name says what it chooses, not only its current value; a plain item made clickable (a MouseArea or TapHandler) must have an owner with an acting role. | Passes in all 41 states after the fixes below. | A real screen reader (Narrator): not run; the user's machine settings are not changed. Whether each name is *well chosen* is reviewed by hand only (the names were read in the QML while fixing). |
| Text contrast 4.5:1 in both themes, glass on, over black and white backdrops | Slice 2 (next). | Not done yet. | - |
| Layouts correct at 100 to 250 % scaling | Slice 3 (next). | Not done yet. | - |

## 1. Keyboard and labels (slice 1)

### How the audit works

`ray::test::auditWindow` (`tests/ui/a11y_audit.cpp`) walks the whole item tree of the window, popups included:

- **Controls**: enabled, shown items that take input: Qt Quick controls that act (buttons of every kind, combo boxes,
  text fields that are not read-only, sliders, spin boxes, switches, menu items, tab buttons, item delegates such as
  tree rows), and plain items made clickable by a MouseArea or TapHandler with a click, press or tap handler. A
  clickable plain item is judged by its owner, the nearest item at or above it with an acting role (button, list item,
  tree item, check box, radio button, link, page tab, slider, ...); one without an owner is an issue.
- **Labelled**: the control's accessible interface has an acting role and a non-empty name; a combo box named only
  by its current value is an issue.
- **Reachable**: Tab is pressed from the first focus item until it comes round again (an issue if it does not: a
  trap). A control is reached when Tab stops on it or on an item inside it, or on the keyboard-navigable list that
  holds it: a list view (its current row) or an item with the role List, Tree or Table that takes the focus and moves
  between its rows with the arrow keys. In a modal dialog, menu or popup the audit is limited to it, Tab starts in it
  and every stop (Tab and Shift+Tab) must stay in it.
- A self-test (`"the audit finds what it is there to find"`) builds a small window with one control of each kind the
  audit must report (no name, not reachable, clickable without a role, a role without a Tab stop) and two it must
  pass, so a change that blinds the audit fails.

### States audited

Start screen (empty, and with a recent file); command palette; settings (each of its five sections); keyboard
shortcuts; Design with an imported part (syn_02), with a face selected, the 3D view's context menu opened by
Shift+F10, the File menu, the view options menu; Measure; Section and draft; Push/Pull; datum plane, extrude and
fillet tools; Design with a sketch, an extrude and a parameter (the feature tree with its rows, rollback bar and
parameter table); new sketch (plane picker) and the sketch mode with its constraint toolbar; reference review empty
and with rows; replace import before and after a replace (the summary rows); the unsaved-changes dialog; CAM with a
setup and two operations; the setup panel, the operation panel, the tool library, templates, fixtures, the setup
sheet dialog and the post dialog; Simulate.

### Exempt, with the keyboard way instead

| Item | Why it is not a Tab stop | The keyboard way |
|-|-|-|
| The 3D view (`viewportItem`) | Picking faces, edges and points is by pointer. | The view's keys and the view cube's buttons move the camera; the commands act on the selection; the model tree selects bodies. |
| Command palette rows (`paletteRow.*`) | The search field keeps the focus (a combo box's pattern). | Up and Down move through the list, Enter runs the row. |
| Push/Pull arrow (`directEditHandle.*`) | A drag handle over the view. | Its value is the panel's field, typed (Shift+P opens the tool with the field focused). |
| Feature tool arrows (`featureHandle.*`) | Drag handles over the view. | Their values are the panel's fields, typed. |

### Fixes (src/ui)

- **Modal dialogs kept Tab only by luck.** `DialogBase` handled Tab in `Keys.onTabPressed`, but a focused button moves
  on Tab itself, so Tab left the unsaved-changes and recovery dialogs for the shell behind the scrim (88 Tab stops for
  a three-button dialog). It now watches the window's focus and puts it back, round the dialog's own items, both ways.
- **The view cube**: its faces and corner dots are Tab stops (Enter or Space looks from there) with a focus mark;
  each corner has its own name ("Top front right view") instead of eight "Corner view".
- **The model tree**: the Features and Parameters section headers are Tab stops (Space folds); the Bodies list is a
  Tab stop (Up and Down over the rows shown, Enter selects the body or folds the section, Space shows or hides the
  body, Right and Left unfold and fold), and its current row shows the focus ring (`TreeRow.keyboardCurrent`).
- **Settings**: the section list can be reached by Tab again after leaving it; the navigation styles are Tab stops
  (Space or Enter picks); the units, theme, tier and anti-aliasing boxes and the graphics switches say what they set.
- **Reference review and replace import**: each row is a Tab stop (Enter or Space shows it, as a click), with a focus
  ring, and the list scrolls to it.
- **Sketch constraint toolbar**: its buttons take the focus by Tab only (`Qt.TabFocus`), so a click still leaves Delete
  and Esc with the sketch but the keyboard reaches them.
- **Context menus open from the keyboard**: the Menu key and Shift+F10 open the context menu of what has the focus (the
  3D view, a body row), as a right-click there does (`CommandCatalog::eventFilter`).
- **Combo boxes**: `ComboBox.accessibleLabel` makes the name "Theme: Dark" (what it sets, then the value); set on the
  boxes that had only their value (palette forms, parameter kind, the replace dialog's part, draft pull direction and
  the settings above).

### Not reached by the audit (not verified)

The recovery dialog and the read-only notice (they need a crashed or locked document); the jobs panel while a job
runs; the G-code view with a program and Simulate with a run (its timeline); the palette's form page; the tool
library's tool editor and the templates' preview; the sketch's dimension entry; the feature tree's rename field; the
developer controls gallery. Their controls are the same base controls, so names and Tab stops are likely right, but
they were not audited.

## 2. Contrast (slice 2)

Not done yet.

## 3. Scaling 100 to 250 % (slice 3)

Not done yet.
