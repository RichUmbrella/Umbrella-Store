import QtQuick
import QtQuick.Controls as QQC
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

ColumnLayout {
    id: page
    objectName: "software-updates"
    readonly property int gutter: 22
    readonly property bool scheduled: market.offlineScheduled
    readonly property bool prepared: market.offlinePrepared
    readonly property bool hasRpm: market.updates.some(entry => entry.format === "RPM")
    readonly property bool operationAvailable: !market.busy && !market.downloading
    readonly property bool canCheck: operationAvailable && !market.checkingUpdates
    readonly property bool checked: Boolean(market.updateCheckedAt) && !isNaN(market.updateCheckedAt.getTime())
    property bool errorsExpanded: false
    spacing: 14

    function formatHeading(format) {
        switch (format) {
        case "RPM": return qsTr("RPM packages")
        case "Flatpak": return qsTr("Flatpak apps")
        case "Snap": return qsTr("Snap apps")
        case "AppImage": return qsTr("AppImage apps")
        case "Firmware": return qsTr("Device firmware")
        default: return format
        }
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.leftMargin: page.gutter
        Layout.rightMargin: page.gutter
        Title { text: qsTr("Software updates"); Layout.fillWidth: true; elide: Text.ElideRight }
        StoreButton {
            text: qsTr("Check for updates")
            icon.name: "view-refresh-symbolic"
            enabled: page.canCheck
            onClicked: {
                updates.positionViewAtBeginning()
                page.errorsExpanded = false
                market.checkUpdates(true)
            }
        }
        PrimaryButton {
            objectName: "update-all"
            text: qsTr("Update all")
            enabled: page.canCheck && market.updates.some(entry => entry.format !== "RPM" || !page.scheduled)
            onClicked: market.updateAll()
        }
    }

    ListView {
        id: updates
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.leftMargin: page.gutter
        Layout.rightMargin: page.gutter - 12
        clip: true
        keyNavigationEnabled: false
        model: market.updates
        reuseItems: true
        cacheBuffer: 140
        boundsBehavior: Flickable.StopAtBounds
        Accessible.name: qsTr("Available updates")
        QQC.ScrollBar.vertical: StoreScrollBar {}

        header: ColumnLayout {
            property real previousHeight: 0
            width: Math.max(0, updates.width - 12)
            // The view keeps its offset when the header grows, which would hide the new part.
            onHeightChanged: {
                const change = Math.abs(height - previousHeight)
                previousHeight = height
                if (updates.contentY <= updates.originY + change + 1)
                    Qt.callLater(updates.positionViewAtBeginning)
            }
            spacing: 12

            Surface {
                Layout.fillWidth: true
                implicitHeight: checkStatus.implicitHeight + 36
                ColumnLayout {
                    id: checkStatus
                    anchors.fill: parent
                    anchors.margins: 18
                    spacing: 8
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 12
                        Kirigami.Icon {
                            source: market.checkingUpdates ? "view-refresh-symbolic"
                                : market.updateFailedSources.length ? "dialog-warning-symbolic"
                                : market.updates.length || page.prepared || page.scheduled
                                    ? "download-symbolic"
                                : page.checked ? "dialog-ok-apply-symbolic" : "view-refresh-symbolic"
                            Layout.preferredWidth: 24
                            Layout.preferredHeight: 24
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 3
                            QQC.Label {
                                Layout.fillWidth: true
                                font.weight: Font.DemiBold
                                text: market.checkingUpdates ? qsTr("Checking for updates…")
                                     : market.updateFailedSources.length ? qsTr("Update check incomplete")
                                     : market.updates.length === 1 ? qsTr("1 update available")
                                     : market.updates.length ? qsTr("%1 updates available").arg(market.updates.length)
                                     : page.prepared || page.scheduled ? qsTr("No additional updates found")
                                     : page.checked ? qsTr("You’re up to date") : qsTr("Ready to check for updates")
                                wrapMode: Text.Wrap
                            }
                            QQC.Label {
                                visible: text.length > 0
                                Layout.fillWidth: true
                                opacity: 0.68
                                text: market.checkingUpdates ? qsTr("Checking installed software and firmware.")
                                     : market.updateFailedSources.length ? qsTr("Couldn’t check: %1").arg(market.updateFailedSources.join(", "))
                                     : page.checked ? qsTr("Last checked %1").arg(
                                        market.updateCheckedAt.toLocaleString(Qt.locale(), Locale.ShortFormat)) : ""
                                textFormat: Text.PlainText
                                wrapMode: Text.Wrap
                            }
                        }
                        StoreButton {
                            visible: !market.checkingUpdates && market.updateFailedSources.length > 0
                            appearance: "quiet"
                            text: page.errorsExpanded ? qsTr("Hide errors") : qsTr("Details")
                            Accessible.name: page.errorsExpanded ? qsTr("Hide update check errors") : qsTr("Show update check errors")
                            onClicked: page.errorsExpanded = !page.errorsExpanded
                        }
                    }
                    TextEdit {
                        visible: page.errorsExpanded && !market.checkingUpdates && Boolean(market.updateErrors)
                        Layout.fillWidth: true
                        Layout.leftMargin: 36
                        text: market.updateErrors
                        textFormat: Text.PlainText
                        wrapMode: TextEdit.Wrap
                        readOnly: true
                        selectByMouse: true
                        activeFocusOnTab: visible
                        color: Kirigami.Theme.textColor
                        selectionColor: Kirigami.Theme.highlightColor
                        selectedTextColor: Kirigami.Theme.highlightedTextColor
                        font: Kirigami.Theme.defaultFont
                        Accessible.name: qsTr("Update check errors")
                    }
                }
            }

            Surface {
                visible: Boolean(market.offlineState || market.upgrade || page.hasRpm || page.prepared || page.scheduled)
                Layout.fillWidth: true
                implicitHeight: maintenance.implicitHeight + 36
                ColumnLayout {
                    id: maintenance
                    anchors.fill: parent
                    anchors.margins: 18
                    spacing: 10
                    RowLayout {
                        Title { section: true; text: qsTr("Fedora offline updates") }
                    }
                    QQC.Label {
                        Layout.fillWidth: true
                        visible: Boolean(text)
                        text: market.offlineState || (page.hasRpm && !page.prepared && !page.scheduled
                            ? qsTr("Download RPM updates now, then schedule installation for your next restart.") : "")
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                    }
                    Flow {
                        Layout.fillWidth: true
                        spacing: 8
                        PrimaryButton {
                            text: qsTr("Restart…")
                            icon.name: "system-reboot-symbolic"
                            visible: page.scheduled
                            enabled: page.operationAvailable
                            onClicked: market.reboot()
                        }
                        PrimaryButton {
                            text: qsTr("Download RPM updates…")
                            visible: page.hasRpm && !page.prepared && !page.scheduled
                            enabled: page.operationAvailable
                            onClicked: market.prepareRpm("")
                        }
                        StoreButton {
                            text: qsTr("Download Fedora %1 upgrade…").arg(market.upgrade)
                            visible: Boolean(market.upgrade) && !page.prepared && !page.scheduled
                            enabled: page.operationAvailable
                            onClicked: market.prepareRpm(market.upgrade)
                        }
                        PrimaryButton {
                            text: qsTr("Schedule for next restart…")
                            icon.name: "appointment-soon-symbolic"
                            visible: page.prepared
                            enabled: page.operationAvailable
                            onClicked: market.queuePrepared()
                        }
                        StoreButton {
                            text: qsTr("Unschedule…")
                            visible: page.scheduled
                            enabled: page.operationAvailable
                            onClicked: market.cancelOffline()
                        }
                    }
                }
            }

            RowLayout {
                visible: market.firmwareRestartPending
                Layout.fillWidth: true
                QQC.Label {
                    Layout.fillWidth: true
                    text: qsTr("Restart required to finish a firmware update.")
                    wrapMode: Text.Wrap
                }
                StoreButton {
                    visible: !page.scheduled
                    text: qsTr("Restart…")
                    enabled: page.operationAvailable
                    onClicked: market.reboot()
                }
            }
        }

        delegate: Item {
            id: item
            required property var modelData
            required property int index
            readonly property bool firstOfFormat: index === 0 || market.updates[index - 1]?.format !== modelData.format
            width: Math.max(0, updates.width - 12)
            readonly property real offset: firstOfFormat ? heading.implicitHeight + 30 : 0
            height: Math.max(58, row.implicitHeight + 18) + offset
            Kirigami.Separator {
                visible: !item.firstOfFormat
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                opacity: 0.6
            }
            Title {
                section: true
                id: heading
                visible: item.firstOfFormat
                anchors.top: parent.top
                anchors.topMargin: 18
                anchors.left: parent.left
                text: page.formatHeading(item.modelData.format)
            }
            RowLayout {
                id: row
                anchors.fill: parent
                anchors.topMargin: item.offset
                spacing: 14
                AppIcon {
                    entry: item.modelData.format === "Firmware" ? { iconName: "media-flash" } : item.modelData
                    Layout.preferredWidth: 32
                    Layout.preferredHeight: 32
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3
                    QQC.Label {
                        Layout.fillWidth: true
                        text: item.modelData.name || ""
                        textFormat: Text.PlainText
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                        QQC.ToolTip.visible: truncated && updateHover.hovered
                        QQC.ToolTip.text: text
                        HoverHandler { id: updateHover }
                    }
                    QQC.Label {
                        Layout.fillWidth: true
                        text: [item.modelData.version, item.modelData.arch, item.modelData.branch, item.modelData.source].filter(Boolean).join(" · ")
                        textFormat: Text.PlainText
                        opacity: 0.68
                        wrapMode: Text.Wrap
                    }
                }
                StoreButton {
                    visible: item.modelData.format !== "RPM"
                    enabled: page.operationAvailable
                    text: qsTr("Update…")
                    Accessible.name: qsTr("Update %1").arg(item.modelData.name)
                    onActiveFocusChanged: if (activeFocus) updates.positionViewAtIndex(item.index, ListView.Contain)
                    onClicked: market.act("update", item.modelData)
                }
            }
        }

        footer: Item { height: 16 }
    }
}
