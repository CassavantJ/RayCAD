// The 2D drawing view (feature-gaps.md 2.4; Drawings, drawing/drawing_model.h): the open drawing's sheet over the
// whole view area. Opened by File > New Drawing from Part (drawings.new) or Open Drawing... (drawings.open).
//   Toolbar   sheet size, sheet scale, projection angle, the sheet's settings, add a projected view of the selected
//             view (choose the side), add an isometric view, delete the selected view, fit, export PDF, export DXF
//             (a menu: the sheet shown, or every sheet to its own file; dimensions exploded, or as DIMENSION entities),
//             print, close; then the section, detail, auxiliary and broken view
//             tools, the dimension and annotation tools (Drawings.tools, drawings.tool.*: their keys work while the
//             drawing is open) and the dimension style.
//   Sheets    a tab per sheet under the sheet (a click shows it, a double-click opens its settings to rename it) and a
//             button that adds one.
//   Status    what the view is doing, what the tool in use asks for, and how many dimensions need attention (Show
//             selects the next of them).
//   Sheet     SheetItem (drawing/sheet_item.h): wheel zooms, middle or right drag (or Space + drag) pans; a click
//             selects a view or an annotation, a drag moves it (one undo step); arrows nudge it, Delete removes it,
//             F fits. With a tool: the pointer snaps, a click picks or places, Enter finishes, Esc steps back.
//   Panel     the tool's options (the note's text, the finish, the datum letter, the feature control frame; a section:
//             look the other way), else the selected annotation's fields (value, prefix, suffix, tolerance, the
//             note's text, the frame, the datum, the finish; a broken one: why, Re-attach and Delete), else the
//             selected view (its name, letter, label, scale and switches; a section's or auxiliary view's direction,
//             a detail's radius, an auxiliary view whose edge cannot be found in the model, a view's breaks (each
//             one's lines, deleted with its button; add one with the break tool; their style and gap),
//             the sheet a base view is on), else the dimension style or the sheet's settings (name, size,
//             orientation, custom width and height, scale, projection, its place among the sheets, delete) or the
//             title block (TitleBlockFields: the template, the fields, the revision rows, saving the template to a
//             library) when their toolbar button is on. A double-click on the title block opens it at that field.
//   Template  the title block panel's "Edit template..." opens the template editor over the sheet and the panel
//             (TitleTemplateEditor: the cells on a canvas, their properties, the block, zones, revision table and
//             notes; each change one undo step); Done closes it.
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
    property bool sheetOpen: false
    property bool titleOpen: false
    property bool templateOpen: false
    readonly property var opts: Drawings.toolOptions
    readonly property bool viewTool: Drawings.tool === "section" || Drawings.tool === "detail"
                                     || Drawings.tool === "auxiliary" || Drawings.tool === "break"
    // The kinds of view that carry a letter (and a label under them by default).
    function lettered(kind) {
        return kind === "section" || kind === "detail" || kind === "auxiliary"
    }
    readonly property bool panelShown: toolOn || hasAnnotation || Drawings.selectedAnnotations.length > 1
                                       || hasSelection || styleOpen || sheetOpen || titleOpen
    // The title block panel shows when nothing else asks for the panel.
    readonly property bool titleShown: titleOpen && !styleOpen && !sheetOpen && !toolOn && !hasAnnotation
                                       && !hasSelection && Drawings.selectedAnnotations.length === 0
    // The side panel: wide enough for its fields' text (never cut), up to half the view.
    readonly property real panelWidth: Math.min(width * 0.5,
                                                Math.max(Theme.controlHeight * 9, hiddenSwitch.implicitWidth,
                                                         tangentSwitch.implicitWidth, centresSwitch.implicitWidth,
                                                         labelSwitch.implicitWidth, scaleNoteSwitch.implicitWidth))

    // The key of a command, for a tooltip (read only while hovered: the shortcut map loads on first use).
    function shortcut(id, hovered) {
        if (!hovered)
            return ""
        const s = Shortcuts.revision >= 0 ? Shortcuts.shortcutText(id) : ""
        return s !== "" ? " (" + s + ")" : ""
    }
    // A view's sheet names, for the panel's "Sheet" choice.
    function sheetNames() {
        const out = []
        for (const sh of Drawings.sheets)
            out.push(sh.name)
        return out
    }
    // The title block panel, at a field (or a revision row, index >= 0) when given.
    function openTitleBlock(field, revision) {
        root.styleOpen = false
        root.sheetOpen = false
        root.titleOpen = true
        Drawings.clearSelection()
        if (Drawings.titleTemplates.length === 0)
            Drawings.refreshTitleTemplates()
        Qt.callLater(() => {
            if (revision !== undefined && revision >= 0)
                titleFields.focusRevision(revision)
            else if (field !== undefined && field !== "")
                titleFields.focusField(field)
        })
    }
    function openSheetSettings(focusName) {
        root.styleOpen = false
        root.titleOpen = false
        root.sheetOpen = true
        Drawings.clearSelection()
        if (focusName)
            Qt.callLater(() => sheetNameField.forceActiveFocus())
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
            // Not shown in tests (Files.useNativeDialogs is off there), as the other file dialogs.
            if (!Files.useNativeDialogs)
                return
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
        function onTitleEditRequested(field, revision) {
            root.openTitleBlock(field, revision)
        }
    }

    Loader {
        id: exportDialogLoader
        active: false
        sourceComponent: Component {
            FileDialog {
                objectName: "drawingExportDialog"
                property string kind: "pdf"
                title: kind === "pdf" ? qsTr("Export drawing as PDF")
                       : kind === "dxfAll" ? qsTr("Export every sheet as DXF (one file each, -Sheet1, -Sheet2, ...)")
                       : qsTr("Export drawing sheet as DXF")
                fileMode: FileDialog.SaveFile
                nameFilters: kind === "pdf" ? [qsTr("PDF documents (*.pdf)")] : [qsTr("DXF drawings (*.dxf)")]
                defaultSuffix: kind === "pdf" ? "pdf" : "dxf"
                onAccepted: {
                    if (kind === "pdf")
                        Drawings.exportPdf(selectedFile)
                    else
                        Drawings.exportDxf(selectedFile, kind === "dxfAll")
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
                    objectName: "drawingSheetSettings"
                    iconName: "sheet-size"
                    checked: root.sheetOpen
                    toolTipText: qsTr("Sheet settings: name, size (or your own), orientation, scale, projection, order")
                    Accessible.checkable: true
                    Accessible.checked: checked
                    onClicked: {
                        if (root.sheetOpen)
                            root.sheetOpen = false
                        else
                            root.openSheetSettings(false)
                    }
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
                    id: dxfButton
                    objectName: "drawingExportDxf"
                    iconName: "export"
                    text: qsTr("DXF…")
                    enabled: !Drawings.exporting
                    toolTipText: Drawings.sheetCount > 1
                                 ? qsTr("Export as DXF: the sheet shown, or every sheet to its own file; dimensions as "
                                        + "lines and text, or as editable DIMENSION entities")
                                 : qsTr("Export the sheet shown as DXF, one layer per line type; dimensions as lines "
                                        + "and text, or as editable DIMENSION entities")
                    onClicked: dxfMenuLoader.open()
                    Loader {
                        id: dxfMenuLoader
                        active: false
                        function open() {
                            active = true
                            item.popup(dxfButton, 0, dxfButton.height)
                        }
                        sourceComponent: Component {
                            Menu {
                                objectName: "drawingDxfMenu"
                                MenuItem {
                                    objectName: "drawingDxf.sheet"
                                    text: Drawings.sheetCount > 1 ? qsTr("The sheet shown…") : qsTr("Export DXF…")
                                    onTriggered: Drawings.chooseExportDxf(false)
                                }
                                MenuItem {
                                    objectName: "drawingDxf.all"
                                    text: qsTr("Every sheet, one file each…")
                                    visible: Drawings.sheetCount > 1
                                    height: visible ? implicitHeight : 0
                                    onTriggered: Drawings.chooseExportDxf(true)
                                }
                                MenuSeparator {}
                                MenuItem {
                                    id: dxfEntitiesItem
                                    objectName: "drawingDxf.entities"
                                    // Off by default: dimensions as lines, arrowheads and text, which look the same
                                    // in every program. Kept for the session.
                                    text: qsTr("Editable dimensions (DIMENSION entities)")
                                    marked: Drawings.dxfDimensionEntities
                                    readonly property string tip:
                                        qsTr("Writes each dimension as a DXF DIMENSION entity that other CAD programs "
                                             + "can edit. These have not been checked in other CAD programs yet: "
                                             + "another program may redraw them differently or refuse the file. Off: "
                                             + "lines, arrowheads and text, the same in every program.")
                                    Accessible.description: tip
                                    onTriggered: Drawings.dxfDimensionEntities = !Drawings.dxfDimensionEntities
                                    HoverToolTip {
                                        objectName: "drawingDxf.entitiesTip"
                                        text: dxfEntitiesItem.tip
                                    }
                                }
                            }
                        }
                    }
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
                    onClicked: {
                        root.styleOpen = !root.styleOpen
                        if (root.styleOpen) {
                            root.sheetOpen = false
                            root.titleOpen = false
                        }
                    }
                }
                ToolButton {
                    objectName: "drawingTitleBlock"
                    iconName: "title-block"
                    checked: root.titleOpen
                    toolTipText: qsTr("Title block: its fields, the revisions and the template (double-click the "
                                      + "title block on the sheet to edit a field)")
                    Accessible.checkable: true
                    Accessible.checked: checked
                    onClicked: {
                        if (root.titleOpen)
                            root.titleOpen = false
                        else
                            root.openTitleBlock("", -1)
                    }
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
                          : qsTr("%1, %2, scale %3. Drag a view or a dimension to move it; arrows nudge it, Delete removes it.")
                                .arg(Drawings.sheetName).arg(Drawings.sheetSizeName).arg(Drawings.sheetScale)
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
                visible: !root.templateOpen // the template editor covers it
                anchors.left: parent.left
                anchors.right: sidePanel.visible ? sidePanel.left : parent.right
                anchors.rightMargin: sidePanel.visible ? Theme.spacingS : 0
                anchors.top: status.bottom
                anchors.topMargin: Theme.spacingXs
                anchors.bottom: sheetTabs.top
                anchors.bottomMargin: Theme.spacingXs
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

            // ---- the sheet tabs ----
            Row {
                id: sheetTabs
                objectName: "drawingSheetTabs"
                visible: !root.templateOpen
                anchors.left: parent.left
                anchors.right: sheetItem.right
                anchors.bottom: parent.bottom
                height: Theme.controlHeight
                spacing: Theme.spacingXs
                Accessible.role: Accessible.PageTabList
                Accessible.name: qsTr("Sheets")

                ListView {
                    id: sheetTabList
                    objectName: "drawingSheetTabList"
                    width: Math.min(contentWidth, sheetTabs.width - addSheet.width - sheetTabs.spacing)
                    height: parent.height
                    orientation: ListView.Horizontal
                    spacing: Theme.spacingXs
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    model: Drawings.sheets
                    currentIndex: Drawings.sheetIndex
                    onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)
                    delegate: ToolButton {
                        id: sheetTab
                        required property var modelData
                        required property int index
                        objectName: "drawingSheetTab." + index
                        height: sheetTabList.height
                        width: Math.min(implicitWidth, Theme.controlHeight * 8)
                        text: modelData.name
                        checkable: true
                        checked: index === Drawings.sheetIndex
                        toolTipText: qsTr("%1: double-click for its settings").arg(modelData.name)
                        Accessible.role: Accessible.PageTab
                        Accessible.name: qsTr("Sheet %1").arg(modelData.name)
                        onClicked: {
                            Drawings.sheetIndex = index
                            checked = Qt.binding(() => index === Drawings.sheetIndex)
                        }
                        onDoubleClicked: {
                            Drawings.sheetIndex = index
                            root.openSheetSettings(true)
                        }
                        HoverHandler {
                            cursorShape: Qt.PointingHandCursor
                        }
                    }
                }
                ToolButton {
                    id: addSheet
                    objectName: "drawingAddSheet"
                    iconName: "plus"
                    toolTipText: qsTr("Add a sheet") + root.shortcut("drawings.sheet.add", hovered)
                    onClicked: Drawings.addSheet()
                    HoverHandler {
                        cursorShape: Qt.PointingHandCursor
                    }
                }
            }

            // ---- the template editor, over the sheet and the panel ----
            TitleTemplateEditor {
                id: templateEditor
                visible: root.templateOpen && Drawings.open
                z: 2
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: status.bottom
                anchors.topMargin: Theme.spacingXs
                anchors.bottom: parent.bottom
                onCloseRequested: {
                    root.templateOpen = false
                    Drawings.clearTemplateError()
                }
            }

            Item {
                id: sidePanel
                objectName: "drawingViewPanel"
                visible: root.panelShown && !root.templateOpen
                anchors.right: parent.right
                anchors.top: status.bottom
                anchors.topMargin: Theme.spacingXs
                anchors.bottom: parent.bottom
                width: root.panelWidth
                Accessible.role: Accessible.Pane
                Accessible.name: root.toolOn ? Drawings.toolTitle
                                 : root.hasAnnotation ? root.ann.title
                                 : root.hasSelection ? qsTr("View %1").arg(root.sel.name)
                                 : root.styleOpen ? qsTr("Dimension style")
                                 : root.titleShown ? qsTr("Title block")
                                 : qsTr("Sheet %1").arg(Drawings.sheetName)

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
                            // A section or auxiliary view being placed: which way it looks.
                            Button {
                                objectName: "drawingToolFlip"
                                visible: (Drawings.tool === "section" || Drawings.tool === "auxiliary")
                                         && Drawings.toolStage === 3
                                iconName: "flip"
                                text: qsTr("Look the other way")
                                toolTipText: Drawings.tool === "auxiliary"
                                             ? qsTr("The view looks at the edge from its other side (Shift+F)")
                                             : qsTr("The section looks the other way (Shift+F)")
                                onClicked: Drawings.flip()
                            }
                            // The break tool: upright or level break lines.
                            ComboBox {
                                objectName: "drawingToolBreakAxis"
                                visible: Drawings.tool === "break"
                                width: parent.width
                                readonly property var keys: ["x", "y"]
                                model: [qsTr("Upright break lines (shortened across)"),
                                    qsTr("Level break lines (shortened up and down)")]
                                currentIndex: Math.max(0, keys.indexOf(root.opts.breakAxis))
                                accessibleLabel: qsTr("Break lines")
                                onActivated: index => Drawings.setToolOption("breakAxis", keys[index])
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
                                    visible: !root.viewTool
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
                                      : root.sel.brokenRef !== undefined && root.sel.brokenRef !== ""
                                            ? qsTr("Its edge cannot be found in the model: %1").arg(root.sel.brokenRef)
                                      : root.sel.stale || root.sel.missing ? qsTr("Updating from the model…")
                                      : root.sel.kind === "projected" ? qsTr("Projected view, aligned with its parent")
                                      : root.sel.kind === "section" ? (root.sel.axis !== "free"
                                            ? qsTr("Section view, aligned with its parent: drag the cutting line's ends on the parent")
                                            : qsTr("Section view: drag the cutting line's ends on the parent"))
                                      : root.sel.kind === "detail" ? qsTr("Detail view: drag its circle on the parent, or its rim to resize it")
                                      : root.sel.kind === "auxiliary" ? qsTr("Auxiliary view: it looks square to an edge of its parent and slides along the edge's normal")
                                      : root.sel.kind === "base" ? qsTr("Base view") : ""
                            }
                            // Its name, and a section's or detail's letter.
                            Label {
                                width: parent.width
                                secondary: true
                                text: qsTr("Name")
                            }
                            TextField {
                                id: viewNameField
                                objectName: "drawingViewName"
                                width: parent.width
                                text: root.hasSelection ? root.sel.name : ""
                                Accessible.name: qsTr("View name")
                                onEditingFinished: if (root.hasSelection && text.trim() !== root.sel.name)
                                                       Drawings.setViewName(root.sel.id, text)
                            }
                            Label {
                                visible: root.hasSelection && root.lettered(root.sel.kind)
                                width: parent.width
                                secondary: true
                                text: qsTr("Letter")
                            }
                            TextField {
                                id: viewLetterField
                                objectName: "drawingViewLetter"
                                visible: root.hasSelection && root.lettered(root.sel.kind)
                                width: parent.width
                                text: root.hasSelection && root.sel.letter !== undefined ? root.sel.letter : ""
                                maximumLength: 3
                                Accessible.name: qsTr("Letter")
                                onEditingFinished: if (root.hasSelection && text.trim().toUpperCase() !== root.sel.letter)
                                                       Drawings.setViewLetter(root.sel.id, text)
                            }
                            Connections {
                                target: root
                                // Another view selected (or this one changed): the fields show it, unless being typed in.
                                function onSelChanged() {
                                    if (!root.hasSelection)
                                        return
                                    if (!viewNameField.activeFocus)
                                        viewNameField.text = root.sel.name
                                    if (!viewLetterField.activeFocus)
                                        viewLetterField.text = root.sel.letter !== undefined ? root.sel.letter : ""
                                    if (!captionField.activeFocus)
                                        captionField.text = root.sel.caption !== undefined ? root.sel.caption : ""
                                }
                            }
                            Button {
                                objectName: "drawingViewFlip"
                                visible: root.hasSelection && (root.sel.kind === "section" || root.sel.kind === "auxiliary")
                                iconName: "flip"
                                text: qsTr("Look the other way")
                                toolTipText: root.hasSelection && root.sel.kind === "auxiliary"
                                             ? qsTr("The view looks at the edge from its other side (Shift+F)")
                                             : qsTr("The section looks the other way (Shift+F)")
                                onClicked: Drawings.flipSection(root.sel.id)
                            }
                            Label {
                                visible: root.hasSelection && root.sel.kind === "detail"
                                width: parent.width
                                secondary: true
                                text: qsTr("Circle radius")
                            }
                            NumberField {
                                objectName: "drawingViewRadius"
                                visible: root.hasSelection && root.sel.kind === "detail"
                                width: parent.width
                                label: qsTr("Circle radius")
                                unit: Drawings.unit
                                decimals: Drawings.unit === "in" ? 3 : 2
                                from: 0.01
                                to: 10000
                                stepSize: Drawings.unit === "in" ? 0.05 : 1
                                value: root.hasSelection && root.sel.radius !== undefined ? root.sel.radius : 10
                                onValueModified: v => Drawings.setDetailRadius(root.sel.id, v)
                            }
                            ComboBox {
                                objectName: "drawingViewScale"
                                width: parent.width
                                readonly property var choices: [""].concat(Drawings.scaleChoices)
                                model: [!root.hasSelection || root.sel.kind === "base"
                                        ? qsTr("Sheet scale (%1)").arg(Drawings.sheetScale)
                                        : root.sel.kind === "detail" ? qsTr("Twice its parent's (%1)").arg(root.sel.defaultScale)
                                        : qsTr("Its parent's (%1)").arg(root.sel.defaultScale)].concat(Drawings.scaleChoices)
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
                            // The label under it and its scale note.
                            Switch {
                                id: labelSwitch
                                objectName: "drawingViewLabel"
                                width: parent.width
                                text: qsTr("Label under the view")
                                checked: root.hasSelection && root.sel.showLabel === true
                                onToggled: Drawings.setViewOption(root.sel.id, "label", checked)
                            }
                            TextField {
                                id: captionField
                                objectName: "drawingViewCaption"
                                visible: root.hasSelection && root.sel.showLabel === true
                                width: parent.width
                                text: root.hasSelection && root.sel.caption !== undefined ? root.sel.caption : ""
                                placeholderText: root.hasSelection && root.sel.defaultCaption !== undefined
                                                 ? root.sel.defaultCaption : ""
                                Accessible.name: qsTr("Label text")
                                Accessible.description: qsTr("Empty: %1").arg(placeholderText)
                                onEditingFinished: if (root.hasSelection && text.trim() !== root.sel.caption)
                                                       Drawings.setViewCaption(root.sel.id, text)
                            }
                            Switch {
                                id: scaleNoteSwitch
                                objectName: "drawingViewScaleNote"
                                width: parent.width
                                text: qsTr("Scale under it when not the sheet's")
                                checked: root.hasSelection && root.sel.showScale === true
                                onToggled: Drawings.setViewOption(root.sel.id, "scaleNote", checked)
                            }
                            // A broken view's breaks: each one's lines (view coordinates), deleted with its button;
                            // another added with the break tool; the lines' style and the gap between them.
                            Label {
                                visible: root.hasSelection && root.sel.canBreak === true
                                width: parent.width
                                secondary: true
                                text: root.hasSelection && root.sel.breaks !== undefined && root.sel.breaks.length > 0
                                      ? qsTr("Breaks") : qsTr("Breaks: none")
                            }
                            Repeater {
                                // A count, not the list: the rows stay (with what is being typed, and the focus)
                                // when the view changes.
                                model: root.hasSelection && root.sel.breaks !== undefined ? root.sel.breaks.length : 0
                                delegate: Column {
                                    id: breakRow
                                    required property int index
                                    readonly property var modelData: root.hasSelection && root.sel.breaks !== undefined
                                                                     && root.sel.breaks[index] !== undefined
                                                                     ? root.sel.breaks[index]
                                                                     : ({ axis: "x", from: 0, to: 0 })
                                    width: sideColumn.width
                                    spacing: Theme.spacingXs
                                    readonly property bool upright: modelData.axis === "x"
                                    Row {
                                        width: parent.width
                                        spacing: Theme.spacingXs
                                        Label {
                                            width: parent.width - breakRemove.width - parent.spacing
                                            height: breakRemove.height
                                            verticalAlignment: Text.AlignVCenter
                                            elide: Text.ElideRight
                                            text: breakRow.upright ? qsTr("Break %1, upright lines").arg(breakRow.index + 1)
                                                                   : qsTr("Break %1, level lines").arg(breakRow.index + 1)
                                        }
                                        ToolButton {
                                            id: breakRemove
                                            objectName: "drawingViewBreakRemove." + breakRow.index
                                            iconName: "trash"
                                            toolTipText: qsTr("Delete break %1").arg(breakRow.index + 1)
                                            onClicked: Drawings.removeBreak(root.sel.id, breakRow.index)
                                        }
                                    }
                                    NumberField {
                                        objectName: "drawingViewBreakFrom." + breakRow.index
                                        width: parent.width
                                        label: breakRow.upright ? qsTr("First line at x") : qsTr("First line at y")
                                        unit: Drawings.unit
                                        decimals: Drawings.unit === "in" ? 3 : 2
                                        from: -1e6
                                        to: 1e6
                                        value: breakRow.modelData.from
                                        // Leaving the field rewrites its text at its decimals: only a real change.
                                        onValueModified: v => {
                                            if (Math.abs(v - breakRow.modelData.from) >= Math.pow(10, -decimals) / 2)
                                                Drawings.setBreak(root.sel.id, breakRow.index, v, breakRow.modelData.to)
                                        }
                                    }
                                    NumberField {
                                        objectName: "drawingViewBreakTo." + breakRow.index
                                        width: parent.width
                                        label: breakRow.upright ? qsTr("Second line at x") : qsTr("Second line at y")
                                        unit: Drawings.unit
                                        decimals: Drawings.unit === "in" ? 3 : 2
                                        from: -1e6
                                        to: 1e6
                                        value: breakRow.modelData.to
                                        onValueModified: v => {
                                            if (Math.abs(v - breakRow.modelData.to) >= Math.pow(10, -decimals) / 2)
                                                Drawings.setBreak(root.sel.id, breakRow.index, breakRow.modelData.from, v)
                                        }
                                    }
                                }
                            }
                            Button {
                                objectName: "drawingViewAddBreak"
                                visible: root.hasSelection && root.sel.canBreak === true
                                iconName: "view-break"
                                text: qsTr("Add a break")
                                toolTipText: qsTr("Click the break's two lines on the view") + root.shortcut("drawings.tool.break", hovered)
                                onClicked: {
                                    Commands.trigger("drawings.tool.break")
                                    sheetItem.forceActiveFocus()
                                }
                            }
                            ComboBox {
                                objectName: "drawingViewBreakStyle"
                                visible: root.hasSelection && root.sel.breaks !== undefined && root.sel.breaks.length > 0
                                width: parent.width
                                model: [qsTr("Zigzag break lines"), qsTr("Straight break lines")]
                                currentIndex: root.hasSelection && root.sel.breakStyle === "straight" ? 1 : 0
                                accessibleLabel: qsTr("Break line style")
                                onActivated: index => Drawings.setBreakStyle(root.sel.id, index === 1 ? "straight" : "zigzag")
                            }
                            NumberField {
                                objectName: "drawingViewBreakGap"
                                visible: root.hasSelection && root.sel.breaks !== undefined && root.sel.breaks.length > 0
                                width: parent.width
                                label: qsTr("Gap between break lines")
                                unit: "mm"
                                decimals: 1
                                from: 0
                                to: 100
                                stepSize: 1
                                value: root.hasSelection && root.sel.breakGap !== undefined ? root.sel.breakGap : 5
                                onValueModified: v => {
                                    if (Math.abs(v - root.sel.breakGap) >= Math.pow(10, -decimals) / 2)
                                        Drawings.setBreakGap(root.sel.id, v)
                                }
                            }
                            // A base view (and the views made from it) can go to another sheet.
                            ComboBox {
                                objectName: "drawingViewSheet"
                                visible: root.hasSelection && root.sel.canMove === true && Drawings.sheetCount > 1
                                width: parent.width
                                model: root.sheetNames()
                                currentIndex: Drawings.sheetIndex
                                accessibleLabel: qsTr("Sheet")
                                onActivated: index => {
                                    if (index !== Drawings.sheetIndex)
                                        Drawings.moveViewToSheet(root.sel.id, index)
                                }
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

                        // ---- the sheet's settings ----
                        Column {
                            objectName: "drawingSheetPanel"
                            visible: root.sheetOpen && !root.styleOpen && !root.toolOn && !root.hasAnnotation
                                     && !root.hasSelection && Drawings.selectedAnnotations.length === 0
                            width: parent.width
                            spacing: Theme.spacingXs
                            PanelHeader {
                                width: parent.width
                                title: qsTr("Sheet %1 of %2").arg(Drawings.sheetIndex + 1).arg(Drawings.sheetCount)
                                iconName: "sheet-size"
                                ToolButton {
                                    objectName: "drawingSheetClose"
                                    iconName: "close"
                                    compact: true
                                    toolTipText: qsTr("Close the sheet settings")
                                    onClicked: root.sheetOpen = false
                                }
                            }
                            Label {
                                width: parent.width
                                secondary: true
                                text: qsTr("Name")
                            }
                            TextField {
                                id: sheetNameField
                                objectName: "drawingSheetName"
                                width: parent.width
                                text: Drawings.sheetName
                                Accessible.name: qsTr("Sheet name")
                                onEditingFinished: if (text.trim() !== "" && text.trim() !== Drawings.sheetName)
                                                       Drawings.renameSheet(Drawings.sheetIndex, text)
                                Connections {
                                    target: Drawings
                                    function onDrawingChanged() {
                                        if (!sheetNameField.activeFocus)
                                            sheetNameField.text = Drawings.sheetName
                                    }
                                }
                            }
                            ComboBox {
                                objectName: "drawingSheetPanelSize"
                                width: parent.width
                                model: Drawings.sheetSizeNames
                                currentIndex: Drawings.sheetSizeNames.indexOf(Drawings.sheetSizeName)
                                accessibleLabel: qsTr("Sheet size")
                                onActivated: index => Drawings.setSheetSize(Drawings.sheetSizeNames[index])
                            }
                            ComboBox {
                                objectName: "drawingSheetOrientation"
                                width: parent.width
                                model: [qsTr("Landscape"), qsTr("Portrait")]
                                currentIndex: Drawings.sheetOrientation === "portrait" ? 1 : 0
                                accessibleLabel: qsTr("Orientation")
                                onActivated: index => Drawings.setSheetOrientation(index === 1 ? "portrait" : "landscape")
                            }
                            Label {
                                visible: Drawings.sheetSizeName === "Custom"
                                width: parent.width
                                secondary: true
                                text: qsTr("Width and height")
                            }
                            NumberField {
                                id: sheetWidthField
                                objectName: "drawingSheetWidth"
                                visible: Drawings.sheetSizeName === "Custom"
                                width: parent.width
                                label: qsTr("Width")
                                unit: Drawings.unit
                                decimals: Drawings.unit === "in" ? 2 : 1
                                from: Drawings.unit === "in" ? 0.4 : 10
                                to: Drawings.unit === "in" ? 393 : 10000
                                value: Drawings.sheetWidth
                                onValueModified: v => Drawings.setSheetCustomSize(v, Drawings.sheetHeight)
                            }
                            NumberField {
                                objectName: "drawingSheetHeight"
                                visible: Drawings.sheetSizeName === "Custom"
                                width: parent.width
                                label: qsTr("Height")
                                unit: Drawings.unit
                                decimals: Drawings.unit === "in" ? 2 : 1
                                from: Drawings.unit === "in" ? 0.4 : 10
                                to: Drawings.unit === "in" ? 393 : 10000
                                value: Drawings.sheetHeight
                                onValueModified: v => Drawings.setSheetCustomSize(Drawings.sheetWidth, v)
                            }
                            ComboBox {
                                objectName: "drawingSheetPanelScale"
                                width: parent.width
                                model: Drawings.scaleChoices
                                currentIndex: Drawings.scaleChoices.indexOf(Drawings.sheetScale)
                                displayText: qsTr("Scale %1").arg(Drawings.sheetScale)
                                accessibleLabel: qsTr("Sheet scale")
                                onActivated: index => Drawings.setSheetScale(Drawings.scaleChoices[index])
                            }
                            ComboBox {
                                objectName: "drawingSheetPanelProjection"
                                width: parent.width
                                model: [qsTr("Third angle"), qsTr("First angle")]
                                currentIndex: Drawings.projection === "first" ? 1 : 0
                                accessibleLabel: qsTr("Projection angle")
                                onActivated: index => Drawings.setProjection(index === 1 ? "first" : "third")
                            }
                            Flow {
                                width: parent.width
                                spacing: Theme.spacingXs
                                ToolButton {
                                    objectName: "drawingSheetLeft"
                                    iconName: "chevron-left"
                                    enabled: Drawings.sheetIndex > 0
                                    toolTipText: qsTr("Move the sheet before the one on its left")
                                    onClicked: Drawings.moveSheet(Drawings.sheetIndex, Drawings.sheetIndex - 1)
                                }
                                ToolButton {
                                    objectName: "drawingSheetRight"
                                    iconName: "chevron-right"
                                    enabled: Drawings.sheetIndex + 1 < Drawings.sheetCount
                                    toolTipText: qsTr("Move the sheet after the one on its right")
                                    onClicked: Drawings.moveSheet(Drawings.sheetIndex, Drawings.sheetIndex + 1)
                                }
                                Button {
                                    objectName: "drawingSheetDelete"
                                    iconName: "trash"
                                    text: qsTr("Delete sheet")
                                    enabled: Drawings.sheetCount > 1
                                    toolTipText: Drawings.sheetCount > 1
                                                 ? qsTr("Delete %1 with its views and annotations").arg(Drawings.sheetName)
                                                 : qsTr("A drawing keeps at least one sheet")
                                    onClicked: Drawings.removeSheet(Drawings.sheetIndex)
                                }
                            }
                        }

                        // ---- the title block ----
                        Column {
                            objectName: "drawingTitlePanel"
                            visible: root.titleShown
                            width: parent.width
                            spacing: Theme.spacingXs
                            PanelHeader {
                                width: parent.width
                                title: qsTr("Title block")
                                iconName: "title-block"
                                ToolButton {
                                    objectName: "drawingTitleClose"
                                    iconName: "close"
                                    compact: true
                                    toolTipText: qsTr("Close the title block")
                                    onClicked: root.titleOpen = false
                                }
                            }
                            TitleBlockFields {
                                id: titleFields
                                width: parent.width
                                onEditTemplateRequested: {
                                    Drawings.clearTemplateError()
                                    root.templateOpen = true
                                    Qt.callLater(() => templateEditor.focusCanvas())
                                }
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
