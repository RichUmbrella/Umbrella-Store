import QtQuick
import QtQuick.Controls as QQC
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

T.Switch {
    id: control
    readonly property color ink: Kirigami.Theme.textColor
    readonly property color accent: Kirigami.Theme.highlightColor
    implicitWidth: implicitContentWidth + leftPadding + rightPadding
    implicitHeight: Math.max(28, implicitContentHeight)
    spacing: 12
    hoverEnabled: true
    indicator: Rectangle {
        y: (control.height - height) / 2
        width: 38
        height: 22
        radius: 11
        color: control.checked ? control.accent : Qt.rgba(control.ink.r, control.ink.g, control.ink.b, control.hovered ? 0.2 : 0.13)
        border.width: control.visualFocus ? 2 : 0
        border.color: control.checked ? control.ink : control.accent
        opacity: control.enabled ? 1 : 0.5
        Behavior on color { ColorAnimation { duration: Kirigami.Units.shortDuration } }
        Rectangle {
            x: control.checked ? parent.width - width - 3 : 3
            anchors.verticalCenter: parent.verticalCenter
            width: 16
            height: 16
            radius: 8
            color: control.checked ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
            Behavior on x { NumberAnimation { duration: Kirigami.Units.shortDuration; easing.type: Easing.OutCubic } }
        }
    }
    contentItem: QQC.Label {
        leftPadding: control.indicator.width + control.spacing
        text: control.text
        textFormat: Text.PlainText
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
}
