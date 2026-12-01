// A menu's title in the menu bar (MenuBar.qml). Its access key (the menu's `accessKey`, a letter of the title) is
// underlined while the bar shows its access keys.
import QtQuick
import QtQuick.Templates as T
import RayCad.Ui

T.MenuBarItem {
    id: control

    readonly property bool menuShown: menu !== null && menu.visible
    readonly property string accessKey: menu !== null && menu.accessKey !== undefined ? menu.accessKey : ""
    readonly property bool showMnemonic: menuBar !== null && menuBar.showMnemonics !== undefined
                                         && menuBar.showMnemonics

    // The title as styled text, its access key underlined when `underline`.
    function styled(title, key, underline) {
        const escape = s => s.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
        const at = key !== "" ? title.toLowerCase().indexOf(key.toLowerCase()) : -1
        if (!underline || at < 0)
            return escape(title)
        return escape(title.substring(0, at)) + "<u>" + escape(title[at]) + "</u>" + escape(title.substring(at + 1))
    }

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset,
                            implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset,
                             implicitContentHeight + topPadding + bottomPadding)

    leftPadding: Theme.spacingS
    rightPadding: Theme.spacingS
    topPadding: 0
    bottomPadding: 0
    font: Theme.uiFont
    hoverEnabled: true

    // A menu bar's title is a menu item that opens its menu (Qt's own says MenuBar, the role of the bar itself).
    Accessible.role: Accessible.MenuItem
    Accessible.name: text

    contentItem: Text {
        objectName: "menuBarItemText"
        text: control.styled(control.text, control.accessKey, control.showMnemonic)
        textFormat: Text.StyledText
        font: control.font
        verticalAlignment: Text.AlignVCenter
        horizontalAlignment: Text.AlignHCenter
        color: !control.enabled ? Theme.textDisabled
               : control.highlighted || control.menuShown ? Theme.textPrimary
               : Theme.textSecondary
    }

    background: Rectangle {
        implicitWidth: Theme.controlHeight
        implicitHeight: Theme.controlHeight
        radius: Math.min(Theme.radiusControl, height / 2)
        color: control.menuShown || control.down ? Theme.controlBgPressed
               : control.highlighted && control.enabled ? Theme.controlBgHover
               : "transparent"

        FocusRing {
            visible: control.highlighted && control.menuBar !== null && control.menuBar.activeFocus
                     && !control.menuShown
        }
    }
}
