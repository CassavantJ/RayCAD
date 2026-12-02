// The sketch mode's panels over the view (task T-092), in the shell's viewportArea:
//
//   modelTools       with a document open and no sketch: the "New sketch" button (T-098 adds the feature tools here).
//   sketchPlanePicker  choosing where a new sketch goes: XY / XZ / YZ, the document's datum planes, the selected
//                    planar face; an offset makes a datum plane on it first.
//   sketchToolbar    while sketching: the drawing tools (the same commands as their keys and the palette), the
//                    construction toggle and Finish.
//   sketchStatus     (top centre) the sketch's name, how constrained it is (in the status colours) and what the tool wants next.
import QtQuick
import RayCad.Ui

Item {
    id: root
    objectName: "sketchPanel"

    // Where a panel beside the tool column on the left starts (the feature panel, the section panel and the others,
    // Shell.qml toolsReserve): right of the model tools or the sketch toolbar, whichever is shown and wider (either can
    // flow into more than one column), and never less than one column of buttons.
    readonly property real toolsRight: Math.max(Theme.controlHeight + 2 * Theme.spacingXs,
                                                modelTools.visible ? modelTools.x + modelTools.width : 0,
                                                toolbar.visible ? toolbar.x + toolbar.width : 0)
                                       + Theme.panelGap

    // The key of a command, for a tooltip. Asked only while the button is hovered: the shortcut map is read on first
    // use, not at start-up.
    function shortcut(id, hovered) {
        if (!hovered)
            return ""
        const s = Shortcuts.revision >= 0 ? Shortcuts.shortcutText(id) : ""
        return s !== "" ? " (" + s + ")" : ""
    }

    // ---------- no sketch open ----------
    PanelBase {
        id: modelTools
        objectName: "modelTools"
        visible: Session.hasDocument && !SketchTool.active && !SketchTool.placing
        anchors.left: parent.left
        anchors.verticalCenter: parent.verticalCenter
        // Centred on the view, clear of the selection filter's row above (and as far from the bottom). The tools run
        // down no more than 60 % of the view's height and flow on into a second column (ModelToolButtons.qml), so the
        // view shows above and below them; never more than two columns (the panels beside them keep their room): when
        // two columns are taller than the view (a short window, the UI scaled up) the column scrolls. A narrow view
        // (the smallest window, wide side panels) keeps one column, scrolling: its width is worth more than its
        // height there, and the panels on its right (the replace dialog, the reference review) need it.
        readonly property real topReserve: Theme.controlHeight + 2 * Theme.spacingXs + Theme.panelGap
        readonly property real room: Math.max(3 * Theme.controlHeight, parent.height - 2 * topReserve)
        function rowsIn(h) {
            return Math.floor((h - 2 * Theme.spacingXs + modelColumn.rowSpacing)
                              / (Theme.controlHeight + modelColumn.rowSpacing))
        }
        readonly property bool twoColumns: parent.width >= Theme.controlHeight * 20
        readonly property int rows: twoColumns ? Math.max(4, rowsIn(Math.min(room, parent.height * 0.6)),
                                                          Math.ceil(modelColumn.cells / 2))
                                               : modelColumn.cells
        width: modelColumn.implicitWidth + 2 * Theme.spacingXs
        height: Math.min(modelColumn.implicitHeight + 2 * Theme.spacingXs, room)

        Flickable {
            id: modelScroll
            objectName: "modelToolsScroll"
            anchors.fill: parent
            anchors.margins: Theme.spacingXs
            contentWidth: modelColumn.implicitWidth
            contentHeight: modelColumn.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            interactive: contentHeight > height

            // A tool reached with Tab while scrolled out of sight comes into view.
            Connections {
                target: modelScroll.Window.window
                function onActiveFocusItemChanged() {
                    const item = modelScroll.Window.activeFocusItem
                    if (!item || !modelScroll.interactive)
                        return
                    let p = item
                    while (p && p !== modelColumn)
                        p = p.parent
                    if (!p)
                        return
                    const y = item.mapToItem(modelColumn, 0, 0).y
                    if (y < modelScroll.contentY)
                        modelScroll.contentY = y
                    else if (y + item.height > modelScroll.contentY + modelScroll.height)
                        modelScroll.contentY = y + item.height - modelScroll.height
                }
            }

            // New sketch, the feature tools (T-098) and the direct edits, in modelTools.rows rows.
            ModelToolButtons {
                id: modelColumn
                maxRows: modelTools.rows

            }
        }
    }

    // ---------- the plane picker ----------
    PanelBase {
        id: picker
        objectName: "sketchPlanePicker"
        visible: SketchTool.placing
        anchors.left: parent.left
        anchors.verticalCenter: parent.verticalCenter
        width: Math.max(pickerColumn.implicitWidth, Theme.controlHeight * 7) + 2 * Theme.spacingM
        height: pickerColumn.implicitHeight + 2 * Theme.spacingM

        Column {
            id: pickerColumn
            anchors.fill: parent
            anchors.margins: Theme.spacingM
            spacing: Theme.spacingXs

            Label {
                font: Theme.strongFont
                text: qsTr("New sketch")
            }
            Label {
                width: parent.width
                secondary: true
                wrapMode: Text.Wrap
                elide: Text.ElideNone
                text: qsTr("Pick a plane, or select a planar face in the view.")
            }
            Repeater {
                model: SketchTool.placing ? SketchTool.planes : []
                delegate: Button {
                    required property var modelData
                    objectName: "sketchPlane." + modelData.key
                    width: pickerColumn.width
                    text: modelData.title
                    onClicked: SketchTool.placeOn(modelData.key, offsetField.text)
                }
            }
            Row {
                spacing: Theme.spacingS
                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    secondary: true
                    text: qsTr("Offset")
                }
                TextField {
                    id: offsetField
                    objectName: "sketchPlaneOffset"
                    width: pickerColumn.width - x
                    placeholderText: "0 " + Units.unitLabel
                    Accessible.name: qsTr("Offset of the sketch plane (makes a datum plane)")
                }
            }
            Button {
                objectName: "sketchPlaneCancel"
                width: pickerColumn.width
                text: qsTr("Cancel")
                onClicked: SketchTool.cancelPlacing()
            }
        }
    }

    // ---------- the toolbar ----------
    PanelBase {
        id: toolbar
        objectName: "sketchToolbar"
        visible: SketchTool.active
        anchors.left: parent.left
        anchors.verticalCenter: parent.verticalCenter
        width: toolColumn.implicitWidth + 2 * Theme.spacingXs
        height: Math.min(parent.height, toolColumn.implicitHeight + 2 * Theme.spacingXs)
        clip: true

        // A second column when the tools do not fit the view's height (a short window, the UI scaled up).
        Grid {
            id: toolColumn
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.top: parent.top
            anchors.topMargin: Theme.spacingXs
            flow: Grid.TopToBottom
            rowSpacing: Theme.spacingXs / 2
            columnSpacing: Theme.spacingXs / 2
            rows: Math.max(4, Math.floor((toolbar.parent.height - 2 * Theme.spacingXs + rowSpacing)
                                         / (Theme.controlHeight + rowSpacing)))

            Repeater {
                model: [
                    { name: "select", icon: "select", title: qsTr("Select and drag") },
                    { name: "point", icon: "point", title: qsTr("Point") },
                    { name: "line", icon: "line", title: qsTr("Line") },
                    { name: "rectangle", icon: "rectangle", title: qsTr("Rectangle") },
                    { name: "circle", icon: "circle", title: qsTr("Circle") },
                    { name: "arc3", icon: "arc3", title: qsTr("Arc through three points") },
                    { name: "arcCenter", icon: "arcCenter", title: qsTr("Arc from centre, start and end") },
                    { name: "arcTangent", icon: "arcTangent", title: qsTr("Tangent arc") },
                    { name: "slot", icon: "slot", title: qsTr("Slot") },
                    { name: "slotCenter", icon: "slotCenter", title: qsTr("Centre-point slot") },
                    { name: "slotArc", icon: "slotArc", title: qsTr("Arc slot") },
                    { name: "spline", icon: "spline", title: qsTr("Spline") },
                    { name: "trim", icon: "trim", title: qsTr("Trim") },
                    { name: "extend", icon: "extend", title: qsTr("Extend") },
                    { name: "offset", icon: "offset", title: qsTr("Offset") },
                    { name: "fillet", icon: "fillet", title: qsTr("Fillet corner") },
                    { name: "chamfer", icon: "sketchChamfer", title: qsTr("Chamfer corner") },
                    // Feature gap A3: the polygon is a drawing tool; the others open their options panel.
                    { name: "polygon", icon: "polygon", title: qsTr("Polygon") },
                    { name: "text", icon: "text", title: qsTr("Text") },
                    { name: "ellipse", icon: "ellipse", title: qsTr("Ellipse") },
                    { name: "mirror", icon: "mirror", title: qsTr("Mirror the selection") },
                    { name: "linearPattern", icon: "linearPattern", title: qsTr("Linear pattern of the selection") },
                    { name: "circularPattern", icon: "circularPattern", title: qsTr("Circular pattern of the selection") },
                    { name: "project", icon: "project", title: qsTr("Project model edges, faces or vertices") }
                ]
                delegate: ToolButton {
                    required property var modelData
                    objectName: "sketchTool." + modelData.name
                    iconName: modelData.icon
                    checked: (SketchTool.tool === modelData.name && SketchTool.operation === ""
                              && !(modelData.name === "select" && SketchConstraints.dimensionTool)) // T-093
                             || SketchTool.operation === modelData.name
                    toolTipText: modelData.title + root.shortcut("sketch.tool." + modelData.name, hovered)
                    Accessible.checkable: true
                    Accessible.checked: checked
                    onClicked: Commands.trigger("sketch.tool." + modelData.name)
                }
            }
            Rectangle {
                width: Theme.controlHeight
                height: Theme.borderWidth
                color: Theme.panelBorder
            }
            ToolButton {
                objectName: "sketchTool.construction"
                iconName: "construction"
                checked: SketchTool.construction
                toolTipText: qsTr("Construction geometry: the selection, or what is drawn next")
                             + root.shortcut("sketch.tool.construction", hovered)
                Accessible.checkable: true
                Accessible.checked: checked
                onClicked: Commands.trigger("sketch.tool.construction")
            }
            ToolButton {
                objectName: "sketchFinish"
                iconName: "finish"
                toolTipText: qsTr("Finish the sketch") + root.shortcut("sketch.mode.finish", hovered)
                onClicked: Commands.trigger("sketch.mode.finish")
            }
        }
    }

    // ---------- status ----------
    PanelBase {
        id: status
        objectName: "sketchStatus"
        visible: SketchTool.active
        // Top centre: where the selection filter is outside the sketch (it is hidden while sketching); clear of the
        // tool column, which reaches the top when the UI is scaled up.
        readonly property real leftClear: toolbar.visible ? toolbar.x + toolbar.width + Theme.panelGap : Theme.spacingL
        anchors.top: parent.top
        x: Math.max(leftClear, (parent.width - width) / 2)
        width: Math.min(parent.width - leftClear - Theme.spacingL, statusRow.implicitWidth + 2 * Theme.spacingM)
        height: statusRow.implicitHeight + 2 * Theme.spacingS

        Row {
            id: statusRow
            anchors.left: parent.left
            anchors.leftMargin: Theme.spacingM
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.spacingM

            Column {
                id: statusColumn
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.spacingXs / 2

                Row {
                    spacing: Theme.spacingS
                    Rectangle {
                        width: Theme.spacingS
                        height: width
                        radius: width / 2
                        anchors.verticalCenter: parent.verticalCenter
                        color: SketchTool.status === "full" ? Theme.sketchConstrained
                               : SketchTool.status === "over" || SketchTool.status === "conflict"
                                 || SketchTool.status === "failed" ? Theme.sketchConflict
                               : Theme.sketchGeometry
                    }
                    Label {
                        font: Theme.strongFont
                        text: SketchTool.sketchName
                    }
                    Label {
                        objectName: "sketchStatusText"
                        secondary: true
                        text: SketchTool.statusText
                    }
                }
                Label {
                    objectName: "sketchHint"
                    secondary: true
                    font: Theme.smallFont
                    text: SketchTool.hint
                }
            }
            // The grid and Snap to Grid: view settings of the sketch, beside its status (the tool column is full at
            // 200 % scaling).
            Row {
                objectName: "sketchGridToggles"
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.spacingXs / 2

                ToolButton {
                    objectName: "sketchTool.grid"
                    iconName: "grid"
                    checked: AppSettings.values["view.sketchGrid"] === true
                    toolTipText: qsTr("Sketch grid in the background") + root.shortcut("view.toggleSketchGrid", hovered)
                    Accessible.name: qsTr("Sketch grid")
                    Accessible.checkable: true
                    Accessible.checked: checked
                    onClicked: Commands.trigger("view.toggleSketchGrid")
                }
                ToolButton {
                    objectName: "sketchTool.gridSnap"
                    iconName: "gridSnap"
                    checked: AppSettings.values["view.sketchGridSnap"] === true
                    toolTipText: qsTr("Snap to the grid's crossings (hold Alt not to snap)")
                                 + root.shortcut("view.toggleSketchGridSnap", hovered)
                    Accessible.name: qsTr("Snap to grid")
                    Accessible.checkable: true
                    Accessible.checked: checked
                    onClicked: Commands.trigger("view.toggleSketchGridSnap")
                }
            }
        }
    }
    // ---------- mirror, patterns and the polygon's options (feature gap A3) ----------
    PanelBase {
        id: operationPanel
        objectName: "sketchOperationPanel"
        readonly property string op: SketchTool.operation
        readonly property bool polygon: op === "" && SketchTool.tool === "polygon"
        readonly property bool textTool: op === "" && SketchTool.tool === "text"
        visible: SketchTool.active && (op !== "" || polygon || textTool)
        x: toolbar.x + toolbar.width + Theme.panelGap
        anchors.bottom: parent.bottom
        // Above the constraint toolbar along the bottom.
        anchors.bottomMargin: constraintsPanel.toolbarHeight + Theme.panelGap
        // As wide as it needs, but within the view (a large scale): the hints wrap and the rows flow.
        width: Math.max(Theme.controlHeight * 4, Math.min(Theme.controlHeight * 12, parent.width - x - Theme.spacingL))
        height: operationColumn.implicitHeight + 2 * Theme.spacingM

        function apply() {
            if (operationPanel.textTool) {
                operationError.text = SketchTool.applyText()
                return
            }
            const why = SketchTool.applyOperation({
                axis: ["x", "y", "line"][axisChoice.currentIndex],
                direction: ["x", "y", "line"][directionChoice.currentIndex],
                center: ["origin", "point"][centerChoice.currentIndex],
                count: Number(countField.text),
                spacing: spacingField.text,
                angle: Number(angleField.text)
            })
            operationError.text = why
        }
        onOpChanged: operationError.text = ""

        Column {
            id: operationColumn
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.margins: Theme.spacingM
            width: operationPanel.width - 2 * Theme.spacingM
            spacing: Theme.spacingS

            Label {
                width: parent.width
                wrapMode: Text.WordWrap
                elide: Text.ElideNone
                font: Theme.strongFont
                text: operationPanel.polygon ? qsTr("Polygon")
                      : operationPanel.textTool ? qsTr("Text")
                      : operationPanel.op === "mirror" ? qsTr("Mirror")
                      : operationPanel.op === "linearPattern" ? qsTr("Linear pattern")
                      : operationPanel.op === "project" ? qsTr("Project model geometry")
                      : qsTr("Circular pattern")
            }
            Label {
                width: parent.width
                wrapMode: Text.WordWrap
                elide: Text.ElideNone
                secondary: true
                font: Theme.smallFont
                visible: !operationPanel.polygon
                text: operationPanel.textTool
                      ? (SketchTool.textPlaced
                         ? qsTr("Apply writes the text where you clicked, as fixed lines and curves (not editable text)")
                         : qsTr("Click in the sketch where the text starts, then Apply"))
                      : operationPanel.op === "mirror"
                      ? qsTr("Select what to mirror (and the construction line to mirror about), then Apply")
                      : operationPanel.op === "linearPattern"
                        ? qsTr("Select what to copy (and a construction line for the direction), then Apply")
                        : operationPanel.op === "project"
                        ? qsTr("Alt+click model edges, faces or vertices in the view, then Apply. The projected "
                               + "geometry follows the model")
                        : qsTr("Select what to copy (and a construction point as the centre), then Apply")
            }
            // Polygon
            Flow {
                width: parent.width
                visible: operationPanel.polygon
                spacing: Theme.spacingS
                Label { height: Theme.controlHeight; verticalAlignment: Text.AlignVCenter; text: qsTr("Sides") }
                TextField {
                    objectName: "sketchPolygonSides"
                    width: Theme.controlHeight * 2
                    text: String(SketchTool.polygonSides)
                    Accessible.name: qsTr("Number of sides")
                    onEditingFinished: SketchTool.polygonSides = Math.max(3, Math.min(64, Number(text) || 6))
                }
                ComboBox {
                    width: Math.min(implicitWidth, operationColumn.width)
                    objectName: "sketchPolygonKind"
                    model: [qsTr("Inscribed (to a corner)"), qsTr("Circumscribed (to a side)")]
                    currentIndex: SketchTool.polygonInscribed ? 0 : 1
                    Accessible.name: qsTr("Inscribed or circumscribed")
                    onActivated: index => SketchTool.polygonInscribed = index === 0
                }
            }
            // Text
            Flow {
                width: parent.width
                visible: operationPanel.textTool
                spacing: Theme.spacingS
                TextField {
                    objectName: "sketchTextString"
                    width: operationColumn.width
                    text: SketchTool.textString
                    Accessible.name: qsTr("Text")
                    onTextEdited: SketchTool.textString = text
                    onAccepted: operationPanel.apply()
                }
                ComboBox {
                    id: fontChoice
                    objectName: "sketchTextFont"
                    width: Math.min(implicitWidth, operationColumn.width)
                    // Read when the panel first shows (the system's fonts), not at start-up.
                    model: operationPanel.textTool ? Qt.fontFamilies() : []
                    currentIndex: model.length !== undefined ? model.indexOf(SketchTool.textFamily) : -1
                    Accessible.name: qsTr("Font")
                    onActivated: index => SketchTool.textFamily = textAt(index)
                }
                Label { height: Theme.controlHeight; verticalAlignment: Text.AlignVCenter; text: qsTr("Height") }
                TextField {
                    objectName: "sketchTextHeight"
                    width: Theme.controlHeight * 3
                    text: SketchTool.textHeight
                    Accessible.name: qsTr("Height of the capital letters")
                    onEditingFinished: SketchTool.textHeight = text
                    onAccepted: operationPanel.apply()
                }
            }
            // Mirror
            Flow {
                width: parent.width
                visible: operationPanel.op === "mirror"
                spacing: Theme.spacingS
                Label { height: Theme.controlHeight; verticalAlignment: Text.AlignVCenter; text: qsTr("About") }
                ComboBox {
                    width: Math.min(implicitWidth, operationColumn.width)
                    id: axisChoice
                    objectName: "sketchMirrorAxis"
                    currentIndex: 1
                    model: [qsTr("X axis"), qsTr("Y axis"), qsTr("Selected construction line")]
                    Accessible.name: qsTr("Mirror about")
                }
            }
            // Patterns
            Flow {
                width: parent.width
                visible: operationPanel.op === "linearPattern" || operationPanel.op === "circularPattern"
                spacing: Theme.spacingS
                Label { height: Theme.controlHeight; verticalAlignment: Text.AlignVCenter; text: qsTr("Count") }
                TextField {
                    id: countField
                    objectName: "sketchPatternCount"
                    width: Theme.controlHeight * 2
                    text: "4"
                    Accessible.name: qsTr("Number of instances, the selection included")
                }
            }
            Flow {
                width: parent.width
                visible: operationPanel.op === "linearPattern"
                spacing: Theme.spacingS
                Label { height: Theme.controlHeight; verticalAlignment: Text.AlignVCenter; text: qsTr("Spacing") }
                TextField {
                    id: spacingField
                    objectName: "sketchPatternSpacing"
                    width: Theme.controlHeight * 4
                    text: Units.system === "inch" ? "0.5 in" : "10 mm"
                    Accessible.name: qsTr("Spacing between instances")
                }
                ComboBox {
                    width: Math.min(implicitWidth, operationColumn.width)
                    id: directionChoice
                    objectName: "sketchPatternDirection"
                    model: [qsTr("Along X"), qsTr("Along Y"), qsTr("Along the selected construction line")]
                    Accessible.name: qsTr("Direction")
                }
            }
            Flow {
                width: parent.width
                visible: operationPanel.op === "circularPattern"
                spacing: Theme.spacingS
                Label { height: Theme.controlHeight; verticalAlignment: Text.AlignVCenter; text: qsTr("Angle") }
                TextField {
                    id: angleField
                    objectName: "sketchPatternAngle"
                    width: Theme.controlHeight * 3
                    text: "360"
                    Accessible.name: qsTr("Total angle in degrees (360: all the way round)")
                }
                ComboBox {
                    width: Math.min(implicitWidth, operationColumn.width)
                    id: centerChoice
                    objectName: "sketchPatternCenter"
                    model: [qsTr("About the origin"), qsTr("About the selected construction point")]
                    Accessible.name: qsTr("Centre")
                }
            }
            Label {
                id: operationError
                objectName: "sketchOperationError"
                visible: text !== ""
                color: Theme.sketchConflict
                wrapMode: Text.WordWrap
                width: parent.width
            }
            Flow {
                width: parent.width
                visible: !operationPanel.polygon
                spacing: Theme.spacingS
                Button {
                    objectName: "sketchOperationApply"
                    text: qsTr("Apply")
                    onClicked: operationPanel.apply()
                }
                Button {
                    objectName: "sketchOperationCancel"
                    text: qsTr("Cancel")
                    onClicked: operationPanel.textTool ? Commands.trigger("sketch.tool.select") : SketchTool.cancelOperation()
                }
            }
        }
    }

    // T-093: the constraint toolbar and the list of conflicting constraints (ConstraintsPanel.qml).
    ConstraintsPanel {
        id: constraintsPanel
        anchors.fill: parent
        leftReserve: toolbar.visible ? toolbar.width + Theme.panelGap : 0 // T-103: clear of the sketch tools
    }
}
