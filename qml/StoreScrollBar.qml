import QtQuick
import QtQuick.Controls as QQC
import org.kde.kirigami as Kirigami

QQC.ScrollBar {
    id: bar
    implicitWidth: 9
    implicitHeight: 9
    minimumSize: Math.min(1, 28 / Math.max(1, orientation === Qt.Vertical ? availableHeight : availableWidth))
    padding: 2
    hoverEnabled: true
    background: null

    contentItem: Rectangle {
        radius: 4
        readonly property color ink: Kirigami.Theme.textColor
        color: Qt.rgba(ink.r, ink.g, ink.b, bar.pressed || bar.hovered ? 0.5 : 0.2)
        visible: bar.size < 1
    }
}
