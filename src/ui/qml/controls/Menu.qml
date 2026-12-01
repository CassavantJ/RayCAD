// Popup menu (context menus, the view options menu, the menu bar's menus). Items: MenuItem, MenuSeparator, nested
// Menu. Create menus lazily (inside a Loader, or their entries as they open) unless they are on the first screen.
import QtQuick
import QtQuick.Templates as T
import RayCad.Ui

T.Menu {
    id: control

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset,
                            contentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset,
                             contentHeight + topPadding + bottomPadding)

    margins: Theme.spacingS
    padding: Theme.spacingXs
    overlap: Theme.spacingXs
    font: Theme.uiFont

    delegate: MenuItem {}

    // T-103: as wide as its widest entry (its list view says no width of its own), so no entry is cut short at any
    // scale; worked out each time it opens (an entry's text can change: "Undo Import part.stp").
    // A menu that makes its entries as it opens (the menu bar's) calls fitWidth() again once they are there.
    onAboutToShow: fitWidth()
    function fitWidth() {
        let widest = 0
        for (let i = 0; i < count; ++i) {
            const entry = itemAt(i)
            if (entry)
                widest = Math.max(widest, entry.implicitWidth)
        }
        contentWidth = widest
    }

    contentItem: ListView {
        implicitHeight: contentHeight
        model: control.contentModel
        interactive: Window.window ? contentHeight + control.topPadding + control.bottomPadding > control.height : false
        clip: true
        currentIndex: control.currentIndex
        boundsBehavior: Flickable.StopAtBounds
        T.ScrollBar.vertical: ScrollBar {}
    }

    background: Rectangle {
        implicitWidth: Theme.controlHeight * 7
        implicitHeight: Theme.rowHeight
        radius: Theme.radiusSmall + Theme.spacingXs
        color: Theme.panelBg
        border.width: Theme.borderWidth
        border.color: Theme.panelBorder
    }
}
