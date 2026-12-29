import QtQuick
import org.kde.kirigami as Kirigami

Item {
    id: root
    property var entry
    readonly property int pixelSize: Math.max(1, Math.ceil(Math.max(width, height) * Screen.devicePixelRatio))
    readonly property string nativeIcon: entry
        ? market.resolveAppIcon(entry.iconName || "", entry.id || "", entry.package || "") : ""
    property int artworkIndex: 0
    readonly property string artworkSignature: {
        const primary = entry?.icon || ""
        const fallback = entry?.iconFallback || ""
        const publisher = nativeIcon ? "" : entry?.publisherIcon || ""
        return [...new Set([primary, fallback, publisher].filter(Boolean))].join("\u001f")
    }
    readonly property var artworkSources: artworkSignature ? artworkSignature.split("\u001f") : []
    onArtworkSourcesChanged: artworkIndex = 0

    readonly property string placeholder: {
        const tags = root.entry?.categories || []
        const icons = { Game: "applications-games", Graphics: "applications-graphics",
            AudioVideo: "applications-multimedia", Development: "applications-development",
            Network: "applications-internet", Office: "applications-office", Science: "applications-science",
            Education: "applications-education", Utility: "applications-utilities", System: "applications-system",
            Settings: "preferences-system", Font: "preferences-desktop-font", Accessibility: "preferences-desktop-accessibility",
            Driver: "preferences-system", Addon: "application-x-addon" }
        for (const tag of tags)
            if (icons[tag])
                return icons[tag]
        return root.entry?.format === "RPM" ? "package-x-generic-symbolic" : "application-x-executable"
    }
    implicitWidth: 48
    implicitHeight: 48

    Kirigami.Icon {
        anchors.fill: parent
        anchors.margins: 2
        visible: artwork.status !== Image.Ready
        source: root.nativeIcon || root.placeholder
        fallback: "application-x-executable"
    }
    Image {
        id: artwork
        objectName: "app-icon-artwork"
        anchors.fill: parent
        anchors.margins: root.entry?.publisherIcon && String(source) === root.entry.publisherIcon ? 4 : 2
        visible: status === Image.Ready
        source: root.artworkSources[root.artworkIndex] || ""
        fillMode: Image.PreserveAspectFit
        asynchronous: true
        sourceSize: Qt.size(root.pixelSize, root.pixelSize)
        onStatusChanged: {
            if (status !== Image.Error || root.artworkIndex + 1 >= root.artworkSources.length)
                return
            const failed = String(source)
            Qt.callLater(function() {
                if (artwork.status === Image.Error && String(artwork.source) === failed
                    && root.artworkIndex + 1 < root.artworkSources.length)
                    root.artworkIndex++
            })
        }
    }
}
