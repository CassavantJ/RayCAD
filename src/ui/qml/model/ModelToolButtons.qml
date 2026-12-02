// The model tools (sketch/SketchPanel.qml modelTools): New sketch, the feature tools (task T-098: Extrude, Revolve,
// Fillet and the others) and the direct edits (T-083). Each button runs its command (model.tool.*), as its key and the
// command palette do; the button of the open tool is checked.
// They run down in one column up to `maxRows` rows, then flow on into a second (and further) column, so every tool
// stays in sight without scrolling and the column never runs the view's whole height. A divider between the groups
// is a thin row in one column and a cell of its own (a line across its middle) beside a column of buttons.
import QtQuick
import RayCad.Ui

Grid {
    id: root
    objectName: "modelToolButtons"
    property int maxRows: 1000
    // The cells: New sketch, the two dividers and the tools.
    readonly property int cells: 3 + featureTools.count + editTools.count
    flow: Grid.TopToBottom
    rows: Math.max(1, maxRows)
    rowSpacing: Theme.spacingXs / 2
    columnSpacing: Theme.spacingXs / 2
    horizontalItemAlignment: Grid.AlignHCenter
    verticalItemAlignment: Grid.AlignVCenter

    // The key of a command, for a tooltip; read only while hovered (the shortcut map loads on first use).
    function shortcut(id, hovered) {
        if (!hovered)
            return ""
        const s = Shortcuts.revision >= 0 ? Shortcuts.shortcutText(id) : ""
        return s !== "" ? " (" + s + ")" : ""
    }

    ToolButton {
        objectName: "newSketchButton"
        iconName: "sketch"
        enabled: !Session.readOnly
        toolTipText: qsTr("New sketch") + root.shortcut("sketch.mode.new", hovered)
        onClicked: Commands.trigger("sketch.mode.new")
    }
    Rectangle {
        width: Theme.controlHeightSmall
        height: Theme.borderWidth
        color: Theme.panelBorder
    }

    Repeater {
        id: featureTools
        model: [
            { tool: "extrude", type: "extrude", icon: "extrude", title: qsTr("Extrude") },
            { tool: "revolve", type: "revolve", icon: "revolve", title: qsTr("Revolve") },
            { tool: "fillet", type: "fillet", icon: "fillet3d", title: qsTr("Fillet") },
            { tool: "chamfer", type: "chamfer", icon: "chamfer", title: qsTr("Chamfer") },
            { tool: "hole", type: "hole", icon: "hole", title: qsTr("Hole") },
            { tool: "datumPlane", type: "datum_plane", icon: "datum", title: qsTr("Datum plane") },
            { tool: "datumAxis", type: "datum_axis", icon: "datumAxis", title: qsTr("Datum axis") },
            { tool: "datumPoint", type: "datum_point", icon: "datumPoint", title: qsTr("Datum point") },
            { tool: "mirror", type: "mirror", icon: "mirror", title: qsTr("Mirror") },
            { tool: "linearPattern", type: "linear_pattern", icon: "linearPattern", title: qsTr("Linear pattern") },
            { tool: "circularPattern", type: "circular_pattern", icon: "circularPattern", title: qsTr("Circular pattern") },
            { tool: "shell", type: "shell", icon: "shell", title: qsTr("Shell") },
            { tool: "draft", type: "draft", icon: "draft", title: qsTr("Draft") },
            { tool: "splitBody", type: "split_body", icon: "splitBody", title: qsTr("Split body") },
            { tool: "rib", type: "rib", icon: "rib", title: qsTr("Rib") },
            { tool: "sweep", type: "sweep", icon: "sweep", title: qsTr("Sweep") },
            { tool: "loft", type: "loft", icon: "loft", title: qsTr("Loft") }
        ]
        delegate: ToolButton {
            required property var modelData
            objectName: "modelTool." + modelData.tool
            iconName: modelData.icon
            enabled: !Session.readOnly
            checked: FeatureTool.active && FeatureTool.type === modelData.type
            toolTipText: modelData.title + root.shortcut("model.tool." + modelData.tool, hovered)
            Accessible.checkable: true
            Accessible.checked: checked
            onClicked: {
                if (checked)
                    FeatureTool.cancel()
                else
                    Commands.trigger("model.tool." + modelData.tool)
            }
        }
    }

    // T-083: the direct edits on the faces selected in the view (any body, imported or modelled).
    Rectangle {
        width: Theme.controlHeightSmall
        height: Theme.borderWidth
        color: Theme.panelBorder
    }
    Repeater {
        id: editTools
        model: [
            { command: "directEdit.deleteFaces", tool: "delete", icon: "deleteFace", title: qsTr("Delete faces") },
            { command: "directEdit.pushPull", tool: "pushPull", icon: "pushPull", title: qsTr("Push/Pull") },
            { command: "directEdit.resizeHole", tool: "resize", icon: "resizeHole", title: qsTr("Resize hole") }
        ]
        delegate: ToolButton {
            required property var modelData
            objectName: "modelTool." + modelData.tool
            iconName: modelData.icon
            enabled: !Session.readOnly
            checked: DirectEdit.active && DirectEdit.tool === modelData.tool
            toolTipText: modelData.title + root.shortcut(modelData.command, hovered)
            Accessible.checkable: true
            Accessible.checked: checked
            onClicked: {
                if (checked)
                    DirectEdit.cancel()
                else
                    Commands.trigger(modelData.command)
            }
        }
    }
}
