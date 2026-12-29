import QtQuick
import QtQuick.Controls as QQC
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

ColumnLayout {
    id: page
    objectName: "activity-page"
    readonly property int gutter: 22
    readonly property var actions: ["install", "update", "remove", "download", "upgrade"]
    readonly property var outcomes: ["completed", "failed", "canceled", "scheduled", "partial"]
    readonly property bool filtered: search.text.trim().length > 0 || Boolean(actionFilter.selection || outcomeFilter.selection)
    readonly property var entries: {
        const terms = search.text.trim().toLowerCase().split(/\s+/).filter(Boolean)
        const action = actionFilter.selection
        const outcome = outcomeFilter.selection
        const rows = []
        let previousDay = ""
        for (const entry of market.activity) {
            if ((action && entry.action !== action) || (outcome && entry.outcome !== outcome))
                continue
            if (terms.length) {
                const searchable = [entry.name, entry.source, entry.format, entry.version,
                    actionLabel(entry.action), outcomeLabel(entry.outcome)].join(" ").toLowerCase()
                if (!terms.every(term => searchable.includes(term)))
                    continue
            }
            const day = entry.time.toDateString()
            rows.push({ entry, heading: day !== previousDay ? dateHeading(entry.time) : "" })
            previousDay = day
        }
        return rows
    }
    spacing: 14

    function dateHeading(time) {
        const now = new Date()
        if (time.toDateString() === now.toDateString())
            return qsTr("Today")
        now.setDate(now.getDate() - 1)
        return time.toDateString() === now.toDateString() ? qsTr("Yesterday")
            : time.toLocaleDateString(Qt.locale(), Locale.LongFormat)
    }

    function actionLabel(action) {
        switch (action) {
        case "install": return qsTr("Install")
        case "update": return qsTr("Update")
        case "remove": return qsTr("Remove")
        case "download": return qsTr("Download")
        case "upgrade": return qsTr("Fedora upgrade")
        default: return ""
        }
    }

    function actionIcon(action) {
        switch (action) {
        case "install": return "system-software-install-symbolic"
        case "update": return "view-refresh-symbolic"
        case "remove": return "edit-delete-symbolic"
        case "download": return "download-symbolic"
        case "upgrade": return "system-software-update-symbolic"
        default: return "view-history-symbolic"
        }
    }

    function outcomeLabel(outcome) {
        switch (outcome) {
        case "completed": return qsTr("Completed")
        case "failed": return qsTr("Failed")
        case "canceled": return qsTr("Canceled")
        case "scheduled": return qsTr("Scheduled")
        case "partial": return qsTr("Partially completed")
        default: return ""
        }
    }

    function outcomeIcon(outcome) {
        switch (outcome) {
        case "completed": return "dialog-ok-apply-symbolic"
        case "failed": return "dialog-error-symbolic"
        case "canceled": return "process-stop-symbolic"
        case "scheduled": return "appointment-soon-symbolic"
        default: return "dialog-warning-symbolic"
        }
    }

    function focusSearch() {
        search.forceActiveFocus()
        search.selectAll()
    }

    function clearFilters() {
        search.clear()
        actionFilter.selection = ""
        outcomeFilter.selection = ""
        search.forceActiveFocus()
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.leftMargin: page.gutter
        Layout.rightMargin: page.gutter
        Title {
            Layout.fillWidth: true
            text: qsTr("Activity")
        }
        StoreButton {
            visible: page.filtered && page.entries.length > 0
            appearance: "quiet"
            icon.name: "edit-clear-symbolic"
            text: qsTr("Clear filters")
            onClicked: page.clearFilters()
        }
        QQC.Label {
            text: page.entries.length === 1 ? qsTr("1 entry") : qsTr("%1 entries").arg(page.entries.length)
            visible: market.activity.length > 0
            opacity: 0.75
        }
    }

    GridLayout {
        Layout.fillWidth: true
        Layout.leftMargin: page.gutter
        Layout.rightMargin: page.gutter
        columns: page.width >= 700 ? 3 : 2
        columnSpacing: 10
        rowSpacing: 8
        SearchField {
            id: search
            objectName: "activity-search"
            Layout.fillWidth: true
            Layout.columnSpan: page.width >= 700 ? 1 : 2
            placeholderText: qsTr("Search activity")
        }
        FilterField {
            id: actionFilter
            objectName: "activity-action-filter"
            Layout.preferredWidth: 190
            Layout.fillWidth: page.width < 700
            showLabel: false
            panel: page
            panelMargin: page.gutter
            label: qsTr("Filter by action")
            emptyLabel: qsTr("All actions")
            options: page.actions.map(value => ({ label: page.actionLabel(value), value }))
            selection: ""
            onSelected: value => selection = value
        }
        FilterField {
            id: outcomeFilter
            objectName: "activity-outcome-filter"
            Layout.preferredWidth: 190
            Layout.fillWidth: page.width < 700
            showLabel: false
            panel: page
            panelMargin: page.gutter
            label: qsTr("Filter by outcome")
            emptyLabel: qsTr("All outcomes")
            options: page.outcomes.map(value => ({ label: page.outcomeLabel(value), value }))
            selection: ""
            onSelected: value => selection = value
        }
    }

    Item {
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.leftMargin: page.gutter
        Layout.rightMargin: page.gutter - 13

        ColumnLayout {
            anchors.centerIn: parent
            width: Math.min(parent.width, 340)
            spacing: 10
            visible: !page.entries.length

            Kirigami.Icon {
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredWidth: 38
                Layout.preferredHeight: 38
                source: page.filtered ? "edit-find-symbolic" : "view-history-symbolic"
            }
            Title {
                section: true
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: page.filtered ? qsTr("No matching activity") : qsTr("No activity yet")
                wrapMode: Text.Wrap
            }
            QQC.Label {
                visible: !page.filtered
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Installs, updates, removals, and downloads will appear here.")
                wrapMode: Text.Wrap
            }
            StoreButton {
                visible: page.filtered
                Layout.alignment: Qt.AlignHCenter
                text: qsTr("Clear filters")
                onClicked: page.clearFilters()
            }
        }

        ListView {
            id: list
            objectName: "activity-list"
            anchors.fill: parent
            clip: true
            model: page.entries
            boundsBehavior: Flickable.StopAtBounds
            Accessible.name: qsTr("Activity history")
            QQC.ScrollBar.vertical: StoreScrollBar {}

            delegate: ColumnLayout {
                id: row
                required property var modelData
                readonly property var entry: modelData.entry
                property bool expanded: false
                width: Math.max(0, list.width - 13)
                spacing: 0

                Title {
                    section: true
                    visible: Boolean(row.modelData.heading)
                    Layout.fillWidth: true
                    Layout.topMargin: 16
                    Layout.bottomMargin: 10
                    text: row.modelData.heading
                }

                Kirigami.Separator { Layout.fillWidth: true }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: 11
                    Layout.bottomMargin: 11
                    spacing: 12

                    Rectangle {
                        Layout.preferredWidth: 36
                        Layout.preferredHeight: 36
                        Layout.alignment: Qt.AlignTop
                        radius: 8
                        color: Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.08)
                        Kirigami.Icon {
                            anchors.centerIn: parent
                            width: 20
                            height: 20
                            source: page.actionIcon(row.entry.action)
                        }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        spacing: 4
                        QQC.Label {
                            Layout.fillWidth: true
                            text: row.entry.name || ""
                            textFormat: Text.PlainText
                            font.pixelSize: 15
                            font.weight: Font.DemiBold
                            wrapMode: Text.Wrap
                        }
                        QQC.Label {
                            Layout.fillWidth: true
                            text: [page.actionLabel(row.entry.action), row.entry.format, row.entry.source, row.entry.version]
                                .filter((value, index, values) => value && values.indexOf(value) === index).join(" · ")
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                            opacity: 0.8
                        }
                        Flow {
                            visible: Boolean(row.entry.details)
                            Layout.fillWidth: true
                            spacing: 4
                            StoreButton {
                                appearance: "quiet"
                                icon.name: row.expanded ? "arrow-up-symbolic" : "arrow-down-symbolic"
                                text: row.expanded ? qsTr("Hide details") : qsTr("Details")
                                Accessible.name: row.expanded ? qsTr("Hide details for %1").arg(row.entry.name)
                                    : qsTr("Show details for %1").arg(row.entry.name)
                                onClicked: row.expanded = !row.expanded
                            }
                            StoreButton {
                                visible: row.expanded
                                appearance: "quiet"
                                icon.name: "edit-copy-symbolic"
                                text: copyFeedback.running ? qsTr("Copied") : qsTr("Copy details")
                                onClicked: {
                                    detailText.selectAll()
                                    detailText.copy()
                                    detailText.deselect()
                                    copyFeedback.restart()
                                }
                            }
                            Timer {
                                id: copyFeedback
                                interval: 1600
                            }
                        }

                    }

                    ColumnLayout {
                        Layout.alignment: Qt.AlignTop | Qt.AlignRight
                        spacing: 5

                        Rectangle {
                            id: badge
                            Layout.alignment: Qt.AlignRight
                            readonly property color accent: {
                                switch (row.entry.outcome) {
                                case "completed": return Kirigami.Theme.positiveTextColor
                                case "failed": return Kirigami.Theme.negativeTextColor
                                case "partial": return Kirigami.Theme.neutralTextColor
                                case "scheduled": return Kirigami.Theme.linkColor
                                default: return Kirigami.Theme.textColor
                                }
                            }
                            readonly property color ink: Kirigami.Theme.backgroundColor.hslLightness > 0.5
                                ? Qt.darker(accent, 1.4) : Qt.lighter(accent, 1.15)
                            implicitWidth: resultLabel.implicitWidth + 16
                            implicitHeight: resultLabel.implicitHeight + 8
                            radius: height / 2
                            color: Qt.rgba(accent.r, accent.g, accent.b, 0.14)
                            RowLayout {
                                id: resultLabel
                                anchors.centerIn: parent
                                spacing: 5
                                Kirigami.Icon {
                                    Layout.preferredWidth: 14
                                    Layout.preferredHeight: 14
                                    source: page.outcomeIcon(row.entry.outcome)
                                    color: badge.ink
                                }
                                QQC.Label {
                                    text: page.outcomeLabel(row.entry.outcome)
                                    font.weight: Font.Medium
                                    color: badge.ink
                                }
                            }
                        }
                        QQC.Label {
                            Layout.alignment: Qt.AlignRight
                            text: row.entry.time.toLocaleTimeString(Qt.locale(), Locale.ShortFormat)
                            opacity: 0.8
                        }
                    }
                }

                ColumnLayout {
                    visible: row.expanded && Boolean(row.entry.details)
                    Layout.fillWidth: true
                    Layout.leftMargin: 48
                    Layout.bottomMargin: 12
                    spacing: 4
                    TextEdit {
                        id: detailText
                        Layout.fillWidth: true
                        text: row.entry.details || ""
                        textFormat: Text.PlainText
                        wrapMode: TextEdit.Wrap
                        readOnly: true
                        selectByMouse: true
                        activeFocusOnTab: parent.visible
                        color: Kirigami.Theme.textColor
                        selectionColor: Kirigami.Theme.highlightColor
                        selectedTextColor: Kirigami.Theme.highlightedTextColor
                        font: Kirigami.Theme.defaultFont
                        Accessible.name: qsTr("Details for %1").arg(row.entry.name)
                    }
                }
            }
        }
    }
}
