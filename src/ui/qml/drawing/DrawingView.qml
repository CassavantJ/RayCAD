// The 2D drawing view (feature-gaps.md 2.4; Drawings, drawing/drawing_model.h): the open drawing's sheet over the
// whole view area. Opened by File > New Drawing from Part (drawings.new) or Open Drawing... (drawings.open).
//   Toolbar   sheet size, sheet scale, projection angle, add a projected view of the selected view (choose the side),
//             add an isometric view, delete the selected view, fit, export PDF, export DXF, print, close.
//   Sheet     SheetItem (drawing/sheet_item.h): wheel zooms, middle or right drag (or Space + drag) pans; a click
//             selects a view, a drag moves it (one undo step); arrows nudge it, Delete removes it, F fits.
//   Panel     the selected view: its name, scale, and the hidden line, tangent edge and centre line switches.
// Views whose lines are being made again after a model change keep their old lines with a dashed outline, and the
// status line says "Updating views...". Exports wait for nothing: they make any view that is out of date first.
import QtQuick
import QtQuick.Dialogs
import RayCad.Ui

Item {
    id: root
    objectName: "drawingViewHost"

    readonly property var sel: Drawings.selected
    readonly property bool hasSelection: sel.id !== undefined
    // The selected view's panel: wide enough for its switches' text (never cut), up to half the view.
    readonly property real panelWidth: Math.min(width * 0.5,
                                                Math.max(Theme.controlHeight * 7, hiddenSwitch.implicitWidth,
                                                         tangentSwitch.implicitWidth, centresSwitch.implicitWidth))

    Connections {
        target: Drawings
        function onExportDialogRequested(kind, folder, name) {
            exportDialogLoader.active = true
            const dialog = exportDialogLoader.item
            dialog.kind = kind
            if (folder.toString() !== "")
                dialog.currentFolder = folder
            dialog.selectedFile = folder.toString() !== "" ? folder.toString() + "/" + name : name
            dialog.open()
        }
    }

    Loader {
        id: exportDialogLoader
        active: false
        sourceComponent: Component {
            FileDialog {
                objectName: "drawingExportDialog"
                property string kind: "pdf"
                title: kind === "pdf" ? qsTr("Export drawing as PDF") : qsTr("Export drawing sheet as DXF")
                fileMode: FileDialog.SaveFile
                nameFilters: kind === "pdf" ? [qsTr("PDF documents (*.pdf)")] : [qsTr("DXF drawings (*.dxf)")]
                defaultSuffix: kind
                onAccepted: {
                    if (kind === "pdf")
                        Drawings.exportPdf(selectedFile)
                    else
                        Drawings.exportDxf(selectedFile)
                }
            }
        }
    }

    PanelBase {
        id: panel
        objectName: "drawingView"
        anchors.fill: parent
        visible: Drawings.open
        glass: false // the sheet covers the model: nothing to see through
        Accessible.role: Accessible.Pane
        Accessible.name: qsTr("Drawing %1").arg(Drawings.name)

        Item {
            anchors.fill: parent
            anchors.margins: Theme.spacingS

            // ---- toolbar ----
            Flow {
                id: toolbar
                objectName: "drawingToolbar"
                anchors.left: parent.left
                anchors.right: parent.right
                spacing: Theme.spacingXs

                IconText {
                    height: Theme.controlHeight
                    iconName: "drawing"
                    text: Drawings.name
                    font: Theme.strongFont
                }
                ComboBox {
                    id: sizeBox
                    objectName: "drawingSheetSize"
                    width: Math.max(Theme.controlHeight * 3, naturalWidth)
                    model: Drawings.sheetSizeNames
                    currentIndex: Drawings.sheetSizeNames.indexOf(Drawings.sheetSizeName)
                    accessibleLabel: qsTr("Sheet size")
                    onActivated: index => Drawings.setSheetSize(Drawings.sheetSizeNames[index])
                    HoverToolTip {
                        text: qsTr("Sheet size")
                    }
                }
                ComboBox {
                    objectName: "drawingSheetScale"
                    width: Math.max(Theme.controlHeight * 3, naturalWidth)
                    model: Drawings.scaleChoices
                    currentIndex: Drawings.scaleChoices.indexOf(Drawings.sheetScale)
                    displayText: qsTr("Scale %1").arg(Drawings.sheetScale)
                    accessibleLabel: qsTr("Sheet scale")
                    onActivated: index => Drawings.setSheetScale(Drawings.scaleChoices[index])
                }
                ComboBox {
                    objectName: "drawingProjection"
                    width: Math.max(Theme.controlHeight * 4, naturalWidth)
                    model: [qsTr("Third angle"), qsTr("First angle")]
                    currentIndex: Drawings.projection === "first" ? 1 : 0
                    accessibleLabel: qsTr("Projection angle")
                    onActivated: index => Drawings.setProjection(index === 1 ? "first" : "third")
                }
                ToolButton {
                    id: addProjected
                    objectName: "drawingAddProjected"
                    iconName: "view-projected"
                    enabled: root.hasSelection
                    toolTipText: root.hasSelection ? qsTr("Add a view projected from %1").arg(root.sel.name)
                                                   : qsTr("Add a projected view: select the view to project first")
                    onClicked: sideMenuLoader.open()
                    Loader {
                        id: sideMenuLoader
                        active: false
                        function open() {
                            active = true
                            item.popup(addProjected, 0, addProjected.height)
                        }
                        sourceComponent: Component {
                            Menu {
                                objectName: "drawingSideMenu"
                                MenuItem {
                                    objectName: "drawingSide.right"
                                    text: qsTr("From the right")
                                    onTriggered: Drawings.addProjectedView(root.sel.id, "right")
                                }
                                MenuItem {
                                    objectName: "drawingSide.left"
                                    text: qsTr("From the left")
                                    onTriggered: Drawings.addProjectedView(root.sel.id, "left")
                                }
                                MenuItem {
                                    objectName: "drawingSide.top"
                                    text: qsTr("From the top")
                                    onTriggered: Drawings.addProjectedView(root.sel.id, "top")
                                }
                                MenuItem {
                                    objectName: "drawingSide.bottom"
                                    text: qsTr("From the bottom")
                                    onTriggered: Drawings.addProjectedView(root.sel.id, "bottom")
                                }
                            }
                        }
                    }
                }
                ToolButton {
                    objectName: "drawingAddIso"
                    iconName: "cube"
                    toolTipText: qsTr("Add an isometric view")
                    onClicked: Drawings.addIsoView()
                }
                ToolButton {
                    objectName: "drawingDeleteView"
                    iconName: "trash"
                    enabled: root.hasSelection
                    toolTipText: root.hasSelection ? qsTr("Delete %1 and the views projected from it").arg(root.sel.name)
                                                   : qsTr("Delete the selected view")
                    onClicked: Drawings.removeView(root.sel.id)
                }
                ToolButton {
                    objectName: "drawingFit"
                    iconName: "fit"
                    toolTipText: qsTr("Fit the sheet to the view (F)")
                    onClicked: sheetItem.fitToSheet()
                }
                Button {
                    objectName: "drawingExportPdf"
                    iconName: "export"
                    text: qsTr("PDF…")
                    enabled: !Drawings.exporting
                    toolTipText: qsTr("Export the drawing as PDF, every sheet at its true size")
                    onClicked: Drawings.chooseExportPdf()
                }
                Button {
                    objectName: "drawingExportDxf"
                    iconName: "export"
                    text: qsTr("DXF…")
                    enabled: !Drawings.exporting
                    toolTipText: qsTr("Export the sheet shown as DXF, one layer per line type")
                    onClicked: Drawings.chooseExportDxf()
                }
                ToolButton {
                    objectName: "drawingPrint"
                    iconName: "print"
                    enabled: !Drawings.exporting
                    toolTipText: qsTr("Print: opens the drawing as a PDF in your PDF viewer, to print from there at "
                                      + "100 % scale")
                    onClicked: Drawings.print()
                }
                ToolButton {
                    objectName: "drawingClose"
                    iconName: "close"
                    toolTipText: qsTr("Close the drawing (it stays in the document)")
                    onClicked: Drawings.close()
                }
            }

            // ---- status ----
            Label {
                id: status
                objectName: "drawingStatus"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: toolbar.bottom
                anchors.topMargin: Theme.spacingXs
                height: implicitHeight
                wrapMode: Text.Wrap
                secondary: text === ""
                color: Drawings.statusText !== "" ? Theme.warning : Theme.textSecondary
                text: Drawings.exporting ? qsTr("Exporting the drawing…")
                      : Drawings.statusText !== "" ? Drawings.statusText
                      : qsTr("%1, scale %2. Drag a view to move it; arrows nudge it, Delete removes it.")
                            .arg(Drawings.sheetSizeName).arg(Drawings.sheetScale)
            }

            // ---- the sheet, and the selected view's properties ----
            SheetItem {
                id: sheetItem
                objectName: "drawingSheet"
                anchors.left: parent.left
                anchors.right: viewPanel.visible ? viewPanel.left : parent.right
                anchors.rightMargin: viewPanel.visible ? Theme.spacingS : 0
                anchors.top: status.bottom
                anchors.topMargin: Theme.spacingXs
                anchors.bottom: parent.bottom
                model: Drawings
                backgroundColor: Theme.windowBg
                paperColor: Theme.panelBg
                inkColor: Theme.textPrimary
                edgeColor: Theme.panelBorder
                staleColor: Theme.warning
                errorColor: Theme.error
                selectionColor: Theme.selection
                activeFocusOnTab: true
                Accessible.role: Accessible.Graphic
                Accessible.name: qsTr("Drawing sheet %1, %2 views").arg(Drawings.name).arg(Drawings.views.length)
                Accessible.description: qsTr("Click a view to select it; arrows move it, Delete removes it, F fits")
                FocusRing {
                    visible: sheetItem.activeFocus
                }
            }

            Item {
                id: viewPanel
                objectName: "drawingViewPanel"
                visible: root.hasSelection
                anchors.right: parent.right
                anchors.top: status.bottom
                anchors.topMargin: Theme.spacingXs
                anchors.bottom: parent.bottom
                width: root.panelWidth
                Accessible.role: Accessible.Pane
                Accessible.name: qsTr("View %1").arg(root.hasSelection ? root.sel.name : "")

                Column {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    spacing: Theme.spacingXs
                    PanelHeader {
                        width: parent.width
                        title: root.hasSelection ? root.sel.name : ""
                        iconName: "drawing"
                    }
                    Label {
                        width: parent.width
                        wrapMode: Text.Wrap
                        secondary: true
                        visible: text !== ""
                        text: !root.hasSelection ? ""
                              : root.sel.error !== "" ? qsTr("Could not be made: %1").arg(root.sel.error)
                              : root.sel.stale || root.sel.missing ? qsTr("Updating from the model…")
                              : root.sel.kind === "projected" ? qsTr("Projected view, aligned with its parent")
                              : root.sel.kind === "base" ? qsTr("Base view") : ""
                    }
                    ComboBox {
                        objectName: "drawingViewScale"
                        width: parent.width
                        readonly property var choices: [""].concat(Drawings.scaleChoices)
                        model: [qsTr("Sheet scale (%1)").arg(Drawings.sheetScale)].concat(Drawings.scaleChoices)
                        currentIndex: !root.hasSelection || !root.sel.ownScale ? 0
                                      : Math.max(0, Drawings.scaleChoices.indexOf(root.sel.scale) + 1)
                        accessibleLabel: qsTr("View scale")
                        onActivated: index => Drawings.setViewScale(root.sel.id, choices[index])
                    }
                    Switch {
                        id: hiddenSwitch
                        objectName: "drawingViewHidden"
                        width: parent.width
                        text: qsTr("Hidden lines")
                        checked: root.hasSelection && root.sel.showHidden
                        onToggled: Drawings.setViewOption(root.sel.id, "hidden", checked)
                    }
                    Switch {
                        id: tangentSwitch
                        objectName: "drawingViewTangent"
                        width: parent.width
                        text: qsTr("Tangent edges")
                        checked: root.hasSelection && root.sel.showTangent
                        onToggled: Drawings.setViewOption(root.sel.id, "tangent", checked)
                    }
                    Switch {
                        id: centresSwitch
                        objectName: "drawingViewCentres"
                        width: parent.width
                        text: qsTr("Centre lines")
                        checked: root.hasSelection && root.sel.showCentreLines
                        onToggled: Drawings.setViewOption(root.sel.id, "centreLines", checked)
                    }
                }
            }
        }
    }

    // ---- Open Drawing...: the document's drawings ----
    PanelBase {
        id: chooser
        objectName: "drawingChooser"
        visible: Drawings.choosing
        glass: false
        anchors.centerIn: parent
        width: Math.min(parent.width - 2 * Theme.spacingL, Math.max(Theme.sidePanelWidth, chooserColumn.implicitWidth
                                                                     + 2 * Theme.spacingM))
        height: Math.min(parent.height - 2 * Theme.spacingL, chooserColumn.implicitHeight + 2 * Theme.spacingM)
        Accessible.role: Accessible.Dialog
        Accessible.name: qsTr("Open drawing")
        Column {
            id: chooserColumn
            anchors.fill: parent
            anchors.margins: Theme.spacingM
            spacing: Theme.spacingXs
            Label {
                text: qsTr("Open drawing")
                font: Theme.strongFont
            }
            Repeater {
                model: Drawings.drawings
                Button {
                    required property var modelData
                    required property int index
                    objectName: "drawingChoice." + index
                    width: chooserColumn.width
                    text: modelData.name
                    onClicked: Drawings.openDrawing(modelData.id)
                }
            }
            Button {
                objectName: "drawingChooserCancel"
                text: qsTr("Cancel")
                onClicked: Drawings.cancelChoose()
            }
        }
    }
}
