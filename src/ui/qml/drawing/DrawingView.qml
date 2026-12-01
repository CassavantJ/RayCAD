// The 2D drawing view (feature-gaps.md 2.4; Drawings, drawing/drawing_model.h): the open drawing's sheet over the
// whole view area. Opened by File > New Drawing from Part (drawings.new) or Open Drawing... (drawings.open).
//   Toolbar   sheet size, sheet scale, projection angle, add a projected view of the selected view (choose the side),
//             add an isometric view, delete the selected view, fit, export PDF, export DXF, print, close; then the
//             dimension and annotation tools (Drawings.tools, drawings.tool.*: their keys work while the drawing is
//             open) and the dimension style.
//   Status    what the view is doing, what the tool in use asks for, and how many dimensions need attention (Show
//             selects the next of them).
//   Sheet     SheetItem (drawing/sheet_item.h): wheel zooms, middle or right drag (or Space + drag) pans; a click
//             selects a view or an annotation, a drag moves it (one undo step); arrows nudge it, Delete removes it,
//             F fits. With a tool: the pointer snaps, a click picks or places, Enter finishes, Esc steps back.
//   Panel     the tool's options (the note's text, the finish, the datum letter, the feature control frame), else the
//             selected annotation's fields (value, prefix, suffix, tolerance, the note's text, the frame, the datum,
//             the finish; a broken one: why, Re-attach and Delete), else the selected view (its scale and switches),
//             else the dimension style when its toolbar button is on.
// Views whose lines are being made again after a model change keep their old lines with a dashed outline, and the
// status line says "Updating views...". Exports wait for nothing: they make any view that is out of date first.
import QtQuick
import QtQuick.Dialogs
import QtQuick.Templates as T
import RayCad.Ui

