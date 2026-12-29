import QtQuick
import QtQuick.Controls as QQC
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Item {
    id: page
    required property SearchField search
    property string tab: "Browse"
    property bool restoringTab: false
    property var tabState: ({})
    signal entryRequested(var entry)
    signal sourcesRequested()
    property string category: ""
    property string categoryLabel: ""
    property string source: ""
    property string format: ""
    property string shield: ""
    property string installStatus: ""
    property bool filtersOpen: false
    property bool showSystemPackages: false
    readonly property int filterCount: [source, format, shield, browse ? installStatus : ""].filter(Boolean).length
    readonly property bool browse: tab === "Browse"
    readonly property int gutter: 22
    readonly property bool home: browse && !search.text && !category && !filterCount
    property var picks: []
    readonly property var hero: home && picks.length ? picks[0] : null
    readonly property string heroArt: hero?.screenshot || ""
    property var pendingViewport: null
    property bool changingResults: false
    property bool sourceAlertsExpanded: false
    readonly property var catalogAlerts: market.catalogSourceAlerts

    // Popular apps that aren't installed yet, rotated daily.
    function updatePicks() {
        if (!home || market.sortOrder === "name")
            return
        const candidates = []
        for (let row = 0; row < Math.min(60, market.resultCount); ++row) {
            const entry = market.entryAt(row)
            if (entry.screenshot && !entry.installed)
                candidates.push(entry)
        }
        const start = Math.floor(Date.now() / 86400000) * 11
        const next = []
        for (let i = 0; i < Math.min(11, candidates.length); ++i)
            next.push(candidates[(start + i) % candidates.length])
        if (next.map(entry => entry.group).join() !== picks.map(entry => entry.group).join())
            picks = next
    }
    function submitSearch() {
        if (browse) {
            market.submitGithubSearch()
            market.submitSnapSearch()
        } else {
            openCurrent()
        }
    }

    function captureViewport() {
        const selected = results.currentIndex >= 0 ? market.entryAt(results.currentIndex).group || "" : ""
        const atTop = results.contentY <= results.originY + 1
        const first = atTop ? -1 : results.indexAt(2, results.contentY + 1)
        const topItem = first >= 0 ? results.itemAtIndex(first) : null
        const groups = []
        if (topItem) {
            const limit = Math.min(results.count, first + 3)
            for (let row = first; row < limit; ++row)
                groups.push(market.entryAt(row).group)
        }
        return { selected, first, groups, offset: topItem ? results.contentY - topItem.y : 0 }
    }

    function restoreViewport() {
        const viewport = pendingViewport
        if (!viewport || !results.visible || !results.count)
            return
        pendingViewport = null
        results.forceLayout()
        const selected = market.resultIndex(viewport.selected)
        results.currentIndex = selected >= 0 ? selected : -1
        let row = -1
        for (const group of viewport.groups) {
            row = market.resultIndex(group)
            if (row >= 0)
                break
        }
        if (row < 0 && viewport.first >= 0)
            row = Math.min(viewport.first, results.count - 1)
        if (row < 0) {
            results.positionViewAtBeginning()
        } else {
            results.positionViewAtIndex(row, GridView.Beginning)
            const item = results.itemAtIndex(row)
            if (item) {
                const y = item.y + Math.min(viewport.offset, item.height - 1)
                const bottom = Math.max(results.originY, results.originY + results.contentHeight - results.height)
                results.contentY = Math.max(results.originY, Math.min(y, bottom))
            }
        }
    }

    function resetViewport() {
        pendingViewport = null
        results.forceLayout()
        results.currentIndex = results.count ? 0 : -1
        results.positionViewAtBeginning()
    }

    function activateTab(next) {
        if (tab === next)
            return
        tabState[tab] = { query: search.text, category, categoryLabel, source, format, shield,
            installStatus, filtersOpen, showSystemPackages, viewport: pendingViewport || captureViewport() }
        const previous = tabState[next] || {}
        restoringTab = true
        tab = next
        sourceAlertsExpanded = false
        search.text = previous.query || ""
        category = previous.category || ""
        categoryLabel = previous.categoryLabel || ""
        source = previous.source || ""
        format = previous.format || ""
        shield = previous.shield || ""
        installStatus = previous.installStatus || ""
        filtersOpen = Boolean(previous.filtersOpen)
        showSystemPackages = Boolean(previous.showSystemPackages)
        restoringTab = false

        pendingViewport = previous.viewport || null
        changingResults = true
        applyFilters(false)
        changingResults = false
        if (pendingViewport)
            Qt.callLater(restoreViewport)
        else
            resetViewport()
    }

    function focusSearch() {
        search.forceActiveFocus()
        search.selectAll()
    }
    function focusResults() {
        if (!results.count) {
            search.forceActiveFocus()
            return
        }
        if (results.currentIndex < 0) {
            const firstVisible = results.indexAt(2, results.contentY + 2)
            results.currentIndex = Math.max(0, firstVisible)
        }
        results.forceActiveFocus()
    }
    function applyFilters(resetPosition) {
        if (restoringTab)
            return
        if (resetPosition) {
            changingResults = true
            pendingViewport = null
        }
        market.filter(tab, search.text, category, source, format, shield, browse ? installStatus : "", showSystemPackages)
        if (resetPosition) {
            changingResults = false
            resetViewport()
        }
    }
    function setQuery(value) {
        search.text = value
    }
    function chooseCategory(key, label) {
        if (category === key)
            return
        category = key
        categoryLabel = label
        applyFilters(true)
    }
    function clearFilters() {
        source = ""
        format = ""
        shield = ""
        installStatus = ""
        applyFilters(true)
    }
    function openCurrent() {
        if (results.currentIndex >= 0)
            entryRequested(market.entryAt(results.currentIndex))
    }
    Component.onCompleted: applyFilters(true)

    Connections {
        target: page.search
        function onTextChanged() { page.applyFilters(true) }
    }
    Connections {
        target: market
        function onModelAboutToBeReset() {
            if (!page.changingResults && !page.pendingViewport && results.count)
                page.pendingViewport = page.captureViewport()
        }
        function onModelReset() {
            if (page.pendingViewport)
                Qt.callLater(page.restoreViewport)
            page.updatePicks()
            shieldInspection.restart()
        }
        function onCatalogChanged() {
            if (page.source && !market.sources.some(option => option.value === page.source)) {
                page.source = ""
                page.applyFilters(false)
            }
        }
    }

    GridView {
        id: results
        objectName: "catalog-results"
        readonly property int gap: 12
        readonly property int columns: Math.max(1, Math.floor(width / 262))
        anchors.fill: parent
        anchors.leftMargin: page.gutter - 8 // rows are padded by 8, so icons line up with headings
        anchors.rightMargin: page.gutter - gap
        cellWidth: Math.floor(width / columns)
        cellHeight: 104
        model: market
        reuseItems: true
        cacheBuffer: 280
        clip: true
        activeFocusOnTab: count > 0
        keyNavigationEnabled: true
        boundsBehavior: Flickable.StopAtBounds
        Accessible.name: page.browse ? qsTr("Catalog results") : qsTr("Installed results")
        onContentYChanged: shieldInspection.restart()
        onHeightChanged: shieldInspection.restart()
        onVisibleChanged: {
            if (visible) {
                if (page.pendingViewport)
                    Qt.callLater(page.restoreViewport)
                shieldInspection.restart()
            }
        }

        Timer {
            id: shieldInspection
            interval: 250
            onTriggered: {
                if (results.visible) {
                    const first = Math.max(0, results.indexAt(2, results.contentY + 2))
                    market.scanVisibleEvidence(first, (Math.ceil(results.height / results.cellHeight) + 1) * results.columns)
                }
            }
        }
        Keys.onReturnPressed: page.openCurrent()
        Keys.onEnterPressed: page.openCurrent()
        QQC.ScrollBar.vertical: StoreScrollBar {}

        header: Item {
            property real previousHeight: 0
            width: results.width - results.gap
            height: top.implicitHeight
            // The view keeps its offset when the header grows, which would hide the new part.
            onHeightChanged: {
                const change = Math.abs(height - previousHeight)
                previousHeight = height
                if (results.contentY <= results.originY + change + 1)
                    Qt.callLater(results.positionViewAtBeginning)
            }

            ColumnLayout {
                id: top
                x: 8
                width: parent.width - x
                spacing: 14

                Hero {
                    visible: Boolean(page.hero)
                    Layout.fillWidth: true
                    entry: page.hero || ({})
                    art: page.heroArt
                    note: qsTr("Popular, and not on this computer yet")
                    details: (page.hero?.formats || []).join(" · ")
                    PrimaryButton {
                        text: qsTr("View details")
                        onClicked: page.entryRequested(page.hero)
                    }
                    Shield { implicitHeight: 36; evidence: page.hero?.shield || ({}) }
                }

                RowLayout {
                    visible: strip.visible
                    Layout.fillWidth: true
                    Layout.topMargin: 6
                    Title { section: true; text: qsTr("More popular apps you don’t have"); Layout.fillWidth: true }
                    StoreButton {
                        text: qsTr("Previous picks")
                        icon.name: "go-previous-symbolic"
                        display: QQC.AbstractButton.IconOnly
                        implicitHeight: 32
                        implicitWidth: 32
                        enabled: !strip.atXBeginning
                        onClicked: strip.turn(-1)
                    }
                    StoreButton {
                        text: qsTr("More picks")
                        icon.name: "go-next-symbolic"
                        display: QQC.AbstractButton.IconOnly
                        implicitHeight: 32
                        implicitWidth: 32
                        enabled: !strip.atXEnd
                        onClicked: strip.turn(1)
                    }
                }
                ListView {
                    id: strip
                    readonly property int slots: Math.max(1, Math.floor(width / 230))
                    readonly property real step: (width + spacing) / slots
                    visible: Boolean(page.hero) && count > 0
                    Layout.fillWidth: true
                    Layout.leftMargin: -8
                    Layout.preferredHeight: 60
                    orientation: ListView.Horizontal
                    spacing: results.gap
                    clip: true
                    snapMode: ListView.SnapToItem
                    boundsBehavior: Flickable.StopAtBounds
                    model: page.home ? page.picks.slice(1) : []
                    function turn(direction) {
                        slide.to = Math.max(0, Math.min(contentWidth - width, contentX + direction * slots * step))
                        slide.restart()
                    }
                    NumberAnimation on contentX { id: slide; running: false; duration: Kirigami.Units.veryLongDuration; easing.type: Easing.OutCubic }
                    delegate: QQC.ItemDelegate {
                        id: pick
                        required property var modelData
                        width: strip.step - strip.spacing
                        height: 60
                        leftInset: 0; rightInset: 0; topInset: 0; bottomInset: 0
                        leftPadding: 8
                        rightPadding: 8
                        text: modelData.name
                        onClicked: page.entryRequested(modelData)
                        background: RowFace { hovered: pick.hovered; focused: pick.visualFocus }
                        contentItem: RowLayout {
                            spacing: 12
                            AppIcon { entry: pick.modelData; Layout.preferredWidth: 42; Layout.preferredHeight: 42 }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 1
                                QQC.Label { text: pick.text; textFormat: Text.PlainText; font.weight: Font.DemiBold; elide: Text.ElideRight; Layout.fillWidth: true }
                                QQC.Label { text: pick.modelData.summary; textFormat: Text.PlainText; opacity: 0.65; font.pixelSize: 12; elide: Text.ElideRight; Layout.fillWidth: true }
                            }
                        }
                    }
                }

                GridLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: page.hero ? 8 : 2
                    columns: width < 640 ? 1 : 2
                    rowSpacing: 10
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 12
                        Title {
                            section: Boolean(page.hero)
                            text: !page.browse ? qsTr("Installed") : page.categoryLabel || (page.search.text ? qsTr("Results") : qsTr("All apps"))
                            Layout.maximumWidth: Math.ceil(implicitWidth) + 2
                            Layout.fillWidth: true
                        }
                        QQC.Label {
                            Layout.fillWidth: true
                            Layout.alignment: Qt.AlignBottom
                            Layout.bottomMargin: page.hero ? 1 : 5
                            text: market.indexing && !market.resultCount ? qsTr("Loading catalog…")
                                : market.resultCount === 1 ? qsTr("1 result")
                                : qsTr("%1 results").arg(market.resultCount.toLocaleString(Qt.locale(), "f", 0))
                            opacity: 0.62
                            elide: Text.ElideRight
                        }
                    }
                    RowLayout {
                        Layout.alignment: Qt.AlignRight
                        spacing: 8
                        StoreSwitch {
                            objectName: "show-system-packages"
                            visible: page.tab === "Installed"
                            text: qsTr("System packages")
                            checked: page.showSystemPackages
                            Layout.rightMargin: 6
                            QQC.ToolTip.visible: hovered
                            QQC.ToolTip.delay: 550
                            QQC.ToolTip.text: qsTr("Include runtimes, language packs, and other supporting packages.")
                            onToggled: {
                                page.showSystemPackages = checked
                                page.applyFilters(true)
                            }
                        }
                        StoreButton {
                            appearance: "quiet"
                            visible: page.filterCount > 0
                            text: qsTr("Clear filters")
                            onClicked: page.clearFilters()
                        }
                        FilterField {
                            Layout.fillWidth: false
                            Layout.preferredWidth: 150
                            showLabel: false
                            panel: page
                            panelMargin: page.gutter
                            label: qsTr("Sort results")
                            emptyLabel: qsTr("Most popular")
                            options: [{ label: qsTr("Name A–Z"), value: "name" }]
                            selection: market.sortOrder === "name" ? "name" : ""
                            onSelected: value => {
                                page.changingResults = true
                                market.setSortOrder(value === "name" ? "name" : "popular")
                                page.changingResults = false
                                page.resetViewport()
                            }
                        }
                        StoreButton {
                            Layout.preferredHeight: 38
                            text: page.filterCount ? qsTr("Filters (%1)").arg(page.filterCount) : qsTr("Filters")
                            icon.name: "view-filter-symbolic"
                            checkable: true
                            checked: page.filtersOpen
                            objectName: "toggle-filters"
                            onClicked: page.filtersOpen = checked
                        }
                    }
                }

                GridLayout {
                    visible: page.filtersOpen
                    Layout.fillWidth: true
                    columns: width >= 640 ? 4 : 2
                    rowSpacing: 10
                    columnSpacing: 10

                    FilterField {
                        visible: page.browse
                        panel: page; panelMargin: page.gutter; menuWidth: 310
                        label: qsTr("Source"); emptyLabel: qsTr("All sources"); options: market.sources; selection: page.source
                        onSelected: value => { page.source = value; page.applyFilters(true) }
                    }
                    FilterField {
                        panel: page; panelMargin: page.gutter
                        label: qsTr("Format"); emptyLabel: qsTr("All formats"); options: page.browse ? ["RPM", "Flatpak", "Snap", "AppImage", "GitHub"] : ["RPM", "Flatpak", "Snap", "AppImage"]; selection: page.format
                        onSelected: value => { page.format = value; page.applyFilters(true) }
                    }
                    FilterField {
                        panel: page; panelMargin: page.gutter
                        label: qsTr("Shield"); emptyLabel: qsTr("All shields"); options: ["Green", "Blue", "Amber", "Gray", "Red"]; selection: page.shield
                        onSelected: value => {
                            page.shield = value
                            page.applyFilters(true)
                            shieldInspection.restart()
                        }
                    }
                    FilterField {
                        visible: page.browse
                        panel: page; panelMargin: page.gutter
                        label: qsTr("Status"); emptyLabel: qsTr("Any status"); options: ["Installed", "Available"]; selection: page.installStatus
                        onSelected: value => { page.installStatus = value; page.applyFilters(true) }
                    }
                }

                Repeater {
                    model: page.browse ? [
                        { status: market.githubStatus, canRetry: market.githubSearchRetryable, key: "github:search", name: "GitHub" },
                        { status: market.snapStatus, canRetry: market.snapSearchRetryable, key: "snap:search", name: "Snap Store" }
                    ] : []
                    delegate: RowLayout {
                        required property var modelData
                        visible: Boolean(modelData.status)
                        Layout.fillWidth: true
                        QQC.Label {
                            objectName: modelData.key === "github:search" ? "github-status" : "snap-status"
                            Layout.fillWidth: true
                            text: parent.modelData.status
                            textFormat: Text.PlainText
                            opacity: 0.8
                            wrapMode: Text.Wrap
                        }
                        StoreButton {
                            visible: parent.modelData.canRetry
                            appearance: "quiet"
                            text: qsTr("Retry")
                            Accessible.name: qsTr("Retry %1").arg(parent.modelData.name)
                            onClicked: market.retrySource(parent.modelData.key)
                        }
                    }
                }

                RowLayout {
                    visible: page.catalogAlerts.length > 1 && !market.refreshing
                    Layout.fillWidth: true
                    QQC.Label {
                        Layout.fillWidth: true
                        text: page.browse
                            ? (market.refreshing ? qsTr("Checking software sources…") : qsTr("Some sources are cached or unavailable."))
                            : (market.syncingInstalled ? qsTr("Checking installed packages…") : qsTr("Some installed package lists are cached or unavailable."))
                        opacity: 0.8
                        wrapMode: Text.Wrap
                    }
                    StoreButton {
                        visible: page.catalogAlerts.length <= 3
                        appearance: "quiet"
                        text: page.sourceAlertsExpanded ? qsTr("Hide details") : qsTr("Source status")
                        onClicked: page.sourceAlertsExpanded = !page.sourceAlertsExpanded
                    }
                    StoreButton {
                        visible: page.browse && page.catalogAlerts.length > 3
                        appearance: "quiet"
                        text: qsTr("View sources")
                        onClicked: page.sourcesRequested()
                    }
                }

                Repeater {
                    model: page.catalogAlerts.length === 1
                        || (page.sourceAlertsExpanded && page.catalogAlerts.length <= 3) ? page.catalogAlerts : []
                    delegate: RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        QQC.Label {
                            Layout.fillWidth: true
                            text: qsTr("%1 · %2").arg(parent.modelData.label).arg(parent.modelData.status)
                            textFormat: Text.PlainText
                            opacity: 0.8
                            wrapMode: Text.Wrap
                        }
                        StoreButton {
                            visible: Boolean(parent.modelData.canRetry)
                            appearance: "quiet"
                            text: qsTr("Retry")
                            Accessible.name: qsTr("Retry %1").arg(parent.modelData.label)
                            onClicked: market.retrySource(parent.modelData.key)
                        }
                    }
                }
                Item { Layout.preferredHeight: 0 }
            }
        }
        footer: Item { height: 14 }

        delegate: QQC.ItemDelegate {
            id: item
            required property var entry
            required property int index
            width: results.cellWidth - results.gap
            height: results.cellHeight - results.gap
            leftInset: 0; rightInset: 0; topInset: 0; bottomInset: 0
            padding: 8
            focusPolicy: Qt.ClickFocus
            hoverEnabled: true
            readonly property bool selected: GridView.isCurrentItem && results.activeFocus
            readonly property string formatsText: page.browse ? (entry.formats || [entry.format]).join(" · ")
                : entry.source && (entry.source === entry.format || entry.source.includes("· " + entry.format))
                    ? entry.source : [entry.format, entry.source].filter(Boolean).join(" · ")
            text: entry.name
            Accessible.selected: GridView.isCurrentItem
            Accessible.description: [entry.summary, formatsText, entry.installed ? qsTr("Installed") : ""].filter(Boolean).join(". ")
            QQC.ToolTip.visible: appName.truncated && item.hovered && !rating.hovered
            QQC.ToolTip.delay: 550
            QQC.ToolTip.text: entry.name
            onClicked: {
                results.currentIndex = index
                page.entryRequested(entry)
            }
            background: RowFace { hovered: item.hovered || item.down; focused: item.selected }
            contentItem: RowLayout {
                    spacing: 13
                    AppIcon { entry: item.entry; Layout.preferredWidth: 46; Layout.preferredHeight: 46; Layout.alignment: Qt.AlignTop }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.alignment: Qt.AlignTop
                        spacing: 2
                        QQC.Label {
                            id: appName
                            text: item.entry.name
                            textFormat: Text.PlainText
                            font.weight: Font.DemiBold
                            font.pixelSize: 15
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                        QQC.Label {
                            visible: text.length > 0
                            text: item.entry.summary || (page.browse ? item.entry.source || "" : "")
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                            maximumLineCount: 2
                            elide: Text.ElideRight
                            font.pixelSize: 13
                            opacity: 0.68
                            Layout.fillWidth: true
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Kirigami.Icon {
                                visible: page.browse && item.entry.installed
                                source: "checkmark-symbolic"
                                color: Kirigami.Theme.positiveTextColor
                                Layout.preferredWidth: 14
                                Layout.preferredHeight: 14
                            }
                            QQC.Label {
                                text: page.browse && item.entry.installed ? qsTr("Installed · %1").arg(item.formatsText) : item.formatsText
                                textFormat: Text.PlainText
                                elide: Text.ElideRight
                                font.pixelSize: 12
                                opacity: 0.6
                                Layout.fillWidth: true
                            }
                            Shield {
                                id: rating
                                evidence: item.entry.shield
                                compact: true
                                muted: true
                                focusPolicy: item.GridView.isCurrentItem ? Qt.StrongFocus : Qt.ClickFocus
                                ratingContext: item.entry.shieldSource ? qsTr("Highest-rated variant · %1").arg(item.entry.shieldSource) : ""
                            }
                        }
                    }
            }
        }
    }

    ColumnLayout {
        visible: results.count === 0
        anchors.centerIn: parent
        width: Math.min(parent.width - 30, 350)
        spacing: 10
        Kirigami.Icon {
            source: search.text.length ? "search-symbolic" : "applications-other-symbolic"
            Layout.preferredWidth: 42
            Layout.preferredHeight: 42
            Layout.alignment: Qt.AlignHCenter
            opacity: 0.72
        }
        Title {
            section: true
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: !page.browse && market.syncingInstalled ? qsTr("Scanning installed software…")
                : market.indexing || market.refreshing ? qsTr("Reading your sources")
                : page.shield ? qsTr("No results with a %1 shield").arg(page.shield.toLowerCase())
                : page.browse ? qsTr("No matching software")
                : search.text.length || page.filterCount ? qsTr("No matching installed software")
                : page.showSystemPackages ? qsTr("No installed software found") : qsTr("No installed applications found")
            wrapMode: Text.Wrap
        }
        StoreButton {
            visible: !market.indexing && !market.refreshing && (page.browse || !market.syncingInstalled) && (search.text.length > 0 || page.category || page.filterCount > 0)
            text: qsTr("Reset search")
            Layout.alignment: Qt.AlignHCenter
            onClicked: {
                page.restoringTab = true
                search.clear()
                page.category = ""
                page.categoryLabel = ""
                page.restoringTab = false
                page.clearFilters()
                page.focusSearch()
            }
        }
        StoreButton {
            visible: !page.browse && !page.showSystemPackages && !market.indexing && !market.syncingInstalled
                && !search.text.length && !page.filterCount
            text: qsTr("Show system packages")
            Layout.alignment: Qt.AlignHCenter
            onClicked: {
                page.showSystemPackages = true
                page.applyFilters(true)
            }
        }
    }

    component RowFace: Rectangle {
        property bool hovered: false
        property bool focused: false
        readonly property color ink: Kirigami.Theme.textColor
        radius: 8
        color: Qt.rgba(ink.r, ink.g, ink.b, hovered ? 0.08 : 0)
        border.width: focused ? 2 : 0
        border.color: Kirigami.Theme.highlightColor
    }
}
