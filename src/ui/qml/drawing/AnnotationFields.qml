// The selected annotation's panel (drawing/DrawingView.qml; Drawings.annotation): what it is and says, its fields by
// kind, and Delete. A dimension: the value written instead of the measured one ("<>" stands for it), prefix, suffix,
// its decimal places (or the style's), the tolerance (symmetric, deviation, limits or a fit class) and the
// tolerance's decimal places (or the value's). A hole callout: value, prefix, suffix and decimals. A note: its
// text. A datum: its letter. A surface finish: roughness and process. A feature control frame: FcfFields. A broken one
// says why and what it last measured (when it kept that), and offers Re-attach (pick its references again) and
// Delete. Each change is one undo step
// (Drawings.editAnnotation), made when a field is left or Enter is pressed.
import QtQuick
import QtQuick.Templates as T
import RayCad.Ui

Column {
    id: root

    property var ann: ({})
    readonly property bool broken: ann.status === "broken"
    readonly property bool valued: ann.isValue === true
    readonly property bool hole: ann.kind === "holeCallout"
    // The first field, for a double-click on the annotation.
    readonly property Item firstField: broken ? reattachButton
                                       : (valued || hole) ? valueField
                                       : ann.kind === "note" ? noteArea
                                       : ann.kind === "datum" ? datumField
                                       : ann.kind === "surfaceFinish" ? roughnessField
                                       : deleteButton

    function edit(field, value) {
        Drawings.editAnnotation(root.ann.id, field, value)
    }
    // The text fields show the annotation as it is, except one being typed in: an edit landing meanwhile (the field
    // left just before, a rebuild) does not take what is being typed.
    function showValues() {
        const a = root.ann
        const set = (field, value) => {
            if (!field.activeFocus && field.text !== value)
                field.text = value
        }
        set(valueField, a.text !== undefined && a.kind !== "note" ? a.text : "")
        set(prefixField, a.prefix !== undefined ? a.prefix : "")
        set(suffixField, a.suffix !== undefined ? a.suffix : "")
        set(fitField, a.fit !== undefined ? a.fit : "")
        set(noteArea, a.kind === "note" && a.text !== undefined ? a.text : "")
        set(datumField, a.label !== undefined ? a.label : "")
    }
    onAnnChanged: showValues()
    Component.onCompleted: showValues()
    function iconOf(kind) {
        const icons = { linear: "dim-horizontal", diameter: "dim-diameter", radius: "dim-radius",
            angular: "dim-angular", ordinate: "dim-ordinate", holeCallout: "dim-hole", note: "dim-note",
            surfaceFinish: "dim-finish", datum: "dim-datum", featureControl: "dim-fcf",
            centreMark: "dim-centreMark", centreLine: "dim-centreLine" }
        return icons[kind] !== undefined ? icons[kind] : "dim-smart"
    }

    spacing: Theme.spacingXs
    Accessible.role: Accessible.Pane
    Accessible.name: ann.title !== undefined ? ann.title : ""

    PanelHeader {
        width: root.width
        title: root.ann.title !== undefined ? root.ann.title : ""
        iconName: root.iconOf(root.ann.kind)
    }
    // A broken one: why, and the ways out.
    Label {
        objectName: "drawingAnnotationReason"
        visible: root.broken
        width: root.width
        wrapMode: Text.Wrap
        color: Theme.error
        text: qsTr("Needs attention: %1").arg(root.ann.reason !== undefined ? root.ann.reason : "")
    }
    // What it said when it last measured: stale, shown struck through on the sheet.
    Label {
        objectName: "drawingAnnotationLastGood"
        visible: root.broken && root.ann.lastGood !== undefined && root.ann.lastGood !== ""
        width: root.width
        wrapMode: Text.Wrap
        secondary: true
        text: qsTr("Last measured value (out of date): %1").arg(root.ann.lastGood !== undefined ? root.ann.lastGood : "")
    }
    Flow {
        visible: root.broken
        width: root.width
        spacing: Theme.spacingXs
        Button {
            id: reattachButton
            objectName: "drawingAnnotationReattach"
            text: qsTr("Re-attach")
            toolTipText: qsTr("Pick its references again on the drawing")
            onClicked: Drawings.reattach(root.ann.id)
        }
    }
    Label {
        objectName: "drawingAnnotationText"
        visible: !root.broken && root.ann.shown !== undefined && root.ann.shown !== ""
        width: root.width
        wrapMode: Text.Wrap
        secondary: true
        text: root.ann.shown !== undefined ? root.ann.shown : ""
    }

    // ---- a dimension or a hole callout: the text written ----
    TextField {
        id: valueField
        objectName: "drawingAnnotationValue"
        visible: root.valued || root.hole
        width: root.width
        placeholderText: qsTr("Value override")
        Accessible.name: qsTr("Value written")
        Accessible.description: qsTr("Written instead of the measured value; blank writes the measured one, and <> "
                                     + "stands for it inside other text")
        onEditingFinished: root.edit("text", text)
    }
    TextField {
        id: prefixField
        objectName: "drawingAnnotationPrefix"
        visible: root.valued || root.hole
        width: root.width
        placeholderText: qsTr("Prefix (such as 2X)")
        Accessible.name: qsTr("Prefix")
        onEditingFinished: root.edit("prefix", text)
    }
    TextField {
        id: suffixField
        objectName: "drawingAnnotationSuffix"
        visible: root.valued || root.hole
        width: root.width
        placeholderText: qsTr("Suffix (such as TYP)")
        Accessible.name: qsTr("Suffix")
        onEditingFinished: root.edit("suffix", text)
    }
    // Its own decimal places, or the dimension style's.
    ComboBox {
        objectName: "drawingAnnotationDecimals"
        visible: root.valued || root.hole || root.ann.kind === "featureControl"
        width: root.width
        model: {
            const out = [qsTr("Decimals as the style (%1)").arg(root.ann.styleDecimals !== undefined
                                                                   ? root.ann.styleDecimals : 2)]
            for (let n = 0; n <= 8; ++n)
                out.push(qsTr("%n decimal place(s)", "", n))
            return out
        }
        currentIndex: root.ann.decimals !== undefined && root.ann.decimals >= 0 ? root.ann.decimals + 1 : 0
        accessibleLabel: qsTr("Decimal places")
        onActivated: index => root.edit("decimals", index - 1)
    }
    ComboBox {
        id: toleranceBox
        objectName: "drawingAnnotationTolerance"
        visible: root.valued
        width: root.width
        readonly property var keys: ["none", "symmetric", "deviation", "limits", "fit"]
        model: [qsTr("No tolerance"), qsTr("Symmetric ±"), qsTr("Deviation + / -"), qsTr("Limits"),
            qsTr("Fit class")]
        currentIndex: Math.max(0, keys.indexOf(root.ann.tolerance))
        accessibleLabel: qsTr("Tolerance")
        onActivated: index => root.edit("tolerance", keys[index])
    }
    NumberField {
        objectName: "drawingAnnotationUpper"
        visible: root.valued && ["symmetric", "deviation", "limits"].indexOf(root.ann.tolerance) >= 0
        width: root.width
        label: root.ann.tolerance === "symmetric" ? qsTr("Tolerance ±") : qsTr("Upper")
        unit: root.ann.unit !== undefined ? root.ann.unit : ""
        decimals: root.ann.unit === "in" ? 4 : 3
        stepSize: root.ann.unit === "in" ? 0.001 : 0.01
        value: root.ann.upper !== undefined ? root.ann.upper : 0
        onValueModified: v => root.edit("upper", v)
    }
    NumberField {
        objectName: "drawingAnnotationLower"
        visible: root.valued && ["deviation", "limits"].indexOf(root.ann.tolerance) >= 0
        width: root.width
        label: qsTr("Lower")
        unit: root.ann.unit !== undefined ? root.ann.unit : ""
        decimals: root.ann.unit === "in" ? 4 : 3
        stepSize: root.ann.unit === "in" ? 0.001 : 0.01
        value: root.ann.lower !== undefined ? root.ann.lower : 0
        onValueModified: v => root.edit("lower", v)
    }
    // The tolerance's own decimal places, or the value's.
    ComboBox {
        objectName: "drawingAnnotationTolDecimals"
        visible: root.valued && ["symmetric", "deviation"].indexOf(root.ann.tolerance) >= 0
        width: root.width
        model: {
            const out = [qsTr("Tolerance decimals as the value's")]
            for (let n = 0; n <= 8; ++n)
                out.push(qsTr("Tolerance: %n decimal place(s)", "", n))
            return out
        }
        currentIndex: root.ann.tolDecimals !== undefined && root.ann.tolDecimals >= 0 ? root.ann.tolDecimals + 1 : 0
        accessibleLabel: qsTr("Tolerance decimal places")
        onActivated: index => root.edit("tolDecimals", index - 1)
    }
    TextField {
        id: fitField
        objectName: "drawingAnnotationFit"
        visible: root.valued && root.ann.tolerance === "fit"
        width: root.width
        placeholderText: qsTr("Fit class (such as H7 or H7/g6)")
        Accessible.name: qsTr("Fit class")
        onEditingFinished: root.edit("fit", text)
    }

    // ---- a note ----
    T.TextArea {
        id: noteArea
        objectName: "drawingAnnotationNote"
        visible: root.ann.kind === "note"
        width: root.width
        height: Math.max(Theme.controlHeight * 2.5, Math.min(implicitHeight, Theme.controlHeight * 6))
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
        Accessible.description: qsTr("Leaving the field changes the note")
        onEditingFinished: root.edit("text", text)
        // Tab and Shift+Tab move on (a note has no tabs to type).
        Keys.onTabPressed: event => {
            const next = noteArea.nextItemInFocusChain(true)
            if (next)
                next.forceActiveFocus(Qt.TabFocusReason)
            event.accepted = true
        }
        Keys.onBacktabPressed: event => {
            const previous = noteArea.nextItemInFocusChain(false)
            if (previous)
                previous.forceActiveFocus(Qt.BacktabFocusReason)
            event.accepted = true
        }
        background: Rectangle {
            radius: Theme.radiusSmall
            color: Theme.fieldBg
            border.width: noteArea.activeFocus ? Theme.focusRingWidth : Theme.borderWidth
            border.color: noteArea.activeFocus ? Theme.focusRing : Theme.controlBorder
        }
    }

    // ---- a datum ----
    TextField {
        id: datumField
        objectName: "drawingAnnotationDatum"
        visible: root.ann.kind === "datum"
        width: root.width
        placeholderText: qsTr("Datum letter")
        Accessible.name: qsTr("Datum letter")
        onEditingFinished: root.edit("label", text)
    }

    // ---- a surface finish ----
    NumberField {
        id: roughnessField
        objectName: "drawingAnnotationRoughness"
        visible: root.ann.kind === "surfaceFinish"
        width: root.width
        label: qsTr("Roughness Ra")
        unit: "µm"
        decimals: 2
        from: 0
        to: 1000
        stepSize: 0.1
        value: root.ann.roughness !== undefined ? root.ann.roughness : 0
        onValueModified: v => root.edit("roughness", v)
    }
    ComboBox {
        objectName: "drawingAnnotationProcess"
        visible: root.ann.kind === "surfaceFinish"
        width: root.width
        readonly property var keys: ["any", "required", "prohibited"]
        model: [qsTr("Any process"), qsTr("Material removal required"), qsTr("Material removal prohibited")]
        currentIndex: Math.max(0, keys.indexOf(root.ann.process))
        accessibleLabel: qsTr("Process")
        onActivated: index => root.edit("process", keys[index])
    }

    // ---- a feature control frame ----
    FcfFields {
        visible: root.ann.kind === "featureControl"
        width: root.width
        prefix: "drawingAnnotation"
        unit: root.ann.unit === "in" ? "in" : "mm"
        values: ({ characteristic: root.ann.characteristic, tolValue: root.ann.tolValue,
                   diameterZone: root.ann.diameterZone, modifier: root.ann.modifier,
                   datum0: root.ann.datums !== undefined ? root.ann.datums[0] : "",
                   datum1: root.ann.datums !== undefined ? root.ann.datums[1] : "",
                   datum2: root.ann.datums !== undefined ? root.ann.datums[2] : "" })
        onChanged: (key, value) => root.edit(key, value)
    }

    Button {
        id: deleteButton
        objectName: "drawingAnnotationDelete"
        iconName: "trash"
        text: qsTr("Delete")
        toolTipText: qsTr("Delete it (Delete)")
        onClicked: Drawings.removeAnnotations([root.ann.id])
    }
}
