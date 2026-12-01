// The top bar's menu bar: File, Edit, View, the shown workspace's own menu (Model in Design, CAM, Simulate) and Help.
// Each menu is filled from the command catalog as it opens (Commands.menuEntries, palette_commands.h): which commands
// it lists comes from kMenuBar in palette_commands.cpp, and every title, shortcut, check mark and enabled state from
// the catalog, the same source as the command palette and the context menus. An entry runs Commands.trigger, as the
// palette and the keyboard shortcuts do. Entries that need a document are disabled without one (the catalog's
// reason is the entry's accessible description). The five menus exist from the start, empty (Qt's menu bar makes
// its titles from them); their entries are made each time one opens, so they show the state of that moment.
// Object names: the menus are "fileMenu" (as T-019's File menu), "editMenu", "viewMenu", "workspaceMenu" and
// "helpMenu", their titles "<menu>Button" ("fileMenuButton"); an entry is "<key>Menu.<command id>" with the menu's own
// key left off the id ("fileMenu.new", "editMenu.undo", "editMenu.selection.clear", "modelMenu.tool.extrude").
import QtQuick
import RayCad.Ui

MenuBar {
    id: bar
    objectName: "menuBar"

    // The workspace menu's key and title, by AppContext.workspace (Design, CAM, Simulate).
    readonly property var workspaceKeys: ["model", "cam", "simulate"]
    readonly property int workspaceIndex: Math.max(0, Math.min(workspaceKeys.length - 1, AppContext.workspace))

    // A title is translated with its access key marked ("&File"); the menu shows it without the mark and opens with
    // Alt and that letter (MenuBar.qml).
    function plainTitle(keyed) {
        return keyed.replace(/&(.)/g, "$1")
    }
    function accessKeyOf(keyed) {
        const m = keyed.match(/&([^&])/)
        return m ? m[1].toUpperCase() : ""
    }

    // "<key>Menu.<id>", the menu's own key left off the id ("fileMenu.new", "viewMenu.fitAll",
    // "fileMenu.replaceImport.open").
    function itemName(key, id) {
        return key + "Menu." + (id.startsWith(key + ".") ? id.substring(key.length + 1) : id)
    }

    function makeItem(menu, entry) {
        return itemComponent.createObject(bar, {
            commandId: entry.id,
            objectName: itemName(menu.key, entry.id),
            text: entry.label !== undefined ? entry.label : entry.title,
            shortcutText: entry.shortcut,
            enabled: entry.enabled,
            marked: entry.marked,
            reason: entry.reason !== "" ? entry.reason : entry.description
        })
    }

    // Fills `menu` with what the catalog lists for its key now.
    function rebuild(menu) {
        // removeItem and removeMenu destroy what they remove (a submenu with its own items and its row).
        for (let i = menu.count - 1; i >= 0; --i) {
            const old = menu.itemAt(i)
            if (old && old.subMenu)
                menu.removeMenu(old.subMenu)
            else if (old)
                menu.removeItem(old)
        }
        for (const entry of Commands.menuEntries(menu.key)) {
            if (entry.kind === "separator") {
                menu.addItem(separatorComponent.createObject(bar))
            } else if (entry.kind === "menu") {
                const sub = submenuComponent.createObject(bar, { title: entry.title })
                for (const child of entry.items)
                    sub.addItem(makeItem(menu, child))
                menu.addMenu(sub)
            } else {
                menu.addItem(makeItem(menu, entry))
            }
        }
        menu.fitWidth()
    }

    delegate: MenuBarItem {
        objectName: menu !== null ? menu.objectName + "Button" : ""
        enabled: AppContext.hasSession
    }

    Menu {
        id: fileMenu
        objectName: "fileMenu"
        readonly property string key: "file"
        readonly property string keyedTitle: qsTr("&File")
        title: bar.plainTitle(keyedTitle)
        readonly property string accessKey: bar.accessKeyOf(keyedTitle)
        onAboutToShow: bar.rebuild(fileMenu)
    }
    Menu {
        id: editMenu
        objectName: "editMenu"
        readonly property string key: "edit"
        readonly property string keyedTitle: qsTr("&Edit")
        title: bar.plainTitle(keyedTitle)
        readonly property string accessKey: bar.accessKeyOf(keyedTitle)
        onAboutToShow: bar.rebuild(editMenu)
    }
    Menu {
        id: viewMenu
        objectName: "viewMenu"
        readonly property string key: "view"
        readonly property string keyedTitle: qsTr("&View")
        title: bar.plainTitle(keyedTitle)
        readonly property string accessKey: bar.accessKeyOf(keyedTitle)
        onAboutToShow: bar.rebuild(viewMenu)
    }
    Menu {
        id: workspaceMenu
        objectName: "workspaceMenu"
        readonly property string key: bar.workspaceKeys[bar.workspaceIndex]
        readonly property string keyedTitle: [qsTr("&Model"), qsTr("&CAM"), qsTr("&Simulate")][bar.workspaceIndex]
        title: bar.plainTitle(keyedTitle)
        readonly property string accessKey: bar.accessKeyOf(keyedTitle)
        onAboutToShow: bar.rebuild(workspaceMenu)
    }
    Menu {
        id: helpMenu
        objectName: "helpMenu"
        readonly property string key: "help"
        readonly property string keyedTitle: qsTr("&Help")
        title: bar.plainTitle(keyedTitle)
        readonly property string accessKey: bar.accessKeyOf(keyedTitle)
        onAboutToShow: bar.rebuild(helpMenu)
    }

    Component {
        id: itemComponent
        MenuItem {
            property string commandId
            property string reason
            Accessible.description: reason
            onTriggered: {
                bar.entryChosen = true
                Commands.trigger(commandId)
            }
        }
    }
    Component {
        id: separatorComponent
        MenuSeparator {}
    }
    Component {
        id: submenuComponent
        Menu {}
    }
}
