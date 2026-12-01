// The NC program viewer (feature gap 9; NcProgram, cam/nc_program.h): an outside G-code program, editable, beside its
// backplot in the view. Opened from File > Open NC Program... (nc.open) in any workspace, with or without a document.
// The text edits with undo (Ctrl+Z, Ctrl+Y) and saves as typed (Ctrl+S); the backplot follows 400 ms after the last
// edit. The current line highlights its move in the view; a move clicked in the view makes its line current. The
// timeline below draws the program up to a move, with a marker at its end. The summary gives the travel, tools, work
// offsets and an estimated time, and every line RayCAD did not understand.
import QtQuick
import QtQuick.Dialogs
import RayCad.Ui

Item {
    id: root
    objectName: "ncProgramViewHost"

    property var view: null
    property real topInset: 0
    // Width kept free on the left (the Design workspace's tool column): the viewer never covers it.
    property real leftReserve: 0
    // How much of the view the viewer covers from the right edge: the view frames the backplot beside it.
    readonly property real coverRight: panel.visible ? width - panel.x + Theme.panelGap : 0
    property bool confirmClose: false
    property bool loading: false
    // Line (0-based) -> "error" / "warning" / "note", the worst of its issues, for the gutter.
    property var lineMarks: ({})

    Binding {
        target: NcProgram
        property: "view"
        value: root.view
    }

    FontMetrics {
        id: fm
        font: Theme.monoFont
    }
    readonly property real lineHeight: editor.lineCount > 0 && editor.contentHeight > 0
                                       ? editor.contentHeight / editor.lineCount : Math.ceil(fm.height)
    readonly property real advance: fm.advanceWidth("0")
    readonly property real gutterWidth: (Math.max(3, String(NcProgram.lineCount).length) + 2) * advance

    function updateMarks() {
        const marks = {}
        const rank = { "note": 1, "warning": 2, "error": 3 }
        const list = NcProgram.issues
        for (let i = 0; i < list.length; ++i) {
            const l = list[i].line - 1
            const s = list[i].severity
            if (!marks[l] || rank[s] > rank[marks[l]])
                marks[l] = s
        }
        lineMarks = marks
    }
    function markColor(s) {
        return s === "error" ? Theme.error : s === "warning" ? Theme.warning : Theme.textSecondary
    }
    function cursorLine() {
        return Math.max(0, Math.floor(editor.cursorRectangle.y / root.lineHeight + 0.5))
    }
    function goToLine(line) {
        const start = NcProgram.positionOfLine(line)
        if (start < 0)
            return
        const next = NcProgram.positionOfLine(line + 1)
        const end = next > start ? next - 1 : editor.length
        editor.select(start, end)
        editor.forceActiveFocus()
    }

    Connections {
        target: NcProgram
        // The file is in the editor (attachEditor), or in the read-only list when it is large (NcProgram.editable).
        function onTextLoaded() {
            root.loading = true
            editor.text = NcProgram.editorText()
            editor.cursorPosition = 0
            root.loading = false
            root.confirmClose = false
        }
        function onLineRequested(line) {
            if (NcProgram.editable)
                root.goToLine(line)
            else
                lineList.positionViewAtIndex(line, ListView.Contain)
        }
        function onReadingChanged() {
            root.updateMarks()
        }
        function onFileDialogRequested(folder) {
            openDialogLoader.active = true
            if (folder.toString() !== "")
                openDialogLoader.item.currentFolder = folder
            openDialogLoader.item.open()
        }
        function onSaveDialogRequested(folder, name) {
            saveDialogLoader.active = true
            if (folder.toString() !== "")
                saveDialogLoader.item.currentFolder = folder
            saveDialogLoader.item.selectedFile = folder.toString() !== "" && name !== ""
                                                 ? folder.toString() + "/" + name : ""
            saveDialogLoader.item.open()
        }
    }

    Loader {
        id: openDialogLoader
        active: false
        sourceComponent: Component {
            FileDialog {
                objectName: "ncOpenDialog"
                title: qsTr("Open NC program")
                fileMode: FileDialog.OpenFile
                nameFilters: [qsTr("NC programs (*.nc *.tap *.txt *.eia *.min *.ngc *.cnc *.gcode *.mpf *.ptp)"),
                              qsTr("All files (*)")]
                onAccepted: NcProgram.openFile(selectedFile)
                onRejected: if (NcProgram.path === "") NcProgram.close()
            }
        }
    }
    Loader {
        id: saveDialogLoader
        active: false
        sourceComponent: Component {
            FileDialog {
                objectName: "ncSaveDialog"
                title: qsTr("Save NC program as")
                fileMode: FileDialog.SaveFile
                nameFilters: [qsTr("All files (*)")]
                onAccepted: NcProgram.saveAs(selectedFile)
            }
        }
    }

    // The edits not yet passed on (the timer waits for a pause in typing), before a save.
    function flushEdits() {
        editTimer.stop()
        if (NcProgram.editable)
            NcProgram.documentEdited(editor.textDocument)
    }

    Timer {
        id: editTimer
        interval: 250
        // The document's own text: TextEdit.text turns a no-break space into a space.
        onTriggered: NcProgram.documentEdited(editor.textDocument)
    }

    PanelBase {
        id: panel
        objectName: "ncProgramView"
        visible: NcProgram.open
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.topMargin: root.topInset
        width: Math.max(0, Math.min(parent.width - root.leftReserve,
                                    Math.max(Theme.controlHeight * 17, parent.width * 0.48)))
        Accessible.role: Accessible.Pane
        Accessible.name: qsTr("NC program %1").arg(NcProgram.fileName)

        Item {
            id: content
            anchors.fill: parent
            anchors.margins: Theme.spacingS

            // ---- header: the file, open, save, close ----
            Row {
                id: header
                anchors.left: parent.left
                anchors.right: parent.right
                spacing: Theme.spacingXs
                Icon {
                    id: headerIcon
                    anchors.verticalCenter: parent.verticalCenter
                    name: "document"
                    color: Theme.accentText
                }
                Column {
                    width: header.width - headerIcon.width - headerButtons.width - 2 * Theme.spacingXs
                    anchors.verticalCenter: parent.verticalCenter
                    Label {
                        objectName: "ncTitle"
                        width: parent.width
                        font: Theme.strongFont
                        elide: Text.ElideMiddle
                        text: NcProgram.fileName === "" ? qsTr("NC program")
                              : NcProgram.fileName + (NcProgram.modified ? " *" : "")
                    }
                    Label {
                        objectName: "ncPath"
                        width: parent.width
                        secondary: true
                        font: Theme.smallFont
                        elide: Text.ElideMiddle
                        text: NcProgram.path === "" ? "" : qsTr("%1 lines, %2, %3").arg(editor.lineCount)
                                                           .arg(NcProgram.formatText).arg(NcProgram.path)
                        HoverToolTip {
                            text: parent.text
                        }
                    }
                }
                Row {
                    id: headerButtons
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Theme.spacingXs
                    ToolButton {
                        objectName: "ncOpen"
                        compact: true
                        iconName: "document"
                        toolTipText: qsTr("Open another NC program")
                        onClicked: NcProgram.chooseFile()
                    }
                    Button {
                        objectName: "ncSave"
                        text: qsTr("Save")
                        enabled: NcProgram.modified
                        toolTipText: qsTr("Save the program as edited (Ctrl+S)")
                        onClicked: {
                            root.flushEdits()
                            NcProgram.save()
                        }
                    }
                    Button {
                        objectName: "ncSaveAs"
                        text: qsTr("Save As…")
                        enabled: NcProgram.path !== ""
                        onClicked: {
                            root.flushEdits()
                            NcProgram.chooseSaveAs()
                        }
                    }
                    ToolButton {
                        objectName: "ncClose"
                        compact: true
                        iconName: "close"
                        toolTipText: qsTr("Close the NC program")
                        onClicked: {
                            if (NcProgram.modified)
                                root.confirmClose = true
                            else
                                NcProgram.close()
                        }
                    }
                }
            }

            // ---- what the backplot is (always shown) ----
            Rectangle {
                id: notice
                objectName: "ncNotice"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: header.bottom
                anchors.topMargin: Theme.spacingXs
                height: noticeText.implicitHeight + 2 * Theme.spacingXs
                radius: Theme.radiusSmall
                color: "transparent"
                border.width: Theme.borderWidth
                border.color: Theme.warning
                Label {
                    id: noticeText
                    anchors.fill: parent
                    anchors.margins: Theme.spacingXs
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    font: Theme.smallFont
                    text: qsTr("This backplot is RayCAD's reading of the program, not a guarantee of what a control "
                               + "will do. Controls differ in settings RayCAD cannot see (decimal point input, cycle "
                               + "parameters, offsets). Prove the program at the machine: single block, reduced rapid, "
                               + "distance to go.")
                }
            }

            // ---- close with unsaved edits, and file problems ----
            Row {
                id: confirmRow
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: notice.bottom
                anchors.topMargin: visible ? Theme.spacingXs : 0
                height: visible ? implicitHeight : 0
                visible: root.confirmClose
                spacing: Theme.spacingS
                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - discardButton.width - keepButton.width - 2 * Theme.spacingS
                    wrapMode: Text.Wrap
                    text: qsTr("Discard your changes to %1?").arg(NcProgram.fileName)
                }
                Button {
                    id: discardButton
                    objectName: "ncDiscard"
                    text: qsTr("Discard")
                    onClicked: {
                        root.confirmClose = false
                        NcProgram.close()
                    }
                }
                Button {
                    id: keepButton
                    text: qsTr("Keep editing")
                    primary: true
                    onClicked: root.confirmClose = false
                }
            }
            Label {
                id: messageLabel
                objectName: "ncMessage"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: confirmRow.bottom
                anchors.topMargin: visible ? Theme.spacingXs : 0
                height: visible ? implicitHeight : 0
                visible: NcProgram.message !== ""
                wrapMode: Text.Wrap
                color: Theme.error
                text: NcProgram.message
            }

            // ---- how to read it ----
            Flow {
                id: optionsRow
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: messageLabel.bottom
                anchors.topMargin: Theme.spacingXs
                spacing: Theme.spacingS
                ComboBox {
                    objectName: "ncDialect"
                    width: Theme.controlHeight * 6
                    model: [qsTr("Fanuc, Mazak or ISO"), qsTr("Haas")]
                    currentIndex: NcProgram.dialect
                    onActivated: index => NcProgram.dialect = index
                    Accessible.name: qsTr("Control")
                }
                CheckBox {
                    objectName: "ncDefaultInch"
                    text: qsTr("Inch if the program does not say")
                    checked: NcProgram.defaultInch
                    onToggled: NcProgram.defaultInch = checked
                }
                CheckBox {
                    objectName: "ncBlockDelete"
                    text: qsTr("Block delete on")
                    checked: NcProgram.blockDelete
                    onToggled: NcProgram.blockDelete = checked
                }
                CheckBox {
                    objectName: "ncLeastIncrement"
                    text: qsTr("No decimal point = least increment")
                    checked: NcProgram.leastIncrement
                    onToggled: NcProgram.leastIncrement = checked
                }
            }

            // ---- the text ----
            Rectangle {
                id: frame
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: optionsRow.bottom
                anchors.topMargin: Theme.spacingXs
                // Half of what is left under the options, at least four rows, but never more than leaves room for the
                // line row and the timeline under it (a short panel: the summary below gets what remains, maybe none).
                readonly property real below: Theme.spacingXs + optionsRow.y + optionsRow.height
                readonly property real rest: lineRow.height + timeline.height + 3 * Theme.spacingXs
                height: Math.max(0, Math.min(content.height - below - rest,
                                             Math.max(Theme.controlHeight * 4, (content.height - below) * 0.5)))
                radius: Theme.radiusSmall
                color: Theme.fieldBg
                border.width: Theme.borderWidth
                border.color: editor.activeFocus ? Theme.accent : Theme.controlBorder
                clip: true

                // The line numbers of the lines in sight, coloured by the worst issue of each line.
                Item {
                    id: gutter
                    visible: NcProgram.editable
                    x: Theme.borderWidth
                    y: Theme.borderWidth
                    width: root.gutterWidth
                    height: parent.height - 2 * Theme.borderWidth
                    clip: true
                    readonly property int first: Math.max(0, Math.floor(flick.contentY / root.lineHeight))
                    Repeater {
                        model: Math.ceil(gutter.height / root.lineHeight) + 1
                        delegate: Text {
                            required property int index
                            readonly property int line: gutter.first + index
                            visible: line < editor.lineCount
                            y: line * root.lineHeight - flick.contentY
                            width: root.gutterWidth - root.advance
                            height: root.lineHeight
                            horizontalAlignment: Text.AlignRight
                            verticalAlignment: Text.AlignVCenter
                            font: Theme.monoFont
                            textFormat: Text.PlainText
                            color: root.lineMarks[line] ? root.markColor(root.lineMarks[line]) : Theme.gcodeLineNumber
                            text: line + 1
                        }
                    }
                }

                Flickable {
                    id: flick
                    objectName: "ncFlick"
                    visible: NcProgram.editable
                    anchors.fill: parent
                    anchors.leftMargin: root.gutterWidth + Theme.spacingXs
                    anchors.margins: Theme.borderWidth
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    contentWidth: Math.max(width, editor.contentWidth + root.advance)
                    contentHeight: Math.max(height, editor.contentHeight)
                    ScrollBar.vertical: ScrollBar {}
                    ScrollBar.horizontal: ScrollBar {}

                    function ensureVisible(r) {
                        if (contentY >= r.y)
                            contentY = r.y
                        else if (contentY + height <= r.y + r.height)
                            contentY = r.y + r.height - height
                        if (contentX >= r.x)
                            contentX = Math.max(0, r.x - root.advance * 4)
                        else if (contentX + width <= r.x + r.width)
                            contentX = r.x + r.width - width + root.advance * 4
                    }

                    // The current line's band.
                    Rectangle {
                        width: flick.contentWidth
                        height: root.lineHeight
                        y: NcProgram.currentLine * root.lineHeight
                        visible: NcProgram.currentLine >= 0
                        color: Theme.gcodeCurrentLine
                    }

                    TextEdit {
                        id: editor
                        objectName: "ncEditor"
                        width: Math.max(flick.width, contentWidth)
                        height: Math.max(flick.height, contentHeight)
                        font: Theme.monoFont
                        color: Theme.gcodeText
                        selectionColor: Theme.selectionFill
                        selectedTextColor: Theme.gcodeText
                        textFormat: TextEdit.PlainText
                        wrapMode: TextEdit.NoWrap
                        selectByMouse: true
                        persistentSelection: true
                        // Reached with Tab like any field; Tab and Shift+Tab move on (a program has no tabs to type).
                        activeFocusOnTab: true
                        Keys.onTabPressed: event => {
                            const next = editor.nextItemInFocusChain(true)
                            if (next)
                                next.forceActiveFocus(Qt.TabFocusReason)
                            event.accepted = true
                        }
                        Keys.onBacktabPressed: event => {
                            const previous = editor.nextItemInFocusChain(false)
                            if (previous)
                                previous.forceActiveFocus(Qt.BacktabFocusReason)
                            event.accepted = true
                        }
                        Accessible.name: qsTr("Program text")
                        onTextChanged: if (!root.loading && NcProgram.editable) editTimer.restart()
                        onCursorRectangleChanged: {
                            flick.ensureVisible(cursorRectangle)
                            NcProgram.selectLine(root.cursorLine())
                        }
                        // The editor's own keys win over the window's shortcuts while it has the focus.
                        Keys.onShortcutOverride: event => {
                            const ctrl = (event.modifiers & Qt.ControlModifier) !== 0
                            event.accepted = ctrl && (event.key === Qt.Key_Z || event.key === Qt.Key_Y
                                                      || event.key === Qt.Key_S || event.key === Qt.Key_A
                                                      || event.key === Qt.Key_C || event.key === Qt.Key_V
                                                      || event.key === Qt.Key_X || event.key === Qt.Key_Home
                                                      || event.key === Qt.Key_End)
                        }
                        Keys.onPressed: event => {
                            const ctrl = (event.modifiers & Qt.ControlModifier) !== 0
                            if (ctrl && event.key === Qt.Key_S) {
                                root.flushEdits()
                                NcProgram.save()
                                event.accepted = true
                            } else if (ctrl && event.key === Qt.Key_Y) {
                                editor.redo()
                                event.accepted = true
                            }
                        }
                    }
                }

                // A large file (NcProgram.editable false): read-only, one row per line, any length at once.
                ListView {
                    id: lineList
                    objectName: "ncLines"
                    visible: !NcProgram.editable
                    anchors.fill: parent
                    anchors.margins: Theme.borderWidth
                    clip: true
                    model: NcProgram.lines
                    reuseItems: true
                    boundsBehavior: Flickable.StopAtBounds
                    flickableDirection: Flickable.AutoFlickIfNeeded
                    contentWidth: Math.max(width, Theme.controlHeight * 30)
                    ScrollBar.vertical: ScrollBar {}
                    delegate: Item {
                        id: row
                        required property int index
                        required property int lineNumber
                        required property string lineText
                        width: ListView.view.contentWidth
                        height: Math.ceil(fm.height + 2)
                        Rectangle {
                            anchors.fill: parent
                            visible: row.index === NcProgram.currentLine
                            color: Theme.gcodeCurrentLine
                        }
                        Text {
                            width: root.gutterWidth - root.advance
                            height: parent.height
                            horizontalAlignment: Text.AlignRight
                            verticalAlignment: Text.AlignVCenter
                            font: Theme.monoFont
                            textFormat: Text.PlainText
                            color: root.lineMarks[row.index] ? root.markColor(root.lineMarks[row.index])
                                                             : Theme.gcodeLineNumber
                            text: row.lineNumber
                        }
                        Text {
                            x: root.gutterWidth + Theme.spacingXs
                            height: parent.height
                            verticalAlignment: Text.AlignVCenter
                            font: Theme.monoFont
                            textFormat: Text.PlainText
                            color: Theme.gcodeText
                            text: row.lineText
                        }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: NcProgram.selectLine(row.index)
                        }
                    }
                }
            }

            // ---- undo, redo and the current line ----
            Row {
                id: lineRow
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: frame.bottom
                anchors.topMargin: Theme.spacingXs
                spacing: Theme.spacingXs
                Button {
                    id: undoButton
                    objectName: "ncUndo"
                    text: qsTr("Undo")
                    enabled: NcProgram.editable && editor.canUndo
                    toolTipText: qsTr("Undo the last edit (Ctrl+Z)")
                    onClicked: editor.undo()
                }
                Button {
                    id: redoButton
                    objectName: "ncRedo"
                    text: qsTr("Redo")
                    enabled: NcProgram.editable && editor.canRedo
                    toolTipText: qsTr("Redo (Ctrl+Y)")
                    onClicked: editor.redo()
                }
                Button {
                    id: editLargeButton
                    objectName: "ncEditLarge"
                    visible: !NcProgram.editable
                    width: visible ? implicitWidth : 0
                    text: qsTr("Edit anyway")
                    toolTipText: qsTr("A file this large opens read-only. Editing puts it into the editor, which holds "
                                      + "RayCAD for about a second per megabyte")
                    onClicked: NcProgram.editLarge()
                }
                Label {
                    objectName: "ncLineInfo"
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - undoButton.width - redoButton.width - editLargeButton.width - 3 * Theme.spacingXs
                    secondary: true
                    font: Theme.smallFont
                    wrapMode: Text.Wrap
                    maximumLineCount: 3
                    text: NcProgram.busy ? qsTr("Reading…") : NcProgram.lineInfo
                }
            }

            // ---- the timeline ----
            Row {
                id: timeline
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: lineRow.bottom
                anchors.topMargin: Theme.spacingXs
                spacing: Theme.spacingXs
                enabled: NcProgram.moveCount > 0
                ToolButton {
                    id: playButton
                    objectName: "ncPlay"
                    compact: true
                    iconName: NcProgram.playing ? "pause" : "play"
                    toolTipText: NcProgram.playing ? qsTr("Pause") : qsTr("Play through the program")
                    onClicked: NcProgram.togglePlay()
                }
                ToolButton {
                    id: backButton
                    compact: true
                    iconName: "step-back"
                    toolTipText: qsTr("Previous move")
                    onClicked: NcProgram.stepMove(-1)
                }
                ToolButton {
                    id: forwardButton
                    compact: true
                    iconName: "step-forward"
                    toolTipText: qsTr("Next move")
                    onClicked: NcProgram.stepMove(1)
                }
                Slider {
                    id: slider
                    objectName: "ncTimeline"
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - playButton.width - backButton.width - forwardButton.width - allButton.width
                           - fitButton.width - moveLabel.width - 6 * Theme.spacingXs
                    from: 0
                    to: Math.max(1, NcProgram.moveCount - 1)
                    stepSize: 1
                    value: NcProgram.currentMove < 0 ? NcProgram.moveCount - 1 : NcProgram.currentMove
                    onMoved: NcProgram.setCurrentMove(Math.round(value))
                    Accessible.name: qsTr("Timeline")
                }
                Label {
                    id: moveLabel
                    anchors.verticalCenter: parent.verticalCenter
                    width: Theme.controlHeight * 3
                    horizontalAlignment: Text.AlignHCenter
                    secondary: true
                    font: Theme.smallFont
                    text: NcProgram.currentMove < 0 ? qsTr("%1 moves").arg(NcProgram.moveCount)
                          : qsTr("%1 / %2").arg(NcProgram.currentMove + 1).arg(NcProgram.moveCount)
                }
                ToolButton {
                    id: allButton
                    objectName: "ncShowAll"
                    compact: true
                    iconName: "to-end"
                    toolTipText: qsTr("Show the whole program")
                    onClicked: NcProgram.setCurrentMove(-1)
                }
                ToolButton {
                    id: fitButton
                    objectName: "ncFit"
                    compact: true
                    iconName: "search"
                    toolTipText: qsTr("Frame the backplot in the view")
                    onClicked: NcProgram.frame()
                }
            }

            // ---- summary and issues ----
            ListView {
                id: issueList
                objectName: "ncIssues"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: timeline.bottom
                anchors.topMargin: Theme.spacingXs
                // What is left under the timeline; none in a panel too short for it (then the list is not shown).
                height: Math.max(0, content.height - y)
                visible: height >= Theme.controlHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: NcProgram.issues
                ScrollBar.vertical: ScrollBar {}
                header: Column {
                    width: issueList.width
                    spacing: 2
                    Repeater {
                        model: NcProgram.summary
                        delegate: Row {
                            required property var modelData
                            width: issueList.width
                            spacing: Theme.spacingS
                            Label {
                                width: Theme.controlHeight * 4
                                secondary: true
                                font: Theme.smallFont
                                text: modelData.label
                            }
                            Label {
                                width: parent.width - Theme.controlHeight * 4 - Theme.spacingS
                                font: Theme.smallFont
                                wrapMode: Text.Wrap
                                elide: Text.ElideNone
                                text: modelData.value
                            }
                        }
                    }
                    Label {
                        topPadding: Theme.spacingXs
                        font: Theme.strongFont
                        visible: NcProgram.hasReading
                        text: NcProgram.issues.length === 0 ? qsTr("Nothing to report")
                              : qsTr("%1 errors, %2 warnings (click a row to go to its line)")
                                    .arg(NcProgram.errorCount).arg(NcProgram.warningCount)
                    }
                }
                delegate: Item {
                    id: issueRow
                    required property var modelData
                    required property int index
                    width: issueList.width
                    height: issueText.implicitHeight + 4
                    // A row is a link to its line: clicked, or Tab to it and Enter or Space.
                    activeFocusOnTab: true
                    Keys.onReturnPressed: root.goToLine(issueRow.modelData.line - 1)
                    Keys.onEnterPressed: root.goToLine(issueRow.modelData.line - 1)
                    Keys.onSpacePressed: root.goToLine(issueRow.modelData.line - 1)
                    Accessible.role: Accessible.Button
                    Accessible.name: qsTr("Line %1: %2").arg(issueRow.modelData.line).arg(issueText.text)
                    Accessible.onPressAction: root.goToLine(issueRow.modelData.line - 1)
                    Rectangle {
                        anchors.fill: parent
                        color: Theme.selectionFill
                        visible: rowMouse.containsMouse || issueRow.activeFocus
                    }
                    Label {
                        id: issueLine
                        x: 0
                        width: Theme.controlHeight * 1.6
                        font: Theme.smallFont
                        color: root.markColor(issueRow.modelData.severity)
                        text: issueRow.modelData.line
                    }
                    Label {
                        id: issueText
                        x: issueLine.width + Theme.spacingXs
                        width: parent.width - x
                        font: Theme.smallFont
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                        text: (issueRow.modelData.severity === "error" ? qsTr("Error: ")
                               : issueRow.modelData.severity === "warning" ? qsTr("Warning: ") : "")
                              + issueRow.modelData.text
                    }
                    MouseArea {
                        id: rowMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: root.goToLine(issueRow.modelData.line - 1)
                    }
                }
            }
        }
    }
}
