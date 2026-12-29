import QtQuick
import QtQuick.Controls as QQC
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.newstuff as NewStuff

QQC.ScrollView {
    id: page
    objectName: "plasma-addons-page"
    required property Window host
    property var openCatalog: null
    readonly property color cardText: Kirigami.Theme.textColor
    readonly property int gutter: 22
    implicitWidth: 0
    contentWidth: availableWidth
    QQC.ScrollBar.vertical: StoreScrollBar {
        objectName: "plasma-addons-scrollbar"
        parent: page
        z: 1
        x: page.mirrored ? 0 : Math.max(0, page.width - width)
        y: page.topPadding
        height: page.availableHeight
    }
    QQC.ScrollBar.horizontal.policy: QQC.ScrollBar.AlwaysOff
    clip: true

    function revealCard(card) {
        const viewport = contentItem
        const y = card.mapToItem(viewport.contentItem, 0, 0).y
        const minimum = y + card.height + 12 - viewport.height
        const maximum = y - 12
        viewport.contentY = Math.max(0, Math.min(contentHeight - viewport.height,
            Math.max(minimum, Math.min(maximum, viewport.contentY))))
    }

    function focusAdjacent(index, columnStep, rowStep) {
        const columns = catalogGrid.columns
        const startRow = Math.floor(index / columns)
        const step = columnStep + rowStep * columns
        for (let next = index + step; next >= 0 && next < cards.count; next += step) {
            if (rowStep === 0 && Math.floor(next / columns) !== startRow)
                return false
            const target = cards.itemAt(next)
            if (target && target.enabled) {
                target.forceActiveFocus(Qt.TabFocusReason)
                return true
            }
        }
        return false
    }

    function browse(category, button) {
        if (openCatalog)
            return true
        if (!market.hasAddonCatalog(category.file))
            return false
        const dialog = catalog.createObject(page.host, { configFile: category.file })
        if (!dialog)
            return false
        openCatalog = dialog
        dialog.closing.connect(function() {
            openCatalog = null
            dialog.destroy()
            Qt.callLater(() => {
                if (page.visible && button && button.enabled)
                    button.forceActiveFocus(Qt.TabFocusReason)
            })
        })
        dialog.open()
        return true
    }

    ColumnLayout {
        width: page.width - 2 * page.gutter
        x: page.gutter
        spacing: 15

        Title {
            Layout.fillWidth: true
            text: qsTr("Plasma add-ons")
        }
        QQC.Label {
            Layout.fillWidth: true
            text: qsTr("Explore add-ons from KDE Store and manage those you’ve installed.")
            wrapMode: Text.Wrap
            opacity: 0.83
        }
        GridLayout {
            id: catalogGrid
            Layout.fillWidth: true
            columns: width >= 600 ? 2 : 1
            columnSpacing: 12
            rowSpacing: 12

            Repeater {
                id: cards
                model: [
                    { name: qsTr("Widgets"), detail: qsTr("Panels, clocks, and desktop tools"), icon: "view-grid-symbolic", file: "plasmoids.knsrc" },
                    { name: qsTr("Global themes"), detail: qsTr("Coordinated desktop appearance"), icon: "preferences-desktop-theme", file: "lookandfeel.knsrc" },
                    { name: qsTr("Plasma styles"), detail: qsTr("Panel and widget styling"), icon: "preferences-desktop-plasma", file: "plasma-themes.knsrc" },
                    { name: qsTr("Color schemes"), detail: qsTr("Colors for Plasma and applications"), icon: "preferences-desktop-color", file: "colorschemes.knsrc" },
                    { name: qsTr("Icons"), detail: qsTr("Desktop and application icon sets"), icon: "preferences-desktop-icons", file: "icons.knsrc" },
                    { name: qsTr("Cursors"), detail: qsTr("Mouse pointer themes"), icon: "preferences-desktop-cursors", file: "xcursor.knsrc" },
                    { name: qsTr("Wallpapers"), detail: qsTr("Desktop backgrounds"), icon: "preferences-desktop-wallpaper", file: "wallpaper.knsrc" },
                    { name: qsTr("Window decorations"), detail: qsTr("Window borders and title bars"), icon: "preferences-system-windows", file: "window-decorations.knsrc" },
                    { name: qsTr("Window effects"), detail: qsTr("Animations and visual effects"), icon: "preferences-desktop-effects", file: "kwineffect.knsrc" },
                    { name: qsTr("KWin scripts"), detail: qsTr("Window management extensions"), icon: "application-x-executable", file: "kwinscripts.knsrc" }
                ]
                delegate: QQC.ItemDelegate {
                    id: card
                    required property int index
                    required property var modelData
                    readonly property bool available: page.visible && market.hasAddonCatalog(modelData.file)
                    property bool openFailed: false
                    objectName: "addon-" + modelData.file
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    Layout.minimumHeight: 78
                    leftInset: 0
                    rightInset: 0
                    topInset: 0
                    bottomInset: 0
                    leftPadding: 18
                    rightPadding: 18
                    topPadding: 14
                    bottomPadding: 14
                    hoverEnabled: true
                    activeFocusOnTab: true
                    text: modelData.name
                    Accessible.role: Accessible.Button
                    Accessible.name: qsTr("Browse %1").arg(modelData.name)
                    enabled: available && !page.openCatalog
                    Accessible.description: detail.text
                    onClicked: openFailed = !page.browse(modelData, card)
                    onActiveFocusChanged: if (activeFocus) page.revealCard(card)
                    Keys.onLeftPressed: event => event.accepted = page.focusAdjacent(index, page.mirrored ? 1 : -1, 0)
                    Keys.onRightPressed: event => event.accepted = page.focusAdjacent(index, page.mirrored ? -1 : 1, 0)
                    Keys.onUpPressed: event => event.accepted = page.focusAdjacent(index, 0, -1)
                    Keys.onDownPressed: event => event.accepted = page.focusAdjacent(index, 0, 1)
                    background: Surface {
                        emphasized: card.activeFocus
                        hovered: card.hovered
                    }
                    contentItem: RowLayout {
                        spacing: 14
                        Rectangle {
                            Layout.alignment: Qt.AlignVCenter
                            Layout.preferredWidth: 42
                            Layout.preferredHeight: 42
                            color: Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g,
                                Kirigami.Theme.textColor.b, 0.055)
                            radius: 8
                            Kirigami.Icon {
                                anchors.centerIn: parent
                                width: 27
                                height: 27
                                source: card.modelData.icon
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 3
                            QQC.Label {
                                Layout.fillWidth: true
                                text: card.text
                                color: page.cardText
                                opacity: card.available ? 1 : 0.78
                                font.weight: Font.DemiBold
                                textFormat: Text.PlainText
                                wrapMode: Text.Wrap
                            }
                            QQC.Label {
                                id: detail
                                Layout.fillWidth: true
                                text: !card.available ? qsTr("Catalog unavailable on this system")
                                    : card.openFailed ? qsTr("Couldn’t open the KDE catalog.") : card.modelData.detail
                                color: page.cardText
                                opacity: 0.79
                                textFormat: Text.PlainText
                                wrapMode: Text.Wrap
                            }
                        }
                        Kirigami.Icon {
                            source: card.available ? "arrow-right-symbolic" : "dialog-information-symbolic"
                            Layout.preferredWidth: 15
                            Layout.preferredHeight: 15
                            opacity: 0.73
                        }
                    }
                }
            }
        }
        Item { Layout.preferredHeight: 12 }
    }

    Component {
        id: catalog
        NewStuff.Dialog {
            objectName: "plasma-addon-catalog"
            transientParent: page.host
            width: Math.min(page.host.width - 32, 1000)
            height: Math.min(page.host.height - 32, 720)
            modality: Qt.WindowModal
        }
    }
}
