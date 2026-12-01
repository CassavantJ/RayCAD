// The trim mode of the CAM workspace (feature gap B16; CamTrim, cam/trim_tool.h) in the shell's viewportArea: passes
// and regions removed from the selected operation's toolpath. The pass under the pointer is highlighted; a click marks
// it for removal (again: keeps it); a box dragged in the view marks a region (at every depth). The list holds the
// operation's edits, the new ones marked; Apply stores them as one undo step and generates the toolpath again,
// Cancel (Esc) leaves the operation as it was.
import QtQuick
import RayCad.Ui

Item {
    id: root
    objectName: "trimPanelHost"

    // Below the selection filter, which the shell shows over the view while there are bodies.
    property real topInset: Scene.bodyCount > 0 ? Theme.controlHeight + 2 * Theme.spacingXs + Theme.panelGap : 0
    readonly property real triadSpace: Theme.controlHeight * 2 + Theme.panelGap
    readonly property real rowWidth: Theme.controlHeight * 10
    // How much of the view the panel covers from the left edge (0 while closed): Fit frames the model beside it.
    readonly property real coverLeft: panel.visible ? panel.x + panel.width + Theme.panelGap : 0

    PanelBase {
        id: panel
        objectName: "trimPanel"
        visible: CamTrim.active
        x: 0
        y: root.topInset
        width: column.implicitWidth + 2 * Theme.spacingM
        height: Math.min(root.height - root.topInset - root.triadSpace, column.implicitHeight + 2 * Theme.spacingM)
        clip: true

        Flickable {
            anchors.fill: parent
            anchors.margins: Theme.spacingM
            contentHeight: column.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            interactive: contentHeight > height

            Column {
                id: column
                spacing: Theme.spacingS

                Item {
                    width: root.rowWidth
                    height: Math.max(titleRow.height, closeButton.height)
                    Row {
                        id: titleRow
                        spacing: Theme.spacingS
                        anchors.verticalCenter: parent.verticalCenter
                        Icon {
                            anchors.verticalCenter: parent.verticalCenter
                            name: "path-trim"
                            color: Theme.accentText
                        }
                        Label {
                            objectName: "trimTitle"
                            anchors.verticalCenter: parent.verticalCenter
                            width: root.rowWidth - closeButton.width - Theme.iconSize - 2 * Theme.spacingS
                            font: Theme.strongFont
                            text: qsTr("Trim %1").arg(CamTrim.operationName)
                        }
                    }
                    ToolButton {
                        id: closeButton
                        objectName: "trimClose"
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        compact: true
                        iconName: "close"
                        toolTipText: qsTr("Cancel (Esc)")
                        Accessible.name: qsTr("Cancel the trim")
                        onClicked: CamTrim.cancel()
                    }
                }
                Label {
                    width: root.rowWidth
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    secondary: true
                    font: Theme.smallFont
                    text: qsTr("Click a pass in the view to remove it, click it again to keep it. Drag a box to remove every cut inside it, at every depth (seen from above it is the box drawn). The links around what is removed are made again, and every entry into material checked.")
                }
                Label {
                    objectName: "trimHover"
                    width: root.rowWidth
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    text: CamTrim.hoverText !== "" ? CamTrim.hoverText : qsTr("Point at a pass of the toolpath")
                    secondary: CamTrim.hoverText === ""
                }

                Label {
                    objectName: "trimEmpty"
                    visible: CamTrim.edits.length === 0
                    width: root.rowWidth
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    secondary: true
                    text: qsTr("Nothing removed: the whole toolpath is cut.")
                }
                Repeater {
                    model: CamTrim.edits
                    delegate: Item {
                        id: editRow
                        required property var modelData
                        required property int index
                        objectName: "trimEdit." + index
                        width: root.rowWidth
                        height: Math.max(Theme.rowHeight, editText.implicitHeight)
                        Icon {
                            id: editIcon
                            anchors.verticalCenter: parent.verticalCenter
                            name: editRow.modelData.region ? "rectangle" : "path-trim"
                            color: editRow.modelData.pending ? Theme.error : Theme.textSecondary
                        }
                        Label {
                            id: editText
                            anchors.left: editIcon.right
                            anchors.leftMargin: Theme.spacingXs
                            anchors.right: removeButton.left
                            anchors.rightMargin: Theme.spacingXs
                            anchors.verticalCenter: parent.verticalCenter
                            wrapMode: Text.Wrap
                            elide: Text.ElideNone
                            text: editRow.modelData.text + (editRow.modelData.pending ? " " + qsTr("(new)") : "")
                        }
                        ToolButton {
                            id: removeButton
                            objectName: "trimEditRemove." + editRow.index
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            compact: true
                            iconName: "close"
                            toolTipText: qsTr("Keep this part of the toolpath")
                            Accessible.name: qsTr("Remove edit %1").arg(editRow.index + 1)
                            onClicked: CamTrim.remove(editRow.index)
                        }
                    }
                }

                Label {
                    objectName: "trimMessage"
                    visible: CamTrim.message !== ""
                    width: root.rowWidth
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    color: Theme.textSecondary
                    text: CamTrim.message
                }
                Row {
                    spacing: Theme.spacingS
                    layoutDirection: Qt.RightToLeft
                    width: root.rowWidth
                    Button {
                        objectName: "trimApply"
                        primary: true
                        text: qsTr("Apply")
                        enabled: CamTrim.canApply
                        toolTipText: qsTr("Store the edits and generate the toolpath again")
                        onClicked: CamTrim.apply()
                    }
                    Button {
                        objectName: "trimCancel"
                        text: qsTr("Cancel")
                        toolTipText: qsTr("Leave the toolpath as it was (Esc)")
                        onClicked: CamTrim.cancel()
                    }
                }
            }
        }
    }

    // Esc cancels wherever the focus is while no job claims the keys and no dialog over the
    // workspace (post, setup sheet, tool library, templates) has its own.
    Shortcut {
        sequence: "Esc"
        enabled: CamTrim.active && !Session.jobActive && !CamPost.active && !CamTools.shown
                 && !CamTemplates.shown && !CamSheet.active
        onActivated: CamTrim.cancel()
    }
}
