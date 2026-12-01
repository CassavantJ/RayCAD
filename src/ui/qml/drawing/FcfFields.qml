// The fields of a feature control frame (drawing/DrawingView.qml): the characteristic, the tolerance with its
// diameter zone and material modifier, and up to three datum references ("A", "B(M)"). Used by the Feature Control
// Frame tool's options and by a selected frame's panel; each change is reported as changed(key, value) with the keys
// of Drawings.toolOptions / Drawings.editAnnotation: characteristic, tolValue, diameterZone, modifier, datum0..datum2.
import QtQuick
import RayCad.Ui

Column {
    id: root

    property string prefix: "fcf" // the object names' prefix
    property var values: ({})     // the keys above
    property string unit: "mm"
    signal changed(string key, var value)

    spacing: Theme.spacingXs

    ComboBox {
        objectName: root.prefix + "Characteristic"
        width: root.width
        model: Drawings.gdtNames
        currentIndex: root.values.characteristic !== undefined ? root.values.characteristic : 9
        accessibleLabel: qsTr("Characteristic")
        onActivated: index => root.changed("characteristic", index)
    }
    NumberField {
        objectName: root.prefix + "Tolerance"
        width: root.width
        label: qsTr("Tolerance")
        unit: root.unit
        decimals: root.unit === "in" ? 4 : 3
        from: 0
        to: 1000
        stepSize: root.unit === "in" ? 0.001 : 0.01
        value: root.values.tolValue !== undefined ? root.values.tolValue : 0.1
        onValueModified: v => root.changed("tolValue", v)
    }
    CheckBox {
        objectName: root.prefix + "DiameterZone"
        width: root.width
        text: qsTr("Diameter zone (Ø)")
        checked: root.values.diameterZone === true
        onToggled: root.changed("diameterZone", checked)
    }
    ComboBox {
        objectName: root.prefix + "Modifier"
        width: root.width
        readonly property var keys: ["none", "mmc", "lmc"]
        model: [qsTr("No material modifier"), qsTr("Maximum material (M)"), qsTr("Least material (L)")]
        currentIndex: Math.max(0, keys.indexOf(root.values.modifier))
        accessibleLabel: qsTr("Material modifier")
        onActivated: index => root.changed("modifier", keys[index])
    }
    Repeater {
        model: 3
        TextField {
            id: datumField
            required property int index
            // The value as it is, except while being typed in (another field's change landing does not take it).
            function showValue() {
                const v = root.values["datum" + index] !== undefined ? root.values["datum" + index] : ""
                if (!activeFocus && text !== v)
                    text = v
            }
            objectName: root.prefix + "Datum" + index
            width: root.width
            placeholderText: [qsTr("Primary datum"), qsTr("Secondary datum"), qsTr("Tertiary datum")][index]
            Accessible.name: placeholderText
            onEditingFinished: root.changed("datum" + index, text)
            Component.onCompleted: showValue()
            Connections {
                target: root
                function onValuesChanged() {
                    datumField.showValue()
                }
            }
        }
    }
}
