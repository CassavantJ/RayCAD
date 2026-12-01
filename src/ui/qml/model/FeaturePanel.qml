// The property panel of the open feature tool (task T-098; FeatureTool, model/feature_tools.h) in the shell's
// viewportArea, to the right of the model tools column. One panel for every tool: the rows of the open tool's type
// are shown. Numeric fields take numbers in the display unit, numbers with units, expressions and parameter names;
// each change rebuilds the preview, and the document's message about the values shows below OK and Cancel, the field
// it names marked as invalid. OK (Enter) adds or edits the feature as one undo step; Cancel (Esc) leaves the document
// as it was.
// After a sketch is finished the panel offers Extrude for it.
import QtQuick
import RayCad.Ui

Item {
    id: root
    objectName: "featurePanelHost"

    // The left edge of the panel (the model tools column is left of it) and its top (below the selection filter,
    // which the shell shows over the view while there are bodies and no sketch is open).
    property real leftInset: Theme.controlHeight + 2 * Theme.spacingXs + Theme.panelGap
    // T-103: room the shell keeps above it (the section panel, when open there).
    property real extraTop: 0
    property real topInset: (Scene.bodyCount > 0 && !SketchTool.active
                             ? Theme.controlHeight + 2 * Theme.spacingXs + Theme.panelGap : 0) + extraTop
    // How far right it (or the Extrude offer) reaches over the view (the shell keeps the view cube clear of it).
    readonly property real coverLeft: Math.max(panel.visible ? panel.x + panel.width + Theme.panelGap : 0,
                                               offer.visible ? offer.x + offer.width + Theme.panelGap : 0)

    readonly property string type: FeatureTool.type
    readonly property var values: FeatureTool.values
    readonly property bool sweep: type === "extrude" || type === "revolve"
    readonly property bool blend: type === "fillet" || type === "chamfer"
    // Feature gap 7: mirror and the patterns copy features or a body; what the view picks for the gap 7 tools.
    readonly property bool copy: type === "mirror" || type === "linear_pattern" || type === "circular_pattern"
    readonly property bool picksView: ((type === "mirror" || type === "split_body") && values["plane"] === "face")
                                      || (type === "linear_pattern" && values["direction"] === "edge")
                                      || (type === "circular_pattern" && values["axis"] === "pick")
                                      || type === "shell" || type === "draft"
                                      || (type === "datum_plane" && values["mode"] !== undefined
                                          && values["mode"] !== "offset")
                                      || (type === "datum_axis" && values["mode"] !== "planes")
                                      || (type === "datum_point" && values["mode"] !== "xyz")
    // Feature gap B9: the axis choices with the datum axes.
    function axisChoices(withPick, pickText) {
        const out = [
            { value: "x", text: qsTr("X axis") },
            { value: "y", text: qsTr("Y axis") },
            { value: "z", text: qsTr("Z axis") }
        ]
        for (const a of FeatureTool.datumAxes)
            out.push({ value: a.key, text: a.title })
        if (withPick !== "")
            out.push({ value: withPick, text: pickText })
        return out
    }
    readonly property real labelWidth: Theme.controlHeight * 3.4
    readonly property real fieldWidth: Theme.controlHeight * 5.5

    // ---------- rows ----------
    // The field the message names is marked here; the message itself shows below OK and Cancel (featureMessage): it
    // comes and goes as the values are typed (a half-typed "2" can be a radius too large), and a line that appeared
    // here would move everything below it, OK too, under the pointer.
    component FieldRow: Row {
        id: fieldRow
        property string key
        property string label
        property string placeholder: ""
        readonly property bool erroneous: FeatureTool.messageField === key && FeatureTool.message !== ""
        objectName: "featureField." + key
        spacing: Theme.spacingS
        Label {
            width: root.labelWidth
            anchors.verticalCenter: parent.verticalCenter
            secondary: true
            // A long name ("Second direction") goes on to a second line rather than being cut.
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            text: fieldRow.label
        }
        TextField {
            id: field
            objectName: "featureInput." + fieldRow.key
            width: root.fieldWidth
            text: root.values[fieldRow.key] !== undefined ? String(root.values[fieldRow.key]) : ""
            placeholderText: fieldRow.placeholder
            invalid: fieldRow.erroneous
            Accessible.name: fieldRow.label
            Accessible.description: fieldRow.erroneous ? FeatureTool.message : ""
            onTextEdited: FeatureTool.setValue(fieldRow.key, text)
            Keys.onReturnPressed: FeatureTool.commit()
            Keys.onEnterPressed: FeatureTool.commit()
            Keys.onEscapePressed: FeatureTool.cancel()
        }
    }

    component ChoiceRow: Row {
        id: choiceRow
        property string key
        property string label
        property var choices: [] // [{value, text}]
        readonly property var current: root.values[key]
        objectName: "featureChoice." + key
        spacing: Theme.spacingS
        function sync() {
            const i = combo.indexOfValue(current)
            if (i !== combo.currentIndex)
                combo.currentIndex = i
        }
        onCurrentChanged: sync()
        onChoicesChanged: Qt.callLater(sync)
        Label {
            width: root.labelWidth
            anchors.verticalCenter: parent.verticalCenter
            secondary: true
            // A long name ("Second direction") goes on to a second line rather than being cut.
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            text: choiceRow.label
        }
        ComboBox {
            id: combo
            objectName: "featureCombo." + choiceRow.key
            width: root.fieldWidth
            model: choiceRow.choices
            textRole: "text"
            valueRole: "value"
            Accessible.name: choiceRow.label
            Component.onCompleted: choiceRow.sync()
            onActivated: FeatureTool.setValue(choiceRow.key, currentValue)
        }
    }

    component SwitchRow: CheckBox {
        property string key
        property string toolTipText: ""
        HoverToolTip {
            text: parent.toolTipText
        }
        objectName: "featureCheck." + key
        x: root.labelWidth + Theme.spacingS - Theme.spacingXs
        checked: root.values[key] === true
        onToggled: FeatureTool.setValue(key, checked)
    }

    component PickRow: Column {
        id: pickRow
        objectName: "featurePicks"
        spacing: Theme.spacingXs / 2
        Row {
            spacing: Theme.spacingS
            Label {
                width: root.labelWidth
                anchors.verticalCenter: parent.verticalCenter
                secondary: true
                text: root.sweep ? qsTr("Regions") : root.type === "hole" ? qsTr("Points")
                      : root.type === "datum_plane" && root.values["mode"] === "three_points" ? qsTr("Points")
                      : root.type === "datum_plane" && root.values["mode"] !== "offset" ? qsTr("Picks")
                      : root.type === "datum_axis" ? (root.values["mode"] === "points" ? qsTr("Points")
                                                      : root.values["mode"] === "edge" ? qsTr("Edge") : qsTr("Face"))
                      : root.type === "datum_point" ? (root.values["mode"] === "vertex" ? qsTr("Vertex") : qsTr("Edge"))
                      : root.type === "datum_plane" || root.type === "mirror" || root.type === "split_body" ? qsTr("Face")
                      : root.type === "shell" || root.type === "draft" ? qsTr("Faces")
                      : root.type === "linear_pattern" ? qsTr("Edge")
                      : root.type === "circular_pattern" ? qsTr("Axis") : qsTr("Edges")
            }
            Label {
                objectName: "featurePickText"
                width: root.fieldWidth - clearPicks.width - Theme.spacingXs
                anchors.verticalCenter: parent.verticalCenter
                text: FeatureTool.pickText
            }
            ToolButton {
                id: clearPicks
                objectName: "featurePickClear"
                visible: root.type !== "datum_plane"
                width: visible ? implicitWidth : 0
                compact: true
                iconName: "close"
                enabled: FeatureTool.pickCount > 0
                toolTipText: qsTr("Clear what is picked")
                onClicked: FeatureTool.clearPicks()
            }
        }
        Label {
            x: root.labelWidth + Theme.spacingS
            width: root.fieldWidth
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            secondary: true
            font: Theme.smallFont
            text: FeatureTool.pickHint
        }
    }

    function sketchChoices() {
        const out = []
        for (const s of FeatureTool.sketches)
            out.push({ value: s.id, text: s.name })
        return out
    }
    function bodyChoices() {
        const out = []
        for (const b of FeatureTool.bodies)
            out.push({ value: b.id, text: b.name })
        return out
    }
    function listChoices(list, valueKey, textKey) {
        const out = []
        for (const x of list)
            out.push({ value: x[valueKey], text: x[textKey] })
        return out
    }

    // ---------- the panel ----------
    PanelBase {
        id: panel
        objectName: "featurePanel"
        visible: FeatureTool.active
        x: root.leftInset
        y: root.topInset
        width: column.implicitWidth + 2 * Theme.spacingM
        height: Math.min(root.height - root.topInset, column.implicitHeight + 2 * Theme.spacingM)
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

                Row {
                    spacing: Theme.spacingS
                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        name: root.type === "datum_plane" ? "datum" : root.type === "fillet" ? "fillet3d"
                              : root.type === "linear_pattern" ? "linearPattern"
                              : root.type === "circular_pattern" ? "circularPattern"
                              : root.type === "split_body" ? "splitBody"
                              : root.type === "datum_axis" ? "datumAxis"
                              : root.type === "datum_point" ? "datumPoint" : root.type
                        color: Theme.accentText
                    }
                    Label {
                        objectName: "featurePanelTitle"
                        anchors.verticalCenter: parent.verticalCenter
                        font: Theme.strongFont
                        text: FeatureTool.title
                    }
                }

                // Sketch and picks.
                ChoiceRow {
                    visible: root.sweep || root.type === "hole" || root.type === "rib" || root.type === "sweep"
                             || root.type === "loft"
                    key: "sketch"
                    label: qsTr("Sketch")
                    choices: FeatureTool.active ? root.sketchChoices() : []
                }
                PickRow {
                    visible: FeatureTool.active
                             && (root.sweep || root.blend || root.type === "hole" || root.picksView
                                 || root.type === "rib"
                                 || (root.type === "sweep" && root.values["pathMode"] === "edges")
                                 || (root.type === "datum_plane" && root.values["base"] === "face"))
                }

                // Rib, sweep and loft.
                ChoiceRow {
                    visible: root.type === "sweep"
                    key: "pathMode"
                    label: qsTr("Path")
                    choices: [
                        { value: "sketch", text: qsTr("A sketch") },
                        { value: "edges", text: qsTr("Model edges") }
                    ]
                }
                ChoiceRow {
                    visible: root.type === "sweep" && root.values["pathMode"] !== "edges"
                    key: "pathSketch"
                    label: qsTr("Path sketch")
                    choices: root.type === "sweep" ? root.sketchChoices() : []
                }
                FieldRow {
                    visible: root.type === "sweep"
                    key: "twist"
                    label: qsTr("Twist")
                    placeholder: qsTr("none")
                }
                ChoiceRow {
                    visible: root.type === "sweep"
                    key: "guideSketch"
                    label: qsTr("Guide sketch")
                    choices: root.type === "sweep" ? [{ value: "", text: qsTr("None") }].concat(root.sketchChoices()) : []
                }
                ChoiceRow {
                    visible: root.type === "loft"
                    key: "sketch2"
                    label: qsTr("Section 2")
                    choices: root.type === "loft" ? root.sketchChoices() : []
                }
                // More sections: each row shows once the one before it is chosen.
                Repeater {
                    model: root.type === "loft" ? [3, 4, 5, 6] : []
                    delegate: ChoiceRow {
                        required property int modelData
                        visible: (root.values["sketch" + (modelData - 1)] || "") !== ""
                        key: "sketch" + modelData
                        label: qsTr("Section %1").arg(modelData)
                        choices: [{ value: "", text: qsTr("None") }].concat(root.sketchChoices())
                    }
                }
                SwitchRow {
                    visible: root.type === "loft"
                    key: "ruled"
                    text: qsTr("Straight between sections")
                }
                FieldRow {
                    visible: root.type === "rib"
                    key: "thickness"
                    label: qsTr("Thickness")
                }
                ChoiceRow {
                    visible: root.type === "rib"
                    key: "direction"
                    label: qsTr("Grows")
                    choices: [
                        { value: "parallel", text: qsTr("In the sketch plane") },
                        { value: "normal", text: qsTr("Square to the sketch") }
                    ]
                }
                ChoiceRow {
                    visible: root.type === "rib"
                    key: "sides"
                    label: qsTr("Sides")
                    choices: [
                        { value: "both", text: qsTr("Both sides of the sketch") },
                        { value: "first", text: qsTr("First side") },
                        { value: "second", text: qsTr("Second side") }
                    ]
                }
                SwitchRow {
                    visible: root.type === "rib"
                    key: "flip"
                    text: qsTr("Grow the other way")
                }

                // Extrude and revolve.
                ChoiceRow {
                    visible: root.sweep || root.type === "sweep" || root.type === "loft"
                    key: "operation"
                    label: qsTr("Operation")
                    choices: [
                        { value: "new", text: qsTr("New body") },
                        { value: "join", text: qsTr("Join") },
                        { value: "cut", text: qsTr("Cut") },
                        { value: "intersect", text: qsTr("Intersect") }
                    ]
                }
                ChoiceRow {
                    visible: ((root.sweep || root.type === "sweep" || root.type === "loft")
                              && root.values["operation"] !== "new") || root.type === "hole"
                             || root.type === "split_body" || root.type === "rib"
                    key: "target"
                    label: qsTr("Body")
                    choices: FeatureTool.active ? root.bodyChoices() : []
                }
                ChoiceRow {
                    visible: root.type === "extrude"
                    key: "extent"
                    label: qsTr("End")
                    choices: [
                        { value: "distance", text: qsTr("Distance") },
                        { value: "through_all", text: qsTr("Through all") },
                        { value: "up_to_face", text: qsTr("Up to face") },
                        { value: "up_to_next", text: qsTr("Up to next") },
                        { value: "up_to_vertex", text: qsTr("Up to vertex") },
                        { value: "offset_from_face", text: qsTr("Offset from face") }
                    ]
                }
                // Feature gap B9: the face or vertex it ends at, picked in the view.
                Row {
                    objectName: "featureEndPick"
                    visible: (root.type === "extrude" || root.type === "revolve") && FeatureTool.endPick !== ""
                    spacing: Theme.spacingS
                    Label {
                        width: root.labelWidth
                        anchors.verticalCenter: parent.verticalCenter
                        secondary: true
                        text: qsTr("Ends at")
                    }
                    Label {
                        width: root.fieldWidth
                        anchors.verticalCenter: parent.verticalCenter
                        wrapMode: Text.Wrap
                        text: FeatureTool.endPick
                        Accessible.name: qsTr("Ends at: %1").arg(FeatureTool.endPick)
                    }
                }
                FieldRow {
                    visible: root.type === "extrude" && root.values["extent"] === "distance"
                    key: "distance"
                    label: qsTr("Distance")
                }
                FieldRow {
                    visible: root.type === "extrude" && root.values["extent"] === "offset_from_face"
                    key: "offset"
                    label: qsTr("Offset")
                }
                FieldRow {
                    visible: root.type === "extrude" && root.values["extent"] === "distance"
                             && root.values["symmetric"] !== true
                    key: "distance2"
                    label: qsTr("Other side")
                    placeholder: qsTr("none")
                }
                ChoiceRow {
                    visible: root.type === "revolve"
                    key: "axis"
                    label: qsTr("Axis")
                    choices: root.type === "revolve" ? root.listChoices(FeatureTool.axes, "key", "title") : []
                }
                ChoiceRow {
                    visible: root.type === "revolve"
                    key: "extent"
                    label: qsTr("End")
                    choices: [
                        { value: "angle", text: qsTr("Angle") },
                        { value: "up_to_face", text: qsTr("Up to face") }
                    ]
                }
                FieldRow {
                    visible: root.type === "revolve" && root.values["extent"] !== "up_to_face"
                    key: "angle"
                    label: qsTr("Angle")
                }
                SwitchRow {
                    visible: root.type === "revolve" && root.values["extent"] !== "up_to_face"
                    key: "symmetric"
                    text: qsTr("Mid-plane")
                    toolTipText: qsTr("Half the angle to each side of the sketch")
                }
                SwitchRow {
                    visible: root.sweep || root.type === "hole"
                    key: "flip"
                    text: qsTr("Reverse direction")
                }
                SwitchRow {
                    readonly property bool through: root.values["extent"] === "through_all"
                    visible: root.type === "extrude"
                             && (root.values["extent"] === "distance" || root.values["extent"] === "through_all")
                    key: "symmetric"
                    text: through ? qsTr("Both sides") : qsTr("Symmetric")
                    toolTipText: through ? qsTr("Through the whole body on both sides of the sketch")
                                         : qsTr("Half the distance to each side of the sketch")
                }
                FieldRow {
                    visible: root.type === "extrude"
                    key: "draft"
                    label: qsTr("Draft")
                    placeholder: "0 deg"
                }

                // Fillet and chamfer.
                ChoiceRow {
                    visible: root.type === "fillet"
                    key: "mode"
                    label: qsTr("Round")
                    choices: [
                        { value: "edges", text: qsTr("Picked edges") },
                        { value: "faces", text: qsTr("Edges between faces") }
                    ]
                }
                FieldRow {
                    visible: root.type === "fillet"
                    key: "radius"
                    label: qsTr("Radius")
                }
                FieldRow {
                    visible: root.type === "fillet"
                    key: "radius2"
                    label: qsTr("End radius")
                    placeholder: qsTr("constant")
                }
                FieldRow {
                    visible: root.type === "chamfer"
                    key: "distance"
                    label: qsTr("Distance")
                }

                // Hole.
                ChoiceRow {
                    visible: root.type === "hole"
                    key: "kind"
                    label: qsTr("Kind")
                    choices: [
                        { value: "simple", text: qsTr("Simple") },
                        { value: "counterbore", text: qsTr("Counterbore") },
                        { value: "countersink", text: qsTr("Countersink") }
                    ]
                }
                SwitchRow {
                    visible: root.type === "hole"
                    key: "tapped"
                    text: qsTr("Tapped (thread)")
                }
                ChoiceRow {
                    visible: root.type === "hole" && root.values["tapped"] === true
                    key: "series"
                    label: qsTr("Thread series")
                    choices: root.type === "hole" ? root.listChoices(FeatureTool.threadSeries, "id", "name") : []
                }
                ChoiceRow {
                    visible: root.type === "hole" && root.values["tapped"] === true
                    key: "size"
                    label: qsTr("Size")
                    choices: {
                        if (root.type !== "hole")
                            return []
                        const out = []
                        for (const z of FeatureTool.threadSizes)
                            out.push({ value: z.designation, text: z.designation + "  (" + qsTr("drill %1").arg(z.tapDrill) + ")" })
                        return out
                    }
                }
                FieldRow {
                    visible: root.type === "hole" && root.values["tapped"] === true
                    key: "threadClass"
                    label: qsTr("Class")
                    placeholder: qsTr("e.g. 6H")
                }
                FieldRow {
                    visible: root.type === "hole" && root.values["tapped"] === true
                    key: "threadDepth"
                    label: qsTr("Thread depth")
                    placeholder: qsTr("the whole hole")
                }
                // Feature gap 10: how a tapered pipe thread is tapped.
                Label {
                    objectName: "featureThreadNote"
                    visible: root.type === "hole" && FeatureTool.threadNote !== ""
                    width: root.labelWidth + Theme.spacingS + root.fieldWidth
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    font: Theme.smallFont
                    color: Theme.warning
                    text: FeatureTool.threadNote
                }
                // Feature gap 10: a clearance hole, counterbore or countersink sized for a screw
                // (resources/standards/screws.json); the sizes below are filled in and stay editable.
                ChoiceRow {
                    visible: root.type === "hole" && root.values["tapped"] !== true
                    key: "screwSeries"
                    label: qsTr("Screw")
                    choices: root.type === "hole" ? root.listChoices(FeatureTool.screwSeries, "id", "name") : []
                }
                ChoiceRow {
                    visible: root.type === "hole" && root.values["tapped"] !== true
                    key: "screwSize"
                    label: qsTr("Screw size")
                    choices: root.type === "hole" ? root.listChoices(FeatureTool.screwSizes, "designation", "text") : []
                }
                ChoiceRow {
                    visible: root.type === "hole" && root.values["tapped"] !== true && root.values["screwSize"] !== ""
                    key: "screwFit"
                    label: qsTr("Fit")
                    choices: [
                        { value: "close", text: qsTr("Close") },
                        { value: "normal", text: qsTr("Normal") },
                        { value: "loose", text: qsTr("Loose") }
                    ]
                }
                FieldRow {
                    visible: root.type === "hole" && root.values["tapped"] !== true
                    key: "diameter"
                    label: qsTr("Diameter")
                }
                FieldRow {
                    visible: root.type === "hole" && root.values["kind"] === "counterbore"
                    key: "cboreDiameter"
                    label: qsTr("C'bore ⌀")
                }
                FieldRow {
                    visible: root.type === "hole" && root.values["kind"] === "counterbore"
                    key: "cboreDepth"
                    label: qsTr("C'bore depth")
                }
                FieldRow {
                    visible: root.type === "hole" && root.values["kind"] === "countersink"
                    key: "csinkDiameter"
                    label: qsTr("C'sink ⌀")
                }
                FieldRow {
                    visible: root.type === "hole" && root.values["kind"] === "countersink"
                    key: "csinkAngle"
                    label: qsTr("C'sink angle")
                }
                ChoiceRow {
                    visible: root.type === "hole"
                    key: "end"
                    label: qsTr("Depth")
                    choices: [
                        { value: "through", text: qsTr("Through") },
                        { value: "blind", text: qsTr("Blind") }
                    ]
                }
                FieldRow {
                    visible: root.type === "hole" && root.values["end"] === "blind"
                    key: "depth"
                    label: qsTr("Hole depth")
                }
                ChoiceRow {
                    visible: root.type === "hole" && root.values["end"] === "blind"
                    key: "bottom"
                    label: qsTr("Bottom")
                    choices: [
                        { value: "angle", text: qsTr("Drill point") },
                        { value: "flat", text: qsTr("Flat") }
                    ]
                }
                FieldRow {
                    visible: root.type === "hole" && root.values["end"] === "blind" && root.values["bottom"] === "angle"
                    key: "tipAngle"
                    label: qsTr("Tip angle")
                }

                // Mirror and patterns (feature gap 7): what is copied.
                ChoiceRow {
                    visible: root.copy
                    key: "mode"
                    label: qsTr("Copy")
                    choices: [
                        { value: "features", text: qsTr("A feature") },
                        { value: "bodies", text: qsTr("The whole body") }
                    ]
                }
                ChoiceRow {
                    visible: root.copy && root.values["mode"] === "features"
                    key: "seed"
                    label: qsTr("Feature")
                    choices: root.copy ? root.listChoices(FeatureTool.seeds, "id", "name") : []
                }
                ChoiceRow {
                    visible: root.copy && root.values["mode"] === "bodies"
                    key: "source"
                    label: qsTr("Body")
                    choices: root.copy ? root.bodyChoices() : []
                }
                ChoiceRow {
                    visible: root.type === "mirror" || root.type === "split_body"
                    key: "plane"
                    label: qsTr("Plane")
                    choices: root.type === "mirror" || root.type === "split_body"
                             ? root.listChoices(FeatureTool.planes, "key", "title") : []
                }
                // Linear pattern.
                ChoiceRow {
                    visible: root.type === "linear_pattern"
                    key: "direction"
                    label: qsTr("Direction")
                    choices: root.type === "linear_pattern" ? root.axisChoices("edge", qsTr("Selected edge")) : []
                }
                ChoiceRow {
                    visible: root.type === "circular_pattern"
                    key: "axis"
                    label: qsTr("Axis")
                    choices: root.type === "circular_pattern" ? root.axisChoices("pick", qsTr("Selected edge or face")) : []
                }
                FieldRow {
                    visible: root.type === "linear_pattern" || root.type === "circular_pattern"
                    key: "count"
                    label: qsTr("Count")
                }
                FieldRow {
                    visible: root.type === "linear_pattern"
                    key: "spacing"
                    label: qsTr("Spacing")
                }
                FieldRow {
                    visible: root.type === "circular_pattern"
                    key: "angle"
                    label: qsTr("Angle")
                }
                SwitchRow {
                    visible: root.type === "linear_pattern" || root.type === "circular_pattern"
                    key: "flip"
                    text: qsTr("Reverse direction")
                }
                ChoiceRow {
                    visible: root.type === "linear_pattern"
                    key: "direction2"
                    label: qsTr("Second direction")
                    choices: [
                        { value: "", text: qsTr("None") },
                        { value: "x", text: qsTr("X axis") },
                        { value: "y", text: qsTr("Y axis") },
                        { value: "z", text: qsTr("Z axis") }
                    ]
                }
                FieldRow {
                    visible: root.type === "linear_pattern" && root.values["direction2"] !== ""
                    key: "count2"
                    label: qsTr("Count 2")
                }
                FieldRow {
                    visible: root.type === "linear_pattern" && root.values["direction2"] !== ""
                    key: "spacing2"
                    label: qsTr("Spacing 2")
                }
                SwitchRow {
                    visible: root.type === "linear_pattern" && root.values["direction2"] !== ""
                    key: "flip2"
                    text: qsTr("Reverse second direction")
                }
                // Draft: the neutral plane is a principal or datum plane (the view picks the faces to draft).
                ChoiceRow {
                    visible: root.type === "draft"
                    key: "neutral"
                    label: qsTr("Neutral plane")
                    choices: root.type === "draft"
                             ? root.listChoices(FeatureTool.planes, "key", "title").filter(c => c.value !== "face") : []
                }
                FieldRow {
                    visible: root.type === "draft"
                    key: "angle"
                    label: qsTr("Angle")
                }
                SwitchRow {
                    visible: root.type === "draft"
                    key: "flip"
                    text: qsTr("Reverse pull direction")
                }

                // Shell.
                FieldRow {
                    visible: root.type === "shell"
                    key: "thickness"
                    label: qsTr("Thickness")
                }
                SwitchRow {
                    visible: root.type === "shell"
                    key: "outward"
                    text: qsTr("Walls outside")
                    toolTipText: qsTr("The walls grow outside the body's surface instead of into it")
                }
                SwitchRow {
                    visible: root.type === "mirror" && root.values["mode"] === "bodies"
                    key: "merge"
                    text: qsTr("Join to the body")
                    toolTipText: qsTr("Off: the mirror image becomes a new body")
                }

                // Datum plane (feature gap B9: its modes).
                ChoiceRow {
                    visible: root.type === "datum_plane"
                    key: "mode"
                    label: qsTr("Plane")
                    choices: [
                        { value: "offset", text: qsTr("Offset from a plane") },
                        { value: "angle", text: qsTr("At an angle about an axis") },
                        { value: "three_points", text: qsTr("Through three points") },
                        { value: "mid_plane", text: qsTr("Between two planes") },
                        { value: "tangent", text: qsTr("Tangent to a cylinder") }
                    ]
                }
                ChoiceRow {
                    visible: root.type === "datum_plane" && root.values["mode"] !== "three_points"
                    key: "base"
                    label: qsTr("Base")
                    choices: root.type === "datum_plane" ? root.listChoices(FeatureTool.planes, "key", "title") : []
                }
                ChoiceRow {
                    visible: root.type === "datum_plane" && root.values["mode"] === "mid_plane"
                    key: "base2"
                    label: qsTr("Second plane")
                    choices: root.type === "datum_plane" ? root.listChoices(FeatureTool.planes, "key", "title") : []
                }
                ChoiceRow {
                    visible: root.type === "datum_plane" && root.values["mode"] === "angle"
                    key: "axis"
                    label: qsTr("Axis")
                    choices: root.type === "datum_plane" ? root.axisChoices("edge", qsTr("Selected edge")) : []
                }
                FieldRow {
                    visible: root.type === "datum_plane" && root.values["mode"] === "angle"
                    key: "angle"
                    label: qsTr("Angle")
                }
                FieldRow {
                    visible: root.type === "datum_plane"
                    key: "offset"
                    label: qsTr("Offset")
                }

                // Datum axis and datum point.
                ChoiceRow {
                    visible: root.type === "datum_axis"
                    key: "mode"
                    label: qsTr("Axis")
                    choices: [
                        { value: "edge", text: qsTr("Along an edge") },
                        { value: "face", text: qsTr("Axis of a cylinder") },
                        { value: "points", text: qsTr("Through two points") },
                        { value: "planes", text: qsTr("Where two planes meet") }
                    ]
                }
                ChoiceRow {
                    visible: root.type === "datum_axis" && root.values["mode"] === "planes"
                    key: "plane1"
                    label: qsTr("First plane")
                    choices: root.type === "datum_axis"
                             ? root.listChoices(FeatureTool.planes, "key", "title").filter(c => c.value !== "face") : []
                }
                ChoiceRow {
                    visible: root.type === "datum_axis" && root.values["mode"] === "planes"
                    key: "plane2"
                    label: qsTr("Second plane")
                    choices: root.type === "datum_axis"
                             ? root.listChoices(FeatureTool.planes, "key", "title").filter(c => c.value !== "face") : []
                }
                SwitchRow {
                    visible: root.type === "datum_axis"
                    key: "flip"
                    text: qsTr("Reverse the axis")
                }
                ChoiceRow {
                    visible: root.type === "datum_point"
                    key: "mode"
                    label: qsTr("Point")
                    choices: [
                        { value: "vertex", text: qsTr("At a vertex") },
                        { value: "xyz", text: qsTr("At coordinates") },
                        { value: "center", text: qsTr("Centre of a round edge") },
                        { value: "midpoint", text: qsTr("Middle of an edge") }
                    ]
                }
                FieldRow {
                    visible: root.type === "datum_point" && root.values["mode"] === "xyz"
                    key: "x"
                    label: qsTr("X")
                }
                FieldRow {
                    visible: root.type === "datum_point" && root.values["mode"] === "xyz"
                    key: "y"
                    label: qsTr("Y")
                }
                FieldRow {
                    visible: root.type === "datum_point" && root.values["mode"] === "xyz"
                    key: "z"
                    label: qsTr("Z")
                }
                SwitchRow {
                    visible: root.type === "datum_plane"
                    key: "flip"
                    text: qsTr("Flip the normal")
                }

                Row {
                    spacing: Theme.spacingS
                    layoutDirection: Qt.RightToLeft
                    width: root.labelWidth + root.fieldWidth + Theme.spacingS
                    Button {
                        objectName: "featureOk"
                        primary: true
                        text: FeatureTool.editing ? qsTr("Apply") : qsTr("OK")
                        enabled: FeatureTool.canCommit
                        toolTipText: qsTr("Add the feature (Enter)")
                        onClicked: FeatureTool.commit()
                    }
                    Button {
                        objectName: "featureCancel"
                        text: qsTr("Cancel")
                        toolTipText: qsTr("Close without changing the document (Esc)")
                        onClicked: FeatureTool.cancel()
                    }
                }
                // Below the buttons, so that OK and Cancel never move while the values are typed or a preview builds
                // (these lines come and go with every change: a click on OK must not land where it was a moment ago):
                // the message about the values (the field it names is marked above), and the preview's state.
                Label {
                    objectName: "featureMessage"
                    visible: FeatureTool.message !== ""
                    width: root.labelWidth + root.fieldWidth + Theme.spacingS
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    color: FeatureTool.previewStatus === "warning" ? Theme.warning
                           : FeatureTool.previewStatus === "failed" || FeatureTool.messageField !== "" ? Theme.error
                           : Theme.textSecondary
                    text: FeatureTool.message
                }
                Label {
                    objectName: "featurePreviewState"
                    secondary: true
                    font: Theme.smallFont
                    text: FeatureTool.previewStatus === "building" ? qsTr("Building the preview…")
                          : FeatureTool.previewStatus === "failed" ? qsTr("The preview shows the last values that built")
                          : ""
                    visible: text !== ""
                }
            }
        }
    }

    // Esc cancels wherever the focus is while no job claims it (Enter commits from the panel's fields).
    Shortcut {
        sequence: "Esc"
        enabled: FeatureTool.active && !Session.jobActive
        onActivated: FeatureTool.cancel()
    }

    // ---------- the offer after a sketch ----------
    PanelBase {
        id: offer
        objectName: "extrudeOffer"
        visible: !FeatureTool.active && FeatureTool.offerSketch.id !== undefined && !SketchTool.active
        x: root.leftInset
        y: root.topInset
        width: offerRow.implicitWidth + 2 * Theme.spacingS
        height: offerRow.implicitHeight + 2 * Theme.spacingXs

        Row {
            id: offerRow
            anchors.centerIn: parent
            spacing: Theme.spacingS
            Label {
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Extrude %1?").arg(FeatureTool.offerSketch.name || "")
            }
            Button {
                objectName: "extrudeOfferAccept"
                anchors.verticalCenter: parent.verticalCenter
                primary: true
                iconName: "extrude"
                text: qsTr("Extrude")
                onClicked: FeatureTool.acceptOffer()
            }
            ToolButton {
                anchors.verticalCenter: parent.verticalCenter
                compact: true
                iconName: "close"
                toolTipText: qsTr("Dismiss")
                onClicked: FeatureTool.dismissOffer()
            }
        }
    }
}
