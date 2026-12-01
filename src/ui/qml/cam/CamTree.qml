// The CAM tree (task T-044; CamTreeModel, cam/setup_tree.h): the left panel's content in the CAM workspace. One row per
// setup, in program order, and under each its operations, in order: name, type and a status badge (up to date, stale,
// generating with its progress, failed or broken reference with the reason under the row and in the warning mark's
// tooltip, suppressed, not generated: toolpaths are not saved, so a document opened anew starts so). Click makes a row current; double-click (or Enter) edits it: a setup opens the setup panel,
// an operation goes to the operation panel (T-045). F2 renames, Delete deletes, the arrows on a hovered row move it,
// the switch suppresses an operation. While there is no setup the tree says how to start.
import QtQuick
import RayCad.Ui

Item {
    id: root
    objectName: "camTree"
    // T-045: the operation panel hears the tree's edit requests from its start (CamOperation connects to them).
    readonly property bool operationPanelOpen: CamOperation.active

    Connections {
        target: CamTreeModel
        function onRenameRequested(row) {
            const item = rows.itemAt(row)
            if (item)
                item.startRename()
        }
    }

    // A row's tool button: in its place whether shown or not (`shown` only fades it in and lets it take clicks).
    component RowTool: ToolButton {
        property bool shown: true
        anchors.verticalCenter: parent ? parent.verticalCenter : undefined
        compact: true
        opacity: shown ? 1 : 0
        enabled: shown
        Accessible.ignored: !shown
    }

    // The badge's colour: a dot beside the status text.
    function badgeColor(status) {
        return status === "upToDate" ? Theme.success
             : status === "stale" || status === "notGenerated" ? Theme.warning
             : status === "generating" ? Theme.accent
             : status === "failed" || status === "broken" ? Theme.error
             : Theme.textDisabled
    }

    Flickable {
        id: flick
        objectName: "camTreeScroll"
        anchors.fill: parent
        anchors.topMargin: Theme.spacingXs
        anchors.bottomMargin: Theme.spacingXs
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        contentHeight: content.implicitHeight
        interactive: contentHeight > height
        ScrollBar.vertical: ScrollBar {}

        Column {
            id: content
            width: flick.width

            TreeRow {
                objectName: "setupsHeader"
                visible: CamTreeModel.setupCount > 0
                width: content.width
                text: qsTr("Setups")
                secondaryText: String(CamTreeModel.setupCount)
                font: Theme.strongFont
                rightPadding: rightInset + Theme.spacingS + newSetup.width + fixturesButton.width
                              + (regenerateButton.visible ? regenerateButton.width + Theme.spacingXs : 0)
                              + 2 * Theme.spacingXs
                // T-083: every out-of-date toolpath regenerated in one action (toolpaths.regenerateStale), while there
                // are any: the count is on the button, each stale row says so in amber.
                ToolButton {
                    id: regenerateButton
                    objectName: "camTreeRegenerate"
                    visible: References.staleCount > 0
                    anchors.right: fixturesButton.left
                    anchors.rightMargin: Theme.spacingXs
                    anchors.verticalCenter: parent.verticalCenter
                    compact: true
                    iconName: "refresh"
                    text: String(References.staleCount)
                    toolTipText: qsTr("Regenerate the %1 out-of-date toolpaths").arg(References.staleCount)
                                 + (Shortcuts.revision >= 0 && Shortcuts.shortcutText("toolpaths.regenerateStale") !== ""
                                    ? " (" + Shortcuts.shortcutText("toolpaths.regenerateStale") + ")" : "")
                    onClicked: Commands.trigger("toolpaths.regenerateStale")
                }
                // T-077: the fixtures panel (vise, parallels, your own STEP), left of New setup.
                ToolButton {
                    id: fixturesButton
                    objectName: "camTreeFixtures"
                    anchors.right: newSetup.left
                    anchors.rightMargin: Theme.spacingXs
                    anchors.verticalCenter: parent.verticalCenter
                    compact: true
                    iconName: "lock"
                    checked: CamFixtures.shown
                    toolTipText: qsTr("Fixtures") + (Shortcuts.revision >= 0 && Shortcuts.shortcutText("cam.fixtures.open") !== ""
                                                     ? " (" + Shortcuts.shortcutText("cam.fixtures.open") + ")" : "")
                    Accessible.name: qsTr("Fixtures")
                    onClicked: CamFixtures.shown ? CamFixtures.close() : Commands.trigger("cam.fixtures.open")
                }
                ToolButton {
                    id: newSetup
                    objectName: "camTreeNewSetup"
                    anchors.right: parent.right
                    anchors.rightMargin: parent.rightInset + Theme.spacingXs
                    anchors.verticalCenter: parent.verticalCenter
                    compact: true
                    iconName: "plus"
                    enabled: !CamSetup.active || CamSetup.editing
                    toolTipText: qsTr("New setup") + (Shortcuts.revision >= 0 && Shortcuts.shortcutText("cam.tool.newSetup") !== ""
                                                       ? " (" + Shortcuts.shortcutText("cam.tool.newSetup") + ")" : "")
                    onClicked: Commands.trigger("cam.tool.newSetup")
                }
            }

            FocusScope {
                id: scope
                objectName: "camTreeList"
                visible: CamTreeModel.count > 0
                width: content.width
                height: rowColumn.implicitHeight
                activeFocusOnTab: true
                Accessible.role: Accessible.Tree
                Accessible.name: qsTr("Setups and operations")

                // Gap 5: the clipboard keys are the tree's while it has the focus (a text field keeps its own).
                Keys.onShortcutOverride: event => {
                    if ((event.modifiers & Qt.ControlModifier) && !(event.modifiers & (Qt.AltModifier | Qt.ShiftModifier))
                            && (event.key === Qt.Key_C || event.key === Qt.Key_X || event.key === Qt.Key_V
                                || event.key === Qt.Key_D))
                        event.accepted = true
                }
                Keys.onPressed: event => {
                    const cur = CamTreeModel.currentIndex
                    const ctrl = (event.modifiers & Qt.ControlModifier) && !(event.modifiers & (Qt.AltModifier | Qt.ShiftModifier))
                    if (ctrl && event.key === Qt.Key_C) {
                        Commands.trigger("cam.tree.copy")
                        event.accepted = true
                    } else if (ctrl && event.key === Qt.Key_X) {
                        Commands.trigger("cam.tree.cut")
                        event.accepted = true
                    } else if (ctrl && event.key === Qt.Key_V) {
                        Commands.trigger("cam.tree.paste")
                        event.accepted = true
                    } else if (ctrl && event.key === Qt.Key_D) {
                        Commands.trigger("cam.tree.duplicate")
                        event.accepted = true
                    } else if (event.key === Qt.Key_F2 && cur >= 0) {
                        rows.itemAt(cur).startRename()
                        event.accepted = true
                    } else if ((event.key === Qt.Key_Delete || event.key === Qt.Key_Backspace) && cur >= 0) {
                        CamTreeModel.remove(cur)
                        event.accepted = true
                    } else if (event.key === Qt.Key_Down) {
                        CamTreeModel.currentIndex = Math.min(CamTreeModel.count - 1, cur + 1)
                        event.accepted = true
                    } else if (event.key === Qt.Key_Up) {
                        CamTreeModel.currentIndex = Math.max(0, cur - 1)
                        event.accepted = true
                    } else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && cur >= 0) {
                        CamTreeModel.edit(cur)
                        event.accepted = true
                    } else if ((event.key === Qt.Key_Right || event.key === Qt.Key_Left) && cur >= 0) {
                        const r = CamTreeModel.get(cur)
                        if (r.rowKind === "setup" && r.expanded === (event.key === Qt.Key_Left))
                            CamTreeModel.toggleExpanded(cur)
                        event.accepted = true
                    }
                }

                Column {
                    id: rowColumn
                    width: parent.width

                    Repeater {
                        id: rows
                        model: CamTreeModel
                        delegate: Item {
                            id: row
                            required property int index
                            required property string rowKind
                            required property string rowType // gap B3: an operation's type, for its icon
                            required property string rowId
                            required property string rowName
                            required property string rowDetail
                            required property string status
                            required property string statusText
                            required property string message
                            required property string warnings // after M3: an up-to-date toolpath's, one per line
                            required property real progress
                            required property bool suppressed
                            required property int rowDepth
                            required property bool expanded
                            required property bool canMoveUp
                            required property bool canMoveDown
                            required property string rowTemplate // T-057: the template it came from, "" none
                            required property string cycleTime    // T-059: a setup's estimate, "est. h:mm:ss"
                            required property string cycleTimeTip // and in full, with what it assumed
                            required property bool selected       // gap 5: one of the selected rows
                            required property int trimEdits       // gap B16: its toolpath edits
                            required property string notes        // gap B16: what its edits did (neutral)

                            readonly property bool isSetup: rowKind === "setup"
                            readonly property bool current: CamTreeModel.currentIndex === index
                            readonly property bool bad: status === "failed" || status === "broken"
                            // Generated, with something the generator warns of (amber, under the row as a failure's
                            // reason is).
                            readonly property bool warned: !bad && warnings !== ""
                            readonly property bool marked: bad || warned
                            // Anywhere on the row, its tool buttons included (a passive handler, unlike the
                            // MouseArea's own hover, which a button under the pointer takes).
                            readonly property bool hovered: rowHover.hovered
                            property bool renaming: false

                            function startRename() {
                                renaming = true
                                nameField.text = rowName
                                nameField.forceActiveFocus()
                                nameField.selectAll()
                            }
                            function endRename() {
                                renaming = false
                                nameField.focus = false
                            }

                            objectName: (isSetup ? "setupRow." : "operationRow.") + index
                            width: rowColumn.width
                            implicitHeight: main.height + (details.visible ? details.implicitHeight + Theme.spacingXs : 0)
                                            + (notesLine.visible ? notesLine.implicitHeight + Theme.spacingXs : 0)
                            height: implicitHeight
                            Accessible.role: Accessible.TreeItem
                            Accessible.name: rowName + (statusText !== "" ? ", " + statusText : "")
                                             + (warned ? ", " + qsTr("with warnings") : "")
                                             + (rowTemplate !== "" ? ", " + qsTr("from template %1").arg(rowTemplate) : "")
                            Accessible.selected: current

                            Rectangle {
                                anchors.fill: parent
                                anchors.leftMargin: Theme.spacingXs
                                anchors.rightMargin: Theme.spacingXs
                                radius: Theme.radiusSmall
                                color: row.current || row.selected ? Theme.selectionFill
                                       : row.hovered ? Theme.controlBgHover : "transparent"
                                Rectangle {
                                    visible: row.current
                                    width: Theme.focusRingWidth
                                    height: parent.height - 2 * Theme.spacingXs
                                    radius: width / 2
                                    anchors.verticalCenter: parent.verticalCenter
                                    x: Theme.borderWidth
                                    color: Theme.selection
                                }
                            }

                            HoverHandler {
                                id: rowHover
                            }
                            MouseArea {
                                id: mouse
                                anchors.fill: parent
                                hoverEnabled: true
                                acceptedButtons: Qt.LeftButton
                                onPressed: mouse => {
                                    // Gap 5: Ctrl+click adds or removes a row, Shift+click selects a range.
                                    CamTreeModel.select(row.index, mouse.modifiers)
                                    scope.forceActiveFocus()
                                }
                                onDoubleClicked: CamTreeModel.edit(row.index)
                            }

                            Item {
                                id: main
                                width: parent.width
                                height: Theme.rowHeight

                                Icon {
                                    id: chevron
                                    visible: row.isSetup
                                    x: Theme.spacingXs + Theme.spacingXs
                                    anchors.verticalCenter: parent.verticalCenter
                                    name: row.expanded ? "chevron-down" : "chevron-right"
                                    color: Theme.textSecondary
                                    TapHandler {
                                        onTapped: CamTreeModel.toggleExpanded(row.index)
                                    }
                                }
                                Icon {
                                    id: icon
                                    x: Theme.spacingXs + Theme.spacingS + Theme.spacingL * (row.rowDepth + 1)
                                    anchors.verticalCenter: parent.verticalCenter
                                    // Gap B3: the 3D types have icons of their own (icons.js "op-<type>").
                                    name: row.isSetup ? "cube"
                                          : ["adaptive3d", "parallel3d", "waterline3d", "scallop3d", "pencil3d",
                                             "flatarea3d"].indexOf(row.rowType) >= 0
                                            ? "op-" + row.rowType : "sliders"
                                    color: row.bad ? Theme.error : Theme.textSecondary
                                }
                                Text {
                                    objectName: "camRowName"
                                    visible: !row.renaming
                                    anchors.left: icon.right
                                    anchors.leftMargin: Theme.spacingXs
                                    // Clear of the slot and of the warning mark beside it, however wide the badge.
                                    anchors.right: slot.left
                                    anchors.rightMargin: Theme.spacingXs + (row.marked ? warning.width + Theme.spacingXs : 0)
                                                         + (trimMark.visible ? trimMark.width + Theme.spacingXs : 0)
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: row.rowName
                                    font.family: Theme.uiFont.family
                                    font.pixelSize: Theme.uiFont.pixelSize
                                    font.strikeout: row.suppressed
                                    color: row.suppressed ? Theme.textSecondary : Theme.textPrimary
                                    elide: Text.ElideRight
                                    textFormat: Text.PlainText
                                    // T-059: the cycle-time estimate of the operation or setup, in full.
                                    readonly property bool hovered: nameHover.hovered
                                    HoverHandler {
                                        id: nameHover
                                    }
                                    HoverToolTip {
                                        text: row.cycleTimeTip
                                    }
                                }
                                TextField {
                                    id: nameField
                                    objectName: "camRowRename." + row.index
                                    visible: row.renaming
                                    anchors.left: icon.right
                                    anchors.leftMargin: Theme.spacingXs
                                    anchors.right: parent.right
                                    anchors.rightMargin: Theme.spacingS
                                    anchors.verticalCenter: parent.verticalCenter
                                    Accessible.name: qsTr("New name of %1").arg(row.rowName)
                                    function accept() {
                                        CamTreeModel.rename(row.index, text)
                                        row.endRename()
                                    }
                                    Keys.onReturnPressed: event => {
                                        accept()
                                        event.accepted = true
                                    }
                                    Keys.onEnterPressed: event => {
                                        accept()
                                        event.accepted = true
                                    }
                                    Keys.onEscapePressed: event => {
                                        row.endRename()
                                        event.accepted = true
                                    }
                                    onActiveFocusChanged: if (!activeFocus && row.renaming) row.endRename()
                                }

                                // The right end of the row: the status badge, and in its place while the pointer is
                                // on the row the row's tools (a new operation and Post for setups, T-045 and T-047;
                                // move up and down; suppress for operations), each at a fixed place from the right
                                // edge, kept while hidden (only its opacity changes). The slot is as wide as the wider
                                // of the two whether or not the pointer is there, so the name never moves or shortens
                                // when the tools appear, and no tool ever comes up under a name the pointer is on.
                                Item {
                                    id: slot
                                    objectName: "camRowSlot." + row.index
                                    anchors.right: parent.right
                                    anchors.rightMargin: Theme.spacingS
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: Math.max(badge.implicitWidth, rowTools.implicitWidth)
                                    height: Math.max(badge.implicitHeight, rowTools.implicitHeight)
                                    visible: !row.renaming

                                    // The badge: a dot in the status colour and the status.
                                    Row {
                                        id: badge
                                        objectName: "camRowBadge." + row.index
                                        visible: row.status !== "" && !row.hovered
                                        anchors.right: parent.right
                                        anchors.verticalCenter: parent.verticalCenter
                                        spacing: Theme.spacingXs
                                        Rectangle {
                                            width: Theme.spacingS
                                            height: width
                                            radius: width / 2
                                            anchors.verticalCenter: parent.verticalCenter
                                            color: root.badgeColor(row.status)
                                            Accessible.ignored: true
                                        }
                                        Text {
                                            objectName: "camRowStatus"
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: row.statusText
                                            font: Theme.smallFont
                                            color: row.bad ? (row.current ? Theme.textPrimary : Theme.error) : Theme.textSecondary
                                            textFormat: Text.PlainText
                                        }
                                    }
                                    Row {
                                        id: rowTools
                                        objectName: "camRowTools." + row.index
                                        anchors.right: parent.right
                                        anchors.verticalCenter: parent.verticalCenter
                                        spacing: Theme.spacingXs

                                        RowTool {
                                            objectName: "camRowNewOperation." + row.index
                                            visible: row.isSetup
                                            shown: row.hovered
                                            iconName: "plus"
                                            toolTipText: qsTr("New operation in this setup (Shift+O)")
                                            onClicked: CamOperation.startFor(row.rowId)
                                        }
                                        RowTool {
                                            objectName: "camRowPost." + row.index
                                            visible: row.isSetup
                                            shown: row.hovered
                                            iconName: "post"
                                            toolTipText: qsTr("Post this setup (Ctrl+P)")
                                            onClicked: CamPost.open(row.rowId)
                                        }
                                        // T-076: the setup sheet, beside posting.
                                        RowTool {
                                            objectName: "camRowSheet." + row.index
                                            visible: row.isSetup
                                            shown: row.hovered
                                            iconName: "document"
                                            toolTipText: qsTr("Setup sheet for the operator (Ctrl+Shift+P)")
                                            onClicked: CamSheet.open(row.rowId)
                                        }
                                        // T-057: operation templates.
                                        RowTool {
                                            objectName: "camRowTemplates." + row.index
                                            visible: row.isSetup
                                            shown: row.hovered
                                            iconName: "template"
                                            toolTipText: qsTr("Apply operation templates to this setup's holes")
                                            onClicked: CamTemplates.open(row.rowId)
                                        }
                                        RowTool {
                                            objectName: "camRowSaveTemplate." + row.index
                                            visible: !row.isSetup
                                            shown: row.hovered
                                            iconName: "template"
                                            toolTipText: qsTr("Save this operation as a template")
                                            onClicked: CamTemplates.openSave(row.rowId)
                                        }
                                        RowTool {
                                            objectName: "camRowReapply." + row.index
                                            visible: !row.isSetup && row.rowTemplate !== ""
                                            shown: row.hovered
                                            iconName: "refresh"
                                            toolTipText: qsTr("Re-apply template %1 to this operation").arg(row.rowTemplate)
                                            onClicked: CamTemplates.reapply(row.rowId)
                                        }
                                        RowTool {
                                            objectName: "camRowUp." + row.index
                                            shown: row.hovered && row.canMoveUp
                                            iconName: "chevron-up"
                                            toolTipText: qsTr("Move up")
                                            onClicked: CamTreeModel.moveUp(row.index)
                                        }
                                        RowTool {
                                            objectName: "camRowDown." + row.index
                                            shown: row.hovered && row.canMoveDown
                                            iconName: "chevron-down"
                                            toolTipText: qsTr("Move down")
                                            onClicked: CamTreeModel.moveDown(row.index)
                                        }
                                        RowTool {
                                            objectName: "camRowSuppress." + row.index
                                            visible: !row.isSetup
                                            shown: row.hovered
                                            iconName: "suppress"
                                            checked: row.suppressed
                                            toolTipText: row.suppressed ? qsTr("Unsuppress") : qsTr("Suppress (switch off)")
                                            onClicked: CamTreeModel.setSuppressed(row.index, !row.suppressed)
                                        }
                                    }
                                }

                                // Gap B16: an operation whose toolpath has passes or regions removed: a mark beside
                                // the warning mark (its tooltip says how many edits).
                                Item {
                                    id: trimMark
                                    objectName: "camRowTrimmed." + row.index
                                    visible: !row.isSetup && row.trimEdits > 0 && !row.renaming
                                    x: marks.x - (row.marked ? width + Theme.spacingXs : 0) - width - Theme.spacingXs
                                    width: Theme.iconSize
                                    height: Theme.iconSize
                                    anchors.verticalCenter: parent.verticalCenter
                                    readonly property bool hovered: trimHover.hovered
                                    readonly property bool pressed: false
                                    Icon {
                                        anchors.fill: parent
                                        name: "path-trim"
                                        color: Theme.textSecondary
                                    }
                                    HoverHandler {
                                        id: trimHover
                                    }
                                    HoverToolTip {
                                        target: trimMark
                                        text: row.trimEdits === 1
                                              ? qsTr("Trimmed: 1 toolpath edit (a pass or region removed)")
                                              : qsTr("Trimmed: %1 toolpath edits (passes or regions removed)")
                                                    .arg(row.trimEdits)
                                    }
                                }

                                // The warning mark, right beside the badge (or beside the row's tools while they are
                                // in its place), whatever the slot's width: its tooltip says why the row failed, or
                                // (amber) what the generator warns of.
                                Item {
                                    id: marks
                                    objectName: "camRowMarks." + row.index
                                    x: slot.x + (badge.visible ? badge.x : rowTools.x) - width - Theme.spacingXs
                                    width: Theme.iconSize
                                    height: Theme.iconSize
                                    anchors.verticalCenter: parent.verticalCenter
                                    visible: !row.renaming

                                    Item {
                                        id: warning
                                        objectName: "camRowWarning." + row.index
                                        visible: row.marked
                                        anchors.fill: parent
                                        readonly property bool hovered: warnHover.hovered
                                        readonly property bool pressed: false
                                        Icon {
                                            anchors.fill: parent
                                            name: "warning"
                                            color: row.bad ? Theme.error : Theme.warning
                                        }
                                        HoverHandler {
                                            id: warnHover
                                        }
                                        HoverToolTip {
                                            target: warning
                                            text: row.warned ? row.warnings
                                                  : row.message !== "" ? row.message : row.statusText
                                        }
                                    }
                                }
                            }

                            // What the setup is on, or why the row failed, or (T-057) the template an operation came
                            // from; after M3, before that, what its generator warns of (amber).
                            Label {
                                id: details
                                objectName: "camRowDetails." + row.index
                                visible: row.bad ? row.message !== ""
                                                 : row.isSetup ? row.rowDetail !== ""
                                                 : row.rowTemplate !== "" || row.warned
                                anchors.top: main.bottom
                                x: icon.x
                                width: row.width - x - Theme.spacingS
                                wrapMode: Text.Wrap
                                elide: Text.ElideNone
                                maximumLineCount: 4
                                font: Theme.smallFont
                                // T-103: on the selected row the error colour is under 4.5:1; the row's status says it is bad.
                                color: row.bad ? (row.current ? Theme.textPrimary : Theme.error)
                                       : row.warned ? Theme.warning : Theme.textSecondary
                                // T-059: a setup's cycle-time estimate on a line of its own; in full in the tooltip.
                                // T-057: an operation's template.
                                text: row.bad ? row.message
                                      : row.isSetup ? row.rowDetail + (row.cycleTime !== "" ? "\n" + row.cycleTime : "")
                                                      + (row.warned ? "\n" + row.warnings : "") // B6: tool changes
                                      : (row.warned ? row.warnings : "")
                                        + (row.warned && row.rowTemplate !== "" ? "\n" : "")
                                        + (row.rowTemplate !== "" ? qsTr("From template %1").arg(row.rowTemplate) : "")
                                readonly property bool hovered: detailsHover.hovered
                                HoverHandler {
                                    id: detailsHover
                                }
                                HoverToolTip {
                                    text: row.bad ? "" : row.cycleTimeTip
                                }
                            }

                            // Gap B16: what the operation's toolpath edits did ("Trimmed: 1 pass removed: ..."), in
                            // the neutral colour: a note, not a warning (no warning mark; src/cam/toolpath_edit.h).
                            Label {
                                id: notesLine
                                objectName: "camRowNotes." + row.index
                                visible: !row.bad && !row.isSetup && row.notes !== ""
                                anchors.top: details.visible ? details.bottom : main.bottom
                                anchors.topMargin: details.visible ? Theme.spacingXs : 0
                                x: icon.x
                                width: row.width - x - Theme.spacingS
                                wrapMode: Text.Wrap
                                elide: Text.ElideRight
                                maximumLineCount: 2
                                font: Theme.smallFont
                                color: Theme.textSecondary
                                text: row.notes
                                readonly property bool hovered: notesHover.hovered
                                HoverHandler {
                                    id: notesHover
                                }
                                HoverToolTip {
                                    text: notesLine.truncated ? row.notes : ""
                                }
                            }
                        }
                    }
                }
            }

            // Why a tree action was refused.
            Item {
                visible: CamTreeModel.message !== ""
                width: content.width
                height: treeMessage.implicitHeight + Theme.spacingS
                Label {
                    id: treeMessage
                    objectName: "camTreeMessage"
                    x: Theme.spacingS
                    width: parent.width - 2 * Theme.spacingS - dismiss.width
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    font: Theme.smallFont
                    color: Theme.error
                    text: CamTreeModel.message
                }
                ToolButton {
                    id: dismiss
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.spacingXs
                    compact: true
                    iconName: "close"
                    toolTipText: qsTr("Dismiss")
                    onClicked: CamTreeModel.dismissMessage()
                }
            }
            // Gap B16: what Apply or Clear of the trim mode did (or why it failed), while the mode is closed.
            Item {
                visible: !CamTrim.active && CamTrim.message !== ""
                width: content.width
                height: trimMessage.implicitHeight + Theme.spacingS
                Label {
                    id: trimMessage
                    objectName: "camTreeTrimMessage"
                    x: Theme.spacingS
                    width: parent.width - 2 * Theme.spacingS - trimDismiss.width
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    font: Theme.smallFont
                    color: Theme.textSecondary
                    text: CamTrim.message
                }
                ToolButton {
                    id: trimDismiss
                    objectName: "camTreeTrimDismiss"
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.spacingXs
                    compact: true
                    iconName: "close"
                    toolTipText: qsTr("Dismiss")
                    onClicked: CamTrim.dismissMessage()
                }
            }
            // T-057: what a template action started from a row did (re-apply), while the template panel is closed.
            Item {
                visible: !CamTemplates.shown && CamTemplates.status !== ""
                width: content.width
                height: templatesMessage.implicitHeight + Theme.spacingS
                Label {
                    id: templatesMessage
                    objectName: "camTreeTemplatesMessage"
                    x: Theme.spacingS
                    width: parent.width - 2 * Theme.spacingS - templatesDismiss.width
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    font: Theme.smallFont
                    color: CamTemplates.statusIsError ? Theme.error : Theme.textSecondary
                    text: CamTemplates.status
                }
                ToolButton {
                    id: templatesDismiss
                    objectName: "camTreeTemplatesDismiss"
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.spacingXs
                    compact: true
                    iconName: "close"
                    toolTipText: qsTr("Dismiss")
                    onClicked: CamTemplates.dismissStatus()
                }
            }
        }
    }

    // Gap 5: right-click (or the Menu key) in the tree: the CAM tree's menu (kMenuBar "camTree": edit, generate, cut,
    // copy, paste, duplicate, delete, suppress, move). A click on a row that is not selected selects it first.
    ContextMenu {
        objectName: "camTreeContextMenu"
        anchors.fill: parent
        menuName: "camTree"
        onAboutToOpen: (x, y) => {
            const p = mapToItem(rowColumn, x, y)
            const item = rowColumn.childAt(p.x, p.y)
            if (item && item.index !== undefined && !item.selected)
                CamTreeModel.select(item.index, 0)
            if (CamTreeModel.count > 0)
                scope.forceActiveFocus()
        }
    }

    // No setup yet: how to start.
    Column {
        objectName: "camTreeEmpty"
        visible: CamTreeModel.setupCount === 0
        anchors.centerIn: parent
        width: parent.width - 2 * Theme.spacingL
        spacing: Theme.spacingM
        Label {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            secondary: true
            objectName: "camTreeEmptyText"
            text: !Session.hasDocument ? qsTr("Open or import a part, then add a setup here.")
                  : CamSetup.active ? qsTr("The new setup is being made in its panel: click the top face of the part and an origin on the stock, then OK.")
                  : qsTr("No setups yet. Add one, then click the top face of the part and an origin on the stock.")
        }
        // Not while the setup panel is making one: the panel is where it goes on.
        Button {
            objectName: "camTreeEmptyNewSetup"
            anchors.horizontalCenter: parent.horizontalCenter
            visible: Session.hasDocument && !CamSetup.active
            primary: true
            iconName: "plus"
            text: qsTr("New setup")
            onClicked: Commands.trigger("cam.tool.newSetup")
        }
    }
}
