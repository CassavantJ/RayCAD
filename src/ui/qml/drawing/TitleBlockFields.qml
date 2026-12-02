// The title block's panel (drawing/DrawingView.qml; Drawings title block, drawing/drawing_titleblock.cpp):
//   Template   the sheet's template (RayCAD's own and every library's titleblocks folder), for the whole drawing or
//              this sheet only; a file that cannot be used says why and the drawing keeps its own copy.
//   Fields     every field the template shows: the drawing's own text, or empty to let it fill itself in (the
//              placeholder shows the automatic text: the document's material, the scale, "1 of 2", the notes ...).
//   Revisions  the revision table's rows: rev, date, approved and description; add and delete.
//   Edit       "Edit template..." opens the template editor (TitleTemplateEditor.qml; editTemplateRequested).
//   Save       the sheet's template under a name into a library folder you can write to, as a file to share or edit.
// Each change is one undo step, made when a field is left or Enter is pressed. A double-click on the title block on
// the sheet opens this panel at that field (focusField, focusRevision).
import QtQuick
import RayCad.Ui

Column {
    id: root

    readonly property var tmpl: Drawings.titleTemplate
    // The template entries to choose from, and the one the sheet uses (by id; one that cannot be used never is).
    readonly property var entries: Drawings.titleTemplates
    readonly property int currentEntry: {
        for (let i = 0; i < entries.length; ++i) {
            if (entries[i].error === "" && entries[i].id === tmpl.id && tmpl.modified !== true)
                return i
        }
        return -1
    }
    readonly property Item firstField: fieldRepeater.count > 0 ? fieldRepeater.itemAt(0).field : templateBox
    signal editTemplateRequested()

    function focusField(key) {
        for (let i = 0; i < fieldRepeater.count; ++i) {
            const row = fieldRepeater.itemAt(i)
            if (row && row.key === key) {
                row.field.forceActiveFocus(Qt.OtherFocusReason)
                row.field.selectAll()
                return true
            }
        }
        return false
    }
    function focusRevision(index) {
        const row = revisionRepeater.itemAt(index)
        if (row) {
            row.description.forceActiveFocus(Qt.OtherFocusReason)
            return true
        }
        return false
    }

    spacing: Theme.spacingXs
    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("Title block")

    // ---- the template ----
    Label {
        width: root.width
        secondary: true
        text: qsTr("Template")
    }
    ComboBox {
        id: templateBox
        objectName: "drawingTitleTemplate"
        width: root.width
        model: root.entries.map(e => e.error !== "" ? qsTr("%1 (cannot be used)").arg(e.name)
                                                    : qsTr("%1 (%2)").arg(e.name).arg(e.library))
        currentIndex: root.currentEntry
        displayText: root.currentEntry >= 0 ? currentText
                     : root.tmpl.name !== undefined ? qsTr("%1 (kept in the drawing)").arg(root.tmpl.name) : ""
        accessibleLabel: qsTr("Title block template")
        enabled: !Drawings.titleTemplatesLoading
        onActivated: index => {
            Drawings.useTitleTemplate(root.entries[index].key, sheetOnly.checked)
            currentIndex = Qt.binding(() => root.currentEntry)
        }
    }
    Switch {
        id: sheetOnly
        objectName: "drawingTitleSheetOnly"
        width: root.width
        text: qsTr("For this sheet only")
        checked: root.tmpl.sheetOwn === true
    }
    Label {
        objectName: "drawingTitleTemplateError"
        visible: Drawings.titleTemplateError !== ""
        width: root.width
        wrapMode: Text.Wrap
        color: Theme.error
        text: Drawings.titleTemplateError
    }
    Button {
        objectName: "drawingTitleEditTemplate"
        iconName: "template"
        text: qsTr("Edit template…")
        toolTipText: qsTr("Edit the sheet's template: its cells, a logo, the block, zones, revisions and notes")
        onClicked: root.editTemplateRequested()
    }
    Button {
        objectName: "drawingTitleTemplatesReload"
        iconName: "refresh"
        text: qsTr("Read the libraries again")
        enabled: !Drawings.titleTemplatesLoading
        toolTipText: qsTr("Read the title block templates of the library folders again (titleblocks folder)")
        onClicked: Drawings.refreshTitleTemplates()
    }

    // ---- the fields ----
    Label {
        width: root.width
        font: Theme.strongFont
        text: qsTr("Fields")
    }
    Repeater {
        id: fieldRepeater
        // A count, not the list: the rows stay (with what is being typed) when the drawing changes.
        model: Drawings.titleFields.length
        delegate: Column {
            id: fieldRow
            required property int index
            readonly property var entry: Drawings.titleFields[index] !== undefined ? Drawings.titleFields[index] : ({})
            readonly property string key: entry.key !== undefined ? entry.key : ""
            readonly property alias field: input
            width: root.width
            spacing: 0
            Label {
                width: parent.width
                secondary: true
                text: fieldRow.entry.label !== undefined ? fieldRow.entry.label : ""
            }
            TextField {
                id: input
                objectName: "drawingTitleField." + fieldRow.key
                width: parent.width
                text: fieldRow.entry.value !== undefined ? fieldRow.entry.value : ""
                placeholderText: fieldRow.entry.automatic !== undefined && fieldRow.entry.automatic !== ""
                                 ? fieldRow.entry.automatic : ""
                Accessible.name: fieldRow.entry.label !== undefined ? fieldRow.entry.label : ""
                Accessible.description: fieldRow.entry.automatic !== undefined && fieldRow.entry.automatic !== ""
                                        ? qsTr("Empty: filled in automatically (%1)").arg(fieldRow.entry.automatic)
                                        : ""
                onEditingFinished: Drawings.setTitleField(fieldRow.key, text)
            }
            // The drawing changed (an undo, another field): the text follows unless it is being typed in.
            onEntryChanged: if (!input.activeFocus) input.text = entry.value !== undefined ? entry.value : ""
        }
    }

    // ---- the revisions ----
    Label {
        width: root.width
        font: Theme.strongFont
        text: qsTr("Revisions")
    }
    Label {
        visible: root.tmpl.hasRevisions !== true
        width: root.width
        wrapMode: Text.Wrap
        secondary: true
        text: qsTr("This template has no revision table: the rows are kept but not drawn")
    }
    Repeater {
        id: revisionRepeater
        model: Drawings.revisions.length
        delegate: Column {
            id: revRow
            required property int index
            readonly property var entry: Drawings.revisions[index] !== undefined ? Drawings.revisions[index] : ({})
            readonly property alias description: descriptionField
            width: root.width
            spacing: Theme.spacingXs
            Accessible.role: Accessible.Grouping
            Accessible.name: qsTr("Revision %1").arg(entry.rev !== undefined ? entry.rev : "")
            function sync() {
                if (!revField.activeFocus)
                    revField.text = entry.rev !== undefined ? entry.rev : ""
                if (!dateField.activeFocus)
                    dateField.text = entry.date !== undefined ? entry.date : ""
                if (!approvedField.activeFocus)
                    approvedField.text = entry.approved !== undefined ? entry.approved : ""
                if (!descriptionField.activeFocus)
                    descriptionField.text = entry.description !== undefined ? entry.description : ""
            }
            onEntryChanged: sync()
            Row {
                width: parent.width
                spacing: Theme.spacingXs
                TextField {
                    id: revField
                    objectName: "drawingRevision." + revRow.index + ".rev"
                    width: Math.max(Theme.controlHeight * 1.5, parent.width * 0.18)
                    text: revRow.entry.rev !== undefined ? revRow.entry.rev : ""
                    placeholderText: qsTr("Rev")
                    Accessible.name: qsTr("Revision %1 letter").arg(revRow.index + 1)
                    onEditingFinished: Drawings.editRevision(revRow.index, "rev", text)
                }
                TextField {
                    id: dateField
                    objectName: "drawingRevision." + revRow.index + ".date"
                    width: parent.width - revField.width - approvedField.width - deleteRevision.width
                           - 3 * parent.spacing
                    text: revRow.entry.date !== undefined ? revRow.entry.date : ""
                    placeholderText: qsTr("Date")
                    Accessible.name: qsTr("Revision %1 date").arg(revRow.index + 1)
                    onEditingFinished: Drawings.editRevision(revRow.index, "date", text)
                }
                TextField {
                    id: approvedField
                    objectName: "drawingRevision." + revRow.index + ".approved"
                    width: Math.max(Theme.controlHeight * 2, parent.width * 0.22)
                    text: revRow.entry.approved !== undefined ? revRow.entry.approved : ""
                    placeholderText: qsTr("Approved")
                    Accessible.name: qsTr("Revision %1 approved by").arg(revRow.index + 1)
                    onEditingFinished: Drawings.editRevision(revRow.index, "approved", text)
                }
                ToolButton {
                    id: deleteRevision
                    objectName: "drawingRevision." + revRow.index + ".delete"
                    iconName: "trash"
                    toolTipText: qsTr("Delete revision %1").arg(revRow.entry.rev !== undefined ? revRow.entry.rev : "")
                    onClicked: Drawings.removeRevision(revRow.index)
                }
            }
            TextField {
                id: descriptionField
                objectName: "drawingRevision." + revRow.index + ".description"
                width: parent.width
                text: revRow.entry.description !== undefined ? revRow.entry.description : ""
                placeholderText: qsTr("What changed")
                Accessible.name: qsTr("Revision %1 description").arg(revRow.index + 1)
                onEditingFinished: Drawings.editRevision(revRow.index, "description", text)
            }
        }
    }
    Button {
        objectName: "drawingRevisionAdd"
        iconName: "plus"
        text: qsTr("Add revision")
        toolTipText: qsTr("Add a row to the revision table: the next letter, dated today")
        onClicked: Drawings.addRevision()
    }

    // ---- save the template ----
    Label {
        width: root.width
        font: Theme.strongFont
        text: qsTr("Save the template to a library")
    }
    Label {
        width: root.width
        wrapMode: Text.Wrap
        secondary: true
        visible: Drawings.templateFolders.length === 0
        text: qsTr("There is no library folder RayCAD can write to: set one in the settings (Library)")
    }
    TextField {
        id: saveName
        objectName: "drawingTitleSaveName"
        width: root.width
        text: root.tmpl.name !== undefined ? root.tmpl.name : ""
        placeholderText: qsTr("Template name")
        Accessible.name: qsTr("Template name")
    }
    ComboBox {
        id: saveFolder
        objectName: "drawingTitleSaveFolder"
        width: root.width
        visible: Drawings.templateFolders.length > 0
        model: Drawings.templateFolders.map(f => f.name)
        currentIndex: Drawings.templateFolders.length > 0 ? Drawings.templateFolders.length - 1 : -1
        accessibleLabel: qsTr("Library folder")
    }
    Label {
        objectName: "drawingTitleSavePath"
        visible: saveButton.folder >= 0 && saveName.text.trim() !== ""
        width: root.width
        wrapMode: Text.WrapAnywhere
        secondary: true
        text: visible ? Drawings.titleTemplatePath(saveName.text, saveButton.folder) : ""
    }
    Button {
        id: saveButton
        objectName: "drawingTitleSave"
        readonly property int folder: saveFolder.currentIndex >= 0 && saveFolder.currentIndex < Drawings.templateFolders.length
                                      ? Drawings.templateFolders[saveFolder.currentIndex].index : -1
        // Read again when the list of templates changes (a save adds one).
        readonly property bool exists: Drawings.titleTemplates.length >= 0 && folder >= 0
                                       && Drawings.titleTemplateFileExists(saveName.text, folder)
        iconName: "export"
        text: exists ? qsTr("Replace in library") : qsTr("Save to library")
        enabled: folder >= 0 && saveName.text.trim() !== ""
        toolTipText: exists ? qsTr("A template file of that name is there already: write over it")
                            : qsTr("Write the sheet's template as a file in the library's titleblocks folder")
        onClicked: Drawings.saveTitleTemplate(saveName.text, folder, exists)
    }
}
