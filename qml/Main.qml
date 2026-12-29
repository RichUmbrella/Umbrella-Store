import QtQuick
import QtQuick.Controls as QQC
import QtQuick.Layouts
import QtQuick.Dialogs
import org.kde.kirigami as Kirigami

Kirigami.ApplicationWindow {
    id: window
    width: 1120
    height: 760
    minimumWidth: 720
    minimumHeight: 560
    visible: true
    flags: Qt.Window | Qt.FramelessWindowHint
    title: qsTr("Umbrella Store")
    pageStack.globalToolBar.style: Kirigami.ApplicationHeaderStyle.None

    property string activeTab: "Browse"
    property string layoutView: "catalog"
    property string appStreamRequest: ""
    property string dismissedStatus: ""
    readonly property bool narrowRail: width < 900
    readonly property bool maximized: visibility === Window.Maximized || visibility === Window.FullScreen
    readonly property url storeIcon: Qt.resolvedUrl("../assets/io.github.FedoraMarketplace.png")
    readonly property string operationStatus: [market.status, market.downloadMessage].filter(Boolean).join("\n")

    readonly property bool operationInProgress: market.busy || market.downloading
    readonly property bool canOpenPackage: !operationInProgress && !localDialog.visible && !confirmDialog.visible
    onOperationInProgressChanged: if (operationInProgress) dismissedStatus = ""

    component RetainedPage: Loader {
        id: retained
        required property string viewName
        active: false

        function loadIfSelected() {
            if (!active && window.layoutView === viewName)
                active = true
        }

        Component.onCompleted: loadIfSelected()
        Connections {
            target: window
            function onLayoutViewChanged() { retained.loadIfSelected() }
        }
    }

    function toggleMaximized() {
        if (maximized)
            showNormal()
        else
            showMaximized()
    }
    function navigate(tab) {
        activeTab = tab
        if (tab === "Browse" || tab === "Installed") {
            layoutView = "catalog"
            catalogPage.activateTab(tab)
        } else if (tab === "Updates") {
            layoutView = "updates"
            market.checkUpdates(false)
        } else {
            layoutView = tab === "Activity" ? "activity" : tab === "Sources" ? "sources"
                : tab === "Plasma add-ons" ? "addons" : "settings"
        }
    }
    function backToCatalog() {
        layoutView = "catalog"
        catalogPage.focusResults()
    }
    function revealDetail() {
        layoutView = "detail"
        Qt.callLater(detailPage.resetPage)
    }
    function openEntry(row) {
        if (!row || !row.group)
            return
        market.openGroup(row.group)
        revealDetail()
    }
    function openRequestedComponent() {
        if (appStreamRequest && market.openComponent(appStreamRequest)) {
            appStreamRequest = ""
            revealDetail()
        }
    }
    function consumeUrls() {
        if (!canOpenPackage || market.localPackage.name || !market.pendingUrls.length)
            return
        const url = String(market.pendingUrls[0])
        market.removeFirstUrl()
        if (url.toLowerCase().startsWith("appstream:")) {
            appStreamRequest = decodeURIComponent(url.substring(10).replace(/^\/\//, "").split(/[?#]/)[0])
            navigate("Browse")
            catalogPage.setQuery(appStreamRequest.replace(/\.desktop$/, ""))
            openRequestedComponent()
            Qt.callLater(consumeUrls)
        } else {
            market.openUrl(url)
        }
    }

    Shortcut {
        sequences: [StandardKey.Find]
        onActivated: {
            if (window.layoutView === "sources" && sourcesLoader.item) {
                sourcesLoader.item.focusSearch()
                return
            }
            if (window.layoutView === "activity" && activityLoader.item) {
                activityLoader.item.focusSearch()
                return
            }
            if (activeTab !== "Installed")
                navigate("Browse")
            else
                layoutView = "catalog"
            catalogPage.focusSearch()
        }
    }
    Shortcut {
        sequences: [StandardKey.Open]
        enabled: window.canOpenPackage
        onActivated: openFile.open()
    }
    Shortcut {
        sequence: "Alt+Left"
        onActivated: if (layoutView === "detail") backToCatalog()
    }

    Connections {
        target: market
        function onConfirmation(title, details, action) {
            confirmDialog.title = title
            confirmDialog.details = details
            confirmDialog.action = action
            confirmDialog.open()
        }
        function onLocalChanged() {
            if (market.localPackage.name)
                localDialog.open()
            else if (localDialog.visible)
                localDialog.close()
        }
        function onUrlsChanged() {
            window.show()
            window.raise()
            window.requestActivate()
            consumeUrls()
        }
        function onStateChanged() {
            if (!market.localPackage.name && !localDialog.visible)
                Qt.callLater(consumeUrls)
        }
        function onDownloadChanged() {
            if (!market.downloading)
                Qt.callLater(consumeUrls)
        }
        function onCatalogChanged() { openRequestedComponent() }
    }

    FileDialog {
        id: openFile
        title: qsTr("Open software package")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Software packages (*.rpm *.flatpak *.flatpakref)"), qsTr("All files (*)")]
        onAccepted: market.enqueueFiles([String(selectedFile)])
    }

    TransactionDialog {
        id: confirmDialog
        host: window.contentItem
        onAccepted: market.confirm(true)
        onRejected: market.confirm(false)
        onClosed: Qt.callLater(window.consumeUrls)
    }

    StoreDialog {
        id: localDialog
        anchors.centerIn: parent
        objectName: "local-package-review"
        property bool submitting: false
        readonly property string report: market.localPackage.verification || ""
        readonly property int detailOffset: report.indexOf("\n\n")
        title: market.localPackage.format === "RPM" ? qsTr("Review RPM") : qsTr("Review local package")
        onOpened: {
            submitting = false
            signatureDetails.checked = false
            localReview.contentY = 0
            closeLocal.forceActiveFocus()
        }
        onClosed: {
            if (!submitting && !market.busy) {
                market.discardLocal()
                Qt.callLater(consumeUrls)
            }
        }
        width: Math.min(window.width - 50, 660)
        contentItem: ColumnLayout {
            spacing: 12
            Flickable {
                id: localReview
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(reviewContent.implicitHeight, window.height * 0.64)
                contentWidth: width
                contentHeight: reviewContent.implicitHeight
                boundsBehavior: Flickable.StopAtBounds
                clip: true
                QQC.ScrollBar.vertical: StoreScrollBar {}

                function reveal(item, extraY = 0, targetHeight = item.height) {
                    const top = item.mapToItem(contentItem, 0, extraY).y
                    const bottom = top + Math.min(height, targetHeight)
                    if (top < contentY)
                        contentY = Math.max(0, top)
                    else if (bottom > contentY + height)
                        contentY = Math.min(bottom - height, Math.max(0, contentHeight - height))
                }
                ColumnLayout {
                    id: reviewContent
                    width: Math.max(1, localReview.width - 11)
                    spacing: 12
                    Title { section: true; text: market.localPackage.name || ""; Layout.fillWidth: true; wrapMode: Text.WrapAnywhere }
                    QQC.Label {
                        text: [market.localPackage.format, market.localPackage.version, market.localPackage.arch,
                            market.localPackage.source].filter(Boolean).join(" · ")
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    QQC.Label {
                        readonly property string selectedFile: market.localPackage.fileName || ""
                        visible: Boolean(selectedFile) && selectedFile !== market.localPackage.name
                        text: qsTr("File: %1").arg(selectedFile)
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                        opacity: 0.82
                    }
                    Surface {
                        Layout.fillWidth: true
                        implicitHeight: verificationSummary.implicitHeight + 26
                        ColumnLayout {
                            id: verificationSummary
                            anchors.fill: parent
                            anchors.margins: 13
                            spacing: 7
                            Shield { evidence: market.localPackage.shield || ({}) }
                            QQC.Label {
                                Layout.fillWidth: true
                                text: localDialog.detailOffset < 0 ? localDialog.report
                                    : localDialog.report.slice(0, localDialog.detailOffset)
                                wrapMode: Text.WrapAnywhere
                                textFormat: Text.PlainText
                            }
                        }
                    }
                    StoreSwitch {
                        id: signatureDetails
                        text: qsTr("Show signature details")
                        visible: localDialog.detailOffset >= 0
                        onActiveFocusChanged: if (activeFocus) localReview.reveal(signatureDetails)
                    }
                    TextEdit {
                        id: signatureReport
                        visible: signatureDetails.visible && signatureDetails.checked
                        Layout.fillWidth: true
                        text: localDialog.report.slice(localDialog.detailOffset + 2)
                        textFormat: Text.PlainText
                        wrapMode: TextEdit.Wrap
                        readOnly: true
                        selectByMouse: true
                        activeFocusOnTab: visible
                        color: Kirigami.Theme.textColor
                        selectionColor: Kirigami.Theme.highlightColor
                        selectedTextColor: Kirigami.Theme.highlightedTextColor
                        font: Kirigami.Theme.defaultFont
                        Accessible.name: qsTr("Signature details")
                        onCursorRectangleChanged: if (activeFocus)
                            localReview.reveal(signatureReport, cursorRectangle.y, cursorRectangle.height)
                        onActiveFocusChanged: if (activeFocus)
                            localReview.reveal(signatureReport, cursorRectangle.y, cursorRectangle.height)
                    }
                    QQC.Label {
                        visible: Boolean(market.localPackage.summary)
                        text: market.localPackage.summary || ""
                        Layout.fillWidth: true
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                    }
                }
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                StoreButton {
                    id: closeLocal
                    text: qsTr("Close")
                    onClicked: localDialog.close()
                }
                PrimaryButton {
                    objectName: "local-package-install"
                    visible: !market.localPackage.blocked
                    text: qsTr("Install…")
                    icon.name: "system-software-install-symbolic"
                    enabled: Boolean(market.localPackage.name) && !market.localPackage.blocked && !market.busy
                    onClicked: {
                        localDialog.submitting = true
                        localDialog.close()
                        market.installLocal()
                    }
                }
            }
        }
    }

    DropArea {
        id: packageDrop
        z: 2
        anchors.fill: parent
        enabled: window.canOpenPackage
        onDropped: drop => {
            const packages = drop.urls.filter(url => /\.(rpm|flatpak|flatpakref)$/i.test(String(url)))
            if (packages.length) {
                market.enqueueFiles(packages.map(String))
                drop.acceptProposedAction()
            }
        }
    }

    // Dragging the empty parts of the top strip moves the window.
    MouseArea {
        property point origin
        width: parent.width
        height: 58
        onPressed: mouse => origin = Qt.point(mouse.x, mouse.y)
        onPositionChanged: mouse => {
            if (Math.abs(mouse.x - origin.x) + Math.abs(mouse.y - origin.y) > 6)
                window.startSystemMove()
        }
        onDoubleClicked: window.toggleMaximized()
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            readonly property color ink: Kirigami.Theme.textColor
            Layout.fillHeight: true
            Layout.preferredWidth: window.narrowRail ? 190 : 220
            color: Qt.rgba(ink.r, ink.g, ink.b, 0.055)

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 10
                spacing: 2

                RowLayout {
                    Layout.leftMargin: 10
                    Layout.topMargin: 5
                    Layout.bottomMargin: 13
                    spacing: 10
                    Image {
                        source: window.storeIcon
                        Layout.preferredWidth: 26
                        Layout.preferredHeight: 26
                        sourceSize: Qt.size(52, 52)
                        fillMode: Image.PreserveAspectFit
                    }
                    Title { objectName: "store-brand"; section: true; text: qsTr("Umbrella Store"); font.pixelSize: 15; Layout.fillWidth: true }
                }
                RailButton {
                    text: qsTr("Browse")
                    icon.name: "view-app-grid-symbolic"
                    current: activeTab === "Browse" && !catalogPage.category
                    onClicked: {
                        navigate("Browse")
                        catalogPage.chooseCategory("", "")
                    }
                }
                RailButton {
                    objectName: "nav-installed"
                    text: qsTr("Installed")
                    icon.name: "checkmark-symbolic"
                    countText: market.installedCount ? String(market.installedCount) : ""
                    current: activeTab === "Installed"
                    onClicked: navigate("Installed")
                }
                RailButton {
                    text: qsTr("Updates")
                    icon.name: "download-symbolic"
                    countText: market.updates.length ? String(market.updates.length) : ""
                    current: activeTab === "Updates"
                    onClicked: navigate("Updates")
                }
                RailButton {
                    text: qsTr("Activity")
                    icon.name: "view-history-symbolic"
                    current: activeTab === "Activity"
                    onClicked: navigate("Activity")
                }
                Item { Layout.preferredHeight: 10 }
                CategorySidebar {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    selection: window.activeTab === "Browse" ? catalogPage.category : "none"
                    onCategoryChosen: (key, label) => {
                        if (window.activeTab !== "Browse" || window.layoutView !== "catalog")
                            window.navigate("Browse")
                        catalogPage.chooseCategory(key, label)
                    }
                }
                Item { Layout.preferredHeight: 10 }
                RailButton {
                    objectName: "nav-plasma-addons"
                    visible: market.plasmaSession
                    text: qsTr("Plasma add-ons")
                    icon.name: "applications-other-symbolic"
                    current: activeTab === "Plasma add-ons"
                    onClicked: navigate("Plasma add-ons")
                }
                RailButton {
                    objectName: "nav-sources"
                    text: qsTr("Sources")
                    icon.name: "view-list-details-symbolic"
                    countText: market.sources.length ? String(market.sources.length) : ""
                    current: activeTab === "Sources"
                    onClicked: navigate("Sources")
                }
                RailButton {
                    objectName: "nav-settings"
                    text: qsTr("Settings")
                    icon.name: "configure-symbolic"
                    current: activeTab === "Settings"
                    onClicked: navigate("Settings")
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 22
                Layout.rightMargin: 10
                Layout.topMargin: 10
                Layout.bottomMargin: 12
                spacing: 8
                SearchField {
                    id: storeSearch
                    objectName: "catalog-search"
                    Layout.fillWidth: true
                    placeholderText: !catalogPage.browse ? qsTr("Search installed software")
                        : catalogPage.categoryLabel ? qsTr("Search in %1").arg(catalogPage.categoryLabel)
                        : qsTr("Search apps and packages")
                    onTextEdited: {
                        if (window.layoutView === "catalog")
                            return
                        // Going back to Browse restores its previous query, so put the new one back.
                        const typed = text
                        if (window.layoutView !== "detail")
                            window.navigate("Browse")
                        window.layoutView = "catalog"
                        text = typed
                    }
                    Keys.onDownPressed: event => {
                        if (window.layoutView === "catalog" && market.resultCount && !inputMethodComposing)
                            catalogPage.focusResults()
                        else
                            event.accepted = false
                    }
                    onAccepted: catalogPage.submitSearch()
                }
                StoreButton {
                    id: refreshButton
                    readonly property bool installed: window.activeTab === "Installed"
                    readonly property bool working: market.indexing || (installed ? market.syncingInstalled : market.refreshing)
                    enabled: !working
                    icon.name: "view-refresh-symbolic"
                    text: working ? qsTr("Refreshing…") : installed ? qsTr("Rescan") : qsTr("Refresh")
                    display: window.width < 860 ? QQC.AbstractButton.IconOnly : QQC.AbstractButton.TextBesideIcon
                    Accessible.name: installed ? qsTr("Rescan installed software") : qsTr("Refresh catalog")
                    onClicked: installed ? market.refreshInstalled() : market.refresh(true)
                }
                StoreButton {
                    text: qsTr("Open package…")
                    icon.name: "document-open-symbolic"
                    display: QQC.AbstractButton.IconOnly
                    enabled: window.canOpenPackage
                    onClicked: openFile.open()
                }
                RowLayout {
                    spacing: 2
                    WindowButton { text: qsTr("Minimize"); glyphHeight: 2; onClicked: window.showMinimized() }
                    WindowButton {
                        text: window.maximized ? qsTr("Restore") : qsTr("Maximize")
                        glyphHeight: window.maximized ? 8 : 11
                        onClicked: window.toggleMaximized()
                    }
                    WindowButton { text: qsTr("Close window"); icon.name: "window-close-symbolic"; onClicked: window.close() }
                }
            }

            StackLayout {
                id: stage
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: ["catalog", "detail", "updates", "settings", "sources", "addons", "activity"].indexOf(window.layoutView)
                onCurrentIndexChanged: pageFade.restart()
                NumberAnimation {
                    id: pageFade
                    target: stage
                    property: "opacity"
                    from: 0
                    to: 1
                    duration: Kirigami.Units.longDuration
                    easing.type: Easing.OutCubic
                }
                CatalogPage {
                    id: catalogPage
                    search: storeSearch
                    onEntryRequested: entry => window.openEntry(entry)
                    onSourcesRequested: window.navigate("Sources")
                }
                DetailsPage { id: detailPage; tab: window.activeTab; onBackRequested: window.backToCatalog() }
                RetainedPage { viewName: "updates"; sourceComponent: UpdatesPage {} }
                RetainedPage { viewName: "settings"; sourceComponent: SettingsPage {} }
                RetainedPage { id: sourcesLoader; viewName: "sources"; sourceComponent: SettingsPage { sourcesOnly: true } }
                RetainedPage { viewName: "addons"; sourceComponent: AddonsPage { host: window } }
                RetainedPage { id: activityLoader; viewName: "activity"; sourceComponent: ActivityPage {} }
            }

            Surface {
                id: operationPanel
                Layout.fillWidth: true
                Layout.leftMargin: 22
                Layout.bottomMargin: 14
                Layout.rightMargin: 22
                implicitHeight: operationLayout.implicitHeight + 22
                visible: window.operationInProgress || (window.operationStatus && window.operationStatus !== window.dismissedStatus)
                RowLayout {
                    id: operationLayout
                    anchors.fill: parent
                    anchors.margins: 11
                    anchors.leftMargin: 18
                    spacing: 12
                    Kirigami.Icon {
                        source: market.downloading ? "download-symbolic" : "dialog-information-symbolic"
                        Layout.preferredWidth: 18
                        Layout.preferredHeight: 18
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        QQC.Label {
                            text: window.operationStatus
                            textFormat: Text.PlainText
                            maximumLineCount: 3
                            elide: Text.ElideRight
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                        QQC.ProgressBar {
                            visible: market.busy || market.downloading
                            indeterminate: (market.downloading ? market.downloadProgress : market.progress) < 0
                            from: 0
                            to: 100
                            value: Math.max(0, market.downloading ? market.downloadProgress : market.progress)
                            Layout.fillWidth: true
                            Accessible.name: qsTr("Transaction progress")
                        }
                    }
                    StoreButton {
                        appearance: "quiet"
                        text: qsTr("Dismiss status")
                        icon.name: "window-close-symbolic"
                        display: QQC.AbstractButton.IconOnly
                        visible: !market.busy && !market.downloading
                        onClicked: window.dismissedStatus = window.operationStatus
                    }
                }
            }
        }
    }

    // The window has no system frame, so its edges start the resize themselves.
    Repeater {
        model: window.maximized ? [] : [[-1, -1], [0, -1], [1, -1], [-1, 0], [1, 0], [-1, 1], [0, 1], [1, 1]]
        delegate: MouseArea {
            required property var modelData
            readonly property int across: modelData[0]
            readonly property int down: modelData[1]
            z: 5
            width: across ? (down ? 12 : 5) : parent.width - 24
            height: down ? (across ? 12 : 5) : parent.height - 24
            x: across < 0 ? 0 : across > 0 ? parent.width - width : 12
            y: down < 0 ? 0 : down > 0 ? parent.height - height : 12
            cursorShape: across && down ? (across === down ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor)
                : across ? Qt.SizeHorCursor : Qt.SizeVerCursor
            onPressed: window.startSystemResize((across < 0 ? Qt.LeftEdge : across > 0 ? Qt.RightEdge : 0)
                | (down < 0 ? Qt.TopEdge : down > 0 ? Qt.BottomEdge : 0))
        }
    }

    component WindowButton: StoreButton {
        id: control
        property int glyphHeight: 0
        appearance: "quiet"
        display: QQC.AbstractButton.IconOnly
        implicitWidth: 36
        focusPolicy: Qt.NoFocus
        Accessible.name: text
        Rectangle {
            visible: control.glyphHeight > 0
            anchors.centerIn: parent
            width: Math.max(11, height)
            height: control.glyphHeight
            radius: 2
            color: height > 2 ? "transparent" : control.foreground
            border.width: 1.5
            border.color: control.foreground
        }
    }

    component RailButton: QQC.ItemDelegate {
        id: button
        property bool current: false
        property string countText: ""
        readonly property color accent: Kirigami.Theme.highlightColor
        readonly property color neutral: Kirigami.Theme.textColor
        Layout.fillWidth: true
        implicitHeight: window.height < 680 ? 32 : 36
        leftInset: 0; rightInset: 0; topInset: 0; bottomInset: 0
        leftPadding: 13
        rightPadding: 13
        Accessible.name: countText ? text + ", " + countText : text
        hoverEnabled: true
        opacity: enabled ? 1 : 0.5

        contentItem: RowLayout {
            spacing: 11
            Kirigami.Icon {
                source: button.icon.name
                color: button.current ? button.accent : button.neutral
                Layout.preferredWidth: 17
                Layout.preferredHeight: 17
            }
            QQC.Label {
                text: button.text
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                elide: Text.ElideRight
                font.weight: Font.Medium
            }
            QQC.Label {
                visible: Boolean(button.countText)
                text: button.countText
                opacity: 0.65
                font.pixelSize: 12
            }
        }
        background: Rectangle {
            radius: 8
            color: Qt.rgba(button.neutral.r, button.neutral.g, button.neutral.b, button.current ? 0.11 : button.hovered ? 0.06 : 0)
            border.width: button.visualFocus ? 2 : 0
            border.color: button.accent
            Behavior on color { ColorAnimation { duration: Kirigami.Units.shortDuration } }
        }
        QQC.ToolTip.visible: hovered && contentItem.children[1].truncated
        QQC.ToolTip.delay: 450
        QQC.ToolTip.text: text
    }
}
