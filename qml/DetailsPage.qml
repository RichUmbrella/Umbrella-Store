import QtQuick
import QtQuick.Controls as QQC
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

QQC.ScrollView {
    id: page
    objectName: "package-details"
    required property string tab
    signal backRequested()
    property string selectedKey: ""
    property int screenshot: 0
    readonly property int defaultSelection: tab === "Installed"
        ? Math.max(0, market.detail.findIndex(item => item.installed)) : 0
    readonly property int selection: {
        const chosen = market.detail.findIndex(item => item.selectionKey === selectedKey)
        return chosen >= 0 ? chosen : defaultSelection
    }
    readonly property var variant: market.detail[selection] || ({})
    readonly property var screenshots: variant.screenshots || []
    readonly property int currentScreenshot: Math.min(screenshot, Math.max(0, screenshots.length - 1))
    readonly property int gutter: 22
    readonly property bool external: Boolean(variant.url)
    readonly property var releaseRpms: variant.format === "GitHub"
        ? (variant.assets || []).filter(asset => asset.format === "RPM") : []
    readonly property var releaseAppImages: variant.format === "GitHub"
        ? (variant.assets || []).filter(asset => asset.format === "AppImage") : []
    readonly property bool offersRpmInstall: releaseRpms.length === 1
    readonly property bool offersAppImage: !offersRpmInstall
        && (releaseAppImages.length === 1 || variant.format === "AppImage")
    readonly property bool offersInstall: offersRpmInstall || offersAppImage
    readonly property bool canAct: !market.busy && !market.downloading && !variant.verificationFailed
        && !(variant.unverified && variant.format === "RPM" && !variant.installed)
    QQC.ScrollBar.horizontal.policy: QQC.ScrollBar.AlwaysOff
    QQC.ScrollBar.vertical: StoreScrollBar {
        parent: page
        z: 1
        x: page.mirrored ? Math.max(0, page.leftPadding - width)
                         : page.width - Math.max(width, page.rightPadding)
        y: page.topPadding
        height: page.availableHeight
    }
    clip: true
    contentWidth: availableWidth

    Connections {
        target: page.visible ? page.Window.window : null
        function onActiveFocusItemChanged() {
            const focused = target.activeFocusItem
            const view = page.contentItem
            for (let item = focused; item && view; item = item.parent) {
                if (item === view.contentItem) {
                    page.revealControl(focused)
                    return
                }
            }
        }
    }

    function sourceLabel(entry) {
        const source = entry.source
        const format = entry.format
        if (source && (source === format || source.includes("· " + format)))
            return source
        return [format, source].filter(Boolean).join(" · ")
    }

    function moveScreenshot(step) {
        const next = currentScreenshot + step
        if (next >= 0 && next < screenshots.length)
            screenshot = next
    }

    function revealControl(control) {
        const view = contentItem
        const top = control.mapToItem(view.contentItem, 0, 0).y
        if (top < view.contentY)
            view.contentY = top
        else if (top + control.height > view.contentY + view.height)
            view.contentY = top + control.height - view.height
    }

    function fileSize(bytes) {
        if (bytes >= 1048576)
            return qsTr("%1 MiB").arg((bytes / 1048576).toLocaleString(Qt.locale(), "f", 1))
        if (bytes >= 1024)
            return qsTr("%1 KiB").arg((bytes / 1024).toLocaleString(Qt.locale(), "f", 0))
        return bytes > 0 ? qsTr("%1 bytes").arg(bytes) : ""
    }

    function resetPage() {
        selectedKey = market.detail[defaultSelection]?.selectionKey || ""
        screenshot = 0
        contentItem.contentY = 0
        back.forceActiveFocus()
        market.inspectPermissions(selection)
    }
    function selectVariant(row, index) {
        selectedKey = row.selectionKey
        screenshot = 0
        market.inspectPermissions(index)
    }

    ColumnLayout {
        width: page.width - 2 * page.gutter
        x: page.gutter
        spacing: 18

        StoreButton {
            id: back
            appearance: "quiet"
            text: qsTr("Back to %1").arg(page.tab)
            icon.name: "go-previous-symbolic"
            onClicked: page.backRequested()
        }

        ColumnLayout {
            Layout.fillWidth: true
            visible: market.detail.length === 0
            Title {
                Layout.fillWidth: true
                text: qsTr("App unavailable")
                wrapMode: Text.Wrap
            }
            QQC.Label {
                Layout.fillWidth: true
                text: qsTr("This app is no longer available in the current catalog.")
                wrapMode: Text.Wrap
            }
        }

        AppHeading {
            visible: Boolean(page.variant.name)
            Layout.fillWidth: true
            entry: page.variant
            details: [page.sourceLabel(page.variant), page.variant.version, page.variant.installed ? qsTr("Installed") : ""]
                .filter(Boolean).join(" · ")
            PrimaryButton {
                objectName: page.offersInstall ? "install-publisher-file" : "primary-package-action"
                visible: !page.variant.installed && Boolean(page.variant.operationId || page.external)
                enabled: page.canAct
                text: page.offersRpmInstall ? qsTr("Install RPM…") : page.offersAppImage ? qsTr("Install…")
                    : page.external ? (page.variant.format === "GitHub" && (page.variant.assets || []).length > 1
                        ? qsTr("Download all") : qsTr("Download")) : page.variant.format === "RPM" ? qsTr("Install") : qsTr("Install…")
                icon.name: page.external && !page.offersInstall ? "download-symbolic" : "system-software-install-symbolic"
                onClicked: {
                    if (page.offersInstall)
                        market.installPublisherFile(page.variant, (page.releaseRpms[0] || page.releaseAppImages[0])?.name || "")
                    else if (page.external)
                        market.download(page.variant)
                    else
                        market.act("install", page.variant)
                }
            }
            StoreButton {
                visible: page.offersInstall && !page.variant.installed
                enabled: page.canAct
                icon.name: "download-symbolic"
                text: (page.variant.assets || []).length > 1 ? qsTr("Download all") : qsTr("Download")
                onClicked: market.download(page.variant)
            }
            PrimaryButton {
                objectName: "open-installed-app"
                visible: Boolean(page.variant.installed && page.variant.desktopEntry && page.variant.desktopCompatible !== false)
                text: qsTr("Open")
                icon.name: "system-run-symbolic"
                onClicked: market.launchInstalledApp(page.variant.selectionKey)
            }
            StoreButton {
                visible: Boolean(page.variant.installed)
                enabled: !market.busy
                text: qsTr("Remove…")
                icon.name: "edit-delete-symbolic"
                onClicked: market.act("remove", page.variant)
            }
            StoreButton {
                objectName: "open-install-location"
                visible: Boolean(page.variant.installed)
                    && ["RPM", "Flatpak", "Snap", "AppImage"].includes(page.variant.format)
                text: qsTr("Open file location")
                icon.name: "folder-open-symbolic"
                onClicked: market.openInstallLocation(page.variant)
            }
            StoreButton {
                visible: page.external
                text: qsTr("Publisher release")
                icon.name: "internet-web-browser-symbolic"
                onClicked: market.openUrl(page.variant.url)
            }
            Shield {
                implicitHeight: 36
                evidence: page.variant.shield
                ratingContext: page.sourceLabel(page.variant)
            }
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: page.variant.desktopCompatible === false
            text: qsTr("This installed package is intended for another desktop session.")
        }
        Kirigami.InlineMessage {
            objectName: "blocked-package-verification"
            Layout.fillWidth: true
            visible: Boolean(page.variant.verificationFailed)
            type: Kirigami.MessageType.Error
            text: page.external ? qsTr("Verification failed. Installation and downloads are blocked.")
                : qsTr("Verification failed. Installation is blocked.")
        }
        QQC.Label {
            Layout.fillWidth: true
            visible: Boolean(page.variant.verificationFailed && page.variant.verificationError)
            text: page.variant.verificationError || ""
            textFormat: Text.PlainText
            wrapMode: Text.WrapAnywhere
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: !page.variant.verificationFailed && Boolean(page.variant.unverified) && page.variant.format === "RPM" && !page.variant.installed
            text: qsTr("Enable RPM signature verification for this repository before installing.")
        }

        GridLayout {
            id: columns
            readonly property bool wide: width >= 820
            Layout.fillWidth: true
            columns: wide ? 2 : 1
            columnSpacing: 22
            rowSpacing: 18

            ColumnLayout {
                Layout.row: columns.wide ? 0 : 1
                Layout.column: 0
                Layout.fillWidth: true
                Layout.preferredWidth: 3
                Layout.alignment: Qt.AlignTop
                visible: page.screenshots.length > 0 || Boolean(page.variant.description)
                spacing: 14
                Loader {
                    active: page.visible && page.screenshots.length > 0
                    visible: active
                    Layout.fillWidth: true
                    sourceComponent: ColumnLayout {
                        spacing: 9
                        RowLayout {
                            Layout.fillWidth: true
                            Title { section: true; text: qsTr("Screenshots"); Layout.fillWidth: true }
                            StoreButton {
                                implicitWidth: 32
                                implicitHeight: 32
                                visible: page.screenshots.length > 1
                                enabled: page.currentScreenshot > 0
                                icon.name: "go-previous-symbolic"
                                text: qsTr("Previous screenshot")
                                display: QQC.AbstractButton.IconOnly
                                onClicked: page.moveScreenshot(-1)
                            }
                            QQC.Label {
                                visible: page.screenshots.length > 1
                                text: qsTr("%1 of %2").arg(page.currentScreenshot + 1).arg(page.screenshots.length)
                            }
                            StoreButton {
                                implicitWidth: 32
                                implicitHeight: 32
                                visible: page.screenshots.length > 1
                                enabled: page.currentScreenshot + 1 < page.screenshots.length
                                icon.name: "go-next-symbolic"
                                text: qsTr("Next screenshot")
                                display: QQC.AbstractButton.IconOnly
                                onClicked: page.moveScreenshot(1)
                            }
                            StoreButton {
                                id: enlargeScreenshot
                                objectName: "enlarge-app-screenshot"
                                appearance: "quiet"
                                enabled: shot.status === Image.Ready
                                text: qsTr("Enlarge")
                                icon.name: "view-fullscreen-symbolic"
                                onClicked: screenshotDialog.open()
                            }
                        }
                        QQC.Label {
                            Layout.fillWidth: true
                            text: page.variant.screenshotSource
                                ? qsTr("Images from %1 may show an earlier app version.").arg(page.variant.screenshotSource)
                                : qsTr("Images may show an earlier app version.")
                            opacity: 0.8
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                        }
                        Surface {
                            Layout.fillWidth: true
                            Layout.preferredHeight: shot.status === Image.Error ? 94 : Math.min(370, width * 0.54)
                            Image {
                                id: shot
                                anchors.fill: parent
                                anchors.margins: 8
                                readonly property string primary: page.screenshots[page.currentScreenshot] || ""
                                readonly property string candidateSignature: [primary]
                                    .concat((page.variant.screenshotFallbacks || {})[primary] || []).filter(Boolean).join("\u001f")
                                readonly property var candidates: candidateSignature ? candidateSignature.split("\u001f") : []
                                property int candidate: 0
                                source: candidates[candidate] || ""
                                onCandidatesChanged: candidate = 0
                                onStatusChanged: {
                                    if (status !== Image.Error || candidate + 1 >= candidates.length)
                                        return
                                    const failed = String(source)
                                    Qt.callLater(function() {
                                        if (shot.status === Image.Error && String(shot.source) === failed
                                            && shot.candidate + 1 < shot.candidates.length)
                                            shot.candidate++
                                    })
                                }
                                sourceSize.width: Math.min(1440, Math.ceil(width * Screen.devicePixelRatio))
                                fillMode: Image.PreserveAspectFit
                                asynchronous: true
                                Accessible.name: qsTr("Screenshot of %1").arg(page.variant.name || "")
                            }
                            QQC.BusyIndicator { anchors.centerIn: parent; running: shot.status === Image.Loading }
                            QQC.Label {
                                anchors.centerIn: parent
                                visible: shot.status === Image.Error
                                text: qsTr("Screenshot unavailable")
                            }
                        }

                        StoreDialog {
                            id: screenshotDialog
                            objectName: "app-screenshot-preview"
                            parent: QQC.Overlay.overlay
                            anchors.centerIn: parent
                            width: Math.min(1080, parent ? parent.width - 48 : page.width)
                            height: Math.min(790, parent ? parent.height - 48 : page.height)
                            title: qsTr("Screenshot of %1").arg(page.variant.name || "")
                            onOpened: closeScreenshot.forceActiveFocus()
                            onClosed: if (enlargeScreenshot.visible) enlargeScreenshot.forceActiveFocus()

                            contentItem: ColumnLayout {
                                spacing: 8
                                Keys.onLeftPressed: page.moveScreenshot(-1)
                                Keys.onRightPressed: page.moveScreenshot(1)

                                Item {
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    Image {
                                        id: enlargedShot
                                        anchors.fill: parent
                                        source: screenshotDialog.visible ? shot.source : ""
                                        sourceSize.width: Math.min(1920, Math.ceil(width * Screen.devicePixelRatio))
                                        fillMode: Image.PreserveAspectFit
                                        asynchronous: true
                                        Accessible.name: screenshotDialog.title
                                    }
                                    QQC.BusyIndicator { anchors.centerIn: parent; running: enlargedShot.status === Image.Loading }
                                    QQC.Label {
                                        anchors.centerIn: parent
                                        visible: enlargedShot.status === Image.Error
                                        text: qsTr("Screenshot unavailable")
                                    }
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    StoreButton {
                                        visible: page.screenshots.length > 1
                                        enabled: page.currentScreenshot > 0
                                        text: qsTr("Previous")
                                        icon.name: "go-previous-symbolic"
                                        onClicked: page.moveScreenshot(-1)
                                    }
                                    QQC.Label {
                                        visible: page.screenshots.length > 1
                                        text: qsTr("%1 of %2").arg(page.currentScreenshot + 1).arg(page.screenshots.length)
                                    }
                                    StoreButton {
                                        visible: page.screenshots.length > 1
                                        enabled: page.currentScreenshot + 1 < page.screenshots.length
                                        text: qsTr("Next")
                                        icon.name: "go-next-symbolic"
                                        onClicked: page.moveScreenshot(1)
                                    }
                                    Item { Layout.fillWidth: true }
                                    StoreButton {
                                        id: closeScreenshot
                                        text: qsTr("Close")
                                        onClicked: screenshotDialog.close()
                                    }
                                }
                            }
                        }
                    }
                }
                Title { section: true; text: qsTr("About"); visible: description.visible }
                QQC.Label {
                    id: description
                    Layout.fillWidth: true
                    text: page.variant.description || ""
                    textFormat: Text.PlainText
                    visible: text.length > 0
                    wrapMode: Text.Wrap
                    lineHeight: 1.2
                }
            }
            ColumnLayout {
                Layout.row: 0
                Layout.column: columns.wide ? 1 : 0
                Layout.fillWidth: true
                Layout.preferredWidth: 2
                Layout.alignment: Qt.AlignTop
                spacing: 14
                Title { section: true; text: qsTr("Package variants"); visible: market.detail.length > 0 }

                Surface {
                    Layout.fillWidth: true
                    visible: market.detail.length > 0
                    implicitHeight: variants.implicitHeight + 2 * variants.anchors.margins
                    ColumnLayout {
                        id: variants
                        anchors.fill: parent
                        anchors.margins: 4
                        spacing: 1
                        Repeater {
                            id: variantChoices
                            model: market.detail
                            delegate: QQC.ItemDelegate {
                                id: item
                                required property var modelData
                                required property int index
                                Layout.fillWidth: true
                                objectName: "package-variant-" + index
                                leftInset: 0; rightInset: 0; topInset: 0; bottomInset: 0
                                Layout.minimumHeight: 60
                                leftPadding: 14
                                rightPadding: 14
                                topPadding: 9
                                bottomPadding: 9
                                hoverEnabled: true
                                focusPolicy: Qt.StrongFocus
                                readonly property bool selected: index === page.selection
                                Accessible.role: Accessible.RadioButton
                                Accessible.checkable: true
                                Accessible.checked: selected
                                Accessible.name: [modelData.source, modelData.version, modelData.arch,
                                    modelData.installed ? qsTr("Installed") : ""].filter(Boolean).join(" · ")
                                onClicked: page.selectVariant(modelData, index)
                                Keys.onUpPressed: chooseAdjacent(-1)
                                Keys.onDownPressed: chooseAdjacent(1)
                                Keys.onPressed: event => {
                                    if (event.key === Qt.Key_Home)
                                        chooseAdjacent(-index)
                                    else if (event.key === Qt.Key_End)
                                        chooseAdjacent(variantChoices.count - 1 - index)
                                    else
                                        return
                                    event.accepted = true
                                }
                                function chooseAdjacent(offset) {
                                    const next = variantChoices.itemAt(index + offset)
                                    if (next) {
                                        next.forceActiveFocus()
                                        page.selectVariant(next.modelData, next.index)
                                    }
                                }

                                background: Rectangle {
                                    radius: 8
                                    readonly property color accent: Kirigami.Theme.highlightColor
                                    color: item.selected || item.hovered
                                        ? Qt.rgba(accent.r, accent.g, accent.b, item.selected ? 0.10 : 0.06) : "transparent"
                                    border.width: item.activeFocus ? 1 : 0
                                    border.color: accent
                                }
                                contentItem: RowLayout {
                                    spacing: 12
                                    Rectangle {
                                        Layout.alignment: Qt.AlignVCenter
                                        Layout.preferredWidth: 14
                                        Layout.preferredHeight: 14
                                        radius: 7
                                        color: "transparent"
                                        border.width: item.selected ? 2 : 1
                                        border.color: item.selected ? Kirigami.Theme.highlightColor : Kirigami.Theme.disabledTextColor
                                        Rectangle {
                                            anchors.centerIn: parent
                                            width: 6
                                            height: 6
                                            radius: 3
                                            visible: item.selected
                                            color: Kirigami.Theme.highlightColor
                                        }
                                    }
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 4
                                        QQC.Label {
                                            Layout.fillWidth: true
                                            text: page.sourceLabel(item.modelData)
                                            textFormat: Text.PlainText
                                            font.weight: Font.DemiBold
                                            wrapMode: Text.Wrap
                                        }
                                        QQC.Label {
                                            Layout.fillWidth: true
                                            text: [item.modelData.version || qsTr("Version unavailable"),
                                                item.modelData.arch || qsTr("Architecture unavailable"), item.modelData.branch,
                                                item.modelData.installed ? qsTr("Installed") : ""]
                                                .filter(Boolean).join(" · ")
                                            opacity: 0.73
                                            textFormat: Text.PlainText
                                            wrapMode: Text.Wrap
                                        }
                                    }
                                    Shield {
                                        objectName: "variant-shield-" + item.index
                                        Layout.alignment: Qt.AlignRight | Qt.AlignVCenter
                                        muted: true
                                        evidence: item.modelData.shield
                                        compact: true
                                    }
                                }
                            }
                        }
                    }
                }
                Title {
                    section: true
                    text: qsTr("Release files")
                    visible: files.visible
                }
                Surface {
                    id: files
                    Layout.fillWidth: true
                    visible: page.variant.format === "GitHub" && Boolean(page.variant.assets?.length)
                    implicitHeight: releaseList.implicitHeight + 16

                    ColumnLayout {
                        id: releaseList
                        anchors.fill: parent
                        anchors.margins: 8
                        spacing: 1

                        Repeater {
                            model: files.visible ? page.variant.assets : []
                            delegate: ColumnLayout {
                                id: releaseFile
                                required property var modelData
                                required property int index
                                readonly property real bytes: Number(modelData.size || 0)
                                Layout.fillWidth: true
                                spacing: 0
                                Kirigami.Separator { visible: releaseFile.index > 0; Layout.fillWidth: true }
                                RowLayout {
                                    Layout.fillWidth: true
                                    Layout.margins: 7
                                    spacing: 10
                                    Kirigami.Icon {
                                        source: releaseFile.modelData.format === "AppImage"
                                            ? "application-x-executable" : "package-x-generic"
                                        Layout.preferredWidth: 21
                                        Layout.preferredHeight: 21
                                        opacity: 0.8
                                    }
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 3
                                        QQC.Label {
                                            Layout.fillWidth: true
                                            text: releaseFile.modelData.name || ""
                                            textFormat: Text.PlainText
                                            wrapMode: Text.WrapAnywhere
                                        }
                                        QQC.Label {
                                            Layout.fillWidth: true
                                            text: [releaseFile.modelData.format, page.fileSize(releaseFile.bytes)].filter(Boolean).join(" · ")
                                            textFormat: Text.PlainText
                                            opacity: 0.74
                                        }
                                    }
                                    StoreButton {
                                        objectName: "download-github-file-" + releaseFile.index
                                        enabled: page.canAct
                                        text: qsTr("Download")
                                        Accessible.name: qsTr("Download %1").arg(releaseFile.modelData.name)
                                        onClicked: market.downloadGithubFile(page.variant.selectionKey, releaseFile.modelData.name)
                                    }
                                    StoreButton {
                                        visible: releaseFile.modelData.format === "RPM" ? page.releaseRpms.length > 1
                                            : releaseFile.modelData.format === "AppImage" && !(page.offersAppImage && page.releaseAppImages.length === 1)
                                        enabled: page.canAct
                                        text: qsTr("Install…")
                                        Accessible.name: qsTr("Install %1").arg(releaseFile.modelData.name)
                                        onClicked: market.installPublisherFile(page.variant, releaseFile.modelData.name)
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        Item { Layout.preferredHeight: 14 }
    }
}
