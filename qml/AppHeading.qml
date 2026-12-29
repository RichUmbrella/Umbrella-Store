import QtQuick
import QtQuick.Controls as QQC
import QtQuick.Layouts

RowLayout {
    id: heading
    required property var entry
    property string note: ""
    property string details: ""
    default property alias actions: actionFlow.data
    readonly property bool compact: width < 520
    spacing: compact ? 16 : 22

    AppIcon {
        entry: heading.entry
        Layout.preferredWidth: heading.compact ? 60 : 88
        Layout.preferredHeight: Layout.preferredWidth
        Layout.alignment: Qt.AlignTop
    }
    ColumnLayout {
        Layout.fillWidth: true
        spacing: 4
        QQC.Label { visible: text.length > 0; text: heading.note; opacity: 0.8; Layout.fillWidth: true; elide: Text.ElideRight }
        Title {
            Layout.fillWidth: true
            text: heading.entry?.name || ""
            wrapMode: Text.Wrap
            maximumLineCount: 2
        }
        QQC.Label {
            Layout.fillWidth: true
            visible: text.length > 0
            text: heading.entry?.summary || ""
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
            opacity: 0.9
        }
        QQC.Label {
            Layout.fillWidth: true
            visible: text.length > 0
            text: heading.details
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            opacity: 0.7
        }
        Flow { id: actionFlow; Layout.fillWidth: true; Layout.topMargin: 10; spacing: 8 }
    }
}
