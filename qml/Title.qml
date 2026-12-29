import QtQuick
import QtQuick.Controls as QQC

QQC.Label {
    property bool section: false
    textFormat: Text.PlainText
    font.pixelSize: section ? 17 : 25
    font.weight: Font.DemiBold
    elide: Text.ElideRight
    Accessible.role: Accessible.Heading
    Accessible.name: text
}
