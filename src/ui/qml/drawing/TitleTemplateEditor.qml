// The title block template editor (drawing/DrawingView.qml, opened from the title block panel's "Edit template...";
// Drawings template editor, drawing/drawing_template_edit.cpp): the sheet's template on a canvas as the sheet draws it
// (TemplateCanvas), with a panel of the selected cell's and the block's properties.
//   Canvas     a click selects a cell; a drag moves it, a drag of one of its grips resizes it; each edge snaps to the
//              other cells' edges and the block's (a few pixels), else to a 1 mm grid. Keys (the canvas has the
//              focus, Tab reaches it): arrows move the selected cell 1 mm (Shift: grow or shrink it), Delete removes
//              it, Esc clears the selection. "Show the whole sheet" shows the border and its zones too.
//   Cell       its place and size, label and label height, what it shows (a field from the list, fixed text, the
//              projection symbol, a logo picture from a PNG or JPEG file, or nothing), text height, alignment, a thick
//              outline, wrapping with the least text height it shrinks to.
//   Block      its width and height, the border's margins, zone markers, the revision table and the notes block.
//   Save       the template under a name into a library folder (the title block panel's save).
// Each change is one undo step named after what changed; an edit the template would not allow is refused and the panel
// says why.
import QtQuick
import QtQuick.Dialogs
import RayCad.Ui

