// The STL units prompt (feature gap B17): an STL file holds bare numbers with no unit, so opening or importing one asks
// whether they are millimetres or inches. Answered through Files.answerStlUnits ("mm", "inch" or "cancel").
import QtQuick
import RayCad.Ui

DialogBase {
    id: dialog
    objectName: "stlUnitsDialog"

    title: qsTr("Millimetres or inches?")
    text: qsTr("%1 is an STL mesh, which does not say what unit its numbers are in. It is imported as a reference: "
               + "it can be moved, measured and used as stock, but not edited.").arg(Files.stlUnitsPromptFile)
    initialFocusItem: mmButton

    onRejected: Files.answerStlUnits("cancel")

    buttons: [
        Button {
            objectName: "stlUnitsCancel"
            text: qsTr("Cancel")
            Accessible.description: qsTr("Nothing is imported")
            onClicked: Files.answerStlUnits("cancel")
        },
        Button {
            objectName: "stlUnitsInch"
            text: qsTr("Inches")
            Accessible.description: qsTr("The numbers in the file are inches")
            onClicked: Files.answerStlUnits("inch")
        },
        Button {
            id: mmButton
            objectName: "stlUnitsMm"
            primary: true
            text: qsTr("Millimetres")
            Accessible.description: qsTr("The numbers in the file are millimetres")
            onClicked: Files.answerStlUnits("mm")
        }
    ]
}
