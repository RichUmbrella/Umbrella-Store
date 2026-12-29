import QtQuick
import org.kde.kirigami as Kirigami

// Artwork banner. It stays dark in both themes so text is readable on any screenshot.
Item {
    id: hero
    required property var entry
    property string art: ""
    property string note: ""
    property string details: ""
    default property alias actions: body.actions
    readonly property bool compact: width < 560

    Kirigami.Theme.inherit: false
    Kirigami.Theme.textColor: "#ffffff"
    Kirigami.Theme.backgroundColor: "#121216"
    Kirigami.Theme.alternateBackgroundColor: "#1e1e22"
    Kirigami.Theme.highlightColor: "#5cc0ff"
    Kirigami.Theme.highlightedTextColor: "#04121c"
    implicitHeight: Math.max(compact ? 0 : 172, body.implicitHeight + 2 * body.anchors.margins)

    Rectangle {
        anchors.fill: parent
        radius: 12
        gradient: Gradient {
            GradientStop { position: 0; color: "#22252d" }
            GradientStop { position: 1; color: "#0f1013" }
        }
    }
    Kirigami.ShadowedImage {
        anchors.fill: parent
        radius: 12
        color: "transparent"
        source: hero.art
        sourceSize.width: 1280
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
        opacity: status === Image.Ready ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: Kirigami.Units.veryLongDuration } }
    }
    Rectangle {
        anchors.fill: parent
        radius: 12
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: "#f508080b" }
            GradientStop { position: 0.45; color: "#ee070709" }
            GradientStop { position: 1; color: hero.compact ? "#b008080a" : "#4008080a" }
        }
    }
    Rectangle {
        anchors.fill: parent
        radius: 12
        border.width: 1
        border.color: "#1fffffff"
        gradient: Gradient {
            GradientStop { position: 0.45; color: "transparent" }
            GradientStop { position: 1; color: "#99000000" }
        }
    }

    AppHeading {
        id: body
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.margins: 22
        entry: hero.entry
        note: hero.note
        details: hero.details
    }
}
