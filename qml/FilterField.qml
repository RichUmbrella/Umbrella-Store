import QtQuick
import QtQuick.Controls as QQC
import QtQuick.Layouts
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

ColumnLayout {
    id: field

    required property string label
    required property string emptyLabel
    required property var options
    required property string selection
    required property Item panel
    property int panelMargin: 0
    property int menuWidth: 210
    property bool showLabel: true
    readonly property string selectedLabel: {
        if (!selection)
            return emptyLabel
        for (let i = 0; i < options.length; ++i) {
            const option = options[i]
            if (typeof option === "string" && option === selection)
                return option
            if (option && option.value === selection)
                return option.label || emptyLabel
        }
        return emptyLabel
    }
    signal selected(string value)

    Layout.fillWidth: true
    Layout.minimumWidth: 110
    spacing: 5

    function updateChoices() {
        const desired = [{optionLabel: emptyLabel, optionValue: ""}]
        for (let i = 0; i < options.length; ++i) {
            const option = options[i]
            if (typeof option === "string") {
                if (option.length)
                    desired.push({optionLabel: option, optionValue: option})
            } else if (option && option.label && option.value) {
                desired.push({optionLabel: String(option.label), optionValue: String(option.value)})
            }
        }

        const common = Math.min(choices.count, desired.length)
        for (let i = 0; i < common; ++i) {
            const current = choices.get(i)
            const next = desired[i]
            if (current.optionLabel !== next.optionLabel || current.optionValue !== next.optionValue)
                choices.set(i, next)
        }
        if (choices.count > desired.length)
            choices.remove(desired.length, choices.count - desired.length)
        for (let i = common; i < desired.length; ++i)
            choices.append(desired[i])
        syncSelection()
    }

    function syncSelection() {
        for (let i = 0; i < choices.count; ++i) {
            if (choices.get(i).optionValue === selection) {
                picker.currentIndex = i
                return
            }
        }
        picker.currentIndex = 0
    }

    onOptionsChanged: if (pickerReady) updateChoices()
    onEmptyLabelChanged: if (pickerReady) updateChoices()
    onSelectionChanged: if (pickerReady) syncSelection()
    property bool pickerReady: false
    Component.onCompleted: {
        pickerReady = true
        updateChoices()
    }

    ListModel { id: choices }

    QQC.Label {
        visible: field.showLabel
        text: field.label
        font.weight: Font.DemiBold
    }

    T.ComboBox {
        id: picker
        objectName: "filter-" + field.label
        Layout.fillWidth: true
        Layout.preferredWidth: 145
        Layout.minimumHeight: 38
        implicitHeight: Math.max(38, implicitContentHeight + topPadding + bottomPadding)
        topPadding: 7
        bottomPadding: 7
        focusPolicy: Qt.StrongFocus
        model: choices
        textRole: "optionLabel"
        valueRole: "optionValue"
        displayText: field.selectedLabel
        Accessible.name: field.label
        Accessible.description: displayText
        onActivated: field.selected(String(valueAt(index) || ""))

        contentItem: RowLayout {
            spacing: 7
            QQC.Label {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: picker.displayText
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: Kirigami.Theme.textColor
                verticalAlignment: Text.AlignVCenter
            }
            Kirigami.Icon {
                source: "arrow-down-symbolic"
                Layout.preferredWidth: 13
                Layout.preferredHeight: 13
            }
        }

        leftPadding: 13
        rightPadding: 11
        indicator: null
        background: Surface {
            radius: 8
            emphasized: picker.activeFocus || picker.popup.visible
        }

        delegate: QQC.ItemDelegate {
            id: choice
            required property int index
            required property string optionLabel

            objectName: "option-" + optionLabel
            width: menu.width
            implicitHeight: Math.max(36, implicitContentHeight + 12)
            leftInset: 0; rightInset: 0; topInset: 0; bottomInset: 0
            leftPadding: 12
            text: optionLabel
            highlighted: index === picker.highlightedIndex
            hoverEnabled: true
            Accessible.role: Accessible.ListItem

            contentItem: QQC.Label {
                id: choiceText
                text: choice.optionLabel
                textFormat: Text.PlainText
                color: choice.highlighted || choice.hovered ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
                rightPadding: 12
            }
            background: Rectangle {
                radius: 6
                color: choice.highlighted || choice.hovered ? Kirigami.Theme.highlightColor : "transparent"
            }
            QQC.ToolTip.visible: hovered && choiceText.truncated
            QQC.ToolTip.delay: 500
            QQC.ToolTip.text: optionLabel
        }

        popup: QQC.Popup {
            objectName: "menu-" + field.label
            enter: Transition {
                NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Kirigami.Units.shortDuration }
            }
            exit: Transition {
                NumberAnimation { property: "opacity"; to: 0; duration: Kirigami.Units.shortDuration }
            }
            y: picker.height + 4
            x: {
                const left = picker.mapToItem(field.panel, 0, 0).x
                return Math.min(0, field.panel.width - field.panelMargin - left - width)
            }
            width: Math.min(field.panel.width - 2 * field.panelMargin, Math.max(field.menuWidth, picker.width))
            height: Math.min(330, menu.contentHeight + topPadding + bottomPadding)
            padding: 6
            background: Surface { radius: 10; tint: Kirigami.Theme.alternateBackgroundColor }

            contentItem: ListView {
                id: menu
                clip: true
                model: picker.delegateModel
                currentIndex: picker.highlightedIndex
                boundsBehavior: Flickable.StopAtBounds
                QQC.ScrollBar.vertical: StoreScrollBar {}
            }
        }
    }
}
