// The view cube and its view buttons (task T-020), drawn for RayCAD: a flat-shaded cube that turns with the camera,
// in the top-right corner of the free viewport area, and a small axis triad in the bottom-left corner.
// Click a face for that standard view, a corner dot for the view along that diagonal. Fill the shell's
// viewportArea with it; only the cube, its buttons and the triad take input.
import QtQuick
import QtQuick.Shapes
import RayCad.Ui

Item {
    id: root
    objectName: "viewCube"

    // The ViewportItem to steer.
    required property var view
    // How far down the cube and its view buttons reach in the top-right corner: panels on the right go below it.
    readonly property real coverBottom: cubeColumn.visible ? cubeColumn.y + cubeColumn.height : 0
    // T-103: false hides the cube and its buttons (the axis triad stays): the shell does so while the panels on the
    // left of a narrow view would reach them. The standard views stay on the commands and the view's context menu.
    property bool columnShown: true
    // The width of the cube and its view buttons (the shell checks what else is at the top of the view against it).
    readonly property real columnWidth: cubeColumn.width
    // Where the cube starts below the top edge, over the usual margin: the shell moves it down below the selection
    // filter when a narrow view would otherwise put the two side by side over each other.
    property real topInset: 0

    readonly property vector3d camRight: view ? view.viewRight : Qt.vector3d(1, 0, 0)
    readonly property vector3d camUp: view ? view.viewUp : Qt.vector3d(0, 0, 1)
    readonly property vector3d camForward: view ? view.viewForward : Qt.vector3d(0, 1, 0)

    // Faces: the standard view each one shows (the Front view looks along +Y, so its face is the -Y side).
    readonly property var faces: [
        { key: "top", label: qsTr("Top"), n: Qt.vector3d(0, 0, 1) },
        { key: "bottom", label: qsTr("Bottom"), n: Qt.vector3d(0, 0, -1) },
        { key: "front", label: qsTr("Front"), n: Qt.vector3d(0, -1, 0) },
        { key: "back", label: qsTr("Back"), n: Qt.vector3d(0, 1, 0) },
        { key: "right", label: qsTr("Right"), n: Qt.vector3d(1, 0, 0) },
        { key: "left", label: qsTr("Left"), n: Qt.vector3d(-1, 0, 0) }
    ]
    readonly property var corners: [
        Qt.vector3d(1, 1, 1), Qt.vector3d(-1, 1, 1), Qt.vector3d(1, -1, 1), Qt.vector3d(-1, -1, 1),
        Qt.vector3d(1, 1, -1), Qt.vector3d(-1, 1, -1), Qt.vector3d(1, -1, -1), Qt.vector3d(-1, -1, -1)
    ]

    // The four corners of a face, in order around it.
    function faceCorners(n) {
        const axes = n.x !== 0 ? ["y", "z"] : n.y !== 0 ? ["z", "x"] : ["x", "y"]
        const signs = [[-1, -1], [1, -1], [1, 1], [-1, 1]]
        const out = []
        for (let i = 0; i < 4; ++i) {
            const c = Qt.vector3d(n.x, n.y, n.z)
            c[axes[0]] = signs[i][0]
            c[axes[1]] = signs[i][1]
            out.push(c)
        }
        return out
    }

    Column {
        id: cubeColumn
        objectName: "viewCubeColumn"
        visible: root.columnShown
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: Theme.spacingS
        anchors.topMargin: Theme.spacingS + root.topInset
        spacing: Theme.spacingXs

        Item {
            id: cube
            objectName: "viewCubeCube"
            width: Theme.controlHeight * 3
            height: width
            anchors.horizontalCenter: parent.horizontalCenter
            readonly property real cx: width / 2
            readonly property real cy: height / 2
            readonly property real scale3d: width * 0.27

            function px(c) {
                return Qt.point(cx + scale3d * c.dotProduct(root.camRight), cy - scale3d * c.dotProduct(root.camUp))
            }

            Repeater {
                model: root.faces
                delegate: Shape {
                    id: face
                    required property var modelData
                    readonly property real facing: -modelData.n.dotProduct(root.camForward)
                    readonly property var pts: {
                        const cs = root.faceCorners(modelData.n)
                        const p = cs.map(c => cube.px(c))
                        p.push(p[0])
                        return p
                    }
                    objectName: "viewCubeFace." + modelData.key
                    anchors.fill: parent
                    visible: facing > 0.02
                    containsMode: Shape.FillContains
                    preferredRendererType: Shape.CurveRenderer
                    Accessible.role: Accessible.Button
                    Accessible.name: qsTr("%1 view").arg(modelData.label)
                    // T-103: a Tab stop; Enter or Space looks from this side.
                    activeFocusOnTab: true
                    Keys.onReturnPressed: if (root.view) root.view.setStandardView(face.modelData.key)
                    Keys.onEnterPressed: if (root.view) root.view.setStandardView(face.modelData.key)
                    Keys.onSpacePressed: if (root.view) root.view.setStandardView(face.modelData.key)

                    ShapePath {
                        strokeColor: face.activeFocus ? Theme.focusRing : Theme.controlBorder
                        strokeWidth: face.activeFocus ? Theme.focusRingWidth : Theme.borderWidth
                        joinStyle: ShapePath.RoundJoin
                        fillColor: faceHover.hovered ? Theme.controlBgHover : Theme.controlBg
                        PathPolyline {
                            path: face.pts
                        }
                    }
                    HoverHandler {
                        id: faceHover
                    }
                    TapHandler {
                        onTapped: if (root.view) root.view.setStandardView(face.modelData.key)
                    }
                }
            }

            // Face names at the face centres, faded as the face turns away.
            Repeater {
                model: root.faces
                delegate: Text {
                    required property var modelData
                    readonly property real facing: -modelData.n.dotProduct(root.camForward)
                    readonly property point at: cube.px(modelData.n)
                    visible: facing > 0.35
                    opacity: Math.min(1, (facing - 0.35) * 3)
                    x: at.x - width / 2
                    y: at.y - height / 2
                    text: modelData.label
                    font: Theme.smallFont
                    color: Theme.textPrimary
                    Accessible.ignored: true
                }
            }

            Repeater {
                model: root.corners
                delegate: Rectangle {
                    id: corner
                    required property var modelData
                    required property int index
                    readonly property point at: cube.px(modelData)
                    objectName: "viewCubeCorner." + index
                    visible: -modelData.normalized().dotProduct(root.camForward) > 0.3
                    width: Theme.spacingS
                    height: width
                    radius: width / 2
                    x: at.x - width / 2
                    y: at.y - height / 2
                    color: cornerHover.hovered || activeFocus ? Theme.accent : Theme.textSecondary
                    border.width: activeFocus ? Theme.focusRingWidth : 0
                    border.color: Theme.focusRing
                    Accessible.role: Accessible.Button
                    // Which corner: "Top front right view" (the front is the -Y side, as the Front view's face).
                    Accessible.name: qsTr("%1 %2 %3 view").arg(modelData.z > 0 ? qsTr("Top") : qsTr("Bottom"))
                                     .arg(modelData.y < 0 ? qsTr("front") : qsTr("back"))
                                     .arg(modelData.x > 0 ? qsTr("right") : qsTr("left"))
                    // T-103: a Tab stop; Enter or Space looks from this corner.
                    activeFocusOnTab: true
                    function look() {
                        if (root.view)
                            root.view.viewAlong(-modelData.x, -modelData.y, -modelData.z)
                    }
                    Keys.onReturnPressed: look()
                    Keys.onEnterPressed: look()
                    Keys.onSpacePressed: look()

                    HoverHandler {
                        id: cornerHover
                    }
                    TapHandler {
                        onTapped: corner.look()
                    }
                }
            }
        }

        PanelBase {
            objectName: "viewButtons"
            anchors.horizontalCenter: parent.horizontalCenter
            width: viewButtons.implicitWidth + 2 * Theme.spacingXs
            height: viewButtons.implicitHeight + 2 * Theme.spacingXs

            Row {
                id: viewButtons
                anchors.centerIn: parent
                spacing: Theme.spacingXs / 2

                ToolButton {
                    objectName: "fitAllButton"
                    compact: true
                    text: qsTr("Fit")
                    toolTipText: qsTr("Fit everything in the view (F)")
                    onClicked: if (root.view) root.view.fitAll()
                }
                ToolButton {
                    objectName: "isoViewButton"
                    compact: true
                    text: qsTr("Iso")
                    toolTipText: qsTr("Isometric view (0)")
                    onClicked: if (root.view) root.view.setStandardView("iso")
                }
                ToolButton {
                    objectName: "projectionButton"
                    compact: true
                    text: root.view && root.view.perspective ? qsTr("Persp") : qsTr("Ortho")
                    toolTipText: root.view && root.view.perspective
                                 ? qsTr("Perspective projection (switch to orthographic, P)")
                                 : qsTr("Orthographic projection (switch to perspective, P)")
                    onClicked: if (root.view) root.view.toggleProjection()
                }
            }
        }
    }

    // Axis triad: the world X, Y and Z directions as the camera sees them.
    Item {
        id: triad
        objectName: "axisTriad"
        width: Theme.controlHeight * 2
        height: width
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        readonly property real cx: width / 2
        readonly property real cy: height / 2
        readonly property real len: width * 0.32
        Accessible.ignored: true

        function end(axis) {
            return Qt.point(cx + len * axis.dotProduct(root.camRight), cy - len * axis.dotProduct(root.camUp))
        }
        readonly property point ex: end(Qt.vector3d(1, 0, 0))
        readonly property point ey: end(Qt.vector3d(0, 1, 0))
        readonly property point ez: end(Qt.vector3d(0, 0, 1))

        Shape {
            anchors.fill: parent
            preferredRendererType: Shape.CurveRenderer
            ShapePath {
                strokeColor: Theme.axisX
                strokeWidth: Theme.lineThinPx
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                startX: triad.cx
                startY: triad.cy
                PathLine {
                    x: triad.ex.x
                    y: triad.ex.y
                }
            }
            ShapePath {
                strokeColor: Theme.axisY
                strokeWidth: Theme.lineThinPx
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                startX: triad.cx
                startY: triad.cy
                PathLine {
                    x: triad.ey.x
                    y: triad.ey.y
                }
            }
            ShapePath {
                strokeColor: Theme.axisZ
                strokeWidth: Theme.lineThinPx
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                startX: triad.cx
                startY: triad.cy
                PathLine {
                    x: triad.ez.x
                    y: triad.ez.y
                }
            }
        }
        Text {
            text: "X"
            font: Theme.smallFont
            // T-103: the letter in the text colour, with a halo of the view's colour where it crosses another axis's
            // line (4.5:1 in both themes); the line keeps the axis colour.
            color: Theme.textPrimary
            style: Text.Outline
            styleColor: Theme.viewportBgBottom
            x: triad.ex.x + (triad.ex.x - triad.cx) * 0.25 - width / 2
            y: triad.ex.y + (triad.ex.y - triad.cy) * 0.25 - height / 2
        }
        Text {
            text: "Y"
            font: Theme.smallFont
            // T-103: the letter in the text colour, with a halo of the view's colour where it crosses another axis's
            // line (4.5:1 in both themes); the line keeps the axis colour.
            color: Theme.textPrimary
            style: Text.Outline
            styleColor: Theme.viewportBgBottom
            x: triad.ey.x + (triad.ey.x - triad.cx) * 0.25 - width / 2
            y: triad.ey.y + (triad.ey.y - triad.cy) * 0.25 - height / 2
        }
        Text {
            text: "Z"
            font: Theme.smallFont
            // T-103: the letter in the text colour, with a halo of the view's colour where it crosses another axis's
            // line (4.5:1 in both themes); the line keeps the axis colour.
            color: Theme.textPrimary
            style: Text.Outline
            styleColor: Theme.viewportBgBottom
            x: triad.ez.x + (triad.ez.x - triad.cx) * 0.25 - width / 2
            y: triad.ez.y + (triad.ez.y - triad.cy) * 0.25 - height / 2
        }
    }
}
