// Menu bar (the top bar's File, Edit, View, ...): Qt Quick's own menu bar behaviour, drawn with the theme. A press on
// a menu's title opens it; with one open, moving the pointer to another title opens that one; Left and Right go from
// menu to menu, Up and Down through a menu's entries, Esc closes. Alt pressed and released alone moves the keyboard
// focus to the bar (Windows' convention). Each menu may name its access key (`property string accessKey: "F"`, a
// letter of its title; MenuBarItem.qml underlines it while Alt is held or the bar has the focus): Alt with it opens
// that menu from anywhere in the window, the letter alone while the bar has the focus. (The titles themselves carry
// no "&": Qt would grab Alt+letter for each as well, and two shortcuts on one key cancel each other.)
// Tab stops on the bar once (its first title highlighted): Left and Right pick a menu, Down, Enter or Space open it.
import QtQuick
import QtQml.Models
import QtQuick.Templates as T
import RayCad.Ui

T.MenuBar {
    id: control

    // A menu is open (one of the bar's).
    readonly property bool menuOpen: {
        for (let i = 0; i < menus.length; ++i) {
            if (menus[i].visible)
                return true
        }
        return false
    }
    // Underline the titles' access keys: while Alt is held, or while the bar has the keyboard focus.
    readonly property bool showMnemonics: Commands.altHeld || activeFocus

    // The title highlighted (pointed at, or picked with Left and Right), or null.
    function highlightedItem() {
        for (let i = 0; i < count; ++i) {
            const item = itemAt(i)
            if (item && item.highlighted)
                return item
        }
        return null
    }

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset,
                            contentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset,
                             contentHeight + topPadding + bottomPadding)

    spacing: 0
    font: Theme.uiFont
    // Not on a click: a menu opened with the pointer hands the focus back to where it was when it closes.
    focusPolicy: Qt.TabFocus

    Accessible.name: qsTr("Menu bar")

    // Enter and Space open the highlighted menu as Down does (the bar's own keys: Left, Right, Down, Up, Esc); reached
    // with Tab, nothing is highlighted yet: Down, Enter or Space open the first menu.
    Keys.onPressed: event => {
        if (count === 0)
            return
        if (event.key === Qt.Key_Escape && !menuOpen && focusBefore !== null) {
            const back = focusBefore
            focusBefore = null
            Commands.menuBarKey(control, Qt.Key_Escape) // the bar's own Esc: no title highlighted
            back.forceActiveFocus()
            event.accepted = true
            return
        }
        // A title's access key alone.
        if (event.text !== "" && (event.modifiers & ~Qt.KeypadModifier) === Qt.NoModifier) {
            for (let i = 0; i < count; ++i) {
                const title = itemAt(i)
                if (title && title.enabled && title.accessKey !== ""
                        && title.accessKey.toLowerCase() === event.text.toLowerCase()) {
                    title.triggered()
                    event.accepted = true
                    return
                }
            }
        }
        const item = highlightedItem()
        const open = event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Space
        if (item === null && (open || event.key === Qt.Key_Down)) {
            itemAt(0).triggered()
            event.accepted = true
        } else if (item !== null && open && !menuOpen) {
            item.triggered()
            event.accepted = true
        }
    }

    // Focused (Tab, Alt), the first title is highlighted; the focus gone elsewhere (not into an opened menu), the
    // highlight goes too.
    // An entry was chosen (ShellMenuBar.qml): when the closed menu hands the focus back to the bar, it goes on to
    // where it was before Alt brought it here (unless the command took it, a dialog say).
    property bool entryChosen: false
    onActiveFocusChanged: Qt.callLater(() => {
        if (activeFocus && entryChosen && focusBefore !== null && !menuOpen) {
            const back = focusBefore
            focusBefore = null
            entryChosen = false
            back.forceActiveFocus()
            return
        }
        entryChosen = false
        if (activeFocus && highlightedItem() === null && count > 0)
            Commands.menuBarKey(control, mirrored ? Qt.Key_Left : Qt.Key_Right)
        else if (!activeFocus && !menuOpen) {
            focusBefore = null
            if (highlightedItem() !== null && !highlightedItem().hovered)
                Commands.menuBarKey(control, Qt.Key_Escape)
        }
    })
    // Alt pressed and released alone: the focus comes here, and Esc gives it back.
    property Item focusBefore: null
    Connections {
        target: Commands
        function onMenuBarFocusRequested() {
            if (!control.visible || !control.enabled || control.activeFocus || control.menuOpen)
                return
            control.focusBefore = control.Window.activeFocusItem
            control.forceActiveFocus(Qt.MenuBarFocusReason)
        }
    }

    // Alt with a title's access key, from anywhere in the window.
    Instantiator {
        model: control.count
        delegate: Shortcut {
            required property int index
            readonly property Item title: control.itemAt(index)
            sequence: title !== null && title.accessKey !== "" ? "Alt+" + title.accessKey : ""
            enabled: title !== null && title.enabled && control.visible
            context: Qt.WindowShortcut
            onActivated: title.triggered()
        }
    }

    delegate: MenuBarItem {}

    contentItem: Row {
        spacing: control.spacing
        Repeater {
            model: control.contentModel
        }
    }

    background: Rectangle {
        implicitHeight: Theme.controlHeight
        radius: Theme.radiusControl
        color: "transparent"

        FocusRing {
            visible: control.activeFocus && control.highlightedItem() === null
        }
    }
}
