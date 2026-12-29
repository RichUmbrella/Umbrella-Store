import QtQuick
import QtQuick.Controls as QQC
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

QQC.ScrollView {
    id: page
    property bool sourcesOnly: false
    property string expandedSourceKey: ""
    property bool diagnosticsCopied: false

    function focusSearch() {
        if (sourcesOnly) {
            sourceSearch.forceActiveFocus(Qt.ShortcutFocusReason)
            sourceSearch.selectAll()
        }
    }

    function clearSourceFilters() {
        sourceSearch.clear()
        sourceType.selection = ""
        sourceState.selection = ""
        focusSearch()
    }

    function revealFocus(control) {
        let ancestor = control
        while (ancestor && ancestor !== body)
            ancestor = ancestor.parent
        if (ancestor !== body)
            return
        const viewport = contentItem
        const y = control.mapToItem(viewport.contentItem, 0, 0).y
        const top = viewport.contentY
        const bottom = y + control.height
        if (y < top + 12)
            viewport.contentY = Math.max(0, y - 12)
        else if (bottom > top + viewport.height - 12)
            viewport.contentY = Math.max(0, Math.min(contentHeight - viewport.height, bottom - viewport.height + 12))
    }
    objectName: sourcesOnly ? "source-settings" : "preferences"
    readonly property int gutter: 22
    implicitWidth: 0
    contentWidth: availableWidth
    QQC.ScrollBar.vertical: StoreScrollBar {
        objectName: page.sourcesOnly ? "sources-scrollbar" : "preferences-scrollbar"
        parent: page
        z: 1
        x: page.mirrored ? 0 : Math.max(0, page.width - width)
        y: page.topPadding
        height: page.availableHeight
    }
    clip: true
    QQC.ScrollBar.horizontal.policy: QQC.ScrollBar.AlwaysOff

    Connections {
        target: page.Window.window
        function onActiveFocusItemChanged() {
            if (page.visible && target.activeFocusItem)
                page.revealFocus(target.activeFocusItem)
        }
    }

    ColumnLayout {
        id: body
        width: page.width - 2 * page.gutter
        x: page.gutter
        spacing: 20

        RowLayout {
            Layout.fillWidth: true
            Title {
                objectName: "settings-heading"
                Layout.fillWidth: true
                text: page.sourcesOnly ? qsTr("Sources") : qsTr("Settings")
            }
            StoreButton {
                visible: !page.sourcesOnly
                text: qsTr("About")
                appearance: "quiet"
                icon.name: "help-about-symbolic"
                onClicked: releaseNotes.forceActiveFocus(Qt.ShortcutFocusReason)
            }
            StoreButton {
                objectName: "reset-source-filters"
                visible: page.sourcesOnly && sourceCatalog.filtersActive
                text: qsTr("Clear filters")
                appearance: "quiet"
                onClicked: page.clearSourceFilters()
            }
        }

        SettingsSection {
            visible: !page.sourcesOnly
            heading: qsTr("Store preferences")
            sectionIcon: "configure-symbolic"

            GridLayout {
                id: preferencesGrid
                Layout.fillWidth: true
                columns: width >= 600 ? 2 : 1
                columnSpacing: 18
                rowSpacing: 12
                PreferenceText {
                    id: themeText
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    title: qsTr("Color theme")
                    subtitle: qsTr("Follow the desktop, or always use light or dark.")
                    FilterField {
                        objectName: "color-theme"
                        showLabel: false
                        panel: page
                        panelMargin: page.gutter
                        label: themeText.title
                        emptyLabel: qsTr("System")
                        options: [{ label: qsTr("Light"), value: "Light" }, { label: qsTr("Dark"), value: "Dark" }]
                        selection: market.theme === "System" ? "" : market.theme
                        onSelected: value => market.setTheme(value || "System")
                    }
                }
                PreferenceText {
                    id: explorerText
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    title: qsTr("File explorer")
                    subtitle: qsTr("Choose where installation folders open.")
                    FilterField {
                        objectName: "file-explorer"
                        showLabel: false
                        panel: page
                        panelMargin: page.gutter
                        label: explorerText.title
                        emptyLabel: qsTr("System default")
                        options: market.fileExplorers.filter(name => name !== "System default")
                        selection: market.fileExplorer === "System default" ? "" : market.fileExplorer
                        onSelected: value => market.setFileExplorer(value || "System default")
                    }
                }
            }
            Kirigami.Separator {
                visible: Boolean(market.desktopName)
                Layout.fillWidth: true
                Layout.topMargin: 5
                Layout.bottomMargin: 3
            }
            PreferenceText {
                visible: Boolean(market.desktopName)
                Layout.fillWidth: true
                title: qsTr("Desktop filtering")
                subtitle: qsTr("Browse prioritizes apps for %1 and apps that work across desktops.").arg(market.desktopName)
                StoreSwitch {
                    objectName: "show-other-desktop-apps"
                    Layout.fillWidth: true
                    text: qsTr("Show compatible apps from other desktops")
                    checked: market.showOtherDesktopApps
                    onToggled: market.setShowOtherDesktopApps(checked)
                }
            }
        }

        SettingsSection {
            visible: !page.sourcesOnly
            heading: qsTr("Default file handling")
            sectionIcon: "document-open-symbolic"
            description: qsTr("Choose which files and links open in Umbrella Store for your account.")
            Repeater {
                model: page.sourcesOnly ? [] : [
                    { label: qsTr("RPM packages"), mime: "application/x-rpm", icon: "package-x-generic-symbolic" },
                    { label: qsTr("Flatpak bundles"), mime: "application/vnd.flatpak", icon: "package-x-generic-symbolic" },
                    { label: qsTr("Flatpak references"), mime: "application/vnd.flatpak.ref", icon: "document-open-symbolic" },
                    { label: qsTr("AppStream links"), mime: "x-scheme-handler/appstream", icon: "insert-link" }
                ]
                delegate: ColumnLayout {
                    id: fileType
                    required property var modelData
                    property var handler: ({})
                    property bool canRestore: false
                    Layout.fillWidth: true
                    spacing: 0

                    function refresh() {
                        handler = market.defaultFileHandler(modelData.mime)
                        canRestore = market.hasDefaultBackup(modelData.mime)
                    }
                    Component.onCompleted: refresh()
                    Connections {
                        target: market
                        function onFileHandlingChanged() { fileType.refresh() }
                    }
                    Connections {
                        target: fileType.Window.window
                        function onActiveChanged() { if (target.active) fileType.refresh() }
                    }

                    Kirigami.Separator { Layout.fillWidth: true }
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: 9
                        Layout.bottomMargin: 9
                        spacing: 12
                        Kirigami.Icon {
                            source: fileType.modelData.icon
                            Layout.preferredWidth: 20
                            Layout.preferredHeight: 20
                            opacity: 0.78
                        }
                        PreferenceText {
                            Layout.fillWidth: true
                            title: fileType.modelData.label
                            subtitle: fileType.handler.name
                                ? qsTr("Opens in %1").arg(fileType.handler.name)
                                : qsTr("No default app selected")
                            accentSubtitle: Boolean(fileType.handler.isStore)
                            explanation: fileType.handler.isStore && !fileType.canRestore
                                ? qsTr("No previous opener was saved.") : ""
                        }
                        StoreButton {
                            visible: !fileType.handler.isStore || fileType.canRestore
                            text: fileType.handler.isStore ? qsTr("Restore previous") : qsTr("Make default")
                            enabled: !market.busy
                            Accessible.name: text + " · " + fileType.modelData.label
                            onClicked: market.setDefault(fileType.modelData.mime, !fileType.handler.isStore)
                        }
                    }
                }
            }
        }

        SettingsSection {
            visible: !page.sourcesOnly
            heading: qsTr("About and support")
            sectionIcon: "help-about-symbolic"
            PreferenceText {
                Layout.fillWidth: true
                title: qsTr("Umbrella Store %1").arg(Qt.application.version)
                subtitle: qsTr("License · GPL-3.0-or-later")
            }
            Flow {
                Layout.fillWidth: true
                spacing: 8
                StoreButton {
                    id: releaseNotes
                    text: qsTr("Release notes")
                    icon.name: "internet-web-browser-symbolic"
                    onClicked: market.openUrl("https://github.com/RichUmbrella/Umbrella-Store/releases")
                }
                StoreButton {
                    text: qsTr("Report an issue")
                    icon.name: "help-feedback-symbolic"
                    onClicked: market.openUrl("https://github.com/RichUmbrella/Umbrella-Store/issues")
                }
            }
            Kirigami.Separator { Layout.fillWidth: true; Layout.topMargin: 5 }
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 5
                spacing: 10
                PreferenceText {
                    Layout.fillWidth: true
                    title: qsTr("Diagnostics")
                    subtitle: page.diagnosticsCopied ? qsTr("Copied to clipboard.")
                        : qsTr("Copy system versions, desktop session, and source counts for an issue report.")
                    accentSubtitle: page.diagnosticsCopied
                }
                StoreButton {
                    objectName: "copy-diagnostics"
                    text: qsTr("Copy")
                    icon.name: "edit-copy-symbolic"
                    Accessible.name: qsTr("Copy diagnostics")
                    onClicked: {
                        market.copyDiagnostics()
                        page.diagnosticsCopied = true
                        clearDiagnosticsFeedback.restart()
                    }
                }
                Timer {
                    id: clearDiagnosticsFeedback
                    interval: 3000
                    onTriggered: page.diagnosticsCopied = false
                }
            }
        }

        ColumnLayout {
            id: sourceCatalog
            objectName: "catalog-sources-section"
            visible: page.sourcesOnly
            Layout.fillWidth: true
            spacing: 14
            readonly property bool filtersActive: sourceSearch.text.trim().length > 0
                || Boolean(sourceType.selection || sourceState.selection)
            readonly property var groups: {
                const result = [
                    { title: qsTr("RPM repositories"), icon: "package-x-generic-symbolic", rows: [] },
                    { title: qsTr("Flatpak remotes"), icon: "folder-remote-symbolic", rows: [] },
                    { title: qsTr("Publisher catalogs"), icon: "internet-web-browser-symbolic", rows: [] }
                ]
                const query = sourceSearch.text.trim().toLowerCase()
                for (const source of (page.sourcesOnly ? market.sourceSettings : [])) {
                    if (query && !(source.label + " " + source.key).toLowerCase().includes(query))
                        continue
                    if ((sourceState.selection === "attention" && !(source.visible && source.error))
                        || (sourceState.selection === "hidden" && source.visible))
                        continue
                    const groupIndex = source.key.startsWith("rpm:") ? 0 : source.key.startsWith("flatpak:") ? 1 : 2
                    if (!sourceType.selection || sourceType.selection === String(groupIndex))
                        result[groupIndex].rows.push(source)
                }
                return result
            }

            QQC.Label {
                Layout.fillWidth: true
                text: qsTr("Choose which sources appear in Browse and check their availability.")
                opacity: 0.82
                wrapMode: Text.Wrap
            }
            GridLayout {
                id: sourceFilters
                Layout.fillWidth: true
                columns: width >= 630 ? 3 : 2
                columnSpacing: 8
                rowSpacing: 8
                SearchField {
                    id: sourceSearch
                    objectName: "source-search"
                    Layout.fillWidth: true
                    Layout.columnSpan: sourceFilters.columns === 2 ? 2 : 1
                    placeholderText: qsTr("Find a source")
                    Accessible.name: qsTr("Find a software source")
                    Keys.onEscapePressed: event => {
                        if (text.length)
                            clear()
                        else
                            event.accepted = false
                    }
                }
                FilterField {
                    id: sourceType
                    objectName: "source-type-filter"
                    Layout.preferredWidth: 200
                    Layout.fillWidth: sourceFilters.columns === 2
                    showLabel: false
                    panel: page
                    panelMargin: page.gutter
                    label: qsTr("Filter by source type")
                    emptyLabel: qsTr("All source types")
                    options: [{ label: qsTr("RPM repositories"), value: "0" }, { label: qsTr("Flatpak remotes"), value: "1" },
                        { label: qsTr("Publisher catalogs"), value: "2" }]
                    selection: ""
                    onSelected: value => selection = value
                }
                FilterField {
                    id: sourceState
                    objectName: "source-state-filter"
                    Layout.preferredWidth: 200
                    Layout.fillWidth: sourceFilters.columns === 2
                    showLabel: false
                    panel: page
                    panelMargin: page.gutter
                    label: qsTr("Filter by source status")
                    emptyLabel: qsTr("All statuses")
                    options: [{ label: qsTr("Needs attention"), value: "attention" }, { label: qsTr("Hidden from Browse"), value: "hidden" }]
                    selection: ""
                    onSelected: value => selection = value
                }
            }
            QQC.Label {
                visible: sourceCatalog.groups.every(group => !group.rows.length)
                Layout.fillWidth: true
                Layout.topMargin: 18
                horizontalAlignment: Text.AlignHCenter
                text: sourceState.selection === "attention" && !sourceSearch.text.trim().length && !sourceType.selection
                    ? qsTr("No visible sources need attention.") : qsTr("No sources match these filters.")
                wrapMode: Text.Wrap
            }
            Repeater {
                model: page.sourcesOnly ? sourceCatalog.groups.length : 0
                delegate: SettingsSection {
                    id: sourceGroup
                    required property int index
                    readonly property var bucket: sourceCatalog.groups[index]
                    visible: bucket.rows.length > 0
                    heading: bucket.title
                    sectionIcon: bucket.icon

                    Repeater {
                        model: sourceGroup.bucket.rows.length
                        delegate: ColumnLayout {
                            id: source
                            required property int index
                            readonly property var entry: sourceGroup.bucket.rows[index]
                            readonly property bool expanded: page.expandedSourceKey === entry.key
                            Layout.fillWidth: true
                            spacing: 5
                            Kirigami.Separator {
                                visible: source.index > 0
                                Layout.fillWidth: true
                                Layout.bottomMargin: 3
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 10
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 1
                                    StoreSwitch {
                                        id: sourceToggle
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        text: source.entry.label
                                        checked: source.entry.visible
                                        Accessible.description: [source.entry.key, source.entry.status, source.entry.error]
                                            .filter(Boolean).join("\n")
                                        QQC.ToolTip.visible: hovered
                                        QQC.ToolTip.delay: 550
                                        QQC.ToolTip.text: [source.entry.label, source.entry.key].join("\n")
                                        onToggled: market.setSourceVisible(source.entry.key, checked)
                                    }
                                    QQC.Label {
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        Layout.leftMargin: 50
                                        text: source.entry.visible ? source.entry.status
                                            : qsTr("Hidden from Browse · %1").arg(source.entry.status)
                                        textFormat: Text.PlainText
                                        wrapMode: Text.Wrap
                                        opacity: 0.78
                                    }
                                    QQC.Label {
                                        visible: Boolean(source.entry.lastSuccess)
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        Layout.leftMargin: 50
                                        text: visible ? qsTr("Last successful check · %1")
                                            .arg(source.entry.lastSuccess.toLocaleString(Qt.locale(), Locale.ShortFormat)) : ""
                                        wrapMode: Text.Wrap
                                        opacity: 0.72
                                    }
                                }
                                StoreButton {
                                    visible: source.entry.canRetry
                                    text: qsTr("Retry")
                                    appearance: "quiet"
                                    Accessible.name: qsTr("Retry %1").arg(source.entry.label)
                                    onClicked: {
                                        sourceToggle.forceActiveFocus()
                                        market.retrySource(source.entry.key)
                                    }
                                }
                                StoreButton {
                                    visible: Boolean(source.entry.error)
                                    appearance: "quiet"
                                    text: source.expanded ? qsTr("Hide error") : qsTr("Details")
                                    icon.name: "dialog-warning-symbolic"
                                    Accessible.name: (source.expanded ? qsTr("Hide error for %1") : qsTr("Show error for %1"))
                                        .arg(source.entry.label)
                                    onClicked: page.expandedSourceKey = source.expanded ? "" : source.entry.key
                                }
                            }
                            TextEdit {
                                visible: source.expanded && Boolean(source.entry.error)
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                Layout.leftMargin: 50
                                Layout.bottomMargin: 4
                                text: source.entry.error || ""
                                textFormat: TextEdit.PlainText
                                readOnly: true
                                selectByMouse: true
                                wrapMode: TextEdit.Wrap
                                font: Kirigami.Theme.defaultFont
                                color: Kirigami.Theme.textColor
                                selectionColor: Kirigami.Theme.highlightColor
                                selectedTextColor: Kirigami.Theme.highlightedTextColor
                                Accessible.name: qsTr("Error details for %1").arg(source.entry.label)
                            }
                        }
                    }
                }
            }
        }
        Item { Layout.preferredHeight: 12 }
    }

    component PreferenceText: ColumnLayout {
        id: preference
        property string title: ""
        property string subtitle: ""
        property bool accentSubtitle: false
        property string explanation: ""
        default property alias controls: preferenceControls.data
        Layout.minimumWidth: 0
        spacing: 3
        QQC.Label {
            Layout.fillWidth: true
            text: preference.title
            font.weight: Font.DemiBold
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
        }
        QQC.Label {
            Layout.fillWidth: true
            text: preference.subtitle
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            color: preference.accentSubtitle ? Kirigami.Theme.highlightColor : Kirigami.Theme.textColor
            opacity: preference.accentSubtitle ? 1 : 0.78
        }
        QQC.Label {
            visible: text.length > 0
            Layout.fillWidth: true
            text: preference.explanation
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            opacity: 0.78
        }
        ColumnLayout {
            id: preferenceControls
            visible: children.length > 0
            Layout.fillWidth: true
            Layout.topMargin: 4
        }
    }

    component SettingsSection: Surface {
        id: section
        property string heading: ""
        property string sectionIcon: ""
        property string description: ""
        default property alias controls: stack.data
        Layout.fillWidth: true
        implicitHeight: panel.implicitHeight + 40
        ColumnLayout {
            id: panel
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: 20
            height: implicitHeight
            spacing: 12
            RowLayout {
                visible: section.heading.length > 0
                Layout.fillWidth: true
                spacing: 10
                Kirigami.Icon {
                    source: section.sectionIcon
                    Layout.preferredWidth: 21
                    Layout.preferredHeight: 21
                }
                Title {
                    section: true
                    Layout.fillWidth: true
                    text: section.heading
                    wrapMode: Text.Wrap
                }
            }
            QQC.Label {
                visible: section.description.length > 0
                Layout.fillWidth: true
                text: section.description
                wrapMode: Text.Wrap
                opacity: 0.76
            }
            ColumnLayout { id: stack; Layout.fillWidth: true; spacing: 8 }
        }
    }
}
