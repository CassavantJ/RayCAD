# Accessibility, high-DPI and contrast audit (T-103)

The three requirements of PLAN.md T-103, each made an automated test that stays in the tree so it cannot rot. Windows
only. Every window test runs on the second monitor (`RAY_TEST_SCREEN=DISPLAY1`), never on the primary one; the test
screen's own guard fails a test whose window touches the primary screen.

| Requirement | How it is checked | Result | Not verified |
|-|-|-|-|
| Every control reachable by keyboard | `ray_ui_a11y_tests` (`tests/ui/a11y/`; the audit is `tests/ui/a11y_audit.h`): in 44 states of the real application window, Tab is pressed round the window, and every shown control must be a Tab stop, hold one, or sit in a keyboard-navigable list. Modal dialogs, menus and popups must keep Tab and Shift+Tab inside them. | Passes in all 44 states. | The sketch's size field while drawing: the drawing holds the keys (typed sizes, Tab between them, Enter, Esc), so no Tab walk there. Picking in the 3D view is by pointer, by design. |
| Every control labelled for screen readers | Same test: each control's accessible interface (`QAccessible`) has a role that acts and a non-empty name. A combo box's name must say what it chooses, not only its value. A plain item made clickable (a MouseArea or a TapHandler) needs an owner with an acting role. | Passes in all 44 states. | A real screen reader (Narrator): not run; the user's machine settings are not changed. Whether each name is *well chosen* was reviewed by reading the QML only. |
| Text contrast 4.5:1 in both themes, glass on, over black and white backdrops | `ray_ui_a11y_contrast` (audit: `tests/ui/contrast_audit.h`): in 45 states × 2 themes × 3 backdrops (the theme's own view background, pure black, pure white), every shown text is judged on screen against what is drawn behind it. | Passes in all 270 combinations. The lowest ratio found is 4.50:1: secondary text on a glass panel over a black backdrop in the light theme, the floor the theme's own token check sets. | Text in images and icons (none carries words). |
| Layouts correct at 100 to 250 % scaling | `ray_ui_a11y_scale_1`, `_1_25`, `_1_5`, `_2` and `_2_5` (audit: `tests/ui/layout_audit.h`): in 45 states at each scale, nothing is cut, out of the window, cut off by a toolbar, or lying over another panel or text. | Passes at all five scales, each **on a real window** on DISPLAY1. Window sizes (logical px): 1440 × 900 at 100 and 125 %, 1440 × 862 at 150 %, 1240 × 634 at 200 %, 984 × 560 at 250 %. | Nothing was verified offscreen. At 250 % DISPLAY1 (2560 × 1440) gives only 1024 × 576 logical pixels: the window is at the shell's minimum height, which is a harder case than a 4K screen at 250 % (1536 × 864). That larger case was not run. |

## 1. Keyboard and labels

### How the audit works

`ray::test::auditWindow` (`tests/ui/a11y_audit.cpp`) walks the whole item tree of the window, popups included.

- **Controls** are the enabled, shown items that take input:
  - Qt Quick controls that act: buttons of every kind, combo boxes, text fields that are not read-only, sliders, spin
    boxes, switches, menu items, tab buttons, and item delegates such as tree rows;
  - plain items made clickable by a MouseArea or TapHandler with a click, press or tap handler. Such an item is judged
    by its owner, the nearest item at or above it with an acting role (button, list item, tree item, check box, radio
    button, link, page tab, slider, ...). One without an owner is an issue.
- **Labelled** means the control's accessible interface has an acting role and a non-empty name. A combo box named only
  by its current value is an issue.
- **Reachable** is judged by pressing Tab from the first focus item until it comes round again (if it never does,
  something keeps Tab: an issue). A control is reached when Tab stops:
  - on it, or on an item inside it;
  - on the current row of a list view that holds it;
  - on an item with the role List, Tree or Table that takes the focus and moves between its rows with the arrow keys.
- **Dialogs, menus and popups**: the audit is limited to the one that is open, Tab starts inside it, and every stop of
  Tab and of Shift+Tab must stay inside it.
- **Self-test**: `"the audit finds what it is there to find"` builds a small window with one problem of each kind and
  two controls that must pass. A change that blinds the audit fails it.

### Exempt, with the keyboard way instead

| Item | Why it is not a Tab stop | The keyboard way |
|-|-|-|
| The 3D view (`viewportItem`) | Picking faces, edges and points is by pointer. | The view cube's buttons and the view commands move the camera; the commands act on the selection; the model tree selects bodies (Enter) and shows or hides them (Space); Shift+F10 or the Menu key opens the view's context menu. |
| Command palette rows (`paletteRow.*`) | The search field keeps the focus (a combo box's pattern). | Up and Down move through the list, Enter runs the row. |
| Push/Pull arrow (`directEditHandle.*`) | A drag handle over the view. | Its value is the panel's field, typed (Shift+P opens the tool with the field focused). |
| Feature tool arrows (`featureHandle.*`) | Drag handles over the view. | Their values are the panel's fields, typed. |
| Problem marks on the Simulate timeline (`simMarker.*`) | Marks on the track. | Ctrl+Left and Ctrl+Right go to the previous and next problem; the Simulate panel lists every problem as a Tab stop. |

### Fixes

- **Modal dialogs did not keep Tab.** `DialogBase` handled Tab in `Keys.onTabPressed`, but a focused button moves on
  Tab itself, so Tab left the unsaved-changes and recovery dialogs for the shell behind the scrim (88 Tab stops for a
  three-button dialog).
  - It now watches the window's focus and puts it back, wrapping round the dialog's own items both ways.
  - The first version of that watcher (slice 1, merged) could run while the dialog was being destroyed. In the test,
    Tab in the recovery prompt followed by "Decide later" crashed the process. The watcher now ignores a dialog that
    is closing and moves the focus after the change has finished (slices 2 and 3).
- **View cube**: its faces and corner dots are Tab stops (Enter or Space looks from there), with a focus mark. Each
  corner has its own name ("Top front right view") instead of eight times "Corner view".
- **Model tree**:
  - the Features and Parameters section headers are Tab stops (Space folds);
  - the Bodies list is a Tab stop: Up and Down over the shown rows, Enter selects the body or folds the section, Space
    shows or hides the body, Right and Left unfold and fold;
  - its current row shows the focus ring.
- **Settings**:
  - the section list can be reached by Tab again after leaving it;
  - the navigation styles are Tab stops (Space or Enter picks);
  - the units, theme, tier and anti-aliasing boxes and the graphics switches say what they set.
- **Lists made of plain rows**: these rows are now Tab stops, where Enter or Space acts as a click; each shows a
  focus ring and scrolls into view:
  - the reference review rows;
  - the replace-import summary rows;
  - the Simulate panel's problems.

  The Simulate timeline is a Tab stop too, so a screen reader can read the time there.
- **G-code lines** are list items with their text as name. The list itself was already a Tab stop with its own keys.
- **Sketch constraint toolbar**: its buttons take the focus by Tab only (`Qt.TabFocus`). A click still leaves Delete and
  Esc with the sketch, but the keyboard now reaches them.
- **Context menus open from the keyboard**: the Menu key and Shift+F10 open the context menu of what has the focus (the
  3D view, a body row), as a right-click there does (`CommandCatalog::eventFilter`).
- **Combo boxes**: `ComboBox.accessibleLabel` makes the name "Theme: Dark" (what it sets, then the value). It is set on
  the boxes that had only their value: palette forms, parameter kind, the replace dialog's part, the draft pull
  direction and the settings above.

## 2. Contrast

### How the audit works

`ray::test::auditContrast` (`tests/ui/contrast_audit.cpp`) grabs the window twice: as it is, and with every text item
hidden (opacity 0, restored afterwards; the layout does not change). The second picture is what lies behind each text:
a panel's fill, a glass panel's blurred backdrop under its tint, a selection, a button.

- **The ratio**: the text's own colour, at the item's effective opacity, is blended over each background pixel under
  its painted text, as Qt Quick blends (on encoded sRGB). The text's ratio is the 10th percentile of the WCAG 2 ratios
  over those pixels.
- **Outlined text** (`Text.Outline`) is judged against its halo colour.
- **Not judged**:
  - text of disabled controls, and text drawn in the theme's TextDisabled colour (inactive components, as WCAG
    exempts them; for example a palette row of a command that cannot run now);
  - text scrolled out of view;
  - text covered by another item (it does not show in either picture). It is counted, and the layout audit catches the
    overlap itself.
- **Glass over black and white**: the test turns glass on and sets the 3D view's background to pure black or pure white
  (`ThemeObject::setViewportBackdropForTests`, used by tests only). Glass panels are then judged over the two extreme
  backdrops any model could give them. Text drawn on the 3D view itself (the axis letters) is judged against the
  theme's own view background.
- **Self-test**: a small window with grey on grey, black on white, a faded text and a disabled text. The audit must flag
  the first and the third and not the others, and its ratios must be the colours' own.

### Fixes

- **The view cube's axis letters** were 3.2 to 4.3:1 on the light theme's view background. They are now drawn in the
  text colour with a halo of the view's colour, which also keeps them readable where they cross another axis line. The
  lines keep the axis colours.
- **The setup's WCS axis letters**: the light theme's blue Z was 4.4:1 on its halo. All three are now in the text colour;
  the axis lines keep their colours.
- **Error text on a selected CAM tree row** (the dark theme's red on the selection fill: 3.9:1) is now drawn in the text
  colour while the row is selected. The row's status still says the operation is bad.

## 3. Scaling 100 to 250 %

### How the audit works

`ray::test::auditLayout` (`tests/ui/layout_audit.cpp`) runs at each scale, with the monitor's own scaling off so the
device pixel ratio is exactly the factor. The test checks that ratio and that the window lies on the test screen.
Per state it checks:

- **No text is cut**: no shown text is elided, and its lines fit its height. Two cases are accepted by design, because
  each has a way to read the full text:
  - a combo box past its width limit: its value is in its tooltip and the open list;
  - a text whose tooltip holds it in full: the G-code viewer's file name and path.
- **Nothing runs out of the window**: every control and text lies inside it, or inside the scroll area that holds it. No
  control is cut off by a clipping item that does not scroll, such as a toolbar too short for its tools.
- **No floating panel lies over another**, and no two texts on one panel lie over each other.

One more exemption, with its reason: a Simulate problem's message shows two lines in the list and is shown in full when
its row is chosen.

### Fixes

- **Menus** were the width of their background, so they cut their entries at every scale ("Mouse: Middle-button orbit",
  "Undo Import ..."). They are now as wide as their longest entry, worked out each time they open.
- **The section panel** lay over the model tools column. It now sits beside the column, and the feature and direct-edit
  panels go below it when it is open; before, they lay over each other.
- **The view cube** hides while the panels on the left would reach it (a narrow view at a large scale). The standard
  views stay on the commands and the context menu.
- **The G-code viewer** keeps clear of the panels on its left (Simulate, CAM) and starts below where the view cube
  really ends. It used a fixed estimate, and the cube moves down in a narrow view.
- **The read-only notice** keeps clear of the model tools column.
- **The sketch's constraint toolbar** keeps clear of the sketch tools and goes on to a second row instead of cutting
  tools off.
- **Text that wraps instead of being cut**:
  - the tool editor's labels and the profile's sizes;
  - the G-code viewer's line information, which takes the lines it needs;
  - the G-code viewer's title and path, which show their full text in a tooltip.
- **Shorter placeholders**: the post dialog's and setup sheet's folder field ("Any folder"), and the G-code find field
  ("Find").

## States audited

Each state gets the keyboard, contrast and layout checks unless noted.

- **Start and global**:
  - the start screen, empty and with a recent file;
  - the command palette;
  - settings (each of its five sections);
  - keyboard shortcuts.
- **Design with an imported part (syn_02)**:
  - the part alone, and with a face selected;
  - the 3D view's context menu (Shift+F10), the File menu, the view options menu;
  - Measure; Section; Section and Push/Pull together; Push/Pull; the datum plane tool;
  - the reference review, empty and with rows;
  - the replace dialog, before and after a replace;
  - the unsaved-changes dialog.
- **Design with features**:
  - the feature tree with a sketch, an extrude and a parameter, and its rename field;
  - the extrude and fillet tools;
  - the sketch's plane picker and the sketch mode;
  - drawing a circle with its size field (contrast and layout only: the drawing holds the keys).
- **CAM**:
  - the tree;
  - the setup and operation panels;
  - the tool library and a tool's editor;
  - templates and fixtures;
  - the setup sheet and post dialogs;
  - the G-code view with a posted program.
- **Simulate**: before and after a run (the timeline).
- **Documents**: the recovery prompt and the read-only notice.

### Not reached (not verified)

- The templates' preview: it needs a saved template, which the test does not make.
- The palette's form page.
- The jobs panel while a job runs.
- The developer controls gallery (skipped as agreed).
