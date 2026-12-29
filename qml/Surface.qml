import QtQuick
import org.kde.kirigami as Kirigami

// Flat panel for grouped settings and lists.
Rectangle {
    readonly property color ink: Kirigami.Theme.textColor
    readonly property bool dark: Kirigami.Theme.backgroundColor.hslLightness < 0.5
    property bool hovered: false
    property bool emphasized: false
    property color tint: dark ? Qt.rgba(ink.r, ink.g, ink.b, hovered ? 0.1 : 0.05) : hovered ? "#f7f9fb" : "#ffffff"
    color: tint
    radius: 12
    border.width: 1
    border.color: emphasized ? Kirigami.Theme.highlightColor : Qt.rgba(ink.r, ink.g, ink.b, dark ? 0.09 : 0.11)
}
