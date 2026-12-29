import QtQuick
import QtQuick.Controls as QQC
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

QQC.Button {
    id: button

    property string appearance: "outline"
    readonly property bool accentFilled: appearance === "primary"
    readonly property color accent: Kirigami.Theme.highlightColor
    readonly property color foreground: accentFilled ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
    readonly property color viewColor: Kirigami.Theme.backgroundColor
    readonly property color edge: Qt.rgba(foreground.r, foreground.g, foreground.b, 0.14)

    hoverEnabled: true
    QQC.ToolTip.visible: hovered && display === QQC.AbstractButton.IconOnly
    QQC.ToolTip.delay: 500
    QQC.ToolTip.text: text
    implicitWidth: implicitContentWidth + leftPadding + rightPadding
    implicitHeight: Math.max(36, implicitContentHeight + topPadding + bottomPadding)
    leftPadding: display === QQC.AbstractButton.IconOnly ? 10 : 14
    rightPadding: leftPadding
    topPadding: 6
    bottomPadding: 6

    contentItem: RowLayout {
        spacing: 8
        Kirigami.Icon {
            source: button.icon.name ? button.icon.name : button.icon.source
            visible: (Boolean(button.icon.name) || String(button.icon.source).length > 0)
                && button.display !== QQC.AbstractButton.TextOnly
            color: button.foreground
            Layout.preferredWidth: 16
            Layout.preferredHeight: 16
            Layout.alignment: Qt.AlignCenter
            opacity: button.enabled ? 1 : 0.56
        }
        QQC.Label {
            visible: button.display !== QQC.AbstractButton.IconOnly
            text: button.text
            color: button.foreground
            textFormat: Text.PlainText
            font.weight: Font.Medium
            opacity: button.enabled ? 1 : 0.56
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
    }

    background: Rectangle {
        id: face
        radius: 8
        readonly property color neutral: Kirigami.Theme.textColor
        readonly property real fill: button.down ? 0.2 : button.hovered ? 0.15 : button.appearance === "outline" ? 0.08 : 0
        color: button.accentFilled ? (button.hovered && !button.down ? Qt.lighter(button.accent, 1.1) : button.accent)
             : button.checked ? Qt.rgba(button.accent.r, button.accent.g, button.accent.b, button.hovered ? 0.28 : 0.2)
             : Qt.rgba(neutral.r, neutral.g, neutral.b, fill)
        opacity: button.enabled ? 1 : 0.55
        border.width: button.visualFocus ? 2 : button.appearance === "outline" ? 1 : 0
        border.color: button.visualFocus ? (button.accentFilled ? button.foreground : button.accent)
            : button.checked ? button.accent : button.edge
        Behavior on color { ColorAnimation { duration: Kirigami.Units.shortDuration } }
    }
}
