// The constraint tools while sketching (task T-093), in SketchPanel.qml (the shell's view area):
//
//   constraintToolbar  bottom centre: the smart dimension tool (D), the geometric constraints (each enabled only when
//                      the selection fits; its tooltip says what to select), driven / driving for the selected
//                      dimension, and deleting the selected constraint. The same commands as the palette and the keys
//                      (sketch.constrain.*).
//   constraintIssues   above it, while the last solve names conflicting or redundant constraints: the list of them;
//                      a click selects one (in the view too), so it can be deleted or made driven.
import QtQuick
import RayCad.Ui

Item {
    id: root
    objectName: "constraintsPanel"

    // T-103: width kept free on the left (the sketch tools' column): the toolbar is centred in the rest.
    property real leftReserve: 0
    // The constraint toolbar's height along the bottom (0 when hidden): the sketch's other panels stay above it.
    readonly property real toolbarHeight: toolbar.visible ? toolbar.height : 0

    function shortcut(id, hovered) {
        if (!hovered)
            return ""
        const s = Shortcuts.revision >= 0 ? Shortcuts.shortcutText(id) : ""
        return s !== "" ? " (" + s + ")" : ""
    }

    PanelBase {
        id: toolbar
        objectName: "constraintToolbar"
        visible: SketchTool.active
        anchors.bottom: parent.bottom
        x: root.leftReserve + Math.max(0, (parent.width - root.leftReserve - width) / 2)
        width: toolRow.width + 2 * Theme.spacingXs
        height: toolRow.implicitHeight + 2 * Theme.spacingXs
        clip: true

        // T-103: one row where there is room; in a narrow view (a large scale) the tools go on to a second row
        // instead of being cut off.
        Flow {
            id: toolRow
            // The width of the tools in one row.
            readonly property real naturalWidth: {
                let w = 0
                let n = 0
                for (let i = 0; i < children.length; ++i) {
                    if (children[i].visible && children[i].width > 0) {
                        w += children[i].width
                        ++n
                    }
                }
                return w + Math.max(0, n - 1) * spacing
            }
            x: Theme.spacingXs
            y: Theme.spacingXs
            width: Math.max(Theme.controlHeight, Math.min(naturalWidth, root.width - root.leftReserve - 2 * Theme.spacingXs))
            spacing: Theme.spacingXs / 2

            ToolButton {
                objectName: "constraintTool.dimension"
                iconName: "glyph-dimension"
                focusPolicy: Qt.TabFocus // a click leaves the keys with the sketch (Delete, Esc); Tab reaches it (T-103)
                checked: SketchConstraints.dimensionTool
                toolTipText: qsTr("Smart dimension: length, distance, angle, radius or diameter of what you pick")
                             + root.shortcut("sketch.constrain.dimension", hovered)
                Accessible.checkable: true
                Accessible.checked: checked
                onClicked: SketchConstraints.dimensionTool ? SketchConstraints.setDimensionTool(false)
                                                           : Commands.trigger("sketch.constrain.dimension")
            }
            Item { // a separator (a Flow places it; the line in its middle)
                width: Theme.borderWidth
                height: Theme.controlHeight
                Rectangle {
                    anchors.centerIn: parent
                    width: parent.width
                    height: Theme.controlHeightSmall
                    color: Theme.panelBorder
                }
            }
            Repeater {
                model: SketchConstraints.actions
                // A disabled button gets no hover: the wrapper shows why it is disabled.
                delegate: Item {
                    id: wrap
                    required property var modelData
                    readonly property bool hovered: hover.hovered
                    objectName: "constraintTool." + modelData.name
                    width: button.width
                    height: button.height
                    ToolButton {
                        id: button
                        objectName: "constraintButton." + wrap.modelData.name
                        iconName: wrap.modelData.icon
                        enabled: wrap.modelData.enabled
                        focusPolicy: Qt.TabFocus
                        toolTipText: wrap.modelData.title
                        onClicked: Commands.trigger("sketch.constrain." + wrap.modelData.name)
                    }
                    HoverHandler {
                        id: hover
                    }
                    HoverToolTip {
                        target: wrap
                        text: wrap.modelData.title + root.shortcut("sketch.constrain." + wrap.modelData.name, wrap.hovered)
                              + (wrap.modelData.enabled ? "" : ": " + wrap.modelData.reason)
                    }
                }
            }
            Item { // a separator (a Flow places it; the line in its middle)
                width: Theme.borderWidth
                height: Theme.controlHeight
                Rectangle {
                    anchors.centerIn: parent
                    width: parent.width
                    height: Theme.controlHeightSmall
                    color: Theme.panelBorder
                }
            }
            ToolButton {
                objectName: "constraintTool.driven"
                iconName: "driven"
                focusPolicy: Qt.TabFocus
                enabled: SketchConstraints.selectedIsDimension
                checked: SketchConstraints.selectedDriven
                toolTipText: SketchConstraints.selectedDriven
                             ? qsTr("Driven dimension (a reference): make it driving again")
                             : qsTr("Make the selected dimension driven (a reference that does not constrain)")
                Accessible.checkable: true
                Accessible.checked: checked
                onClicked: Commands.trigger("sketch.constrain.driven")
            }
            ToolButton {
                objectName: "constraintTool.delete"
                iconName: "delete"
                focusPolicy: Qt.TabFocus
                enabled: SketchConstraints.selected !== ""
                toolTipText: qsTr("Delete the selected constraint or dimension (Delete)")
                onClicked: Commands.trigger("sketch.constrain.delete")
            }
        }
    }

    PanelBase {
        id: issues
        objectName: "constraintIssues"
        visible: SketchTool.active && SketchConstraints.offenders.length > 0
        anchors.bottom: toolbar.top
        anchors.bottomMargin: Theme.spacingS
        anchors.horizontalCenter: parent.horizontalCenter
        width: Math.min(parent.width - 2 * Theme.spacingL,
                        Math.max(issueColumn.implicitWidth, Theme.controlHeight * 8) + 2 * Theme.spacingM)
        height: Math.min(parent.height / 3, issueColumn.implicitHeight + 2 * Theme.spacingS)
        clip: true

        Column {
            id: issueColumn
            x: Theme.spacingM
            y: Theme.spacingS
            width: issues.width - 2 * Theme.spacingM
            spacing: Theme.spacingXs / 2

            Label {
                font: Theme.strongFont
                color: Theme.sketchConflict
                text: SketchTool.status === "conflict" ? qsTr("Conflicting constraints") : qsTr("Redundant constraints")
            }
            Label {
                width: parent.width
                secondary: true
                font: Theme.smallFont
                wrapMode: Text.Wrap
                elide: Text.ElideNone
                text: qsTr("Select one to delete it or make it driven.")
            }
            Repeater {
                model: SketchConstraints.offenders
                delegate: Button {
                    required property var modelData
                    required property int index
                    objectName: "constraintIssue." + index
                    width: issueColumn.width
                    checkable: false
                    focusPolicy: Qt.TabFocus
                    text: modelData.title + " · " + modelData.why
                    primary: modelData.selected
                    onClicked: SketchConstraints.selectConstraint(modelData.cid)
                }
            }
        }
    }
}
