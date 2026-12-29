import QtQuick
import QtQuick.Controls as QQC
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

QQC.ScrollView {
    id: sidebar
    objectName: "browse-categories"
    required property string selection
    signal categoryChosen(string key, string label)
    readonly property string activeSection: selection.split("/")[0]
    readonly property var selectedSection: sections.find(section => section.children && (section.key === activeSection
        || (activeSection.startsWith("@other|") && section.key.startsWith("@other|"))))
    property real categoryListOffset: 0
    property string lastSection: ""
    implicitWidth: 0
    contentWidth: availableWidth
    clip: true
    QQC.ScrollBar.horizontal.policy: QQC.ScrollBar.AlwaysOff
    QQC.ScrollBar.vertical: StoreScrollBar {
        objectName: "category-scrollbar"
        parent: sidebar
        z: 1
        x: sidebar.mirrored ? 0 : Math.max(0, sidebar.width - width)
        y: sidebar.topPadding
        height: sidebar.availableHeight
    }
    onActiveSectionChanged: {
        if (!contentItem)
            return
        contentItem.cancelFlick()
        contentItem.contentY = contentItem.originY
    }

    function item(key, label, icon, children = null) {
        return { key, label, icon, children }
    }

    readonly property var mainSections: [
        item("Accessibility", qsTr("Accessibility"), "preferences-desktop-accessibility-symbolic", [
            item("ScreenReader|TextToSpeech", qsTr("Screen reading and speech"), "preferences-desktop-accessibility-symbolic"),
            item("ScreenMagnifier", qsTr("Magnification"), "preferences-desktop-accessibility-symbolic"),
            item("InputAccessibility|Keyboard", qsTr("Keyboard and input"), "preferences-desktop-accessibility-symbolic")
        ]),
        item("Development", qsTr("Development"), "applications-development-symbolic", [
            item("IDE", qsTr("Code editors"), "accessories-text-editor-symbolic"),
            item("Debugger", qsTr("Debuggers"), "tools-report-bug-symbolic"),
            item("RevisionControl", qsTr("Version control"), "vcs-branch-symbolic"),
            item("Database", qsTr("Databases"), "server-database-symbolic")
        ]),
        item("Education", qsTr("Education"), "applications-education-symbolic", [
            item("Languages|Literature", qsTr("Languages and reading"), "applications-education-symbolic"),
            item("History|Geography", qsTr("History and geography"), "applications-education-symbolic"),
            item("KidsGame", qsTr("Learning games"), "applications-education-symbolic"),
            item("Art", qsTr("Art and music"), "applications-education-symbolic")
        ]),
        item("Game", qsTr("Games"), "applications-games-symbolic", [
            item("ActionGame", qsTr("Action"), "applications-games-symbolic"),
            item("ArcadeGame", qsTr("Arcade"), "applications-games-symbolic"),
            item("AdventureGame|RolePlaying", qsTr("Adventure and RPG"), "applications-games-symbolic"),
            item("BoardGame|LogicGame", qsTr("Board and puzzle"), "applications-games-symbolic"),
            item("Emulator", qsTr("Emulators"), "applications-games-symbolic"),
            item("Simulation|SportsGame", qsTr("Simulation and sports"), "applications-games-symbolic"),
            item("StrategyGame", qsTr("Strategy"), "applications-games-symbolic")
        ]),
        item("Graphics", qsTr("Graphics"), "applications-graphics-symbolic", [
            item("3DGraphics", qsTr("3D"), "applications-graphics-symbolic"),
            item("VectorGraphics", qsTr("Drawing"), "draw-freehand-symbolic"),
            item("RasterGraphics|2DGraphics", qsTr("Painting and editing"), "draw-brush-symbolic"),
            item("Photography", qsTr("Photography"), "camera-photo-symbolic"),
            item("Publishing", qsTr("Publishing"), "document-edit-symbolic"),
            item("Scanning|OCR", qsTr("Scanning and OCR"), "scanner-symbolic"),
            item("Viewer", qsTr("Image viewers"), "image-x-generic-symbolic")
        ]),
        item("Network", qsTr("Internet"), "applications-internet-symbolic", [
            item("WebBrowser", qsTr("Web browsers"), "internet-web-browser-symbolic"),
            item("Email", qsTr("Email"), "mail-message-new-symbolic"),
            item("InstantMessaging|Chat", qsTr("Messaging"), "mail-message-symbolic"),
            item("FileTransfer|P2P", qsTr("File sharing"), "folder-remote-symbolic")
        ]),
        item("AudioVideo", qsTr("Multimedia"), "applications-multimedia-symbolic", [
            item("Audio|Music", qsTr("Audio and music"), "audio-x-generic-symbolic"),
            item("Video", qsTr("Video"), "video-x-generic-symbolic"),
            item("AudioVideoEditing", qsTr("Editing"), "document-edit-symbolic"),
            item("Recorder", qsTr("Recording"), "media-record-symbolic")
        ]),
        item("Office", qsTr("Office"), "applications-office-symbolic", [
            item("WordProcessor|Publishing", qsTr("Documents and publishing"), "applications-office-symbolic"),
            item("Spreadsheet", qsTr("Spreadsheets"), "applications-office-symbolic"),
            item("Presentation", qsTr("Presentations"), "applications-office-symbolic"),
            item("Calendar|ProjectManagement", qsTr("Planning and calendars"), "applications-office-symbolic"),
            item("Finance", qsTr("Finance"), "applications-office-symbolic"),
            item("Viewer", qsTr("Document viewers"), "applications-office-symbolic")
        ]),
        item("Science", qsTr("Science and math"), "applications-science-symbolic", [
            item("Math", qsTr("Mathematics"), "accessories-calculator-symbolic"),
            item("Astronomy", qsTr("Astronomy"), "weather-clear-night-symbolic"),
            item("Chemistry|Physics", qsTr("Chemistry and physics"), "applications-science-symbolic"),
            item("Engineering|Electronics", qsTr("Engineering"), "applications-engineering-symbolic")
        ]),
        item("System|Settings", qsTr("System"), "applications-system-symbolic", [
            item("Monitor", qsTr("System monitors"), "applications-system-symbolic"),
            item("PackageManager", qsTr("Package managers"), "applications-system-symbolic"),
            item("TerminalEmulator", qsTr("Terminals"), "applications-system-symbolic"),
            item("FileManager|Filesystem", qsTr("File systems and managers"), "applications-system-symbolic"),
            item("DesktopSettings|HardwareSettings", qsTr("Desktop and hardware settings"), "applications-system-symbolic")
        ]),
        item("Utility", qsTr("Utilities"), "applications-utilities-symbolic", [
            item("Archiving|FileTools", qsTr("Archives and files"), "applications-utilities-symbolic"),
            item("TextEditor|TextTools", qsTr("Text tools"), "applications-utilities-symbolic"),
            item("Clock|Calculator", qsTr("Clocks and calculators"), "applications-utilities-symbolic"),
            item("Security", qsTr("Security"), "applications-utilities-symbolic")
        ]),
        item("HealthFitness", qsTr("Health and fitness"), "applications-science-symbolic", [
            item("MedicalSoftware", qsTr("Medical software"), "applications-science-symbolic"),
            item("Sports", qsTr("Sports and training"), "applications-games-symbolic")
        ]),
        item("Addon", qsTr("App add-ons"), "application-x-addon-symbolic", [
            item("Plugin|Extension", qsTr("Plugins and extensions"), "application-x-addon-symbolic"),
            item("Codec", qsTr("Media codecs"), "applications-multimedia-symbolic"),
            item("Localization", qsTr("Language packs"), "preferences-desktop-locale-symbolic")
        ]),
        item("Font", qsTr("Fonts"), "preferences-desktop-font-symbolic", [
            item("SansSerifFont", qsTr("Sans serif"), "preferences-desktop-font-symbolic"),
            item("SerifFont", qsTr("Serif"), "preferences-desktop-font-symbolic"),
            item("MonospaceFont", qsTr("Monospace"), "preferences-desktop-font-symbolic")
        ]),
        item("Driver", qsTr("Hardware drivers"), "preferences-system-symbolic", [
            item("Printing", qsTr("Printers"), "printer-symbolic"),
            item("Firmware", qsTr("Firmware packages"), "media-flash-symbolic"),
            item("Video", qsTr("Graphics drivers"), "video-display-symbolic")
        ])
    ]

    // The catalog can refresh without changing categories. Keep the existing delegates in that case.
    readonly property string categorySignature: market.categories.join("\u001f")
    readonly property var sections: {
        const known = new Set()
        for (const section of mainSections) {
            for (const key of section.key.split("|"))
                known.add(key)
            for (const child of section.children || [])
                for (const key of child.key.split("|"))
                    known.add(key)
        }
        const extra = categorySignature.split("\u001f").filter(key => !known.has(key) && key && !/[|/]/.test(key))
            .map(key => item(key, key.replace(/([a-z0-9])([A-Z])/g, "$1 $2").replace(/-/g, " "),
                             "view-list-details-symbolic"))
        return extra.length ? mainSections.concat([
            item("@other|" + extra.map(entry => entry.key).join("|"), qsTr("Other categories"), "applications-other-symbolic", extra)
        ]) : mainSections
    }

    function focusBack() {
        if (categoryBack.visible)
            categoryBack.forceActiveFocus()
    }

    function returnToCategories() {
        if (!selectedSection)
            return
        categoryChosen("", "")
        Qt.callLater(restoreCategoryList)
    }

    function moveFocus(current, step) {
        const rows = selectedSection ? [categoryBack, categoryAll] : []
        for (let index = 0; index < categoryRows.count; ++index) {
            const row = categoryRows.itemAt(index)
            if (row)
                rows.push(row)
        }
        const index = step === "first" ? 0 : step === "last" ? rows.length - 1 : rows.indexOf(current) + step
        if (rows[index])
            rows[index].forceActiveFocus()
    }

    function revealRow(row) {
        if (!contentItem || !sidebar.visible)
            return
        const view = contentItem
        const top = row.mapToItem(view.contentItem, 0, 0).y
        if (top < view.contentY)
            view.contentY = top
        else if (top + row.height > view.contentY + view.height)
            view.contentY = top + row.height - view.height
    }

    function restoreCategoryList() {
        if (selectedSection || !contentItem)
            return
        const flickable = contentItem
        const maxOffset = Math.max(0, flickable.contentHeight - flickable.height)
        flickable.contentY = flickable.originY + Math.min(categoryListOffset, maxOffset)
        for (let index = 0; index < categoryRows.count; ++index) {
            const row = categoryRows.itemAt(index)
            if (row && row.modelData.key === lastSection) {
                row.forceActiveFocus()
                break
            }
        }
    }

    ColumnLayout {
        width: sidebar.availableWidth
        spacing: 2
        QQC.Label {
            Layout.topMargin: 4
            Layout.bottomMargin: 4
            Layout.leftMargin: 13
            text: qsTr("Categories")
            font.weight: Font.Medium
            opacity: 0.6
        }
        CategoryButton {
            id: categoryBack
            visible: Boolean(sidebar.selectedSection)
            label: qsTr("All categories")
            glyph: "go-previous-symbolic"
            onClicked: sidebar.returnToCategories()
        }
        CategoryButton {
            id: categoryAll
            visible: Boolean(sidebar.selectedSection)
            label: sidebar.selectedSection ? qsTr("All %1").arg(sidebar.selectedSection.label) : ""
            glyph: sidebar.selectedSection ? sidebar.selectedSection.icon : ""
            selected: sidebar.selection === sidebar.activeSection
            onClicked: sidebar.categoryChosen(sidebar.selectedSection.key, sidebar.selectedSection.label)
        }
        Repeater {
            id: categoryRows
            model: sidebar.selectedSection ? sidebar.selectedSection.children : sidebar.sections
            delegate: CategoryButton {
                required property var modelData
                readonly property string key: sidebar.selectedSection ? sidebar.selectedSection.key + "/" + modelData.key : modelData.key
                label: modelData.label
                glyph: modelData.icon
                selected: sidebar.selection === key
                expandable: Boolean(modelData.children)
                onClicked: {
                    if (expandable) {
                        sidebar.lastSection = modelData.key
                        sidebar.categoryListOffset = Math.max(0, sidebar.contentItem.contentY - sidebar.contentItem.originY)
                        Qt.callLater(sidebar.focusBack)
                    }
                    sidebar.categoryChosen(key, modelData.key ? modelData.label : "")
                }
            }
        }
    }

    component CategoryButton: QQC.ItemDelegate {
        id: row
        property string label
        property string glyph
        property bool selected: false
        property bool expandable: false
        Layout.fillWidth: true
        implicitHeight: 32
        padding: 6
        leftInset: 0; rightInset: 0; topInset: 0; bottomInset: 0
        leftPadding: 13
        rightPadding: 13
        focusPolicy: Qt.StrongFocus
        Accessible.name: label
        Accessible.selected: selected
        Accessible.description: expandable ? qsTr("Opens subcategories") : ""
        onActiveFocusChanged: if (activeFocus) sidebar.revealRow(row)
        Keys.onUpPressed: sidebar.moveFocus(row, -1)
        Keys.onDownPressed: sidebar.moveFocus(row, 1)
        Keys.onShortcutOverride: event => {
            if (sidebar.selectedSection && (event.key === Qt.Key_Backspace || event.key === Qt.Key_Escape))
                event.accepted = true
        }
        Keys.onPressed: event => {
            switch (event.key) {
            case Qt.Key_Home:
                sidebar.moveFocus(row, "first")
                break
            case Qt.Key_End:
                sidebar.moveFocus(row, "last")
                break
            case Qt.Key_Backspace:
            case Qt.Key_Escape:
                if (!sidebar.selectedSection)
                    return
                sidebar.returnToCategories()
                break
            default:
                return
            }
            event.accepted = true
        }
        QQC.ToolTip.visible: labelText.truncated && row.hovered
        QQC.ToolTip.text: label
        background: Rectangle {
            radius: 8
            readonly property color accent: Kirigami.Theme.highlightColor
            readonly property color neutral: Kirigami.Theme.textColor
            color: Qt.rgba(neutral.r, neutral.g, neutral.b, row.selected ? 0.11 : row.hovered ? 0.06 : 0)
            border.width: row.visualFocus ? 2 : 0
            border.color: accent
        }
        contentItem: RowLayout {
            spacing: 11
            Kirigami.Icon {
                source: row.glyph
                color: row.selected ? Kirigami.Theme.highlightColor : Kirigami.Theme.textColor
                Layout.preferredWidth: 16
                Layout.preferredHeight: 16
            }
            QQC.Label {
                id: labelText
                text: row.label
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                elide: Text.ElideRight
            }
            Kirigami.Icon {
                visible: row.expandable
                source: "arrow-right-symbolic"
                Layout.preferredWidth: 12
                Layout.preferredHeight: 12
                opacity: 0.5
            }
        }
    }
}
