// The layout audit of a Qt Quick window (task T-103): what the window shows is laid out right at the scale it runs
// at (the tests run it at 100 to 250 %, ray_ui_a11y_scale_*).
//
//   - no text is cut: a shown text item is not elided (truncated) and its lines fit its height; except a combo box's
//     value past its width limit, and a text whose tooltip holds it in full (both by design, with a way to read it);
//   - nothing shown runs out of the window: every shown control and text lies inside it (inside the scroll area that
//     holds it, when one does: a list scrolls, it does not run out); no control is cut off by a clipping item that
//     does not scroll (a toolbar too short for its tools);
//   - floating panels do not overlap one another (a panel over another hides what that one shows);
//   - texts on one panel do not overlap one another.
// Exempt items are given by objectName prefix with the reason (an elided file name whose full text is in its tooltip,
// ...): the report names them.
#pragma once

#include <QtCore/QString>
#include <QtCore/QStringList>

#include <string>
#include <utility>
#include <vector>

class QQuickItem;
class QQuickWindow;

namespace ray::test {

struct LayoutIssue {
    QString where;
    QString problem;
};

struct LayoutOptions {
    const QQuickItem* scope = nullptr;                      // only what is in this item (a modal dialog); null: all
    std::vector<std::pair<QString, QString>> elideExempt;   // may be elided, by objectName prefix, with the reason
    std::vector<std::pair<QString, QString>> overlapExempt; // panels that may lie over others, with the reason
};

struct LayoutReport {
    int texts = 0;  // texts checked
    int panels = 0; // floating panels checked
    QStringList exempted;
    std::vector<LayoutIssue> issues;
    std::string describe() const;
};

LayoutReport auditLayout(QQuickWindow* window, const LayoutOptions& options);

} // namespace ray::test
