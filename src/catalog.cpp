#include <gio/gio.h>

#include "catalog.h"
#include "appimage.h"
#include "flatpak.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDirIterator>
#include <QDomDocument>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QSaveFile>
#include <QCryptographicHash>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QThread>
#include <QUrlQuery>
#include <zlib.h>
#include <future>
#include <mutex>
#include <atomic>
#include <QTimer>
#include <QTextDocumentFragment>

namespace {
std::atomic_bool stopping = false;
}

void stopBackgroundWork()
{
    stopping.store(true);
}

CommandResult run(const QString &program, const QStringList &arguments, int timeout,
                  const std::function<void()> &onProgress)
{
    if (stopping.load())
        return {-1, {}, "Canceled"};
    QProcess process;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("LC_ALL", "C");
    process.setProcessEnvironment(env);
    process.start(program, arguments);
    if (!process.waitForStarted())
        return {-1, {}, process.errorString()};
    QElapsedTimer elapsed;
    elapsed.start();
    while (process.state() != QProcess::NotRunning && !process.waitForFinished(200)) {
        if (onProgress)
            onProgress();
        if (stopping.load() || elapsed.elapsed() >= timeout) {
            process.kill();
            process.waitForFinished();
            return {-1, {}, stopping.load() ? QString("Canceled") : program + " timed out"};
        }
    }
    return {process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1,
            process.readAllStandardOutput(), QString::fromUtf8(process.readAllStandardError()).trimmed()};
}

QString upstream(const QString &url)
{
    const QUrl parsed(url);
    auto parts = parsed.path().split('/', Qt::SkipEmptyParts);
    if (parsed.scheme() != "https" || parsed.host().compare("github.com", Qt::CaseInsensitive) != 0
        || parts.size() < 2)
        return {};
    auto repo = parts[1];
    if (repo.endsWith(".git"))
        repo.chop(4);
    static const QRegularExpression valid("^[a-zA-Z0-9_.-]+$");
    if (!valid.match(parts[0]).hasMatch() || !valid.match(repo).hasMatch()
        || parts[0] == "." || parts[0] == ".." || repo == "." || repo == "..")
        return {};
    return (parts[0] + '/' + repo).toLower();
}

namespace {
struct DesktopMatch {
    DesktopEnvironment desktop = DesktopEnvironment::Unknown;
    bool recognized = false;
};

DesktopMatch matchDesktop(const QString &names)
{
    static const QRegularExpression separators("[:;]");
    for (auto name : names.split(separators, Qt::SkipEmptyParts)) {
        name = QFileInfo(name.trimmed().toLower()).fileName();
        if (name.endsWith(".desktop"))
            name.chop(8);
        if (name == "kde" || name == "plasma" || name == "plasmax11" || name == "plasmawayland"
            || name == "kde-plasma" || name.startsWith("plasma-"))
            return {DesktopEnvironment::Plasma, true};
        if (name == "gnome" || name == "gnomeshell" || name.startsWith("gnome-"))
            return {DesktopEnvironment::Gnome, true};
        static const QSet<QString> other{"x-cinnamon", "cinnamon", "mate", "xfce", "lxqt", "cosmic", "hyprland",
                                        "sway", "i3", "budgie", "pantheon", "x-pantheon", "unity", "niri"};
        if (other.contains(name))
            return {DesktopEnvironment::Unknown, true};
    }
    return {};
}

DesktopMatch matchSession(const QString &session)
{
    const auto direct = matchDesktop(session);
    if (direct.recognized)
        return direct;
    auto name = QFileInfo(session.trimmed()).fileName();
    static const QRegularExpression valid(R"(\A[a-zA-Z0-9_+.-]+\z)");
    if (!valid.match(name).hasMatch() || name.startsWith('.'))
        return {};
    if (!name.endsWith(".desktop"))
        name += ".desktop";
    for (const auto &directory : {"wayland-sessions/", "xsessions/"}) {
        const auto path = QStandardPaths::locate(QStandardPaths::GenericDataLocation, directory + name);
        if (path.isEmpty())
            continue;
        auto file = g_key_file_new();
        if (!g_key_file_load_from_file(file, QFile::encodeName(path).constData(), G_KEY_FILE_NONE, nullptr)) {
            g_key_file_unref(file);
            continue;
        }
        auto names = g_key_file_get_string(file, "Desktop Entry", "DesktopNames", nullptr);
        const auto result = matchDesktop(QString::fromUtf8(names));
        g_free(names);
        g_key_file_unref(file);
        if (result.recognized)
            return result;
    }
    return {};
}
}

DesktopEnvironment desktopEnvironment(const QString &current, const QString &session)
{
    const auto match = matchDesktop(current);
    return match.recognized ? match.desktop : matchSession(session).desktop;
}

DesktopEnvironment activeDesktop()
{
    static const auto desktop = [] {
        const auto current = matchDesktop(qEnvironmentVariable("XDG_CURRENT_DESKTOP"));
        if (current.recognized)
            return current.desktop;
        for (const auto &key : {"XDG_SESSION_DESKTOP", "DESKTOP_SESSION", "GDMSESSION"}) {
            const auto match = matchSession(qEnvironmentVariable(key));
            if (match.recognized)
                return match.desktop;
        }
        const auto session = run("loginctl", {"show-session", "--property=Desktop", "--value", "--",
            qEnvironmentVariable("XDG_SESSION_ID", "self")}, 1000);
        if (session.ok())
            return matchSession(QString::fromUtf8(session.output).trimmed()).desktop;
        return DesktopEnvironment::Unknown;
    }();
    return desktop;
}

