import QtQuick
import QtQuick.Controls as QQC
import org.kde.kirigami as Kirigami

QQC.Dialog {
    modal: true
    focus: true
    padding: 22
    closePolicy: QQC.Popup.CloseOnEscape
    background: Surface { radius: 14; tint: Kirigami.Theme.alternateBackgroundColor }
    header: Title {
        section: true
        text: parent?.title ?? ""
        leftPadding: 22
        rightPadding: 22
        topPadding: 20
    }
    QQC.Overlay.modal: Rectangle { color: "#a0000000" }
    enter: Transition {
        NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Kirigami.Units.longDuration; easing.type: Easing.OutCubic }
    }
    exit: Transition {
        NumberAnimation { property: "opacity"; to: 0; duration: Kirigami.Units.shortDuration }
    }
}
