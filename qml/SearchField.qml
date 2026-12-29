import QtQuick
import QtQuick.Controls as QQC
import org.kde.kirigami as Kirigami

QQC.TextField {
    id: field
    implicitHeight: 38
    leftPadding: 38
    rightPadding: clear.visible ? 42 : 16
    topPadding: 0
    bottomPadding: 0
    verticalAlignment: TextInput.AlignVCenter
    color: Kirigami.Theme.textColor
    placeholderTextColor: Kirigami.Theme.disabledTextColor
    selectByMouse: true
    Accessible.name: placeholderText

    background: Rectangle {
        readonly property color ink: Kirigami.Theme.textColor
        radius: 8
        color: Kirigami.Theme.backgroundColor.hslLightness < 0.5 ? Qt.rgba(ink.r, ink.g, ink.b, 0.06) : "#ffffff"
        border.width: field.activeFocus ? 2 : 1
        border.color: field.activeFocus ? Kirigami.Theme.highlightColor : Qt.rgba(ink.r, ink.g, ink.b, field.hovered ? 0.22 : 0.12)
        Behavior on border.color { ColorAnimation { duration: Kirigami.Units.shortDuration } }
    }
    Kirigami.Icon {
        source: "search-symbolic"
        fallback: "edit-find-symbolic"
        anchors.left: parent.left
        anchors.leftMargin: 13
        anchors.verticalCenter: parent.verticalCenter
        width: 16
        height: 16
        opacity: 0.7
    }
    StoreButton {
        id: clear
        appearance: "quiet"
        icon.name: "window-close-symbolic"
        text: qsTr("Clear search")
        display: QQC.AbstractButton.IconOnly
        visible: field.text.length > 0
        implicitHeight: 28
        implicitWidth: 28
        anchors.right: parent.right
        anchors.rightMargin: 6
        anchors.verticalCenter: parent.verticalCenter
        onClicked: { field.clear(); field.forceActiveFocus() }
    }
}