namespace {
QString desktopProject(const QString &value)
{
    const auto project = value.trimmed().toLower();
    if (project == "gnome" || project == "org.gnome" || project.startsWith("org.gnome.")
        || project == "the gnome project" || project == "gnome project" || project == "gnome foundation")
        return "gnome";
    if (project == "kde" || project == "org.kde" || project.startsWith("org.kde.")
        || project == "kde community")
        return "kde";
    return {};
}

QString desktopTargetFromText(const QJsonObject &entry)
{
    static const QRegularExpression gnomeToken(
        R"((?:^|[./_+ -])(?:(?i:libgnome)[a-z0-9-]*|(?i:gnome(?:canvas|keyring|vfs)[a-z0-9-]*|gnome)(?=[A-Z0-9./_+ -]|$)))");
    static const QRegularExpression gnomePurpose(
        R"(\b(?:for (?:the )?gnome|gnome[- ](?:based|native|desktop|shell|style|documentation|technologies)|native gnome|(?:aspects|wallpapers) of gnome)\b)",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression gnomePlatform(
        R"((?:^(?:(?:an?|the) )?gnome\d*\b|\b(?:gnome (?:wallpapers?|themes?|bindings|display manager|keyring|docking library|gdm|database programs)|(?:bindings|library|language) for gnome|(?:on|in) gnome\s*$)))",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression kdePurpose(
        R"(\b(?:for (?:the )?kde(?: plasma)?|kde[- ](?:based|native)|kwin (?:script|effect)|plasma widget)\b)",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression shared(
        R"(\b(?:gnome\d*\s*(?:and|or|e|/|,)\s*(?:kde|plasma|xfce|mate|cinnamon)|(?:kde(?: plasma)?|plasma|xfce|mate|cinnamon)\s*(?:and|or|e|/|,)\s*gnome\d*|(?:works?|runs?|tested) (?:best |well )?on gnome)\b)",
        QRegularExpression::CaseInsensitiveOption);

    for (const auto *field : {"id", "name", "package", "upstream"}) {
        const auto value = entry[field].toString();
        if (value.contains("gnome", Qt::CaseInsensitive) && gnomeToken.match(value).hasMatch())
            return "gnome";
    }
    const auto summary = entry["summary"].toString();
    const auto description = entry["description"].toString().left(600);
    const auto label = summary + ' ' + description;
    const bool gnome = label.contains("gnome", Qt::CaseInsensitive)
        && (gnomePurpose.match(label).hasMatch() || gnomePlatform.match(summary).hasMatch());
    const bool kde = (label.contains("kde", Qt::CaseInsensitive) || label.contains("kwin", Qt::CaseInsensitive)
        || label.contains("plasma", Qt::CaseInsensitive)) && kdePurpose.match(label).hasMatch();
    if (gnome == kde || shared.match(label).hasMatch())
        return {};
    return gnome ? "gnome" : "kde";
}

}

bool prefersDesktop(const QJsonObject &entry, DesktopEnvironment desktop)
{
    if (desktop == DesktopEnvironment::Unknown)
        return true;
    const auto identity = desktopProject(entry["id"].toString());
    const auto affiliation = entry["desktopProject"].toString();
    const auto owner = entry["upstream"].toString().section('/', 0, 0).toLower();
    const auto package = entry["package"].toString();
    const QUrl homepage(entry["homepage"].toString());
    static const QSet<QString> gnomeApps{"baobab", "loupe", "gdm", "gjs", "libadwaita"};
    if (identity == "gnome" || affiliation == "gnome" || owner == "gnome" || package.startsWith("gnome-") || package.endsWith("-gnome")
        || gnomeApps.contains(package) || homepage.host() == "apps.gnome.org"
        || (homepage.host() == "gitlab.gnome.org" && homepage.path().startsWith("/GNOME/", Qt::CaseInsensitive)))
        return desktop == DesktopEnvironment::Gnome;
    if (identity == "kde" || affiliation == "kde" || owner == "kde" || package.startsWith("kde-")
        || package.startsWith("plasma-") || homepage.host() == "apps.kde.org")
        return desktop == DesktopEnvironment::Plasma;

    // Desktop categories are launcher tags. Portable apps can carry either tag.
    const auto target = desktopTargetFromText(entry);
    return target.isEmpty() || (target == "gnome" ? desktop == DesktopEnvironment::Gnome
                                                 : desktop == DesktopEnvironment::Plasma);
}

bool supportsDesktop(const QJsonObject &entry, DesktopEnvironment desktop)
{
    if (desktop == DesktopEnvironment::Unknown)
        return true;
    const QString name = desktop == DesktopEnvironment::Gnome ? "gnome" : "kde";
    for (const auto &required : entry["requiredDesktops"].toArray())
        if (required != name)
            return false;
    auto id = entry["id"].toString().toLower();
    if (id.endsWith(".desktop"))
        id.chop(8);
    const auto upstream = entry["upstream"].toString();
    if (id == "com.mattjakeman.extensionmanager" || id == "org.gnome.extensions"
        || id == "org.gnome.shell.extensions" || upstream == "mjakeman/extension-manager")
        return desktop == DesktopEnvironment::Gnome;

    const auto package = entry["package"].toString();
    if (package.startsWith("gnome-shell-extension-") || package == "gnome-shell-extensions"
        || package == "gnome-control-center" || upstream.section('/', 1).startsWith("gnome-shell-extension-"))
        return desktop == DesktopEnvironment::Gnome;
    if (entry["format"] == "RPM") {
        static const QSet<QString> plasmaIntegrations{"plasma-browser-integration", "plasma-welcome",
            "plasma-disks", "kwin-effects", "kwin-scripts", "kdeplasma-addons", "systemsettings"};
        if (package.startsWith("plasma-applet-") || package.startsWith("kwin-effect-")
            || package.startsWith("kwin-script-") || plasmaIntegrations.contains(package))
            return desktop == DesktopEnvironment::Plasma;
    }
    const auto only = entry["onlyShowIn"].toArray();
    const auto excluded = entry["notShowIn"].toArray();
    return !excluded.contains(name) && (only.isEmpty() || only.contains(name));
}

QString plainCatalogText(const QString &text)
{
    static const QRegularExpression markup(R"(<\s*/?\s*(?:p|div|br|ul|ol|li|strong|em|a|span|h[1-6]|table|img)\b|&(?:amp|lt|gt|nbsp|quot|#\d+);)",
                                             QRegularExpression::CaseInsensitiveOption);
    return (markup.match(text).hasMatch() ? QTextDocumentFragment::fromHtml(text).toPlainText() : text).trimmed();
}

QString catalogSummary(const QString &text)
{
    const auto plain = plainCatalogText(text).simplified();
    return plain.size() <= 200 ? plain : plain.left(199).trimmed() + QChar(0x2026);
}

QString sourceLabel(const QString &key, const QString &fallback)
{
    if (key.startsWith("flatpak:")) {
        const auto scope = key.section(':', 1, 1);
        const auto remote = key.section(':', 2);
        const auto name = remote == "flathub" ? QString("Flathub") : remote == "fedora" ? QString("Fedora")
            : remote == "fedora-testing" ? QString("Fedora Testing") : remote;
        return QString("%1 · Flatpak (%2)").arg(name, scope);
    }
    if (!key.startsWith("rpm:"))
        return fallback;
    const auto id = key.sliced(4);
    static const QHash<QString, QString> names{{"fedora", "Fedora · RPM"}, {"updates", "Fedora Updates"},
        {"updates-testing", "Fedora Updates Testing"}, {"fedora-cisco-openh264", "Fedora OpenH264"},
        {"rpmfusion-free", "RPM Fusion Free"}, {"rpmfusion-free-updates", "RPM Fusion Free Updates"},
        {"rpmfusion-nonfree", "RPM Fusion Nonfree"}, {"rpmfusion-nonfree-updates", "RPM Fusion Nonfree Updates"},
        {"brave-browser", "Brave Browser"}, {"google-chrome", "Google Chrome · RPM"}, {"mullvad-stable", "Mullvad VPN"}};
    if (names.contains(id))
        return names.value(id);
    if (id.startsWith("copr:") || id.startsWith("coprdep:")) {
        const auto owner = id.section(':', 2, 2);
        const auto project = id.section(':', 3, 3);
        if (!owner.isEmpty() && !project.isEmpty())
            return QString("%1 · %2/%3").arg(id.startsWith("coprdep:") ? QString("COPR dependency") : QString("COPR"), owner, project);
    }
    return fallback.isEmpty() ? id : fallback;
}

QString installationLocation(const QJsonObject &variant)
{
    if (!variant["installed"].toBool())
        return {};
    const auto format = variant["format"].toString();
    const auto operation = variant["operationId"].toString();
    const auto localPath = [](const QString &path) {
        return QFileInfo(path).isAbsolute() && QFileInfo::exists(path) ? path : QString();
    };

    if (format == "Flatpak") {
        const auto scope = variant["scope"].toString();
        if (scope.isEmpty() || (!operation.startsWith("app/") && !operation.startsWith("runtime/")))
            return {};
        const auto option = scope == "system" || scope == "user" ? "--" + scope : "--installation=" + scope;
        const auto location = run("flatpak", {option, "info", "--show-location", "--", operation}, 8000);
        return location.ok() ? localPath(QString::fromUtf8(location.output).trimmed()) : QString();
    }

    if (format == "Snap") {
        static const QRegularExpression name("^[a-z0-9][a-z0-9-]*$");
        if (!name.match(operation).hasMatch())
            return {};
        for (const auto &root : {"/var/lib/snapd/snap/", "/snap/"}) {
            const auto path = localPath(root + operation + "/current");
            if (!path.isEmpty() && QFileInfo(path).isDir())
                return path;
        }
        return {};
    }

    if (format == "AppImage")
        return localPath(variant["path"].toString());
    if (format != "RPM")
        return {};
    const auto identity = variant["installedId"].toString(operation).split(';');
    if (identity.size() != 4 || identity[0].isEmpty() || identity[1].isEmpty() || identity[2].isEmpty())
        return {};
    const auto version = identity[1].section(':', -1);
    const auto package = identity[0] + '-' + version + '.' + identity[2];
    const auto files = run("rpm", {"-ql", "--", package}, 8000);
    if (!files.ok())
        return {};
    QString executable, desktopFile, packageFile;
    const auto appId = variant["id"].toString().section(".desktop", 0, 0);
    for (const auto &line : files.output.split('\n')) {
        const auto path = localPath(QString::fromUtf8(line));
        const QFileInfo entry(path);
        if (path.isEmpty() || !entry.isFile())
            continue;
        if ((path.startsWith("/usr/bin/") || path.startsWith("/usr/sbin/") ||
             path.startsWith("/usr/libexec/") || path.startsWith("/opt/")) && entry.isExecutable()) {
            if (entry.fileName() == identity[0])
                return path;
            if (executable.isEmpty())
                executable = path;
        } else if (path.startsWith("/usr/share/applications/") && path.endsWith(".desktop")) {
            if (desktopFile.isEmpty() || entry.completeBaseName() == appId)
                desktopFile = path;
        } else if (packageFile.isEmpty() && !path.startsWith("/usr/lib/.build-id/")) {
            packageFile = path;
        }
    }
    return !executable.isEmpty() ? executable : !desktopFile.isEmpty() ? desktopFile : packageFile;
}

QString installedRpmId(const QString &target, const QJsonArray &resolved)
{
    const auto identity = target.split(';');
    if (identity.size() != 4 || identity[0].isEmpty() || identity[1].isEmpty() || identity[2].isEmpty())
        return {};
    const auto evr = [](const QString &version) { return version.startsWith("0:") ? version.sliced(2) : version; };
    for (const auto &value : resolved) {
        const auto id = value.toObject()["operationId"].toString();
        const auto parts = id.split(';');
        if (parts.size() == 4 && parts[0] == identity[0] && evr(parts[1]) == evr(identity[1]) && parts[2] == identity[2])
            return id;
    }
    return {};
}

bool validSha256Digest(const QString &digest)
{
    static const QRegularExpression sha256(R"(\Asha256:[a-fA-F0-9]{64}\z)");
    return sha256.match(digest).hasMatch();
}

QJsonObject shield(const QJsonObject &entry)
{
    const auto concern = entry["concern"].toString();
    if (entry["verificationFailed"].toBool()) {
        const QString blocked = "A signature or checksum failed verification. Installation is blocked.";
        return {{"level", "Red"}, {"score", 0}, {"reasons", concern.isEmpty() ? blocked : concern + '\n' + blocked}};
    }

    const auto format = entry["format"].toString();
    const auto signature = entry["signatureState"].toString();
    const auto publisher = entry["publisherState"].toString();
    const auto access = entry["accessState"].toString();
    const bool signedSource = signature == "enforced";
    const bool verifiedFile = signature == "verified";
    const bool officialFedora = format == "RPM" && signedSource && entry["officialFedora"].toBool();
    const bool signedFlathub = format == "Flatpak" && signedSource && entry["signedFlathub"].toBool();
    const bool flathubPublisher = signedFlathub && (publisher == "flathub-verified" || publisher == "flathub-vendor");
    const bool reviewedFlatpak = format == "Flatpak" && (access == "restricted" || access == "scoped");
    const auto assets = entry["assets"].toArray();
    int score = 0;
    QStringList reasons;
    if (officialFedora) {
        score = 9;
        reasons << "Official Fedora repository with Fedora package signing enforced."
                << "RPMs run with native desktop access.";
    } else if (flathubPublisher) {
        score = 8;
    } else if (format == "Snap" && signedSource && publisher == "snap-verified" && access == "strict") {
        score = 7;
    } else if (signedSource || verifiedFile) {
        score = 6;
    } else if (signature == "disabled" || signature == "unknown-key") {
        score = 2;
    } else if (signature == "unsigned") {
        score = 3;
    } else if (format == "GitHub" && !assets.isEmpty()) {
        const bool allDigests = std::all_of(assets.cbegin(), assets.cend(), [](const QJsonValue &asset) {
            return validSha256Digest(asset.toObject()["digest"].toString());
        });
        score = allDigests ? 4 : 3;
        reasons << (allDigests ? "Every eligible GitHub file has a published SHA-256 digest. Files are checked on download."
                              : "GitHub lists the release. SHA-256 coverage for eligible files is incomplete.");
    }

    const auto signatureReason = entry["integrity"].toString();
    const auto publisherReason = entry["publisher"].toString();
    if (!signatureReason.isEmpty() && !signature.isEmpty() && !officialFedora)
        reasons << signatureReason;
    if (!publisherReason.isEmpty() && !publisher.isEmpty())
        reasons << publisherReason;

    if (access == "bypass") {
        score = qBound(1, (score > 0 ? score : 2) - 3, 4);
        reasons << "Package permissions allow bypassing normal sandbox restrictions.";
    } else if (access == "broad") {
        score = qBound(1, (score > 0 ? score : 2) - 2, 6);
        reasons << "Broad host access lowers the rating.";
    } else if (reviewedFlatpak) {
        if (access == "restricted" && (signedSource || verifiedFile))
            score += 2;
        reasons << (access == "restricted" ? "Reviewed Flatpak permissions are restrictive."
                                           : "Reviewed Flatpak permissions are limited to specific resources.");
    } else if (format == "Flatpak" && entry["operationId"].toString().startsWith("app/")) {
        reasons << "Permissions for this Flatpak commit have not been established.";
    }
    if (format == "Snap" && access == "strict")
        reasons << "Snap declares strict confinement. Its interface grants have not been assessed.";
    if (!concern.isEmpty() && !reasons.contains(concern))
        reasons << concern;
    if (score <= 0) {
        reasons.prepend("There is too little evidence to rate this package variant.");
        return {{"level", "Gray"}, {"score", QJsonValue::Null}, {"reasons", reasons.join('\n')}};
    }

    if (!officialFedora && !(flathubPublisher && reviewedFlatpak))
        score = qMin(score, 7);
    const QString level = score >= 8 ? "Green" : score >= 5 ? "Blue" : "Amber";
    return {{"level", level}, {"score", score}, {"reasons", reasons.join('\n')}};
}

namespace {
QByteArray readMetadata(const QString &path)
{
    if (!path.endsWith(".gz")) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    const auto gz = gzopen(QFile::encodeName(path).constData(), "rb");
    if (!gz)
        return {};
    QByteArray result;
    char buffer[65536];
    for (int size; (size = gzread(gz, buffer, sizeof(buffer))) > 0;)
        result.append(buffer, size);
    gzclose(gz);
    return result;
}

QDomElement localizedElement(const QDomElement &parent, const QString &tag)
{
    const QString locale = QLocale().name().replace('_', '-');
    const auto language = locale.section('-', 0, 0);
    QDomElement fallback;
    QDomElement translation;
    for (auto item = parent.firstChildElement(tag); !item.isNull(); item = item.nextSiblingElement(tag)) {
        const auto lang = item.attribute("xml:lang");
        if (lang == locale)
            return item;
        if (lang == language)
            translation = item;
        if (lang.isEmpty())
            fallback = item;
    }
    return translation.text().isEmpty() ? fallback : translation;
}

QString localized(const QDomElement &parent, const QString &tag)
{
    return localizedElement(parent, tag).text();
}

// QDomElement::text() joins paragraphs and list items without a separator.
QString localizedDescription(const QDomElement &parent)
{
    const auto description = localizedElement(parent, "description");
    QStringList blocks;
    for (auto block = description.firstChildElement(); !block.isNull(); block = block.nextSiblingElement()) {
        if (block.hasAttribute("xml:lang"))
            continue;
        QStringList lines;
        for (auto item = block.firstChildElement("li"); !item.isNull(); item = item.nextSiblingElement("li"))
            if (!item.hasAttribute("xml:lang"))
                lines << QString::fromUtf8("• ") + item.text().simplified();
        const auto text = lines.isEmpty() ? block.text().simplified() : lines.join('\n');
        if (!text.isEmpty())
            blocks << text;
    }
    return blocks.isEmpty() ? description.text().trimmed() : blocks.join("\n\n");
}

bool webUrl(const QString &value)
{
    const QUrl url(value);
    return (url.scheme() == "https" || url.scheme() == "http") && !url.host().isEmpty()
        && url.userInfo().isEmpty();
}

QString mediaUrl(const QString &value, const QUrl &base)
{
    const QUrl url(value.trimmed());
    if (url.isEmpty())
        return {};
    const auto resolved = base.isEmpty() ? url : base.resolved(url);
    return webUrl(resolved.toString()) ? resolved.toString(QUrl::FullyEncoded) : QString();
}

QString componentDesktop(const QString &value)
{
    const auto id = value.trimmed().toLower();
    if (id == "org.gnome.shell" || id == "org.gnome.shell.desktop")
        return "gnome";
    if (id == "org.kde.plasmashell" || id == "org.kde.plasmashell.desktop" || id == "org.kde.plasma.desktop" || id == "org.kde.kwin")
        return "kde";
    return {};
}

void desktopEntryMetadata(QJsonObject &row, const QString &path)
{
    auto settings = g_key_file_new();
    if (g_key_file_load_from_file(settings, QFile::encodeName(path).constData(), G_KEY_FILE_NONE, nullptr)) {
        for (const auto *key : {"OnlyShowIn", "NotShowIn"}) {
            gsize count = 0;
            auto values = g_key_file_get_string_list(settings, "Desktop Entry", key, &count, nullptr);
            QJsonArray desktops;
            for (gsize i = 0; i < count; ++i)
                desktops.append(QString::fromUtf8(values[i]).trimmed().toLower());
            g_strfreev(values);
            if (!desktops.isEmpty())
                row[QByteArrayView(key) == "OnlyShowIn" ? "onlyShowIn" : "notShowIn"] = desktops;
        }
        gsize count = 0;
        auto values = g_key_file_get_string_list(settings, "Desktop Entry", "Categories", &count, nullptr);
        QJsonArray categories;
        for (gsize i = 0; i < count; ++i)
            categories.append(QString::fromUtf8(values[i]));
        g_strfreev(values);
        if (!categories.isEmpty())
            row["categories"] = categories;
        auto icon = g_key_file_get_string(settings, "Desktop Entry", "Icon", nullptr);
        if (icon && *icon)
            row["iconName"] = QString::fromUtf8(icon);
        g_free(icon);
    }
    g_key_file_unref(settings);
}
}

QHash<QString, QJsonObject> appStreamCatalog(const QStringList &paths, bool rpm)
{
    QHash<QString, QJsonObject> result;
    for (const auto &path : paths) {
        QDomDocument xml;
        if (!xml.setContent(readMetadata(path)))
            continue;
        const auto root = xml.documentElement();
        const auto origin = root.attribute("origin");
        auto mediaBase = QUrl(root.attribute("media_baseurl"));
        if (!mediaBase.isEmpty() && !mediaBase.path().endsWith('/'))
            mediaBase.setPath(mediaBase.path() + '/');
        const auto directory = QFileInfo(path).absolutePath();
        const auto iconRoot = QDir::cleanPath(directory + "/../icons");
        const bool knownOrigin = !origin.isEmpty() && QFileInfo(origin).fileName() == origin && !origin.startsWith('.');
        const QStringList iconBases = rpm && knownOrigin ? QStringList{iconRoot + '/' + origin, iconRoot}
            : rpm ? QStringList{iconRoot} : QStringList{directory + "/icons"};
        const auto locale = QLocale().name().replace('_', '-');
        for (auto c = root.tagName() == "component" ? root : root.firstChildElement("component");
             !c.isNull(); c = c.nextSiblingElement("component")) {
            const auto id = localized(c, "id");
            const auto package = localized(c, "pkgname");
            const auto type = c.attribute("type");
            const bool isApplication = type == "desktop" || type == "desktop-application" || type == "console-application";
            const auto structuralCategory = type == "font" ? QString("Font") : type == "driver" || type == "firmware"
                ? QString("Driver") : type == "addon" || type == "codec" || type == "localization" ? QString("Addon") : QString();
            if (id.isEmpty() || (rpm && package.isEmpty()) || (!isApplication && structuralCategory.isEmpty()))
                continue;
            QJsonObject row{{"id", id}, {"name", localized(c, "name")}, {"summary", localized(c, "summary")},
                            {"description", localizedDescription(c)}, {"featured", type.startsWith("desktop")},
                            {"application", isApplication},
                            {"license", localized(c, "project_license")}};
            QJsonArray categories;
            for (auto i = c.firstChildElement("categories").firstChildElement("category");
                 !i.isNull(); i = i.nextSiblingElement("category"))
                categories.append(i.text());
            for (const auto &tag : {structuralCategory, type == "firmware" ? QString("Firmware")
                    : type == "codec" ? QString("Codec") : type == "localization" ? QString("Localization") : QString()}) {
                if (!tag.isEmpty() && !categories.contains(tag))
                    categories.append(tag);
            }
            row["categories"] = categories;
            const auto developer = c.firstChildElement("developer");
            for (const auto &hint : {developer.attribute("id"), localized(developer, "name"),
                                     localized(c, "developer_name"), localized(c, "project_group")}) {
                const auto affiliation = desktopProject(hint);
                if (!affiliation.isEmpty()) {
                    row["desktopProject"] = affiliation;
                    break;
                }
            }
            const auto bundle = c.firstChildElement("bundle");
            if (bundle.attribute("type") == "flatpak")
                row["bundle"] = bundle.text();
            const auto release = c.firstChildElement("releases").firstChildElement("release");
            if (!release.isNull())
                row["release"] = release.attribute("version");
            for (auto i = c.firstChildElement("url"); !i.isNull(); i = i.nextSiblingElement("url")) {
                const auto kind = i.attribute("type");
                if (kind == "homepage" && webUrl(i.text()))
                    row["homepage"] = i.text();
                if (kind == "vcs-browser" || kind == "homepage" || kind == "bugtracker") {
                    const auto repository = upstream(i.text());
                    if (!repository.isEmpty() && !repository.startsWith("flathub/") && (kind == "vcs-browser" || !row.contains("upstream")))
                        row["upstream"] = repository;
                }
            }
            QJsonArray requiredDesktops;
            for (auto i = c.firstChildElement("requires").firstChildElement("id"); !i.isNull();
                 i = i.nextSiblingElement("id")) {
                const auto required = componentDesktop(i.text());
                if (!required.isEmpty() && !requiredDesktops.contains(required))
                    requiredDesktops.append(required);
            }
            if (!requiredDesktops.isEmpty())
                row["requiredDesktops"] = requiredDesktops;

            QString cachedIcon, remoteIcon;
            int cachedScore = -1, remoteScore = -1;
            for (auto i = c.firstChildElement("icon"); !i.isNull(); i = i.nextSiblingElement("icon")) {
                const auto kind = i.attribute("type");
                const auto name = i.text().trimmed();
                const int width = qBound(1, i.attribute("width", "64").toInt(), 4096);
                const int height = qBound(1, i.attribute("height", QString::number(width)).toInt(), 4096);
                const int scale = qBound(1, i.attribute("scale", "1").toInt(), 4);
                const int score = qMin(qMin(width, height) * scale, 256);
                if (kind == "stock" && !name.isEmpty() && QFileInfo(name).fileName() == name) {
                    row["iconName"] = name;
                } else if (kind == "remote" && score > remoteScore) {
                    const auto url = mediaUrl(name, mediaBase);
                    if (!url.isEmpty()) {
                        remoteIcon = url;
                        remoteScore = score;
                    }
                } else if (kind == "cached" && score > cachedScore && !name.startsWith('.')
                           && QFileInfo(name).fileName() == name) {
                    const auto dimensions = QString("%1x%2").arg(width).arg(height);
                    const auto folder = scale > 1 ? dimensions + '@' + QString::number(scale) : dimensions;
                    for (const auto &base : iconBases) {
                        const auto file = base + '/' + folder + '/' + name;
                        if (QFileInfo(file).isFile()) {
                            cachedIcon = QUrl::fromLocalFile(file).toString();
                            cachedScore = score;
                            break;
                        }
                    }
                }
            }
            if (!cachedIcon.isEmpty() || !remoteIcon.isEmpty())
                row["icon"] = cachedIcon.isEmpty() ? remoteIcon : cachedIcon;
            if (!cachedIcon.isEmpty() && !remoteIcon.isEmpty() && cachedIcon != remoteIcon)
                row["iconFallback"] = remoteIcon;
            if (!row.contains("iconName"))
                row["iconName"] = id.endsWith(".desktop") ? id.chopped(8) : id;

            QStringList defaultShots, otherShots;
            QJsonObject fallbacks;
            for (auto shot = c.firstChildElement("screenshots").firstChildElement("screenshot");
                 !shot.isNull(); shot = shot.nextSiblingElement("screenshot")) {
                QList<QPair<int, QString>> candidates;
                for (auto i = shot.firstChildElement("image"); !i.isNull(); i = i.nextSiblingElement("image")) {
                    const auto language = i.attribute("xml:lang").replace('_', '-');
                    const int languageRank = language == locale ? 3 : language == locale.section('-', 0, 0) ? 2
                        : language.isEmpty() || language == "C" ? 1 : 0;
                    const auto url = mediaUrl(i.text(), mediaBase);
                    if (url.isEmpty())
                        continue;
                    const int size = i.attribute("width").toInt();
                    const int rank = languageRank * 10000 + (i.attribute("type") == "source" ? 4000 : 0)
                        + qBound(0, size, 3000);
                    candidates.append({rank, url});
                }
                if (candidates.isEmpty())
                    continue;
                std::stable_sort(candidates.begin(), candidates.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
                const auto primary = candidates.constFirst().second;
                auto &shots = shot.attribute("type") == "default" ? defaultShots : otherShots;
                shots << primary;
                QJsonArray alternatives;
                for (const auto &candidate : candidates)
                    if (candidate.second != primary && !alternatives.contains(candidate.second))
                        alternatives.append(candidate.second);
                if (!alternatives.isEmpty())
                    fallbacks[primary] = alternatives;
            }
            defaultShots << otherShots;
            defaultShots.removeDuplicates();
            row["screenshots"] = QJsonArray::fromStringList(defaultShots);
            if (!fallbacks.isEmpty())
                row["screenshotFallbacks"] = fallbacks;
            for (auto i = c.firstChildElement("custom").firstChildElement("value");
                 !i.isNull(); i = i.nextSiblingElement("value")) {
                if (i.attribute("key") == "flathub::verification::verified" && i.text() == "true")
                    row["flathubVerified"] = true;
            }
            if (rpm) {
                for (auto pkg = c.firstChildElement("pkgname"); !pkg.isNull(); pkg = pkg.nextSiblingElement("pkgname")) {
                    const auto key = origin + '\n' + pkg.text();
                    if (isApplication || !result.value(key)["application"].toBool())
                        result.insert(key, row);
                }
            } else {
                result.insert(id, row);
            }
        }
    }
    return result;
}

namespace {
QStringList filesIn(const QString &path, const QStringList &extensions)
{
    QDirIterator it(path, extensions, QDir::Files);
    QStringList paths;
    while (it.hasNext())
        paths << it.next();
    return paths;
}

QJsonArray parseLines(const CommandResult &command, int columns, const std::function<QJsonObject(QStringList)> &convert)
{
    QJsonArray rows;
    for (const auto &line : command.output.split('\n')) {
        const auto fields = QString::fromUtf8(line).split('\t');
        if (fields.size() >= columns && !fields[0].isEmpty())
            rows.append(convert(fields));
    }
    return rows;
}

QString metadataOrigin(const QString &repository)
{
    if (repository == "updates" || repository == "fedora")
        return "fedora";
    if (repository.startsWith("rpmfusion-"))
        return repository.section('-', 0, 1);
    return repository;
}

qint64 lastModified(const QString &path)
{
    const auto modified = QFileInfo(path).lastModified();
    return modified.isValid() ? modified.toSecsSinceEpoch() : 0;
}

void refreshRpm(bool network, const QStringList &hidden, const QHash<QString, qint64> &recent, const Publish &publish, const QString &only = {})
{
    const auto list = run("dnf5", {"repo", "list", "--enabled", "--json"});
    const auto repos = QJsonDocument::fromJson(list.output).array();
    if (!list.ok() || (repos.isEmpty() && list.output.trimmed() != "[]")) {
        publish({only.isEmpty() ? QString("rpm") : only, "RPM repositories", {}, list.error.isEmpty() ? "Repository listing unavailable" : list.error});
        return;
    }
    QStringList keys;
    for (const auto &item : repos) {
        const auto id = item.toObject()["id"].toString();
        if (!id.isEmpty())
            keys << "rpm:" + id;
    }
    publish({"rpm:enabled", "Enabled RPM repositories", QJsonArray::fromStringList(keys), {}});
    qint64 configTime = lastModified("/etc/dnf/dnf.conf");
    for (const auto &directory : {"/etc/yum.repos.d", "/etc/dnf/repos.d", "/usr/share/dnf5/repos.d", "/etc/dnf/libdnf5.conf.d"}) {
        configTime = qMax(configTime, lastModified(directory));
        for (const auto &file : filesIn(directory, {"*.repo", "*.conf"}))
            configTime = qMax(configTime, lastModified(file));
    }
    QStringList pending;
    for (const auto &key : std::as_const(keys))
        if ((only.isEmpty() || key == only) && !hidden.contains(key) && (network || recent.value(key) <= configTime))
            pending << key;
    if (pending.isEmpty())
        return;
    QStringList paths;
    for (const auto &dir : {"/usr/share/swcatalog", "/var/cache/swcatalog", "/var/lib/swcatalog"})
        paths << filesIn(QString(dir) + "/xml", {"*.xml", "*.xml.gz"});
    QTemporaryDir converted;
    for (const auto &dir : {"/usr/share/swcatalog", "/var/cache/swcatalog", "/var/lib/swcatalog"}) {
        for (const auto &source : filesIn(QString(dir) + "/yaml", {"*.yml", "*.yaml", "*.yml.gz", "*.yaml.gz"})) {
            const auto destination = converted.filePath(QString::number(paths.size()) + ".xml");
            if (converted.isValid() && run("appstreamcli", {"convert", source, destination}).ok())
                paths << destination;
        }
    }
    const auto allMetadata = appStreamCatalog(paths, true);
    auto metadata = allMetadata;
    for (auto it = allMetadata.cbegin(); it != allMetadata.cend(); ++it) {
        const auto origin = it.key().section('\n', 0, 0);
        if (origin.startsWith("rpmfusion-"))
            metadata.insert(origin.section('-', 0, 1) + '\n' + it.key().section('\n', 1), it.value());
    }

    for (const auto &key : pending) {
        if (stopping.load())
            return;
        const auto id = key.sliced(4);
        const QStringList options{"--repo=" + id, "--setopt=" + id + ".skip_if_unavailable=0"};
        const auto info = run("dnf5", options + QStringList{network ? "--refresh" : "--cacheonly", "repo", "info", "--json"},
                              network ? 35000 : 8000);
        const auto records = QJsonDocument::fromJson(info.output).array();
        if (!info.ok() || records.isEmpty()) {
            publish({key, id, {}, info.error.isEmpty() ? "Repository metadata unavailable" : info.error});
            continue;
        }
        const auto config = records.at(0).toObject();
        const auto keys = config["gpg_key"].toArray();
        const bool signedPackages = config["pkg_gpgcheck"].toBool() && !keys.isEmpty();
        const QUrl metalink(config["metalink"].toString());
        const bool hasSource = !metalink.isEmpty() || !config["mirrorlist"].toString().isEmpty()
            || !config["base_url"].toArray().isEmpty();
        const auto repoFile = id == "updates" ? "fedora-updates.repo" : "fedora.repo";
        const auto fedoraKey = "/usr/share/pki/rpm-gpg/RPM-GPG-KEY-fedora-" + QSysInfo::productVersion() + '-';
        const bool fedora = signedPackages && (id == "fedora" || id == "updates")
            && config["repo_file_path"].toString() == QString("/usr/share/dnf5/repos.d/") + repoFile
            && metalink.scheme() == "https" && metalink.host() == "mirrors.fedoraproject.org"
            && metalink.userInfo().isEmpty() && metalink.port() == -1
            && config["base_url"].toArray().isEmpty() && config["mirrorlist"].toString().isEmpty()
            && std::all_of(keys.cbegin(), keys.cend(), [&](const QJsonValue &value) {
                const QUrl url(value.toString());
                const QFileInfo file(url.toLocalFile());
                return url.isLocalFile() && url.host().isEmpty() && file.isFile()
                    && file.absoluteFilePath().startsWith(fedoraKey) && file.canonicalFilePath().startsWith(fedoraKey);
            });
        const auto packages = run("dnf5", options + QStringList{"--cacheonly", "repoquery", "--available", "--latest-limit=1",
            "--queryformat", "%{name}\t%{evr}\t%{arch}\t%{summary}\t%{url}\t%{license}\n"}, 25000);
        const auto rows = parseLines(packages, 6, [&](const QStringList &f) {
            auto row = metadata.value(metadataOrigin(id) + '\n' + f[0]);
            row["name"] = row["name"].toString(f[0]);
            row["summary"] = row["summary"].toString(f[3]);
            row["package"] = f[0];
            if (!row.contains("homepage") && webUrl(f[4]))
                row["homepage"] = f[4];
            if (!row.contains("upstream")) {
                const auto repository = upstream(f[4]);
                if (!repository.isEmpty())
                    row["upstream"] = repository;
            }
            if (row["license"].toString().isEmpty())
                row["license"] = f[5];
            row["version"] = f[1];
            row["arch"] = f[2];
            row["operationId"] = QStringList{f[0], f[1], f[2], id}.join(';');
            row["format"] = "RPM";
            if (signedPackages && hasSource) {
                row["signatureState"] = "enforced";
                row["integrity"] = "DNF package signature verification is enforced for " + id + '.';
            } else if (!signedPackages) {
                row["signatureState"] = config["pkg_gpgcheck"].toBool() ? "unknown-key" : "disabled";
                row["integrity"] = config["pkg_gpgcheck"].toBool()
                    ? "DNF signature checks have no configured repository key."
                    : "DNF package signature verification is disabled.";
                row["unverified"] = true;
            }
            if (fedora)
                row["officialFedora"] = true;
            return row;
        });
        publish({key, id, rows, packages.ok() ? QString() :
                 (packages.error.isEmpty() ? "Package listing unavailable" : packages.error), !network});
    }
}

QStringList flatpakScopes()
{
    QStringList scopes{"system", "user"};
    for (const auto &path : filesIn("/etc/flatpak/installations.d", {"*.conf"})) {
        QSettings settings(path, QSettings::IniFormat);
        for (const auto &group : settings.childGroups()) {
            static const QRegularExpression match("^Installation \"([^\"]+)\"$");
            const auto result = match.match(group);
            if (result.hasMatch())
                scopes << result.captured(1);
        }
    }
    scopes.removeDuplicates();
    return scopes;
}

QString flatpakRoot(const QString &scope)
{
    if (scope == "system")
        return "/var/lib/flatpak";
    if (scope == "user")
        return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/flatpak";
    for (const auto &path : filesIn("/etc/flatpak/installations.d", {"*.conf"})) {
        QSettings settings(path, QSettings::IniFormat);
        settings.beginGroup("Installation \"" + scope + "\"");
        if (settings.contains("Path"))
            return settings.value("Path").toString();
    }
    return {};
}

QString scopeOption(const QString &scope)
{
    return scope == "system" || scope == "user" ? "--" + scope : "--installation=" + scope;
}

void refreshFlatpak(bool network, const QStringList &hidden, const QHash<QString, qint64> &recent, const Publish &publish, const QString &only = {})
{
    QStringList keys;
    QString failure;

    for (const auto &scope : flatpakScopes()) {
        const auto option = scopeOption(scope);
        const auto root = flatpakRoot(scope);
        const auto configTime = lastModified(root + "/repo/config");
        const auto remotes = run("flatpak", {option, "remotes", "--show-disabled", "--columns=name,options,url"});
        if (!remotes.ok()) {
            failure += remotes.error;
            continue;
        }
        for (const auto &line : remotes.output.split('\n')) {
            const auto f = QString::fromUtf8(line).split('\t');
            if (f.size() < 3 || f[0].isEmpty())
                continue;
            const auto flags = f[1].split(',');
            if (flags.contains("disabled"))
                continue;
            const auto remote = f[0];
            const auto label = remote + " (" + scope + ")";
            const auto key = "flatpak:" + scope + ":" + remote;
            keys << key;
            if ((!only.isEmpty() && key != only) || hidden.contains(key))
                continue;
            const auto base = root + "/appstream/" + remote + "/" + QSysInfo::currentCpuArchitecture();
            const auto appStreamTime = qMax(lastModified(base + "/active"), lastModified(base + "/appstream.xml.gz"));
            const auto saved = recent.value(key);
            if (!network && saved > configTime && saved > appStreamTime)
                continue;
            if (network) {
                const auto refresh = run("flatpak", {option, "update", "--appstream", remote}, 35000);
                if (!refresh.ok()) {
                    publish({key, label, {}, refresh.error.isEmpty() ? "AppStream refresh failed" : refresh.error});
                    continue;
                }
            }
            const bool ostreeSigned = !flags.contains("no-gpg-verify") && !flags.contains("oci");
            const QUrl remoteUrl(f[2]);
            const bool flathub = ostreeSigned && remoteUrl.scheme() == "https"
                && (remoteUrl.host() == "dl.flathub.org" || remoteUrl.host() == "flathub.org")
                && remoteUrl.userInfo().isEmpty() && remoteUrl.port() == -1
                && !remoteUrl.hasQuery() && !remoteUrl.hasFragment()
                && (remoteUrl.path() == "/repo" || remoteUrl.path() == "/repo/");
            const QStringList arguments{option, "remote-ls", "--app", "--all",
                                        "--columns=ref,version,description,name,commit", remote};
            auto catalog = network ? run("flatpak", arguments, 20000)
                : run("flatpak", QStringList{option, "remote-ls", "--cached"} + arguments.mid(2), 20000);
            if (!network && flathub && !catalog.ok())
                catalog = run("flatpak", arguments, 8000);
            const auto metadata = appStreamCatalog({base + "/active/appstream.xml.gz", base + "/appstream.xml.gz"}, false);
            const auto commits = ostreeSigned ? cachedFlatpakCommits(scope, remote) : QHash<QString, QString>();
            const auto listedRow = [&](const QStringList &fields) {
                auto ref = fields[0].split('/');
                if (ref.size() == 3)
                    ref.prepend("app");
                if (ref.size() != 4 || ref[0] != "app")
                    return QJsonObject();
                auto row = metadata.value(ref[1]);
                row["id"] = ref[1];
                if (row["iconName"].toString().isEmpty())
                    row["iconName"] = ref[1];
                row["signedFlathub"] = flathub;
                row["name"] = row["name"].toString(fields[3].isEmpty() ? ref[1] : fields[3]);
                row["summary"] = row["summary"].toString(fields[2]);
                row["featured"] = true;
                row["operationId"] = ref.join('/');
                row["arch"] = ref[2];
                row["branch"] = ref[3];
                row["version"] = fields[1];
                const auto fullCommit = commits.value(ref.join('/'));
                row["commit"] = !fullCommit.isEmpty() && fullCommit.startsWith(fields[4]) ? fullCommit : fields[4];
                row["format"] = "Flatpak";
                row["scope"] = scope;
                row["remote"] = remote;
                if (ostreeSigned && !remoteUrl.host().isEmpty()) {
                    row["signatureState"] = "enforced";
                    row["integrity"] = "Flatpak remote enforces OSTree signature verification.";
                } else if (flags.contains("no-gpg-verify")) {
                    row["signatureState"] = "disabled";
                    row["integrity"] = "Flatpak signature verification is disabled for this remote.";
                    row["unverified"] = true;
                }
                if (flathub && row["flathubVerified"].toBool()) {
                    row["publisherState"] = "flathub-verified";
                    row["publisher"] = "Flathub verified the publisher listed in its catalog.";
                }
                return row;
            };
            QJsonArray rows = parseLines(catalog, 5, listedRow);
            if (!catalog.ok()) {
                for (auto it = metadata.cbegin(); it != metadata.cend(); ++it) {
                    const auto bundle = it.value()["bundle"].toString();
                    if (bundle.isEmpty())
                        continue;
                    const auto row = listedRow({bundle, it.value()["release"].toString(), {}, {}, {}});
                    if (!row.isEmpty())
                        rows.append(row);
                }
            }
            publish({key, label, rows, catalog.ok() ? QString() :
                     (catalog.error.isEmpty() ? "Remote listing unavailable" : catalog.error), !network});
        }
    }
    publish({"flatpak:enabled", "Enabled Flatpak remotes", QJsonArray::fromStringList(keys), failure});
}

}

QString githubRepositoryQuery(const QString &query)
{
    const auto term = query.trimmed();
    static const QRegularExpression slug(R"(^[a-z0-9_.-]+/[a-z0-9_.-]+$)", QRegularExpression::CaseInsensitiveOption);
    if (slug.match(term).hasMatch() || term.startsWith("github.com/", Qt::CaseInsensitive))
        return upstream("https://" + (term.startsWith("github.com/", Qt::CaseInsensitive) ? term : "github.com/" + term));
    QUrl url(term);
    if (url.scheme() == "http")
        url.setScheme("https");
    return url.userInfo().isEmpty() && url.port() == -1 ? upstream(url.toString()) : QString();
}

QString githubQueryKey(const QString &query)
{
    const auto repo = githubRepositoryQuery(query);
    return repo.isEmpty() ? query.simplified().toCaseFolded() : repo;
}

QString releaseAssetFormat(const QString &name)
{
    const auto suffix = QFileInfo(name).suffix().toLower();
    if (suffix == "rpm")
        return "RPM";
    if (suffix == "appimage")
        return "AppImage";
    if (suffix == "flatpak")
        return "Flatpak";
    return {};
}

QString releaseAssetArchitecture(const QString &name)
{
    static const QRegularExpression arches(
        R"((?<![a-z0-9])(x86[-_]64|amd64|x64|aarch64|arm[-_]64|loongarch64|riscv64|s390x|ppc64le|ppc64|i[3-6]86|x86|armv[5-8][a-z0-9]*|armhf|arm|noarch)(?![a-z0-9]))",
        QRegularExpression::CaseInsensitiveOption);
    auto matches = arches.globalMatch(name);
    QString result;
    while (matches.hasNext()) {
        auto arch = matches.next().captured(1).toLower();
        if (arch == "x86-64" || arch == "amd64" || arch == "x64")
            arch = "x86_64";
        else if (arch == "arm64" || arch == "arm-64" || arch == "arm_64")
            arch = "aarch64";
        if (!result.isEmpty() && arch != result)
            return {};
        result = arch;
    }
    return result;
}

QJsonArray eligibleReleaseAssets(const QJsonArray &items, const QString &repository, const QString &tag,
                                 QString architecture, int fedora)
{
    if (architecture == "arm64")
        architecture = "aarch64";
    static const QRegularExpression excluded(
        R"((?:^|[._-])(?:windows|win(?:32|64)?|macos|darwin|osx|android|ios|freebsd|source|src|nosrc|debuginfo|debugsource)(?=[._-]|$))",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression fedoraVersion(
        R"((?:^|[._-])(?:fc|fedora[._-]?)([0-9]+)(?=[._-]|$))", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression allFedora(
        R"((?:^|[._-])fedora[._-]all(?=[._-]|$))", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression fedoraSupport(
        R"(^(?:RPM for )?(?:all (?:supported )?|any )Fedora (?:releases|versions)[.]?$)", QRegularExpression::CaseInsensitiveOption);
    QJsonArray assets;
    QSet<QString> names;
    for (const auto &item : items) {
        const auto asset = item.toObject();
        const auto name = asset["name"].toString();
        const auto format = releaseAssetFormat(name);
        const auto arch = releaseAssetArchitecture(name);
        const QUrl url(asset["browser_download_url"].toString(asset["url"].toString()));
        const auto path = url.path();
        const auto expected = "releases/download/" + tag + '/' + name;
        if (name.isEmpty() || name.startsWith('.') || name.contains('/') || name.contains('\\')
            || name.contains(QRegularExpression("[\\x00-\\x1f\\x7f]")) || names.contains(name)
            || format.isEmpty() || excluded.match(name).hasMatch()
            || arch.isEmpty() || (arch != architecture && !(format == "RPM" && arch == "noarch"))
            || repository.isEmpty() || tag.isEmpty() || upstream(url.toString()) != repository
            || !url.userInfo().isEmpty() || url.port() != -1 || url.hasQuery() || url.hasFragment()
            || path.section('/', 1, 2).toLower() != repository || path.section('/', 3) != expected
            || asset["state"].toString("uploaded") != "uploaded")
            continue;
        if (format == "RPM") {
            bool compatible = allFedora.match(name).hasMatch() || fedoraSupport.match(asset["label"].toString().trimmed()).hasMatch();
            auto versions = fedoraVersion.globalMatch(name);
            if (versions.hasNext())
                compatible = versions.next().captured(1).toInt() == fedora && !versions.hasNext();
            if (fedora <= 0 || !compatible)
                continue;
        }
        names.insert(name);
        assets.append(QJsonObject{{"name", name}, {"url", url.toString()}, {"size", asset["size"]},
                                  {"digest", asset["digest"]}, {"label", asset["label"]}, {"format", format}});
    }
    return assets;
}

QJsonArray eligibleReleaseAssets(const QJsonArray &items, const QString &repository, const QString &tag)
{
    return eligibleReleaseAssets(items, repository, tag, QSysInfo::currentCpuArchitecture(),
                                 QSysInfo::productType() == "fedora" ? QSysInfo::productVersion().toInt() : 0);
}

qint64 githubRetryAt(bool needsRepositorySearch)
{
    const QSettings settings;
    auto retry = qMax(settings.value("github/retry/core").toLongLong(),
                      settings.value("github/retryAfter").toLongLong());
    if (needsRepositorySearch)
        retry = qMax(retry, settings.value("github/retry/search").toLongLong());
    return retry;
}

namespace {
struct HttpResult {
    QJsonDocument json;
    int status = 0;
    QString error;
};

HttpResult getJson(const QUrl &url, const std::atomic_bool *canceled = nullptr)
{
    const bool github = url.host() == "api.github.com";
    const auto limitKey = url.path().startsWith("/search/") ? "github/retry/search" : "github/retry/core";
    static std::mutex githubRequests;
    std::unique_lock lock(githubRequests, std::defer_lock);
    if (github)
        lock.lock();
    if (stopping.load() || (canceled && canceled->load()))
        return {{}, 0, "Canceled"};
    QSettings settings;
    const auto now = QDateTime::currentSecsSinceEpoch();
    if (github && qMax(settings.value(limitKey).toLongLong(), settings.value("github/retryAfter").toLongLong()) > now)
        return {{}, 429, "GitHub is rate limited. Try again shortly."};
    QNetworkAccessManager manager;
    QNetworkRequest request(url);
    if (github)
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    request.setTransferTimeout(12000);
    request.setRawHeader("User-Agent", "Umbrella-Store/" + QCoreApplication::applicationVersion().toLatin1());
    request.setRawHeader("Accept", "application/json");
    if (github)
        request.setRawHeader("X-GitHub-Api-Version", "2022-11-28");
    auto reply = manager.get(request);
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer interruption;
    interruption.setInterval(200);
    QObject::connect(&interruption, &QTimer::timeout, &loop, [reply, canceled] {
        if (stopping.load() || (canceled && canceled->load()))
            reply->abort();
    });
    interruption.start();
    if (!reply->isFinished())
        loop.exec();
    const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (github) {
        const auto now = QDateTime::currentSecsSinceEpoch();
        const auto retryHeader = reply->rawHeader("Retry-After");
        const auto retrySeconds = retryHeader.toLongLong();
        const auto retryDate = QDateTime::fromString(QString::fromLatin1(retryHeader), Qt::RFC2822Date);
        if (!retryHeader.isEmpty() || status == 429)
            settings.setValue("github/retryAfter", retrySeconds > 0 ? now + retrySeconds
                : retryDate.isValid() ? qMax(now + 1, retryDate.toSecsSinceEpoch()) : now + 60);
        if (reply->rawHeader("X-RateLimit-Remaining") == "0") {
            const auto reset = reply->rawHeader("X-RateLimit-Reset").toLongLong();
            settings.setValue(limitKey, reset > now ? reset : now + 60);
        }
    }
    const auto doc = QJsonDocument::fromJson(reply->readAll());
    if (github && (status == 429 || (status == 403 && (doc.object()["message"].toString().contains("rate limit", Qt::CaseInsensitive)
                                                       || reply->rawHeader("X-RateLimit-Remaining") == "0")))) {
        if (settings.value("github/retryAfter").toLongLong() <= QDateTime::currentSecsSinceEpoch()
            && reply->rawHeader("X-RateLimit-Remaining") != "0")
            settings.setValue("github/retryAfter", QDateTime::currentSecsSinceEpoch() + 60);
        return {{}, 429, "GitHub is rate limited. Try again shortly."};
    }
    const auto error = reply->error() == QNetworkReply::NoError
        ? (doc.isNull() ? QString("The server returned invalid JSON.") : QString()) : reply->errorString();
    return {doc, status, error};
}
}

QString releaseTarget(const QString &file, int current)
{
    QDomDocument xml;
    if (!xml.setContent(readMetadata(file)))
        return {};
    int next = 0;
    const auto releases = xml.elementsByTagName("release");
    for (int i = 0; i < releases.size(); ++i) {
        const auto item = releases.at(i).toElement();
        const auto date = QDate::fromString(item.attribute("date"), Qt::ISODate);
        const auto version = item.attribute("version").toInt();
        if (item.attribute("type") == "stable" && date.isValid() && date <= QDate::currentDate()
            && version > current && version <= current + 2 && (!next || version < next))
            next = version;
    }
    return next ? QString::number(next) : QString();
}

QString appImageArtwork(const QString &reference)
{
    if (reference.isEmpty())
        return {};
    const QUrl asset(reference);
    const QUrl base("https://appimage.github.io/database/");
    auto resolved = base.resolved(asset);
    const auto path = resolved.path();
    if (resolved.host() == base.host() && !path.startsWith("/database/") &&
        (path.contains("/icons/") || resolved.fileName().startsWith("screenshot", Qt::CaseInsensitive))) {
        resolved.setPath("/database" + path);
    }
    const auto value = resolved.toString();
    return webUrl(value) ? value : QString();
}

QJsonArray appImages(const QJsonArray &items)
{
    QJsonArray rows;
    for (const auto &item : items) {
        const auto app = item.toObject();
        QString release;
        QString repository;
        for (const auto &itemLink : app["links"].toArray()) {
            const auto link = itemLink.toObject();
            const auto url = link["url"].toString();
            if (link["type"] == "GitHub")
                repository = upstream("https://github.com/" + url);
            if (link["type"] == "Download" && webUrl(url))
                release = url;
        }
        const auto direct = QUrl(release).fileName().endsWith(".AppImage", Qt::CaseInsensitive) && QUrl(release).scheme() == "https"
            ? release : QString();
        if (!repository.isEmpty()) {
            if (upstream(release) != repository || !direct.isEmpty())
                release = "https://github.com/" + repository + "/releases";
        }
        if (release.isEmpty())
            continue;
        const auto description = plainCatalogText(app["description"].toString());
        QJsonObject row{{"name", app["name"]}, {"summary", catalogSummary(description)}, {"description", description}, {"format", "AppImage"},
                        {"categories", app["categories"]}, {"url", release}, {"upstream", repository},
                        {"featured", true}, {"unknownSource", true},
                        {"concern", "AppImageHub links to the publisher. File integrity has not been verified."}};
        if (!direct.isEmpty())
            row["assets"] = QJsonArray{QJsonObject{{"name", QUrl(direct).fileName()}, {"url", direct}}};
        static const QRegularExpression dimensions(R"(/(\d{1,4})x\d{1,4}/)");
        int bestSize = -1;
        for (const auto &reference : app["icons"].toArray()) {
            const auto icon = appImageArtwork(reference.toString());
            if (icon.isEmpty())
                continue;
            const int size = qMin(dimensions.match(QUrl(icon).path()).captured(1).toInt(), 256);
            if (size > bestSize) {
                row["icon"] = icon;
                bestSize = size;
            }
        }
        QJsonArray screenshots;
        for (const auto &itemImage : app["screenshots"].toArray()) {
            const auto url = appImageArtwork(itemImage.toString());
            if (!url.isEmpty() && !screenshots.contains(url))
                screenshots.append(url);
        }
        row["screenshots"] = screenshots;
        rows.append(row);
    }
    return rows;
}

namespace {
CommandResult snapRequest(const QString &endpoint, const QStringList &options = {},
                          const QString &socket = QStringLiteral("/run/snapd.socket"), int timeout = 14)
{
    return run("curl", QStringList{"-q", "--silent", "--show-error", "--fail-with-body", "--noproxy", "*",
                   "--max-time", QString::number(timeout), "--unix-socket", socket,
                   "http://localhost/v2/" + endpoint} + options, (timeout + 2) * 1000);
}

QJsonArray snapRows(const QJsonArray &apps, bool installed)
{
    QJsonArray rows;
    for (const auto &value : apps) {
        const auto app = value.toObject();
        const auto name = app["name"].toString();
        if (name.isEmpty())
            continue;
        QJsonObject row{{"name", app["title"].toString(name)}, {"package", name}, {"operationId", name},
                        {"summary", app["summary"]}, {"description", app["description"]}, {"format", "Snap"}, {"iconName", name},
                        {"version", app["version"]}, {"featured", true}};
        if (installed && app["type"] == "app") {
            for (const auto &value : app["apps"].toArray()) {
                const auto command = value.toObject();
                if (!command["daemon"].toString().isEmpty() || command["name"].toString().isEmpty())
                    continue;
                row["application"] = true;
                const auto path = command["desktop-file"].toString();
                const QFileInfo desktop(path);
                if (desktop.path() == "/var/lib/snapd/desktop/applications"
                    && desktop.suffix() == "desktop" && desktop.isFile()) {
                    row["desktopEntry"] = path;
                    desktopEntryMetadata(row, path);
                    break;
                }
            }
        }
        const auto icon = app["icon"].toString();
        if (webUrl(icon))
            row["icon"] = icon;
        const auto publisher = app["publisher"].toObject();
        if (publisher["validation"] == "verified") {
            const auto affiliation = desktopProject(publisher["display-name"].toString());
            if (!affiliation.isEmpty())
                row["desktopProject"] = affiliation;
            row["publisherState"] = "snap-verified";
            row["publisher"] = "Snap Store verified the publisher " + publisher["display-name"].toString() + '.';
        }
        if (!app["id"].toString().isEmpty()) {
            row["signatureState"] = "enforced";
            row["integrity"] = "snapd verifies assertions for signed Snap Store packages.";
        }
        if (app["devmode"].toBool() || app["confinement"] == "devmode")
            row["accessState"] = "bypass";
        else if (app["confinement"] == "classic")
            row["accessState"] = "broad";
        else if (app["confinement"] == "strict")
            row["accessState"] = "strict";
        rows.append(row);
    }
    return rows;
}

CatalogBatch snaps(const QString &key, const QString &endpoint)
{
    const auto reply = snapRequest(endpoint);
    const auto json = QJsonDocument::fromJson(reply.output).object();
    const auto error = json["result"].toObject()["message"].toString(reply.error);
    return {key, "Snap Store", snapRows(json["result"].toArray(), endpoint == "snaps"),
            reply.ok() && json["result"].isArray() ? QString() :
                (error.isEmpty() ? QString("snapd is unavailable") : error), false};
}
}

CatalogBatch searchSnap(const QString &query)
{
    if (query.isEmpty())
        return snaps("snap:catalog", "find?section=featured");
    return snaps("snap:query:" + query, "find?q=" + QString::fromLatin1(QUrl::toPercentEncoding(query)));
}

SnapOperationResult snapOperation(const QString &action, const QString &name,
                                  const std::function<void(int, bool)> &progress, const QString &socket)
{
    const auto tr = [](const char *message) { return QCoreApplication::translate("SnapOperation", message); };
    const auto endpoint = "snaps/" + QString::fromLatin1(QUrl::toPercentEncoding(name));
    const auto body = QJsonDocument(QJsonObject{{"action", action}}).toJson(QJsonDocument::Compact);
    const QStringList post{"--header", "Content-Type: application/json", "--data", QString::fromUtf8(body)};
    auto reply = snapRequest(endpoint, post, socket);
    auto response = QJsonDocument::fromJson(reply.output).object();
    if (response["status-code"].toInt() == 401 && response["result"].toObject()["kind"] != "auth-cancelled") {
        progress(-1, true);
        reply = snapRequest(endpoint, post + QStringList{"--header", "X-Allow-Interaction: true"}, socket, 180);
        response = QJsonDocument::fromJson(reply.output).object();
        progress(-1, false);
    }
    const auto error = response["result"].toObject();
    if (error["kind"] == "auth-cancelled")
        return {false, true, tr("Snap authorization was canceled.")};
    const auto change = response["change"].toString();
    static const QRegularExpression changeId(R"(\A[0-9]+\z)");
    if (!reply.ok() || response["status-code"].toInt() != 202 || !changeId.match(change).hasMatch()) {
        auto message = error["message"].toString(reply.error);
        if (message.isEmpty())
            message = tr("Snap did not return a transaction.");
        return {false, false, message};
    }

    QElapsedTimer elapsed;
    elapsed.start();
    int lastProgress = -1;
    while (!stopping.load() && elapsed.elapsed() < 3600000) {
        const auto status = snapRequest("changes/" + change, {}, socket);
        const auto response = QJsonDocument::fromJson(status.output).object();
        const auto result = response["result"].toObject();
        if (!status.ok() || response["status-code"].toInt() != 200 || result.isEmpty())
            return {false, false, tr("Lost contact with snapd. The operation may still be running.")};
        if (result["ready"].toBool()) {
            const auto error = result["err"].toString();
            if (result["status"] == "Done" && error.isEmpty())
                return {true, false, {}};
            return {false, false, error.isEmpty() ? tr("Snap did not complete the operation.") : error};
        }
        const auto tasks = result["tasks"].toArray();
        double completed = 0;
        for (const auto &item : tasks) {
            const auto task = item.toObject();
            const auto units = task["progress"].toObject();
            const auto total = units["total"].toDouble();
            completed += task["status"] == "Done" ? 1.0
                : total > 0 ? qBound(0.0, units["done"].toDouble() / total, 1.0) : 0.0;
        }
        const int percentage = tasks.isEmpty() ? -1 : qRound(100 * completed / tasks.size());
        if (percentage != lastProgress) {
            progress(percentage, false);
            lastProgress = percentage;
        }
        QThread::msleep(500);
    }
    return {false, false, tr("The Snap operation may still be running.")};
}

namespace {
HttpResult cachedGithub(const QString &path, const std::atomic_bool *canceled = nullptr, int ttl = 3600)
{
    const auto directory = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/github";
    const auto key = QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha256).toHex();
    const auto filename = directory + '/' + QString::fromLatin1(key) + ".json";
    QFile file(filename);
    QJsonDocument previous;
    qint64 fetched = 0;
    if (file.open(QIODevice::ReadOnly)) {
        fetched = file.fileTime(QFileDevice::FileModificationTime).toSecsSinceEpoch();
        previous = QJsonDocument::fromJson(file.readAll());
        file.close();
    }
    const bool missing = previous.object()["_umbrellaHttpStatus"] == 404;
    const auto age = QDateTime::currentSecsSinceEpoch() - fetched;
    if (missing && age < 600)
        return {{}, 404, {}};
    if (!missing && !previous.isNull() && age < ttl)
        return {previous, 200, {}};
    auto reply = getJson(QUrl("https://api.github.com" + path), canceled);
    if (reply.error.isEmpty() || reply.status == 404) {
        QDir().mkpath(directory);
        QSaveFile cache(filename);
        if (cache.open(QIODevice::WriteOnly)) {
            const auto document = reply.status == 404
                ? QJsonDocument(QJsonObject{{"_umbrellaHttpStatus", 404}}) : reply.json;
            const auto data = document.toJson(QJsonDocument::Compact);
            if (cache.write(data) == data.size())
                cache.commit();
        }
    } else if (!missing) {
        reply.json = previous;
    }
    return reply;
}

bool stableRelease(const QJsonObject &release, const QString &repository)
{
    const QUrl url(release["html_url"].toString());
    return release["draft"].isBool() && !release["draft"].toBool()
        && release["prerelease"].isBool() && !release["prerelease"].toBool()
        && !release["tag_name"].toString().isEmpty() && upstream(url.toString()) == repository
        && url.path().section('/', 3) == "releases/tag/" + release["tag_name"].toString()
        && url.userInfo().isEmpty() && url.port() == -1 && !url.hasQuery() && !url.hasFragment();
}

QJsonArray githubFeaturedDefinitions()
{
    static const auto definitions = [] {
        QFile file(":/assets/github-featured.json");
        return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).array() : QJsonArray{};
    }();
    return definitions;
}

QJsonObject releaseRow(const QJsonObject &repo, const QJsonObject &release, const QJsonObject &metadata)
{
    const auto repository = upstream(repo["html_url"].toString());
    if (repository.isEmpty() || repo["private"].toBool(true) || !stableRelease(release, repository))
        return {};
    const auto tag = release["tag_name"].toString();
    const auto assets = eligibleReleaseAssets(release["assets"].toArray(), repository, tag);
    if (assets.isEmpty())
        return {};
    auto row = metadata;
    const auto description = plainCatalogText(repo["description"].toString());
    row["name"] = metadata["name"].toString(repo["name"].toString());
    row["summary"] = description;
    row["description"] = description;
    row["format"] = "GitHub";
    row["assets"] = assets;
    row["upstream"] = repository;
    row["version"] = tag;
    row["url"] = release["html_url"];
    row["arch"] = QSysInfo::currentCpuArchitecture();
    row["publisherIcon"] = repo["owner"].toObject()["avatar_url"];
    row["stars"] = repo["stargazers_count"];
    row["license"] = repo["license"].toObject()["spdx_id"];
    return row;
}

QJsonObject findRelease(const QJsonObject &repo, const QJsonObject &metadata, QString &error,
                        const std::atomic_bool *canceled = nullptr)
{
    const auto repository = upstream(repo["html_url"].toString());
    if (repository.isEmpty() || repo["private"].toBool(true))
        return {};
    const auto path = "/repos/" + repository + "/releases";
    const auto latest = cachedGithub(path + "/latest", canceled);
    if (latest.status != 404 && !latest.error.isEmpty())
        error = latest.error;
    const auto current = releaseRow(repo, latest.json.object(), metadata);
    if (!current.isEmpty() || (canceled && canceled->load()))
        return current;
    const auto releases = cachedGithub(path + "?per_page=10", canceled);
    if (releases.status != 404 && !releases.error.isEmpty())
        error = releases.error;
    for (const auto &release : releases.json.array()) {
        const auto row = releaseRow(repo, release.toObject(), metadata);
        if (!row.isEmpty())
            return row;
    }
    return {};
}

QJsonObject curatedMetadata(const QString &repository)
{
    for (const auto &value : githubFeaturedDefinitions()) {
        const auto definition = value.toObject();
        if (upstream(definition["repo"].toObject()["html_url"].toString()) == repository)
            return definition["metadata"].toObject();
    }
    return {};
}
}

CatalogBatch featuredGithub(bool refresh, const std::atomic_bool *canceled)
{
    CatalogBatch batch{"github:featured", "GitHub", {}, {}};
    for (const auto &value : githubFeaturedDefinitions()) {
        if (canceled && canceled->load())
            break;
        const auto definition = value.toObject();
        const auto repo = definition["repo"].toObject();
        const auto metadata = definition["metadata"].toObject();
        const auto row = refresh ? findRelease(repo, metadata, batch.error, canceled)
                                 : releaseRow(repo, definition["release"].toObject(), metadata);
        if (!row.isEmpty())
            batch.rows.append(row);
    }
    return batch;
}

CatalogBatch searchGithub(const QString &query, const std::atomic_bool *canceled, const Publish &publish)
{
    CatalogBatch batch{"github:query:" + githubQueryKey(query), "GitHub", {}, {}};
    const auto exact = githubRepositoryQuery(query);
    QJsonArray candidates;
    if (!exact.isEmpty()) {
        const auto repo = cachedGithub("/repos/" + exact, canceled);
        if (repo.status != 404)
            batch.error = repo.error;
        candidates.append(repo.json.object());
    } else {
        QUrl url;
        url.setPath("/search/repositories");
        url.setQuery(QUrlQuery{{"q", query + " in:name,description is:public archived:false"}, {"per_page", "6"}});
        const auto found = cachedGithub(url.toString(QUrl::FullyEncoded), canceled);
        batch.error = found.error;
        candidates = found.json.object()["items"].toArray();
    }
    for (const auto &item : candidates) {
        if (canceled && canceled->load())
            break;
        const auto repo = item.toObject();
        const auto row = findRelease(repo, curatedMetadata(upstream(repo["html_url"].toString())), batch.error, canceled);
        if (row.isEmpty() || (canceled && canceled->load()))
            continue;
        batch.rows.append(row);
        publish(batch);
    }
    return batch;
}

QJsonObject readmeArtwork(const QString &readme, const QUrl &base, const QString &readmePath)
{
    static const QRegularExpression code(R"(^[ \t]*(```+|~~~+)[^\n]*\n[\s\S]*?^[ \t]*\1[ \t]*$)",
                                         QRegularExpression::MultilineOption);
    static const QRegularExpression comment(R"(<!--[\s\S]*?-->)");
    static const QRegularExpression definitions(R"(^[ \t]*\[([^\]\n]+)\]:[ \t]*<?([^\s>]+)>?[^\n]*$)",
                                                QRegularExpression::MultilineOption);
    static const QRegularExpression items(
        R"re(^[ \t]{0,3}#{1,6}[ \t]+([^\n]+)|!\[([^\]]*)\](?:\(<?([^\s)>]+)>?[^)]*\)|[ \t]*\[([^\]\n]*)\])|<img\b[^>]*>)re",
        QRegularExpression::MultilineOption | QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression source(R"re((?:^|\s)(?:src|data-src)\s*=\s*["']([^"']+)["'])re",
                                           QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression alt(R"re((?:^|\s)(?:alt|title)\s*=\s*["']([^"']*)["'])re",
                                        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression decoration(
        R"(\b(?:badge|badges|shields|sponsor|sponsors|backers|contributors|build status)\b|img\.shields\.io|badge\.fury\.io|badgen\.net|codecov\.io|coveralls\.io|opencollective\.com|contrib\.rocks|/badge\.svg)",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression shot(R"(screen[-_ ]?(?:shot|capture)|preview|gallery|(?:^|\s)demo\b|/screens/)",
                                          QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression logo(R"((?:^|[^a-z])(?:logo|icon|branding)(?:[^a-z]|$))",
                                          QRegularExpression::CaseInsensitiveOption);
    static const QSet<QString> types{"png", "jpg", "jpeg", "webp", "gif", "avif", "svg", "jxl"};

    auto content = readme;
    content.remove(code);
    content.remove(comment);
    const auto referenceKey = [](const QString &key) { return key.simplified().toCaseFolded(); };
    QHash<QString, QString> references;
    auto entries = definitions.globalMatch(content);
    while (entries.hasNext()) {
        const auto match = entries.next();
        references.insert(referenceKey(match.captured(1)), match.captured(2));
    }
    auto root = base;
    const auto path = base.path();
    const auto suffix = '/' + readmePath;
    root.setPath(!readmePath.isEmpty() && path.endsWith(suffix) ? path.chopped(readmePath.size())
                                                              : path.section('/', 0, 3) + '/');

    QJsonObject artwork;
    QJsonArray screenshots;
    QString section;
    auto matches = items.globalMatch(content);
    while (matches.hasNext()) {
        const auto match = matches.next();
        if (!match.captured(1).isEmpty()) {
            section = match.captured(1);
            continue;
        }
        const bool html = match.captured().startsWith('<');
        auto reference = html ? source.match(match.captured()).captured(1) : match.captured(3);
        const auto label = html ? alt.match(match.captured()).captured(1) : match.captured(2);
        if (!html && reference.isEmpty())
            reference = references.value(referenceKey(match.captured(4).isEmpty() ? label : match.captured(4)));
        reference.replace("&amp;", "&");
        if (reference.isEmpty())
            continue;
        auto url = reference.startsWith('/') && !reference.startsWith("//")
            ? root.resolved(QUrl(reference.sliced(1))) : base.resolved(QUrl(reference));
        const auto route = url.path().section('/', 3, 3);
        if (url.host() == "github.com" && (route == "blob" || route == "raw")) {
            url.setHost("raw.githubusercontent.com");
            url.setPath(url.path().section('/', 0, 2) + '/' + url.path().section('/', 4));
        }
        const bool attachment = (url.host() == "github.com" && url.path().startsWith("/user-attachments/assets/"))
            || url.host() == "user-images.githubusercontent.com" || url.host() == "github-production-user-asset-6210df.s3.amazonaws.com";
        const auto identity = label + ' ' + url.toString();
        if (url.scheme() != "https" || !url.userInfo().isEmpty() || url.host().isEmpty()
            || (!attachment && !types.contains(QFileInfo(url.path()).suffix().toLower()))
            || decoration.match(identity).hasMatch() || decoration.match(section).hasMatch())
            continue;
        const auto image = url.toString(QUrl::FullyEncoded);
        if (logo.match(identity).hasMatch() && !shot.match(identity).hasMatch()) {
            if (!artwork.contains("icon"))
                artwork["icon"] = image;
        } else if ((shot.match(identity).hasMatch() || shot.match(section).hasMatch()) && screenshots.size() < 8
                   && !screenshots.contains(image)) {
            screenshots.append(image);
        }
    }
    if (!screenshots.isEmpty())
        artwork["screenshots"] = screenshots;
    return artwork;
}

QJsonObject githubArtwork(const QString &repository, const std::atomic_bool *canceled)
{
    if (repository.isEmpty() || upstream("https://github.com/" + repository) != repository)
        return {};
    const auto reply = cachedGithub("/repos/" + repository + "/readme", canceled, 86400);
    const auto data = reply.json.object();
    const QUrl base(data["download_url"].toString());
    if (base.scheme() != "https" || base.host() != "raw.githubusercontent.com")
        return {};
    return readmeArtwork(QString::fromUtf8(QByteArray::fromBase64(data["content"].toString().toLatin1())), base, data["path"].toString());
}

namespace {
QHash<QString, QJsonObject> installedDesktopApps()
{
    const QString directory = "/usr/share/applications/";
    const auto desktops = filesIn(directory, {"*.desktop"});
    if (desktops.isEmpty())
        return {};
    const auto owners = run("rpm", QStringList{"-qf", "--qf", "[%{=NAME}\t%{FILENAMES}\n]", "--"} + desktops, 15000);
    QHash<QString, QJsonObject> rows;
    for (const auto &line : owners.output.split('\n')) {
        const auto fields = QString::fromUtf8(line).split('\t');
        if (fields.size() != 2 || !fields[1].startsWith(directory) || !fields[1].endsWith(".desktop"))
            continue;
        QSettings desktop(fields[1], QSettings::IniFormat);
        desktop.beginGroup("Desktop Entry");
        if (desktop.value("NoDisplay").toBool() || desktop.value("Hidden").toBool()
            || desktop.value("Type").toString() != "Application")
            continue;
        auto name = desktop.value("Name[" + QLocale().name() + "]").toString();
        if (name.isEmpty())
            name = desktop.value("Name").toString();
        if (name.isEmpty())
            continue;
        QJsonObject row{{"id", QFileInfo(fields[1]).fileName()}, {"name", name}, {"featured", true},
                        {"desktopEntry", fields[1]}, {"application", true}};
        desktopEntryMetadata(row, fields[1]);
        const auto previous = rows.constFind(fields[0]);
        if (previous == rows.cend() || (!supportsDesktop(previous.value(), activeDesktop()) && supportsDesktop(row, activeDesktop())))
            rows.insert(fields[0], row);
    }
    return rows;
}
}

QByteArray flatpakOverrideStamp()
{
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const auto &scope : flatpakScopes()) {
        const auto root = flatpakRoot(scope);
        if (root.isEmpty())
            continue;
        const QDir overrides(root + "/overrides");
        hash.addData(overrides.path().toUtf8());
        for (const auto &name : overrides.entryList(QDir::Files | QDir::Hidden, QDir::Name)) {
            hash.addData(name.toUtf8() + '\0');
            QFile file(overrides.filePath(name));
            if (file.open(QIODevice::ReadOnly))
                hash.addData(QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256));
        }
    }
    return hash.result().toHex();
}

void refreshCatalog(bool network, const QStringList &hidden, const QHash<QString, qint64> &recent,
                    const Publish &publish)
{
    auto rpmSources = std::async(std::launch::async, [&] { refreshRpm(network, hidden, recent, publish); });
    auto flatpakSources = std::async(std::launch::async, [&] { refreshFlatpak(network, hidden, recent, publish); });
    if (network && !hidden.contains("snap:catalog"))
        publish(snaps("snap:updates", "find?select=refresh"));
    rpmSources.get();
    flatpakSources.get();
}

void refreshCatalogSource(const QString &key, const Publish &publish)
{
    if (key.startsWith("rpm:"))
        refreshRpm(true, {}, {}, publish, key);
    else if (key.startsWith("flatpak:"))
        refreshFlatpak(true, {}, {}, publish, key);
}

void refreshInstalledCatalog(const Publish &publish, const QString &only)
{
    const auto listFlatpaks = [](bool apps) {
        const auto local = run("flatpak", {"list", apps ? "--app" : "--runtime", "--all",
            "--columns=application,arch,branch,version,origin,installation,active"});
        const auto rows = parseLines(local, 6, [apps](const QStringList &f) {
            QJsonObject row{{"id", f[0]}, {"name", f[0]}, {"format", "Flatpak"}, {"arch", f[1]}, {"branch", f[2]},
                            {"version", f[3]}, {"remote", f[4]}, {"scope", f[5]}, {"commit", f.value(6)},
                            {"operationId", QStringList{apps ? "app" : "runtime", f[0], f[1], f[2]}.join('/')},
                            {"application", apps}};
            if (apps) {
                const auto root = flatpakRoot(f[5]);
                if (!root.isEmpty()) {
                    const auto deployment = root + "/app/" + f[0] + '/' + f[1] + '/' + f[2] + "/active";
                    const auto fullCommit = QFileInfo(QFileInfo(deployment).symLinkTarget()).fileName().left(64);
                    if (!fullCommit.isEmpty() && fullCommit.startsWith(f.value(6)))
                        row["commit"] = fullCommit;
                    const auto directory = deployment + "/export/share/applications";
                    const auto primary = directory + '/' + f[0] + ".desktop";
                    if (QFileInfo(primary).isFile()) {
                        row["desktopEntry"] = primary;
                    } else {
                        const auto launchers = filesIn(directory, {f[0] + ".*.desktop"});
                        if (!launchers.isEmpty())
                            row["desktopEntry"] = launchers.constFirst();
                    }
                }
            }
            if (row["desktopEntry"].isString())
                desktopEntryMetadata(row, row["desktopEntry"].toString());
            return row;
        });
        return CatalogBatch{apps ? "installed:Flatpak" : "installed:Flatpak runtimes",
                            apps ? "Installed Flatpaks" : "Installed Flatpak runtimes", rows,
                            local.ok() ? QString() : local.error};
    };
    if (only.isEmpty() || only == "installed:Flatpak") {
        publish(listFlatpaks(true));
        publish(listFlatpaks(false));
    }
    if (only == "installed:Snap") {
        publish(snaps("installed:Snap", "snaps"));
        return;
    }
    if (only.isEmpty() || only == "installed:AppImage")
        publish({"installed:AppImage", "Installed AppImages", installedAppImages(), {}});
    if (!only.isEmpty() && only != "installed:RPM")
        return;
    const auto installed = run("dnf5", {"--cacheonly", "repoquery", "--installed", "--queryformat", "%{name}\t%{evr}\t%{arch}\t%{summary}\t%{from_repo}\n"});
    const auto desktops = installedDesktopApps();
    const auto rows = parseLines(installed, 5, [&](const QStringList &f) {
        const auto evr = f[1].startsWith("0:") ? f[1].mid(2) : f[1];
        auto row = desktops.value(f[0]);
        row["name"] = row["name"].toString(f[0]);
        row["package"] = f[0];
        row["version"] = evr;
        row["arch"] = f[2];
        row["summary"] = f[3];
        row["format"] = "RPM";
        row["operationId"] = QStringList{f[0], evr, f[2], f[4]}.join(';');
        return row;
    });
    publish({"installed:RPM", "Installed RPMs", rows, installed.ok() ? QString() : installed.error});
    if (only.isEmpty()) {
        if (QFileInfo::exists("/run/snapd.socket"))
            publish(snaps("installed:Snap", "snaps"));
        else
            publish({"installed:Snap", "Snap Store", {}, {}});
    }
}
 
CatalogBatch snapUpdates()
{
    return snaps("snap:updates", "find?select=refresh");
}

QJsonArray releaseAssets(const QString &repository, QString *error, int maxAge)
{
    if (repository.isEmpty() || upstream("https://github.com/" + repository) != repository) {
        *error = "A direct publisher download is unavailable.";
        return {};
    }
    const auto reply = cachedGithub("/repos/" + repository + "/releases?per_page=10", nullptr, maxAge);
    for (const auto &item : reply.json.array()) {
        const auto release = item.toObject();
        if (!stableRelease(release, repository))
            continue;
        QJsonArray assets;
        for (const auto &value : eligibleReleaseAssets(release["assets"].toArray(), repository, release["tag_name"].toString())) {
            auto asset = value.toObject();
            if (asset["format"] != "AppImage")
                continue;
            asset["version"] = release["tag_name"];
            assets.append(asset);
        }
        if (!assets.isEmpty())
            return assets;
    }
    *error = reply.error.isEmpty() ? QString("No compatible stable AppImage is listed by this publisher.") : reply.error;
    return {};
}

CatalogBatch refreshAppImage()
{
    const auto feed = getJson(QUrl("https://appimage.github.io/feed.json"));
    const auto items = feed.json.object()["items"];
    const auto error = !feed.error.isEmpty() ? feed.error :
        (!items.isArray() ? QString("The AppImageHub feed has an unexpected format.") : QString());
    return {"appimage", "AppImageHub", appImages(items.toArray()), error};
}


QJsonArray flathubPopularity(const QJsonArray &hits)
{
    QJsonArray rows;
    QSet<QString> ids;
    for (const auto &value : hits) {
        const auto id = value.toObject()["app_id"].toString();
        if (id.isEmpty() || ids.contains(id))
            continue;
        ids.insert(id);
        rows.append(QJsonObject{{"id", id}, {"rank", rows.size() + 1}});
    }
    return rows;
}

CatalogBatch refreshFlathubPopularity()
{
    const auto reply = getJson(QUrl("https://flathub.org/api/v2/collection/popular"));
    const auto rows = flathubPopularity(reply.json.object()["hits"].toArray());
    const auto error = !reply.error.isEmpty() ? reply.error
        : rows.isEmpty() ? QString("Flathub did not return a popularity ranking.") : QString();
    return {"flathub:popularity", "Flathub Popular Apps", rows, error};
}
