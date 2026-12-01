// B10: a tab for every open document, under the top bar while more than one is open. A click shows that document (its
// view, selection and tree row as they were); the cross closes it, asking first when it has unsaved changes.
// The tabs scroll sideways when they do not fit.
import QtQuick
import RayCad.Ui

PanelBase {
    id: root
    objectName: "documentTabs"

    readonly property var documents: Session.documents
    visible: documents.length > 1
    height: visible ? Theme.controlHeight + 2 * Theme.spacingXs : 0

    ListView {
        id: tabList
        objectName: "documentTabList"
        anchors.fill: parent
        anchors.margins: Theme.spacingXs
        orientation: ListView.Horizontal
        spacing: Theme.spacingXs
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: root.documents
        currentIndex: {
            for (let i = 0; i < root.documents.length; ++i) {
                if (root.documents[i].active)
                    return i
            }
            return -1
        }
        onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)

        delegate: Row {
            id: tab
            required property var modelData
            required property int index
            spacing: 0
            height: tabList.height

            ToolButton {
                id: tabButton
                objectName: "documentTab." + tab.index
                height: parent.height
                // The title with a dot while it has unsaved changes; a long one is cut, in full in the tooltip.
                width: Math.min(implicitWidth, Theme.controlHeight * 8)
                text: tab.modelData.title + (tab.modelData.dirty ? " •" : "")
                checkable: true
                checked: tab.modelData.active
                toolTipText: tab.modelData.path !== "" ? tab.modelData.path : tab.modelData.title
                Accessible.name: qsTr("Document %1").arg(tab.modelData.title)
                                 + (tab.modelData.dirty ? qsTr(", unsaved changes") : "")
                onClicked: Session.activate(tab.modelData.id)
            }
            ToolButton {
                objectName: "documentTabClose." + tab.index
                anchors.verticalCenter: parent.verticalCenter
                compact: true
                iconName: "close"
                toolTipText: qsTr("Close %1").arg(tab.modelData.title)
                onClicked: Files.closeTab(tab.modelData.id)
            }
        }
    }
}
