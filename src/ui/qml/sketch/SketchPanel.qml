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
        width: modelColumn.implicitWidth + 2 * Theme.spacingXs
        height: modelColumn.implicitHeight + 2 * Theme.spacingXs

        Column {
            id: modelColumn
            anchors.centerIn: parent
            spacing: Theme.spacingXs / 2
            ToolButton {
                objectName: "newSketchButton"
                iconName: "sketch"
                enabled: !Session.readOnly
                toolTipText: qsTr("New sketch") + root.shortcut("sketch.mode.new", hovered)
                onClicked: Commands.trigger("sketch.mode.new")
            }
            ModelToolButtons {} // T-098: the feature tools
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
                    { name: "spline", icon: "spline", title: qsTr("Spline") },
                    { name: "trim", icon: "trim", title: qsTr("Trim") },
                    { name: "extend", icon: "extend", title: qsTr("Extend") },
                    { name: "offset", icon: "offset", title: qsTr("Offset") },
                    { name: "fillet", icon: "fillet", title: qsTr("Fillet corner") },
                    // Feature gap A3: the polygon is a drawing tool; the others open their options panel.
                    { name: "polygon", icon: "polygon", title: qsTr("Polygon") },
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
        visible: SketchTool.active && (op !== "" || polygon)
        x: toolbar.x + toolbar.width + Theme.panelGap
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Theme.spacingL
        width: operationColumn.implicitWidth + 2 * Theme.spacingM
        height: operationColumn.implicitHeight + 2 * Theme.spacingM

        function apply() {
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
            spacing: Theme.spacingS

            Label {
                font: Theme.strongFont
                text: operationPanel.polygon ? qsTr("Polygon")
                      : operationPanel.op === "mirror" ? qsTr("Mirror")
                      : operationPanel.op === "linearPattern" ? qsTr("Linear pattern")
                      : operationPanel.op === "project" ? qsTr("Project model geometry")
                      : qsTr("Circular pattern")
            }
            Label {
                secondary: true
                font: Theme.smallFont
                visible: !operationPanel.polygon
                text: operationPanel.op === "mirror"
                      ? qsTr("Select what to mirror (and the construction line to mirror about), then Apply")
                      : operationPanel.op === "linearPattern"
                        ? qsTr("Select what to copy (and a construction line for the direction), then Apply")
                        : operationPanel.op === "project"
                        ? qsTr("Alt+click model edges, faces or vertices in the view, then Apply. The projected "
                               + "geometry follows the model")
                        : qsTr("Select what to copy (and a construction point as the centre), then Apply")
            }
            // Polygon
            Row {
                visible: operationPanel.polygon
                spacing: Theme.spacingS
                Label { anchors.verticalCenter: parent.verticalCenter; text: qsTr("Sides") }
                TextField {
                    objectName: "sketchPolygonSides"
                    width: Theme.controlHeight * 2
                    text: String(SketchTool.polygonSides)
                    Accessible.name: qsTr("Number of sides")
                    onEditingFinished: SketchTool.polygonSides = Math.max(3, Math.min(64, Number(text) || 6))
                }
                ComboBox {
                    objectName: "sketchPolygonKind"
                    model: [qsTr("Inscribed (to a corner)"), qsTr("Circumscribed (to a side)")]
                    currentIndex: SketchTool.polygonInscribed ? 0 : 1
                    Accessible.name: qsTr("Inscribed or circumscribed")
                    onActivated: index => SketchTool.polygonInscribed = index === 0
                }
            }
            // Mirror
            Row {
                visible: operationPanel.op === "mirror"
                spacing: Theme.spacingS
                Label { anchors.verticalCenter: parent.verticalCenter; text: qsTr("About") }
                ComboBox {
                    id: axisChoice
                    objectName: "sketchMirrorAxis"
                    currentIndex: 1
                    model: [qsTr("X axis"), qsTr("Y axis"), qsTr("Selected construction line")]
                    Accessible.name: qsTr("Mirror about")
                }
            }
            // Patterns
            Row {
                visible: operationPanel.op === "linearPattern" || operationPanel.op === "circularPattern"
                spacing: Theme.spacingS
                Label { anchors.verticalCenter: parent.verticalCenter; text: qsTr("Count") }
                TextField {
                    id: countField
                    objectName: "sketchPatternCount"
                    width: Theme.controlHeight * 2
                    text: "4"
                    Accessible.name: qsTr("Number of instances, the selection included")
                }
            }
            Row {
                visible: operationPanel.op === "linearPattern"
                spacing: Theme.spacingS
                Label { anchors.verticalCenter: parent.verticalCenter; text: qsTr("Spacing") }
                TextField {
                    id: spacingField
                    objectName: "sketchPatternSpacing"
                    width: Theme.controlHeight * 4
                    text: Units.system === "inch" ? "0.5 in" : "10 mm"
                    Accessible.name: qsTr("Spacing between instances")
                }
                ComboBox {
                    id: directionChoice
                    objectName: "sketchPatternDirection"
                    model: [qsTr("Along X"), qsTr("Along Y"), qsTr("Along the selected construction line")]
                    Accessible.name: qsTr("Direction")
                }
            }
            Row {
                visible: operationPanel.op === "circularPattern"
                spacing: Theme.spacingS
                Label { anchors.verticalCenter: parent.verticalCenter; text: qsTr("Angle") }
                TextField {
                    id: angleField
                    objectName: "sketchPatternAngle"
                    width: Theme.controlHeight * 3
                    text: "360"
                    Accessible.name: qsTr("Total angle in degrees (360: all the way round)")
                }
                ComboBox {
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
                width: Math.min(implicitWidth, Theme.controlHeight * 14)
            }
            Row {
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
                    onClicked: SketchTool.cancelOperation()
                }
            }
        }
    }

    // T-093: the constraint toolbar and the list of conflicting constraints (ConstraintsPanel.qml).
    ConstraintsPanel {
        anchors.fill: parent
        leftReserve: toolbar.visible ? toolbar.width + Theme.panelGap : 0 // T-103: clear of the sketch tools
    }
}
