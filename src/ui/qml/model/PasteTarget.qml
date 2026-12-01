// B10: Paste Feature of a feature that cuts or joins a body this document does not have: which of this document's
// bodies it works on (FeatureTool.pasteBodies), or Cancel. In the feature panel's place: right of the model tools
// column, below the selection filter; the shell keeps the view cube clear of it (coverLeft, Shell.qml panelsLeft).
import QtQuick
import RayCad.Ui

Item {
    id: root

    readonly property var bodies: FeatureTool.pasteBodies
    // As FeaturePanel.qml: the model tools column on the left, the selection filter above while there are bodies.
    property real leftInset: Theme.controlHeight + 2 * Theme.spacingXs + Theme.panelGap
    property real topInset: (Scene.bodyCount > 0 && !SketchTool.active
                             ? Theme.controlHeight + 2 * Theme.spacingXs + Theme.panelGap : 0)
    readonly property real coverLeft: panel.visible ? panel.x + panel.width + Theme.panelGap : 0

    PanelBase {
        id: panel
        objectName: "pasteTarget"
        visible: root.bodies.length > 0
        x: root.leftInset
        y: root.topInset
        width: Math.min(parent.width - root.leftInset - Theme.spacingL, Theme.controlHeight * 12)
        height: column.implicitHeight + 2 * Theme.spacingM

        Column {
            id: column
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: Theme.spacingM
            spacing: Theme.spacingS

            Label {
                width: parent.width
                wrapMode: Text.WordWrap
                elide: Text.ElideNone
                font: Theme.strongFont
                text: qsTr("Paste feature")
            }
            Label {
                width: parent.width
                wrapMode: Text.WordWrap
                elide: Text.ElideNone
                secondary: true
                text: qsTr("The copied feature cuts or joins a body. Which body of this document?")
            }
            ComboBox {
                id: bodyChoice
                objectName: "pasteTargetBody"
                width: parent.width
                model: root.bodies
                textRole: "name"
                valueRole: "id"
                Accessible.name: qsTr("Body to cut or join")
            }
            Flow {
                width: parent.width
                spacing: Theme.spacingS
                Button {
                    objectName: "pasteTargetOk"
                    text: qsTr("Paste")
                    onClicked: FeatureTool.pasteInto(bodyChoice.currentValue)
                }
                Button {
                    objectName: "pasteTargetCancel"
                    text: qsTr("Cancel")
                    onClicked: FeatureTool.cancelPaste()
                }
            }
        }
    }
}
