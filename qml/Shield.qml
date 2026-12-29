import QtQuick
import QtQuick.Controls as QQC
import QtQuick.Layouts
import QtQuick.Shapes
import org.kde.kirigami as Kirigami

QQC.ToolButton {
    id: root
    property var evidence: ({})
    property string ratingContext: ""
    property bool compact: false
    property bool muted: false
    property bool pinned: false
    readonly property string ratingLabel: {
        switch (evidence ? evidence.level : "") {
        case "Green": return qsTr("Strong provenance")
        case "Blue": return qsTr("Some trust evidence")
        case "Amber": return qsTr("Limited trust")
        case "Red": return qsTr("Verification failed")
        default: return qsTr("Unknown")
        }
    }
    readonly property bool hasScore: visible && evidence.level !== "Gray"
    readonly property bool dark: Kirigami.Theme.backgroundColor.hslLightness < 0.5
    readonly property color glyphColor: {
        switch (evidence ? evidence.level : "") {
        case "Green": return dark ? "#65d291" : "#16834a"
        case "Blue": return dark ? "#69b1fb" : "#2474c4"
        case "Amber": return dark ? "#ffba45" : "#bc7807"
        case "Red": return dark ? "#ff7d86" : "#c02e40"
        default: return dark ? "#acb6c1" : "#626f7c"
        }
    }
    readonly property color ink: {
        switch (evidence ? evidence.level : "") {
        case "Green": return dark ? "#9ae5ba" : "#16603d"
        case "Blue": return dark ? "#a5d3ff" : "#1c548b"
        case "Amber": return dark ? "#ffcf81" : "#704700"
        case "Red": return dark ? "#ffaeae" : "#90282d"
        default: return Kirigami.Theme.textColor
        }
    }

    visible: Boolean(evidence && evidence.level)
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    implicitWidth: implicitContentWidth + leftPadding + rightPadding
    implicitHeight: Math.max(28, implicitContentHeight + 8)
    leftPadding: 10
    rightPadding: 11
    topPadding: 4
    bottomPadding: 4
    text: {
        if (!visible)
            return ""
        if (!hasScore)
            return ratingLabel
        return compact ? qsTr("%1/10").arg(evidence.score) : qsTr("%1 · %2/10").arg(ratingLabel).arg(evidence.score)
    }
    font.pixelSize: 12
    font.weight: Font.Medium
    display: QQC.AbstractButton.TextBesideIcon
    Accessible.name: hasScore
        ? qsTr("%1 shield, %2 out of 10").arg(ratingLabel).arg(evidence.score)
        : visible ? qsTr("Unknown trust rating") : ""
    Accessible.description: [ratingContext, evidence ? evidence.reasons : ""].filter(Boolean).join("\n")
    palette.buttonText: ink

    contentItem: RowLayout {
        spacing: 5
        Shape {
            objectName: "shield-glyph-" + (root.evidence && root.evidence.level ? root.evidence.level : "")
            Layout.preferredWidth: 14
            Layout.preferredHeight: 14
            Layout.alignment: Qt.AlignVCenter
            ShapePath {
                strokeColor: root.dark ? Qt.lighter(root.glyphColor, 1.12) : Qt.darker(root.glyphColor, 1.2)
                strokeWidth: 1
                joinStyle: ShapePath.RoundJoin
                fillColor: root.glyphColor
                startX: 7
                startY: 1
                PathLine { x: 12; y: 3 }
                PathLine { x: 12; y: 6.4 }
                PathQuad { controlX: 12; controlY: 10; x: 7; y: 13 }
                PathQuad { controlX: 2; controlY: 10; x: 2; y: 6.4 }
                PathLine { x: 2; y: 3 }
                PathLine { x: 7; y: 1 }
            }
        }
        QQC.Label {
            Layout.alignment: Qt.AlignVCenter
            text: root.text
            color: root.ink
            font: root.font
        }
    }
    background: Rectangle {
        radius: 8
        color: Qt.rgba(root.ink.r, root.ink.g, root.ink.b, root.hovered || root.activeFocus ? 0.19 : root.muted ? 0 : 0.105)
        border.width: root.activeFocus ? 1 : 0
        border.color: root.ink
    }
    onClicked: pinned = !pinned
    onActiveFocusChanged: if (!activeFocus) pinned = false
    onEvidenceChanged: pinned = false
    QQC.ToolTip.visible: root.visible && (root.pinned || root.hovered || root.activeFocus)
    QQC.ToolTip.delay: root.activeFocus || root.pinned ? 0 : 350
    QQC.ToolTip.text: root.Accessible.description
    QQC.ToolTip.timeout: -1
}
