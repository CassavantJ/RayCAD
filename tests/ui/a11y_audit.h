// The accessibility audit of a Qt Quick window (task T-103): every control shown is reachable by the keyboard and
// labelled for screen readers.
//
// What counts as a control: an enabled, shown item that takes input, found by walking the whole item tree (popups
// included: they live under the window's content item):
//   - a Qt Quick control that acts (buttons of every kind, combo boxes, text fields, sliders, spin boxes, switches,
//     menu items, tab buttons, item delegates such as the tree rows);
//   - a plain item that takes clicks: a MouseArea or a TapHandler with a click, press or tap handler connected. Such an
//     item is judged by its "owner": the nearest item at or above it that says what it is (an Accessible role that
//     acts: button, list item, tree item, check box, link, page tab, slider, ...). A clickable with no such owner is
//     reported: a screen reader would not know it is there.
//
// Labelled: the control's accessible interface (QAccessible) has a role that acts and a non-empty name; a combo box's
// name is more than its current value (it says what the box chooses).
// Reachable by the keyboard: Tab, pressed from the window's first focus item until it comes round again, stops on the
// control or on an item inside it; or on the keyboard-navigable list that holds it (a ListView and its kin, or an item
// with the Accessible role List, Tree, Table or MenuBar that takes the focus: they move between their rows, or a menu
// bar between its menus' titles, with the arrow keys).
// Exempt items are listed with their reason (a drag handle over the view whose value has a typed field, the 3D view
// itself, ...): the report names them.
#pragma once

#include <QtCore/QString>
#include <QtCore/QStringList>

#include <string>
#include <utility>
#include <vector>

class QQuickItem;
class QQuickWindow;

namespace ray::test {

struct A11yIssue {
    QString where;   // the item's object path ("Shell/viewportArea/referenceReview/referenceRow.3") and class
    QString problem; // "no accessible name", "not reachable by Tab", ...
};

struct A11yOptions {
    // Items exempt from the keyboard check, by objectName prefix, with the keyboard alternative (for the report).
    std::vector<std::pair<QString, QString>> keyboardExempt;
    // Items exempt from both checks (their subtree too), by objectName prefix, with the reason: the 3D view, ...
    std::vector<std::pair<QString, QString>> exempt;
    // Only the controls in this item are checked (a modal dialog: what is behind it does not take input); null: all.
    // Tab then starts in it, and must stay in it: a stop outside is an issue.
    const QQuickItem* scope = nullptr;
    int maxTabs = 4000;
};

struct A11yReport {
    int controls = 0;       // controls checked
    int tabStops = 0;       // distinct items Tab stopped on
    bool tabCycled = false; // Tab came round to where it started (no trap)
    QStringList exempted;   // "objectName: reason", once per item
    std::vector<A11yIssue> issues;
    std::string describe() const; // the issues, one per line (for INFO / UNSCOPED_INFO)
};

// Audits what the window shows now. Presses Tab (the window must have the focus); the focus is left where Tab ended.
A11yReport auditWindow(QQuickWindow* window, const A11yOptions& options);

// The object path of an item, for messages.
QString itemPath(const QQuickItem* item);

} // namespace ray::test