Rectangle {
    id: root
    objectName: "drawingTemplateEditor"

    signal closeRequested()

    // Read only while the editor is shown (it composes the title block).
    readonly property var te: visible ? Drawings.templateEdit : ({})
    readonly property var cells: te.cells !== undefined ? te.cells : []
    property int selected: -1
    readonly property var cell: selected >= 0 && selected < cells.length ? cells[selected] : null
    readonly property real originX: te.origin !== undefined ? te.origin.x : 0
    readonly property real originY: te.origin !== undefined ? te.origin.y : 0
    property bool wholeSheet: false
    // A drag under way: the edges dragged ("move", or "l", "r", "b", "t" together), where it started (item pixels),
    // the cell's rectangle then (block mm), and where it would go now (snapped).
    property var drag: null
    property var preview: null
    readonly property var shownRect: preview !== null ? preview
                                     : cell !== null ? {x: cell.x, y: cell.y, width: cell.width, height: cell.height}
                                     : null
    readonly property real gripSize: Theme.spacingS * 1.5
    readonly property real propsWidth: Math.min(width * 0.4, Math.max(Theme.controlHeight * 9, width * 0.25))

    color: Theme.panelBg
    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("Title block template %1").arg(te.name !== undefined ? te.name : "")

    // A cell just added: selected once the drawing has it.
    property int pendingSelect: -1
    function selectWhenThere(index) {
        if (index < cells.length) {
            selected = index
            pendingSelect = -1
        } else {
            pendingSelect = index
        }
    }
    onCellsChanged: {
        if (pendingSelect >= 0 && pendingSelect < cells.length) {
            selected = pendingSelect
            pendingSelect = -1
        } else if (pendingSelect < 0 && selected >= cells.length) {
            selected = cells.length - 1
        }
        preview = null
    }

    // ---- the cell's rectangle on the canvas (item pixels) ----
    function itemRect(r) {
        // canvas.pxPerMm and canvas.revision in the expression: re-read when the mapping changes.
        if (r === null || canvas.pxPerMm <= 0 || canvas.revision < 0)
            return Qt.rect(0, 0, 0, 0)
        const a = canvas.toItem(originX + r.x, originY + r.y + r.height)
        const b = canvas.toItem(originX + r.x + r.width, originY + r.y)
        return Qt.rect(a.x, a.y, b.x - a.x, b.y - a.y)
    }
    // The grip (edges) under an item point, "" none.
    function gripAt(px, py) {
        if (root.shownRect === null)
            return ""
        for (let i = 0; i < gripRepeater.count; ++i) {
            const g = gripRepeater.itemAt(i)
            if (g && Math.abs(px - (g.x + g.width / 2)) <= g.width / 2 + 1
                    && Math.abs(py - (g.y + g.height / 2)) <= g.height / 2 + 1)
                return g.edges
        }
        return ""
    }
    function beginDrag(edges, px, py) {
        const c = root.cells[root.selected]
        root.drag = {edges: edges, x: px, y: py, moved: false,
                     r: {x: c.x, y: c.y, width: c.width, height: c.height}}
        root.preview = null
    }
    function dragTo(px, py) {
        if (root.drag === null)
            return
        const k = canvas.pxPerMm
        const dx = (px - root.drag.x) / k, dy = -(py - root.drag.y) / k
        if (!root.drag.moved && Math.abs(px - root.drag.x) + Math.abs(py - root.drag.y) < 3)
            return
        root.drag.moved = true
        const e = root.drag.edges
        const r = Object.assign({}, root.drag.r)
        if (e === "move") {
            r.x += dx
            r.y += dy
        } else {
            if (e.indexOf("l") >= 0) {
                r.x += dx
                r.width -= dx
            }
            if (e.indexOf("r") >= 0)
                r.width += dx
            if (e.indexOf("b") >= 0) {
                r.y += dy
                r.height -= dy
            }
            if (e.indexOf("t") >= 0)
                r.height += dy
        }
        root.preview = Drawings.snapTemplateRect(root.selected, r.x, r.y, r.width, r.height, e,
                                                 Theme.spacingS / k)
    }
    function endDrag() {
        const d = root.drag
        root.drag = null
        if (d === null || !d.moved || root.preview === null) {
            root.preview = null
            return
        }
        const p = root.preview
        if (!Drawings.setTemplateCellRect(root.selected, p.x, p.y, p.width, p.height))
            root.preview = null
    }
    // A key's move or resize of the selected cell, 1 mm.
    function nudge(dx, dy, resize) {
        if (root.cell === null)
            return
        const c = root.cell
        if (resize)
            Drawings.setTemplateCellRect(root.selected, c.x, c.y, Math.max(2, c.width + dx), Math.max(2, c.height + dy))
        else
            Drawings.setTemplateCellRect(root.selected, c.x + dx, c.y + dy, c.width, c.height)
    }
    function focusCanvas() {
        canvas.forceActiveFocus(Qt.OtherFocusReason)
    }
    function contentIndex(content) {
        return ["field", "text", "symbol", "image", "none"].indexOf(content)
    }

    Connections {
        target: Drawings
        function onDrawingChanged() {
            root.preview = null
        }
        function onTemplateImageRequested(index, folder) {
            // Not shown in tests (Files.useNativeDialogs is off there): they give the file themselves.
            if (!Files.useNativeDialogs)
                return
            logoDialogLoader.active = true
            const dialog = logoDialogLoader.item
            dialog.cell = index
            if (folder.toString() !== "")
                dialog.currentFolder = folder
            dialog.open()
        }
    }
    Loader {
        id: logoDialogLoader
        active: false
        sourceComponent: Component {
            FileDialog {
                objectName: "drawingTemplateLogoDialog"
                property int cell: -1
                title: qsTr("Choose a logo picture (PNG or JPEG, at most 512 KB)")
                fileMode: FileDialog.OpenFile
                nameFilters: [qsTr("Pictures (*.png *.jpg *.jpeg)")]
                onAccepted: Drawings.setTemplateCellImage(cell, selectedFile)
            }
        }
    }

    // ---- a number with its label on the left ----
    component NumberRow: Row {
        id: nr
        property alias label: caption.text
        property alias value: input.value
        property alias from: input.from
        property alias to: input.to
        property alias decimals: input.decimals
        property alias unit: input.unit
        property alias stepSize: input.stepSize
        property alias fieldName: input.objectName
        signal modified(real value)
        spacing: Theme.spacingXs
        Label {
            id: caption
            width: nr.width * 0.5 - nr.spacing
            anchors.verticalCenter: parent.verticalCenter
            wrapMode: Text.Wrap
        }
        NumberField {
            id: input
            width: nr.width * 0.5
            unit: "mm"
            decimals: 1
            from: 0
            to: 2000
            label: caption.text
            onValueModified: v => nr.modified(v)
        }
    }
    component SectionTitle: Label {
        font: Theme.strongFont
        wrapMode: Text.Wrap
    }

    PanelHeader {
        id: header
        anchors.left: parent.left
        anchors.right: parent.right
        title: qsTr("Title block template")
        iconName: "template"
        Button {
            objectName: "drawingTemplateDone"
            text: qsTr("Done")
            toolTipText: qsTr("Close the template editor (its changes are in the drawing; undo takes them back)")
            onClicked: root.closeRequested()
        }
    }

    // ---- the toolbar ----
    Flow {
        id: toolbar
        anchors.top: header.bottom
        anchors.left: parent.left
        anchors.right: props.left
        anchors.margins: Theme.spacingS
        spacing: Theme.spacingXs
        Button {
            objectName: "drawingTemplateAddCell"
            iconName: "plus"
            text: qsTr("Add cell")
            toolTipText: qsTr("Add a cell where there is room in the block; drag it into place")
            onClicked: {
                const i = Drawings.addTemplateCell()
                if (i >= 0)
                    root.selectWhenThere(i)
            }
        }
        Button {
            objectName: "drawingTemplateDeleteCell"
            iconName: "trash"
            text: qsTr("Delete cell")
            enabled: root.cell !== null
            toolTipText: root.cell !== null ? qsTr("Delete the cell %1").arg(root.cell.title) : qsTr("Select a cell first")
            onClicked: {
                const i = root.selected
                root.selected = -1
                Drawings.removeTemplateCell(i)
            }
        }
        ComboBox {
            id: cellList
            objectName: "drawingTemplateCellList"
            width: Math.max(Theme.controlHeight * 5, naturalWidth)
            model: root.cells.map(c => c.title)
            currentIndex: root.selected
            displayText: root.cell !== null ? root.cell.title : qsTr("No cell selected")
            accessibleLabel: qsTr("Cell to edit")
            onActivated: index => {
                root.pendingSelect = -1
                root.selected = index
                currentIndex = Qt.binding(() => root.selected)
            }
        }
        Switch {
            objectName: "drawingTemplateWholeSheet"
            text: qsTr("Show the whole sheet")
            checked: root.wholeSheet
            onToggled: root.wholeSheet = checked
        }
    }

    // ---- the canvas ----
    Item {
        id: canvasArea
        anchors.top: toolbar.bottom
        anchors.left: parent.left
        anchors.right: props.left
        anchors.bottom: parent.bottom
        anchors.margins: Theme.spacingS

        TemplateCanvas {
            id: canvas
            objectName: "drawingTemplateCanvas"
            anchors.fill: parent
            model: Drawings
            regionX: root.wholeSheet || root.te.region === undefined ? 0 : root.te.region.x
            regionY: root.wholeSheet || root.te.region === undefined ? 0 : root.te.region.y
            regionWidth: root.wholeSheet || root.te.region === undefined
                         ? (root.te.sheetWidth !== undefined ? root.te.sheetWidth : 420) : root.te.region.width
            regionHeight: root.wholeSheet || root.te.region === undefined
                          ? (root.te.sheetHeight !== undefined ? root.te.sheetHeight : 297) : root.te.region.height
            backgroundColor: Theme.windowBg
            paperColor: Theme.panelBg
            inkColor: Theme.textPrimary
            edgeColor: Theme.panelBorder
            activeFocusOnTab: true
            Accessible.role: Accessible.Graphic
            Accessible.name: root.cell !== null
                             ? qsTr("Title block template, %1 cells; %2 selected").arg(root.cells.length).arg(root.cell.title)
                             : qsTr("Title block template, %1 cells").arg(root.cells.length)
            Accessible.description: qsTr("Click a cell to select it, drag it to move it or drag its grips to resize "
                                         + "it; arrows move the selected cell 1 mm, Shift+arrows resize it, Delete "
                                         + "removes it")
            onPointerPressed: (x, y, modifiers) => {
                const grip = root.gripAt(x, y)
                if (grip !== "" && root.cell !== null) {
                    root.beginDrag(grip, x, y)
                    return
                }
                const s = canvas.toSheet(x, y)
                const i = Drawings.templateCellAt(s.x - root.originX, s.y - root.originY)
                root.pendingSelect = -1
                root.selected = i
                if (i >= 0)
                    root.beginDrag("move", x, y)
            }
            onPointerMoved: (x, y) => root.dragTo(x, y)
            onPointerReleased: (x, y) => root.endDrag()
            Keys.onPressed: event => {
                const big = (event.modifiers & Qt.ShiftModifier) !== 0
                if (event.key === Qt.Key_Left)
                    root.nudge(-1, 0, big)
                else if (event.key === Qt.Key_Right)
                    root.nudge(1, 0, big)
                else if (event.key === Qt.Key_Up)
                    root.nudge(0, 1, big)
                else if (event.key === Qt.Key_Down)
                    root.nudge(0, -1, big)
                else if (event.key === Qt.Key_Delete && root.cell !== null) {
                    const i = root.selected
                    root.selected = -1
                    Drawings.removeTemplateCell(i)
                } else if (event.key === Qt.Key_Escape && root.selected >= 0)
                    root.selected = -1
                else
                    return
                event.accepted = true
            }
            FocusRing {
                visible: canvas.activeFocus
            }
        }
        // The selected cell (or where the drag puts it) and its grips; they take no input (the canvas does).
        Rectangle {
            id: selectionBox
            objectName: "drawingTemplateSelection"
            readonly property rect r: root.itemRect(root.shownRect)
            visible: root.shownRect !== null
            x: r.x
            y: r.y
            width: r.width
            height: r.height
            color: "transparent"
            border.width: Theme.borderWidth * 2
            border.color: Theme.selection
        }
        Repeater {
            id: gripRepeater
            model: root.shownRect !== null ? ["lb", "b", "rb", "r", "rt", "t", "lt", "l"] : []
            delegate: Rectangle {
                required property string modelData
                readonly property string edges: modelData
                objectName: "drawingTemplateGrip." + modelData
                readonly property rect r: selectionBox.r
                width: root.gripSize
                height: root.gripSize
                x: (modelData.indexOf("l") >= 0 ? r.x : modelData.indexOf("r") >= 0 ? r.x + r.width : r.x + r.width / 2)
                   - width / 2
                y: (modelData.indexOf("t") >= 0 ? r.y : modelData.indexOf("b") >= 0 ? r.y + r.height : r.y + r.height / 2)
                   - height / 2
                color: Theme.selection
                border.width: Theme.borderWidth
                border.color: Theme.panelBg
                Accessible.ignored: true
            }
        }
    }

    // ---- the properties ----
    Flickable {
        id: props
        objectName: "drawingTemplatePanel"
        anchors.top: header.bottom
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Theme.spacingS
        width: root.propsWidth
        contentWidth: width
        contentHeight: propColumn.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        Accessible.role: Accessible.Pane
        Accessible.name: qsTr("Template properties")

        // Tab into a field below or above what is shown: the panel scrolls to it.
        function ensureVisible(item) {
            let p = item
            while (p !== null && p !== propColumn)
                p = p.parent
            if (p === null)
                return
            const r = item.mapToItem(propColumn, 0, 0, item.width, item.height)
            if (r.y < contentY)
                contentY = Math.max(0, r.y - Theme.spacingS)
            else if (r.y + r.height > contentY + height)
                contentY = Math.min(Math.max(0, contentHeight - height), r.y + r.height - height + Theme.spacingS)
        }
        Connections {
            target: root.Window.window
            enabled: root.visible
            function onActiveFocusItemChanged() {
                const item = root.Window.window ? root.Window.window.activeFocusItem : null
                if (item)
                    props.ensureVisible(item)
            }
        }

        Column {
            id: propColumn
            width: props.width - Theme.spacingM
            spacing: Theme.spacingXs

            Label {
                objectName: "drawingTemplateName"
                width: parent.width
                wrapMode: Text.Wrap
                secondary: true
                text: root.te.sheetOwn === true ? qsTr("%1 (this sheet's own)").arg(root.te.name)
                                                : root.te.name !== undefined ? root.te.name : ""
            }
            Label {
                objectName: "drawingTemplateError"
                visible: Drawings.templateError !== ""
                width: parent.width
                wrapMode: Text.Wrap
                color: Theme.error
                text: Drawings.templateError
            }

            // ---- the selected cell ----
            SectionTitle {
                width: parent.width
                text: root.cell !== null ? qsTr("Cell: %1").arg(root.cell.title) : qsTr("Cell")
            }
            Label {
                visible: root.cell === null
                width: parent.width
                wrapMode: Text.Wrap
                secondary: true
                text: qsTr("Click a cell on the canvas, or choose it in the list, to edit it")
            }
            Column {
                id: cellProps
                visible: root.cell !== null
                width: parent.width
                spacing: Theme.spacingXs
                readonly property var c: root.cell !== null ? root.cell : ({})
                readonly property bool hasText: c.content === "field" || c.content === "text"
                NumberRow {
                    width: parent.width
                    label: qsTr("Left (x)")
                    fieldName: "drawingTemplateCellX"
                    value: cellProps.c.x !== undefined ? cellProps.c.x : 0
                    onModified: v => Drawings.setTemplateCellRect(root.selected, v, cellProps.c.y, cellProps.c.width,
                                                                  cellProps.c.height)
                }
                NumberRow {
                    width: parent.width
                    label: qsTr("Bottom (y)")
                    fieldName: "drawingTemplateCellY"
                    value: cellProps.c.y !== undefined ? cellProps.c.y : 0
                    onModified: v => Drawings.setTemplateCellRect(root.selected, cellProps.c.x, v, cellProps.c.width,
                                                                  cellProps.c.height)
                }
                NumberRow {
                    width: parent.width
                    label: qsTr("Width")
                    fieldName: "drawingTemplateCellWidth"
                    value: cellProps.c.width !== undefined ? cellProps.c.width : 0
                    onModified: v => Drawings.setTemplateCellRect(root.selected, cellProps.c.x, cellProps.c.y, v,
                                                                  cellProps.c.height)
                }
                NumberRow {
                    width: parent.width
                    label: qsTr("Height")
                    fieldName: "drawingTemplateCellHeight"
                    value: cellProps.c.height !== undefined ? cellProps.c.height : 0
                    onModified: v => Drawings.setTemplateCellRect(root.selected, cellProps.c.x, cellProps.c.y,
                                                                  cellProps.c.width, v)
                }
                Label {
                    width: parent.width
                    secondary: true
                    text: qsTr("Label")
                }
                TextField {
                    id: labelField
                    objectName: "drawingTemplateCellLabel"
                    width: parent.width
                    text: cellProps.c.label !== undefined ? cellProps.c.label : ""
                    placeholderText: qsTr("No label")
                    Accessible.name: qsTr("Cell label")
                    onEditingFinished: Drawings.setTemplateCell(root.selected, "label", text)
                }
                NumberRow {
                    width: parent.width
                    label: qsTr("Label height")
                    fieldName: "drawingTemplateCellLabelHeight"
                    from: 0.5
                    to: 20
                    stepSize: 0.1
                    decimals: 2
                    value: cellProps.c.labelHeight !== undefined ? cellProps.c.labelHeight : 1.8
                    onModified: v => Drawings.setTemplateCell(root.selected, "labelHeight", v)
                }
                ComboBox {
                    objectName: "drawingTemplateCellContent"
                    width: parent.width
                    model: [qsTr("A field"), qsTr("Fixed text"), qsTr("The projection symbol"), qsTr("A logo picture"),
                            qsTr("Nothing")]
                    currentIndex: root.contentIndex(cellProps.c.content)
                    accessibleLabel: qsTr("What the cell shows")
                    onActivated: index => {
                        if (index === 3)
                            Drawings.chooseTemplateCellImage(root.selected)
                        else
                            Drawings.setTemplateCell(root.selected, "content", ["field", "text", "symbol", "image",
                                                                                "none"][index])
                        currentIndex = Qt.binding(() => root.contentIndex(cellProps.c.content))
                    }
                }
                ComboBox {
                    id: fieldBox
                    objectName: "drawingTemplateCellField"
                    visible: cellProps.c.content === "field"
                    width: parent.width
                    readonly property var choices: {
                        const out = Drawings.templateFieldChoices.slice()
                        const f = cellProps.c.field
                        if (f !== undefined && f !== "" && !out.some(x => x.key === f))
                            out.push({key: f, label: f})
                        return out
                    }
                    model: choices.map(x => x.label)
                    currentIndex: choices.findIndex(x => x.key === cellProps.c.field)
                    accessibleLabel: qsTr("Field shown")
                    onActivated: index => {
                        Drawings.setTemplateCell(root.selected, "field", choices[index].key)
                        currentIndex = Qt.binding(() => choices.findIndex(x => x.key === cellProps.c.field))
                    }
                }
                TextField {
                    objectName: "drawingTemplateCellText"
                    visible: cellProps.c.content === "text"
                    width: parent.width
                    text: cellProps.c.text !== undefined ? cellProps.c.text : ""
                    placeholderText: qsTr("Fixed text")
                    Accessible.name: qsTr("Cell text")
                    onEditingFinished: Drawings.setTemplateCell(root.selected, "text", text)
                }
                Flow {
                    visible: cellProps.c.content === "image"
                    width: parent.width
                    spacing: Theme.spacingXs
                    Label {
                        objectName: "drawingTemplateCellLogoInfo"
                        width: parent.width
                        wrapMode: Text.Wrap
                        secondary: true
                        text: cellProps.c.image !== undefined && cellProps.c.image !== ""
                              ? qsTr("Logo: %1").arg(cellProps.c.image) : ""
                    }
                    Button {
                        objectName: "drawingTemplateCellLogo"
                        text: qsTr("Choose logo…")
                        toolTipText: qsTr("Choose a PNG or JPEG file (at most 512 KB); the template keeps a copy")
                        onClicked: Drawings.chooseTemplateCellImage(root.selected)
                    }
                    Button {
                        objectName: "drawingTemplateCellLogoRemove"
                        iconName: "trash"
                        text: qsTr("Remove logo")
                        onClicked: Drawings.setTemplateCell(root.selected, "clearImage", true)
                    }
                }
                NumberRow {
                    visible: cellProps.hasText
                    width: parent.width
                    label: qsTr("Text height")
                    fieldName: "drawingTemplateCellTextHeight"
                    from: 0.5
                    to: 50
                    stepSize: 0.5
                    decimals: 2
                    value: cellProps.c.textHeight !== undefined ? cellProps.c.textHeight : 3.5
                    onModified: v => Drawings.setTemplateCell(root.selected, "textHeight", v)
                }
                ComboBox {
                    objectName: "drawingTemplateCellAlign"
                    visible: cellProps.c.content !== "symbol" && cellProps.c.content !== "none"
                    width: parent.width
                    model: [qsTr("Left"), qsTr("Centre"), qsTr("Right")]
                    currentIndex: ["left", "centre", "right"].indexOf(cellProps.c.align)
                    accessibleLabel: qsTr("Alignment")
                    onActivated: index => {
                        Drawings.setTemplateCell(root.selected, "align", ["left", "centre", "right"][index])
                        currentIndex = Qt.binding(() => ["left", "centre", "right"].indexOf(cellProps.c.align))
                    }
                }
                Switch {
                    objectName: "drawingTemplateCellThick"
                    width: parent.width
                    text: qsTr("Thick outline")
                    checked: cellProps.c.thick === true
                    onToggled: Drawings.setTemplateCell(root.selected, "thick", checked)
                }
                Switch {
                    objectName: "drawingTemplateCellWrap"
                    visible: cellProps.hasText
                    width: parent.width
                    text: qsTr("Wrap the text over lines")
                    checked: cellProps.c.wrap === true
                    onToggled: Drawings.setTemplateCell(root.selected, "wrap", checked)
                }
                NumberRow {
                    visible: cellProps.hasText && cellProps.c.wrap === true
                    width: parent.width
                    label: qsTr("Shrink down to")
                    fieldName: "drawingTemplateCellMinHeight"
                    from: 0
                    to: 50
                    stepSize: 0.5
                    decimals: 2
                    value: cellProps.c.minTextHeight !== undefined && cellProps.c.minTextHeight > 0
                           ? cellProps.c.minTextHeight : (cellProps.c.textHeight !== undefined ? cellProps.c.textHeight : 0)
                    onModified: v => Drawings.setTemplateCell(root.selected, "minTextHeight", v)
                }
            }

            // ---- the block ----
            SectionTitle {
                width: parent.width
                text: qsTr("Block and border")
            }
            NumberRow {
                width: parent.width
                label: qsTr("Block width")
                fieldName: "drawingTemplateBlockWidth"
                from: 1
                value: root.te.width !== undefined ? root.te.width : 180
                onModified: v => Drawings.setTemplateValue("width", v)
            }
            NumberRow {
                width: parent.width
                label: qsTr("Block height")
                fieldName: "drawingTemplateBlockHeight"
                from: 1
                value: root.te.height !== undefined ? root.te.height : 40
                onModified: v => Drawings.setTemplateValue("height", v)
            }
            Repeater {
                model: [{key: "left", label: qsTr("Left margin")}, {key: "bottom", label: qsTr("Bottom margin")},
                        {key: "right", label: qsTr("Right margin")}, {key: "top", label: qsTr("Top margin")}]
                delegate: NumberRow {
                    required property var modelData
                    width: propColumn.width
                    label: modelData.label
                    fieldName: "drawingTemplateMargin." + modelData.key
                    to: 200
                    value: root.te.margins !== undefined ? root.te.margins[modelData.key] : 10
                    onModified: v => Drawings.setTemplateValue("margins." + modelData.key, v)
                }
            }
            Switch {
                objectName: "drawingTemplateZones"
                width: parent.width
                text: qsTr("Zone markers")
                checked: root.te.zones !== undefined && root.te.zones.on === true
                onToggled: Drawings.setTemplateValue("zones.on", checked)
            }
            Column {
                visible: root.te.zones !== undefined && root.te.zones.on === true
                width: parent.width
                spacing: Theme.spacingXs
                NumberRow {
                    width: parent.width
                    label: qsTr("Zone size")
                    fieldName: "drawingTemplateZoneSize"
                    from: 10
                    to: 1000
                    value: root.te.zones !== undefined ? root.te.zones.size : 50
                    onModified: v => Drawings.setTemplateValue("zones.size", v)
                }
                NumberRow {
                    width: parent.width
                    label: qsTr("Zone text height")
                    fieldName: "drawingTemplateZoneText"
                    from: 0.5
                    to: 20
                    decimals: 2
                    value: root.te.zones !== undefined ? root.te.zones.textHeight : 3.5
                    onModified: v => Drawings.setTemplateValue("zones.textHeight", v)
                }
                ComboBox {
                    objectName: "drawingTemplateZoneFrom"
                    width: parent.width
                    model: [qsTr("Counted from the top left"), qsTr("Counted from the bottom right")]
                    currentIndex: root.te.zones !== undefined && root.te.zones.from === "bottomRight" ? 1 : 0
                    accessibleLabel: qsTr("Zones counted from")
                    onActivated: index => Drawings.setTemplateValue("zones.from", index === 1 ? "bottomRight" : "topLeft")
                }
            }

            // ---- the revision table ----
            SectionTitle {
                width: parent.width
                text: qsTr("Revision table")
            }
            Switch {
                objectName: "drawingTemplateRevisions"
                width: parent.width
                text: qsTr("Revision table")
                checked: root.te.revisions !== undefined && root.te.revisions.on === true
                onToggled: Drawings.setTemplateValue("revisions.on", checked)
            }
            Column {
                visible: root.te.revisions !== undefined && root.te.revisions.on === true
                width: parent.width
                spacing: Theme.spacingXs
                ComboBox {
                    objectName: "drawingTemplateRevisionAnchor"
                    width: parent.width
                    model: [qsTr("On the title block, growing up"), qsTr("In the top-right corner, growing down")]
                    currentIndex: root.te.revisions !== undefined && root.te.revisions.anchor === "topRight" ? 1 : 0
                    accessibleLabel: qsTr("Revision table place")
                    onActivated: index => Drawings.setTemplateValue("revisions.anchor",
                                                                    index === 1 ? "topRight" : "aboveTitle")
                }
                TextField {
                    objectName: "drawingTemplateRevisionTitle"
                    width: parent.width
                    text: root.te.revisions !== undefined ? root.te.revisions.title : ""
                    placeholderText: qsTr("No title row")
                    Accessible.name: qsTr("Revision table title")
                    onEditingFinished: Drawings.setTemplateValue("revisions.title", text)
                }
                NumberRow {
                    width: parent.width
                    label: qsTr("Row height")
                    fieldName: "drawingTemplateRevisionRow"
                    from: 2
                    to: 50
                    value: root.te.revisions !== undefined ? root.te.revisions.rowHeight : 6
                    onModified: v => Drawings.setTemplateValue("revisions.rowHeight", v)
                }
                NumberRow {
                    width: parent.width
                    label: qsTr("Revision text height")
                    fieldName: "drawingTemplateRevisionText"
                    from: 0.5
                    to: 50
                    decimals: 2
                    value: root.te.revisions !== undefined ? root.te.revisions.textHeight : 2.5
                    onModified: v => Drawings.setTemplateValue("revisions.textHeight", v)
                }
                NumberRow {
                    width: parent.width
                    label: qsTr("Rows at most")
                    fieldName: "drawingTemplateRevisionRows"
                    unit: ""
                    decimals: 0
                    from: 1
                    to: 100
                    value: root.te.revisions !== undefined ? root.te.revisions.maxRows : 8
                    onModified: v => Drawings.setTemplateValue("revisions.maxRows", v)
                }
                Switch {
                    objectName: "drawingTemplateRevisionEmpty"
                    width: parent.width
                    text: qsTr("Show it with no revisions")
                    checked: root.te.revisions !== undefined && root.te.revisions.showEmpty === true
                    onToggled: Drawings.setTemplateValue("revisions.showEmpty", checked)
                }
            }

            // ---- the notes block ----
            SectionTitle {
                width: parent.width
                text: qsTr("General notes")
            }
            Switch {
                objectName: "drawingTemplateNotes"
                width: parent.width
                text: qsTr("Notes block")
                checked: root.te.notes !== undefined && root.te.notes.on === true
                onToggled: Drawings.setTemplateValue("notes.on", checked)
            }
            Column {
                visible: root.te.notes !== undefined && root.te.notes.on === true
                width: parent.width
                spacing: Theme.spacingXs
                Repeater {
                    model: [{key: "x", label: qsTr("Notes left (x)"), from: -2000},
                            {key: "y", label: qsTr("Notes bottom (y)"), from: -2000},
                            {key: "width", label: qsTr("Notes width"), from: 1}]
                    delegate: NumberRow {
                        required property var modelData
                        width: propColumn.width
                        label: modelData.label
                        fieldName: "drawingTemplateNotes." + modelData.key
                        from: modelData.from
                        value: root.te.notes !== undefined ? root.te.notes[modelData.key] : 0
                        onModified: v => Drawings.setTemplateValue("notes." + modelData.key, v)
                    }
                }
                NumberRow {
                    width: parent.width
                    label: qsTr("Notes text height")
                    fieldName: "drawingTemplateNotes.textHeight"
                    from: 0.5
                    to: 50
                    decimals: 2
                    value: root.te.notes !== undefined ? root.te.notes.textHeight : 2.5
                    onModified: v => Drawings.setTemplateValue("notes.textHeight", v)
                }
                NumberRow {
                    width: parent.width
                    label: qsTr("Line spacing")
                    fieldName: "drawingTemplateNotes.lineSpacing"
                    unit: "×"
                    from: 1
                    to: 5
                    decimals: 2
                    stepSize: 0.1
                    value: root.te.notes !== undefined ? root.te.notes.lineSpacing : 1.6
                    onModified: v => Drawings.setTemplateValue("notes.lineSpacing", v)
                }
                Switch {
                    objectName: "drawingTemplateNotes.frame"
                    width: parent.width
                    text: qsTr("Frame around the notes")
                    checked: root.te.notes !== undefined && root.te.notes.frame === true
                    onToggled: Drawings.setTemplateValue("notes.frame", checked)
                }
            }

            // ---- save to a library ----
            SectionTitle {
                width: parent.width
                text: qsTr("Save to a library")
            }
            Label {
                width: parent.width
                wrapMode: Text.Wrap
                secondary: true
                visible: Drawings.templateFolders.length === 0
                text: qsTr("There is no library folder RayCAD can write to: set one in the settings (Library)")
            }
            TextField {
                id: saveName
                objectName: "drawingTemplateSaveName"
                width: parent.width
                text: root.te.name !== undefined ? root.te.name : ""
                placeholderText: qsTr("Template name")
                Accessible.name: qsTr("Template name")
            }
            ComboBox {
                id: saveFolder
                objectName: "drawingTemplateSaveFolder"
                width: parent.width
                visible: Drawings.templateFolders.length > 0
                model: Drawings.templateFolders.map(f => f.name)
                currentIndex: Drawings.templateFolders.length > 0 ? Drawings.templateFolders.length - 1 : -1
                accessibleLabel: qsTr("Library folder")
            }
            Button {
                id: saveButton
                objectName: "drawingTemplateSave"
                readonly property int folder: saveFolder.currentIndex >= 0
                                              && saveFolder.currentIndex < Drawings.templateFolders.length
                                              ? Drawings.templateFolders[saveFolder.currentIndex].index : -1
                readonly property bool exists: Drawings.titleTemplates.length >= 0 && folder >= 0
                                               && Drawings.titleTemplateFileExists(saveName.text, folder)
                iconName: "export"
                text: exists ? qsTr("Replace in library") : qsTr("Save to library")
                enabled: folder >= 0 && saveName.text.trim() !== ""
                toolTipText: exists ? qsTr("A template file of that name is there already: write over it")
                                    : qsTr("Write the template as a file in the library's titleblocks folder")
                onClicked: Drawings.saveTitleTemplate(saveName.text, folder, exists)
            }
        }
    }
}
