import QtQuick
import QtQuick.Controls as QQC
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

StoreDialog {
    id: dialog
    objectName: "transaction-dialog"

    required property Item host
    property string details
    property string action
    readonly property int inset: 22
    readonly property bool hasDetails: details.trim().length > 0

    anchors.centerIn: parent
    width: Math.min(host.width - 40, 680)
    padding: 0
    header: null
    footer: null
    spacing: 0
    onOpened: {
        preview.contentY = 0
        previewText.deselect()
        copied.stop()
        cancelButton.forceActiveFocus()
    }

    contentItem: ColumnLayout {
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: dialog.inset
            Layout.rightMargin: dialog.inset
            Layout.topMargin: 16
            Layout.bottomMargin: 16
            spacing: 10

            Title {
                section: true
                objectName: "transaction-title"
                text: dialog.title
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                wrapMode: Text.Wrap
                maximumLineCount: 3
                elide: Text.ElideRight
                QQC.ToolTip.visible: truncated && titleHover.hovered
                QQC.ToolTip.text: text
                HoverHandler { id: titleHover }
            }
            StoreButton {
                appearance: "quiet"
                text: qsTr("Close")
                icon.name: "window-close-symbolic"
                display: QQC.AbstractButton.IconOnly
                Layout.preferredWidth: 32
                Layout.preferredHeight: 32
                onClicked: dialog.reject()
            }
        }

        Kirigami.Separator { Layout.fillWidth: true }
        Flickable {
            id: preview
            visible: dialog.hasDetails
            Layout.fillWidth: true
            Layout.leftMargin: dialog.inset
            Layout.rightMargin: dialog.inset
            Layout.topMargin: 16
            Layout.bottomMargin: 16
            Layout.preferredHeight: Math.min(dialog.host.height * 0.45, Math.max(55, previewText.implicitHeight))
            clip: true
            contentWidth: width
            contentHeight: previewText.implicitHeight
            boundsBehavior: Flickable.StopAtBounds

            TextEdit {
                id: previewText
                objectName: "transaction-details"
                width: Math.max(1, preview.width - 9)
                text: dialog.details
                textFormat: Text.PlainText
                wrapMode: TextEdit.Wrap
                readOnly: true
                selectByMouse: true
                activeFocusOnTab: dialog.hasDetails
                color: Kirigami.Theme.textColor
                selectionColor: Kirigami.Theme.highlightColor
                selectedTextColor: Kirigami.Theme.highlightedTextColor
                font: Kirigami.Theme.defaultFont
                Accessible.name: qsTr("Transaction details")
                onCursorRectangleChanged: {
                    if (!activeFocus)
                        return
                    const top = cursorRectangle.y
                    const bottom = top + cursorRectangle.height
                    if (top < preview.contentY)
                        preview.contentY = top
                    else if (bottom > preview.contentY + preview.height)
                        preview.contentY = Math.min(bottom - preview.height, Math.max(0, preview.contentHeight - preview.height))
                }
            }
            QQC.ScrollBar.vertical: StoreScrollBar {}
        }
        Kirigami.Separator { Layout.fillWidth: true; visible: dialog.hasDetails }

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: dialog.inset
            Layout.rightMargin: dialog.inset
            Layout.topMargin: 16
            Layout.bottomMargin: 18
            spacing: 9

            StoreButton {
                objectName: "transaction-copy-details"
                visible: dialog.hasDetails
                appearance: "quiet"
                icon.name: "edit-copy-symbolic"
                text: copied.running ? qsTr("Copied") : qsTr("Copy details")
                onClicked: {
                    previewText.selectAll()
                    previewText.copy()
                    previewText.deselect()
                    copied.restart()
                }
            }
            Timer {
                id: copied
                interval: 1600
            }
            Item { Layout.fillWidth: true }
            StoreButton {
                id: cancelButton
                objectName: "transaction-cancel"
                text: qsTr("Cancel")
                Layout.minimumWidth: 86
                Layout.preferredHeight: acceptButton.implicitHeight
                onClicked: dialog.reject()
            }
            PrimaryButton {
                id: acceptButton
                objectName: "transaction-accept"
                text: dialog.action
                Layout.minimumWidth: 86
                onClicked: dialog.accept()
            }
        }
    }
}
