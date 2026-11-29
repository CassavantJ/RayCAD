// The text contrast audit of a Qt Quick window (task T-103): every text shown reaches a contrast ratio (WCAG 2) with
// what is actually drawn behind it.
//
// The window is grabbed twice: as it is, and with every text item hidden (opacity 0, restored afterwards; the layout
// does not change). The second picture is what lies behind each text: a panel's fill, a glass panel's blurred backdrop
// under its tint, a selection, a button. The text's colour is its own `color`, at the item's effective opacity,
// blended over each of those background pixels as Qt Quick blends (on encoded sRGB). The contrast of the text is the
// 10th percentile of the ratios over its pixels (a stray pixel of a border does not decide; a text whose lower part
// sits on a light band does). Outlined text (Text.Outline) is judged against its outline colour, the halo it is read
// on. A text that does not show at all (the pictures with and without it are the same there) is covered by another
// item: counted, not judged.
//
// Not judged: text of disabled controls (WCAG exempts inactive components), empty text, text scrolled out of view
// (clipped by a Flickable), and with `panelsOnly` text that is not on a panel or popup (the axis letters drawn on
// the 3D view itself: they are judged against the theme's own view background, in a run without `panelsOnly`).
#pragma once

#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtGui/QColor>

#include <string>
#include <utility>
#include <vector>

class QQuickItem;
class QQuickWindow;

namespace ray::test {

struct ContrastIssue {
    QString where; // the text item's path
    QString text;  // what it says (shortened)
    double ratio = 0;
    QColor fg, bg; // the text colour and the background pixel at the percentile
};

struct ContrastOptions {
    double minRatio = 4.5;
    bool panelsOnly = false; // only text on a panel (PanelBase content), a popup or a dialog
    const QQuickItem* scope = nullptr;
    // Text items exempt, by objectName prefix of the item or an ancestor, with the reason (for the report).
    std::vector<std::pair<QString, QString>> exempt;
    // Text drawn in one of these colours marks an inactive component (the theme's TextDisabled): not judged, as WCAG
    // exempts inactive components, also where the component is not disabled itself (a palette row of a command that
    // cannot run now).
    std::vector<QColor> inactiveColors;
    // With RAY_CONTRAST_DUMP set to a folder, the picture of what lies behind the texts is saved there as
    // <dumpName>.png (debugging).
    QString dumpName;
};

struct ContrastReport {
    int texts = 0;      // texts judged
    double worst = 21;  // the lowest ratio met
    QString worstWhere; // and where
    int covered = 0;    // texts that do not show at all: another item covers them (not judged)
    QStringList coveredWhere;
    std::vector<ContrastIssue> issues;
    std::string describe() const;
};

ContrastReport auditContrast(QQuickWindow* window, const ContrastOptions& options);

// WCAG 2 contrast ratio of two opaque sRGB colours.
double contrastRatio(QColor a, QColor b);

} // namespace ray::test
