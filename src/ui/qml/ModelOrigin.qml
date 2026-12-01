// The model origin over the 3D view: a dot at world (0, 0, 0) and its X, Y and Z axes in the axis colours, as the
// camera sees them. One size on screen whatever the zoom (the axes are foreshortened as the view turns, like the
// view cube's triad), drawn over the model so it is never hidden inside a part.
//
// It is an overlay of its own, not a viewport item: it takes no part in fit all, the model's bounds or picking (no
// pointer handling: clicks go through to the view), and it repaints only when the camera, the size or the setting
// changes (an idle view draws no frames). Shown per workspace by the view.origin.model / view.origin.cam settings
// (view.toggleOrigin, Commands.originKey).
import QtQuick
import QtQuick.Shapes
import RayCad.Ui

Item {
    id: root
    objectName: "modelOrigin"

    // The ViewportItem.
    property var view: null
    readonly property bool shown: AppSettings.values[Commands.originKey(AppContext.workspace)] === true
    // The origin in this item's coordinates (undefined when it is behind the camera); re-read whenever the camera
    // moves (viewRight notifies on every camera change) or the view's size changes.
    readonly property var at: {
        if (!view)
            return undefined
        view.viewRight
        view.width
        view.height
        return view.projectWorld(0, 0, 0)
    }
    readonly property real len: Theme.controlHeight * 1.25

    visible: shown && at !== undefined && at !== null
    Accessible.ignored: true

    function end(axis) {
        if (!view || !at)
            return Qt.point(0, 0)
        return Qt.point(at.x + len * axis.dotProduct(view.viewRight), at.y - len * axis.dotProduct(view.viewUp))
    }
    readonly property point ex: end(Qt.vector3d(1, 0, 0))
    readonly property point ey: end(Qt.vector3d(0, 1, 0))
    readonly property point ez: end(Qt.vector3d(0, 0, 1))

    Shape {
        anchors.fill: parent
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeColor: Theme.axisX
            strokeWidth: Theme.lineThinPx * 1.5
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            startX: root.at ? root.at.x : 0
            startY: root.at ? root.at.y : 0
            PathLine {
                x: root.ex.x
                y: root.ex.y
            }
        }
        ShapePath {
            strokeColor: Theme.axisY
            strokeWidth: Theme.lineThinPx * 1.5
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            startX: root.at ? root.at.x : 0
            startY: root.at ? root.at.y : 0
            PathLine {
                x: root.ey.x
                y: root.ey.y
            }
        }
        ShapePath {
            strokeColor: Theme.axisZ
            strokeWidth: Theme.lineThinPx * 1.5
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            startX: root.at ? root.at.x : 0
            startY: root.at ? root.at.y : 0
            PathLine {
                x: root.ez.x
                y: root.ez.y
            }
        }
    }
    // The origin's dot: the text colour with a halo of the view's colour, readable on any face behind it.
    Rectangle {
        objectName: "modelOriginDot"
        readonly property real size: Theme.spacingS
        width: size
        height: size
        radius: size / 2
        x: (root.at ? root.at.x : 0) - size / 2
        y: (root.at ? root.at.y : 0) - size / 2
        color: Theme.textPrimary
        border.width: Theme.borderWidth
        border.color: Theme.viewportBgBottom
    }
}