Item {
    id: root
    objectName: "drawingViewHost"

    readonly property var sel: Drawings.selected
    readonly property bool hasSelection: sel.id !== undefined
    readonly property var ann: Drawings.annotation
    readonly property bool hasAnnotation: ann.id !== undefined
    readonly property bool toolOn: Drawings.tool !== ""
    property bool styleOpen: false
    readonly property var opts: Drawings.toolOptions
    readonly property bool panelShown: toolOn || hasAnnotation || Drawings.selectedAnnotations.length > 1
                                       || hasSelection || styleOpen
    // The side panel: wide enough for its fields' text (never cut), up to half the view.
    readonly property real panelWidth: Math.min(width * 0.5,
                                                Math.max(Theme.controlHeight * 9, hiddenSwitch.implicitWidth,
                                                         tangentSwitch.implicitWidth, centresSwitch.implicitWidth))

    // The key of a command, for a tooltip (read only while hovered: the shortcut map loads on first use).
    function shortcut(id, hovered) {
        if (!hovered)
            return ""
        const s = Shortcuts.revision >= 0 ? Shortcuts.shortcutText(id) : ""
        return s !== "" ? " (" + s + ")" : ""
    }
    function toolIcon(id) {
        for (const t of Drawings.tools) {
            if (t.id === id)
                return t.icon
        }
        return "drawing"
    }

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
        function onEditRequested(id) {
            // A double-click on an annotation: its first field.
            Qt.callLater(() => {
                const f = annotationLoader.item ? annotationLoader.item.firstField : null
                if (f)
                    f.forceActiveFocus()
            })
        }
        function onToolChanged() {
            if (Drawings.toolTyping)
                Qt.callLater(() => noteText.forceActiveFocus())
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
                    enabled: root.hasSelection || Drawings.selectedAnnotations.length > 0
                    toolTipText: Drawings.selectedAnnotations.length > 0 ? qsTr("Delete the selected annotations")
                                 : root.hasSelection ? qsTr("Delete %1 and the views projected from it").arg(root.sel.name)
                                 : qsTr("Delete the selected view or annotations")
                    onClicked: Drawings.removeSelected()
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
                // The dimension and annotation tools.
                Rectangle {
                    width: Theme.borderWidth
                    height: Theme.controlHeight
                    color: Theme.panelBorder
                }
                Repeater {
                    model: Drawings.tools
                    delegate: ToolButton {
                        required property var modelData
                        objectName: "drawingTool." + modelData.id
                        iconName: modelData.icon
                        checked: Drawings.tool === modelData.id
                        toolTipText: modelData.title + root.shortcut(modelData.command, hovered)
                        Accessible.checkable: true
                        Accessible.checked: checked
                        onClicked: {
                            Commands.trigger(modelData.command)
                            sheetItem.forceActiveFocus()
                        }
                    }
                }
                ToolButton {
                    objectName: "drawingDimStyle"
                    iconName: "dim-style"
                    checked: root.styleOpen
                    toolTipText: qsTr("Dimension style: standard, decimals, text height and arrow size")
                    Accessible.checkable: true
                    Accessible.checked: checked
                    onClicked: root.styleOpen = !root.styleOpen
                }
            }

            // ---- status ----
            Flow {
                id: status
                objectName: "drawingStatusRow"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: toolbar.bottom
                anchors.topMargin: Theme.spacingXs
                spacing: Theme.spacingS
                Label {
                    id: statusText
                    objectName: "drawingStatus"
                    width: Math.min(implicitWidth, status.width)
                    wrapMode: Text.Wrap
                    secondary: text === ""
                    color: Drawings.statusText !== "" ? Theme.warning : root.toolOn ? Theme.textPrimary
                                                                                    : Theme.textSecondary
                    text: Drawings.exporting ? qsTr("Exporting the drawing…")
                          : Drawings.statusText !== "" ? Drawings.statusText
                          : root.toolOn ? qsTr("%1: %2").arg(Drawings.toolTitle).arg(Drawings.toolPrompt)
                          : qsTr("%1, scale %2. Drag a view or a dimension to move it; arrows nudge it, Delete removes it.")
                                .arg(Drawings.sheetSizeName).arg(Drawings.sheetScale)
                }
                Label {
                    objectName: "drawingBroken"
                    visible: Drawings.brokenCount > 0
                    height: brokenNext.height
                    verticalAlignment: Text.AlignVCenter
                    color: Theme.error
                    text: Drawings.brokenText
                }
                Button {
                    id: brokenNext
                    objectName: "drawingBrokenNext"
                    visible: Drawings.brokenCount > 0
                    text: qsTr("Show")
                    toolTipText: qsTr("Select the next dimension that needs attention: its panel says why")
                    onClicked: Drawings.selectNextBroken()
                }
            }

            // ---- the sheet, and the side panel ----
            SheetItem {
                id: sheetItem
                objectName: "drawingSheet"
                anchors.left: parent.left
                anchors.right: sidePanel.visible ? sidePanel.left : parent.right
                anchors.rightMargin: sidePanel.visible ? Theme.spacingS : 0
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
                snapColor: Theme.accent
                previewColor: Theme.accent
                snapRadius: Theme.iconSize * 0.75
                activeFocusOnTab: true
                Accessible.role: Accessible.Graphic
                Accessible.name: qsTr("Drawing sheet %1, %2 views, %3 annotations").arg(Drawings.name)
                                     .arg(Drawings.views.length).arg(Drawings.annotations.length)
                Accessible.description: root.toolOn ? Drawings.toolPrompt
                                                    : qsTr("Click a view or a dimension to select it; arrows move it, "
                                                           + "Delete removes it, F fits")
                FocusRing {
                    visible: sheetItem.activeFocus
                }
                ToolTip {
                    objectName: "drawingHoverTip"
                    visible: sheetItem.hoverTip !== ""
                    text: sheetItem.hoverTip
                    x: Math.min(sheetItem.hoverPoint.x + Theme.spacingM, Math.max(0, sheetItem.width - width))
                    y: sheetItem.hoverPoint.y + Theme.spacingL
                }
            }

            Item {
                id: sidePanel
                objectName: "drawingViewPanel"
                visible: root.panelShown
                anchors.right: parent.right
                anchors.top: status.bottom
                anchors.topMargin: Theme.spacingXs
                anchors.bottom: parent.bottom
                width: root.panelWidth
                Accessible.role: Accessible.Pane
                Accessible.name: root.toolOn ? Drawings.toolTitle
                                 : root.hasAnnotation ? root.ann.title
                                 : root.hasSelection ? qsTr("View %1").arg(root.sel.name)
                                 : qsTr("Dimension style")

                Flickable {
                    id: sideFlick
                    anchors.fill: parent
                    contentWidth: width
                    contentHeight: sideColumn.implicitHeight
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar {}

                    Column {
                        id: sideColumn
                        width: sideFlick.width
                        spacing: Theme.spacingXs

                        // ---- the tool in use ----
                        Column {
                            objectName: "drawingToolPanel"
                            visible: root.toolOn
                            width: parent.width
                            spacing: Theme.spacingXs
                            PanelHeader {
                                width: parent.width
                                title: Drawings.toolTitle
                                iconName: root.toolIcon(Drawings.tool)
                            }
                            Label {
                                objectName: "drawingToolPrompt"
                                width: parent.width
                                wrapMode: Text.Wrap
                                text: Drawings.toolPrompt
                            }
                            // A note: its text (Enter adds it, Shift+Enter starts a new line).
                            Label {
                                visible: Drawings.tool === "note"
                                width: parent.width
                                secondary: true
                                text: qsTr("Note text")
                            }
                            T.TextArea {
                                id: noteText
                                objectName: "drawingNoteText"
                                visible: Drawings.tool === "note"
                                width: parent.width
                                height: Math.max(Theme.controlHeight * 2.5, Math.min(implicitHeight, Theme.controlHeight * 6))
                                text: root.opts.text !== undefined ? root.opts.text : ""
                                placeholderText: qsTr("Type the note")
                                placeholderTextColor: Theme.textSecondary
                                wrapMode: TextEdit.Wrap
                                font: Theme.uiFont
                                color: Theme.textPrimary
                                selectionColor: Theme.selectionFill
                                selectedTextColor: Theme.textPrimary
                                selectByMouse: true
                                leftPadding: Theme.spacingM
                                rightPadding: Theme.spacingM
                                topPadding: Theme.spacingXs
                                bottomPadding: Theme.spacingXs
                                activeFocusOnTab: visible
                                Accessible.role: Accessible.EditableText
                                Accessible.name: qsTr("Note text")
                                Accessible.description: qsTr("Enter adds the note; Shift+Enter starts a new line")
                                onTextChanged: if (activeFocus && text !== root.opts.text) Drawings.setToolOption("text", text)
                                Keys.onPressed: event => {
                                    if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                                            && !(event.modifiers & Qt.ShiftModifier)) {
                                        Drawings.setToolOption("text", text)
                                        Drawings.finishTool()
                                        event.accepted = true
                                    }
                                }
                                Keys.onEscapePressed: Drawings.cancelTool()
                                // Tab and Shift+Tab move on (a note has no tabs to type).
                                Keys.onTabPressed: event => {
                                    const next = noteText.nextItemInFocusChain(true)
                                    if (next)
                                        next.forceActiveFocus(Qt.TabFocusReason)
                                    event.accepted = true
                                }
                                Keys.onBacktabPressed: event => {
                                    const previous = noteText.nextItemInFocusChain(false)
                                    if (previous)
                                        previous.forceActiveFocus(Qt.BacktabFocusReason)
                                    event.accepted = true
                                }
                                background: Rectangle {
                                    radius: Theme.radiusSmall
                                    color: Theme.fieldBg
                                    border.width: noteText.activeFocus ? Theme.focusRingWidth : Theme.borderWidth
                                    border.color: noteText.activeFocus ? Theme.focusRing : Theme.controlBorder
                                }
                            }
                            // A surface finish: roughness and process.
                            NumberField {
                                objectName: "drawingToolRoughness"
                                visible: Drawings.tool === "surfaceFinish"
                                width: parent.width
                                label: qsTr("Roughness Ra")
                                unit: "µm"
                                decimals: 2
                                from: 0
                                to: 1000
                                stepSize: 0.1
                                value: root.opts.roughness !== undefined ? root.opts.roughness : 3.2
                                onValueModified: v => Drawings.setToolOption("roughness", v)
                            }
                            ComboBox {
                                objectName: "drawingToolProcess"
                                visible: Drawings.tool === "surfaceFinish"
                                width: parent.width
                                readonly property var keys: ["any", "required", "prohibited"]
                                model: [qsTr("Any process"), qsTr("Material removal required"),
                                    qsTr("Material removal prohibited")]
                                currentIndex: Math.max(0, keys.indexOf(root.opts.process))
                                accessibleLabel: qsTr("Process")
                                onActivated: index => Drawings.setToolOption("process", keys[index])
                            }
                            // A datum: its letter.
                            TextField {
                                objectName: "drawingToolDatum"
                                visible: Drawings.tool === "datum"
                                width: parent.width
                                text: root.opts.label !== undefined ? root.opts.label : ""
                                placeholderText: qsTr("Datum letter")
                                Accessible.name: qsTr("Datum letter")
                                onTextEdited: Drawings.setToolOption("label", text)
                            }
                            // A feature control frame.
                            FcfFields {
                                visible: Drawings.tool === "featureControl"
                                width: parent.width
                                prefix: "drawingTool"
                                values: root.opts
                                unit: Drawings.dimStyle.unit !== undefined ? Drawings.dimStyle.unit : "mm"
                                onChanged: (key, value) => Drawings.setToolOption(key, value)
                            }
                            Flow {
                                width: parent.width
                                spacing: Theme.spacingXs
                                Button {
                                    objectName: "drawingToolFinish"
                                    text: qsTr("Finish")
                                    enabled: Drawings.toolCanFinish
                                    toolTipText: qsTr("Finish (Enter)")
                                    onClicked: Drawings.finishTool()
                                }
                                Button {
                                    objectName: "drawingToolCancel"
                                    text: qsTr("Cancel")
                                    toolTipText: qsTr("Drop the picks; again, end the tool (Esc)")
                                    onClicked: Drawings.cancelTool()
                                }
                            }
                        }

                        // ---- several annotations selected ----
                        Column {
                            visible: !root.toolOn && Drawings.selectedAnnotations.length > 1
                            width: parent.width
                            spacing: Theme.spacingXs
                            PanelHeader {
                                width: parent.width
                                title: qsTr("%1 annotations selected").arg(Drawings.selectedAnnotations.length)
                                iconName: "dim-smart"
                            }
                            Button {
                                objectName: "drawingAnnotationsDelete"
                                iconName: "trash"
                                text: qsTr("Delete them")
                                onClicked: Drawings.removeAnnotations(Drawings.selectedAnnotations)
                            }
                        }

                        // ---- the selected annotation ----
                        Loader {
                            id: annotationLoader
                            objectName: "drawingAnnotationPanel"
                            width: parent.width
                            // Made again for each annotation, so its fields start from its values.
                            property string key: !root.toolOn && root.hasAnnotation ? root.ann.id : ""
                            onKeyChanged: {
                                active = false
                                active = key !== ""
                            }
                            active: false
                            sourceComponent: AnnotationFields {
                                width: annotationLoader.width
                                ann: root.ann
                            }
                        }

                        // ---- the selected view ----
                        Column {
                            objectName: "drawingViewFields"
                            visible: !root.toolOn && !root.hasAnnotation && root.hasSelection
                            width: parent.width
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

                        // ---- the dimension style ----
                        Column {
                            objectName: "drawingStylePanel"
                            visible: root.styleOpen && !root.toolOn && !root.hasAnnotation && !root.hasSelection
                                     && Drawings.selectedAnnotations.length === 0
                            width: parent.width
                            spacing: Theme.spacingXs
                            PanelHeader {
                                width: parent.width
                                title: qsTr("Dimension style")
                                iconName: "dim-style"
                                ToolButton {
                                    objectName: "drawingStyleClose"
                                    iconName: "close"
                                    compact: true
                                    toolTipText: qsTr("Close the dimension style")
                                    onClicked: root.styleOpen = false
                                }
                            }
                            ComboBox {
                                objectName: "drawingStyleStandard"
                                width: parent.width
                                model: [qsTr("ISO"), qsTr("ASME")]
                                currentIndex: Drawings.dimStyle.standard === "asme" ? 1 : 0
                                accessibleLabel: qsTr("Standard")
                                onActivated: index => Drawings.setDimStyle("standard", index === 1 ? "asme" : "iso")
                            }
                            NumberField {
                                objectName: "drawingStyleDecimals"
                                width: parent.width
                                label: qsTr("Decimals")
                                decimals: 0
                                from: 0
                                to: 8
                                value: Drawings.dimStyle.decimals !== undefined ? Drawings.dimStyle.decimals : 2
                                onValueModified: v => Drawings.setDimStyle("decimals", Math.round(v))
                            }
                            NumberField {
                                objectName: "drawingStyleAngleDecimals"
                                width: parent.width
                                label: qsTr("Angle decimals")
                                decimals: 0
                                from: 0
                                to: 8
                                value: Drawings.dimStyle.angleDecimals !== undefined ? Drawings.dimStyle.angleDecimals : 1
                                onValueModified: v => Drawings.setDimStyle("angleDecimals", Math.round(v))
                            }
                            NumberField {
                                objectName: "drawingStyleTextHeight"
                                width: parent.width
                                label: qsTr("Text height")
                                unit: "mm"
                                decimals: 2
                                from: 0.5
                                to: 20
                                stepSize: 0.5
                                value: Drawings.dimStyle.textHeight !== undefined ? Drawings.dimStyle.textHeight : 3.5
                                onValueModified: v => Drawings.setDimStyle("textHeight", v)
                            }
                            NumberField {
                                objectName: "drawingStyleArrow"
                                width: parent.width
                                label: qsTr("Arrow length")
                                unit: "mm"
                                decimals: 2
                                from: 0.5
                                to: 20
                                stepSize: 0.5
                                value: Drawings.dimStyle.arrowLength !== undefined ? Drawings.dimStyle.arrowLength : 3
                                onValueModified: v => Drawings.setDimStyle("arrowLength", v)
                            }
                        }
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
