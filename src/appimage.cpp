#include "appimage.h"
#include "catalog.h"
#include <QDir>
#include <QFile>
#include <QLibrary>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QVersionNumber>
#include <cstdio>

namespace {
const QString prefix = "umbrella-store-";

QString dataPath(const QString &name)
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + '/' + name;
}

QString launcherPath(const QString &id)
{
    return dataPath("applications/") + id + ".desktop";
}

QString appId(const QString &repository)
{
    // GitHub owners cannot contain a dot, so owner.repository stays unambiguous.
    auto name = repository.toLower().replace('/', '.');
    return prefix + name.remove(QRegularExpression("[^a-z0-9._-]"));
}

QByteArray contents(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool save(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

QString line(QString value)
{
    return value.replace(QRegularExpression("[\\r\\n]+"), " ").trimmed();
}

QVersionNumber number(const QString &tag)
{
    static const QRegularExpression digits(R"(\d+(?:\.\d+)*)");
    return QVersionNumber::fromString(digits.match(tag).captured());
}

QString withoutVersion(QString name)
{
    static const QRegularExpression version(R"(v?\d+(?:\.\d+)+)");
    return name.replace(version, {}).toLower();
}
}

QString appImageLauncher(const QByteArray &embedded, const QString &path, const QString &icon,
                         const QJsonObject &app, bool fuse)
{
    static const QStringList kept{"Name", "GenericName", "Comment", "Categories", "Keywords", "MimeType",
                                  "StartupWMClass", "StartupNotify", "Terminal"};
    QStringList lines{"[Desktop Entry]", "Type=Application"};
    QString arguments;
    bool section = false, named = false;
    for (const auto &raw : embedded.split('\n')) {
        const auto text = QString::fromUtf8(raw).trimmed();
        if (text.startsWith('[')) {
            section = text == "[Desktop Entry]";
            continue;
        }
        const auto key = text.section('=', 0, 0).trimmed();
        if (!section || !text.contains('='))
            continue;
        if (key == "Exec") {
            // Keep the app's own options and file placeholders, but not its command.
            static const QRegularExpression command(R"(^(?:"(?:[^"\\]|\\.)*"|\S+)\s*)");
            arguments = text.section('=', 1).trimmed().remove(command);
        } else if (kept.contains(key.section('[', 0, 0))) {
            lines << text;
            named |= key == "Name";
        }
    }
    if (!named)
        lines << "Name=" + line(app["name"].toString());
    auto quoted = path;
    quoted.replace("\\", R"(\\\\)").replace('"', R"(\\")").replace("`", R"(\\`)").replace("$", R"(\\$)").replace('%', "%%");
    lines << "Exec=" + QString(fuse ? "" : "env APPIMAGE_EXTRACT_AND_RUN=1 ") + '"' + quoted + '"'
                + (arguments.isEmpty() ? QString() : ' ' + arguments)
          << "TryExec=" + path
          << "Icon=" + (icon.isEmpty() ? QString("application-x-executable") : icon)
          << "X-UmbrellaStore-Repository=" + line(app["upstream"].toString())
          << "X-UmbrellaStore-Version=" + line(app["version"].toString())
          << "X-UmbrellaStore-Asset=" + line(app["asset"].toString());
    return lines.join('\n') + '\n';
}

QString installAppImage(const QString &download, const QJsonObject &app)
{
    QFile file(download);
    if (!file.open(QIODevice::ReadOnly))
        return "Could not read the downloaded AppImage.";
    const auto header = file.read(11);
    file.close();
    if (!header.startsWith("\x7f" "ELF") || header.mid(8, 2) != "AI")
        return "The downloaded file is not a valid AppImage.";
    if (!file.setPermissions(file.permissions() | QFile::ReadUser | QFile::WriteUser | QFile::ExeUser | QFile::ExeOwner))
        return "Could not make the AppImage executable.";

    // An AppImage carries its own menu entry and icon. One without them still gets a plain launcher.
    QTemporaryDir unpacked(QFileInfo(download).absolutePath() + "/.unpack-XXXXXX");
    const auto root = unpacked.path() + "/squashfs-root";
    const auto extract = [&](const QString &pattern) {
        run("env", {"-C", unpacked.path(), QFileInfo(download).absoluteFilePath(), "--appimage-extract", pattern}, 60000);
    };
    extract("*.desktop");
    const auto entries = QDir(root).entryList({"*.desktop"}, QDir::Files);
    const auto embedded = entries.isEmpty() ? QByteArray() : contents(root + '/' + entries.constFirst());
    static const QRegularExpression iconLine(R"(^Icon=([\w.+-]+)\s*$)", QRegularExpression::MultilineOption);
    const auto iconName = iconLine.match(QString::fromUtf8(embedded)).captured(1);
    extract(".DirIcon");
    extract("usr/share/icons/*");
    QStringList icons;
    if (!iconName.isEmpty()) {
        extract(iconName + ".*");
        icons << root + '/' + iconName + ".svg" << root + '/' + iconName + ".png";
    }
    icons << root + "/.DirIcon";

    const auto id = appId(app["upstream"].toString());
    QString icon;
    const auto inside = QFileInfo(root).canonicalFilePath() + '/';
    for (const auto &candidate : std::as_const(icons)) {
        const auto source = QFileInfo(candidate).canonicalFilePath();
        if (source.isEmpty() || !source.startsWith(inside))
            continue;
        const auto image = contents(source);
        const auto type = image.startsWith("\x89PNG") ? QString("png") : image.left(4096).contains("<svg") ? QString("svg") : QString();
        const auto target = dataPath("umbrella-store/icons/") + id + '.' + type;
        if (!type.isEmpty() && save(target, image)) {
            icon = target;
            break;
        }
    }

    QString target;
    for (const auto &value : installedAppImages())
        if (value.toObject()["operationId"] == id)
            target = value.toObject()["path"].toString();
    const bool replacing = !target.isEmpty();
    if (!replacing) {
        // Never replace a file the store did not put there.
        const auto folder = QDir::homePath() + "/Applications/";
        if (!QDir().mkpath(folder))
            return "Could not create the Applications folder.";
        const auto name = app["upstream"].toString().section('/', 1);
        target = folder + name + ".AppImage";
        for (int copy = 2; QFileInfo::exists(target) || QFileInfo(target).isSymLink(); ++copy)
            target = folder + name + '-' + QString::number(copy) + ".AppImage";
    }
    // rename() swaps the file in one step, so a running copy keeps working and a failure keeps the old version.
    if (std::rename(QFile::encodeName(download).constData(), QFile::encodeName(target).constData()) != 0)
        return "Could not move the AppImage into " + QFileInfo(target).absolutePath() + '.';

    // Most AppImages need FUSE 2, which Fedora does not always include. Without it they can unpack themselves.
    QLibrary fuse("fuse", 2);
    const bool hasFuse = fuse.load() && !QStandardPaths::findExecutable("fusermount").isEmpty();
    if (!save(launcherPath(id), appImageLauncher(embedded, target, icon, app, hasFuse).toUtf8())) {
        if (!replacing)
            QFile::remove(target);
        return "Could not add the app to the application menu.";
    }
    return {};
}

QString removeAppImage(const QString &id)
{
    for (const auto &value : installedAppImages()) {
        const auto row = value.toObject();
        if (row["operationId"] != id)
            continue;
        if (!QFile::moveToTrash(row["path"].toString()))
            return "Could not move the AppImage to the trash.";
        if (!QFile::remove(row["desktopEntry"].toString()))
            return "The AppImage is in the trash, but its menu entry could not be removed.";
        const auto icon = row["iconName"].toString();
        if (icon.startsWith(dataPath("umbrella-store/icons/")))
            QFile::remove(icon);
        return {};
    }
    return "This AppImage is no longer installed.";
}

QJsonArray installedAppImages()
{
    QJsonArray rows;
    const QDir folder(dataPath("applications"));
    for (const auto &entry : folder.entryInfoList({prefix + "*.desktop"}, QDir::Files, QDir::Name)) {
        QJsonObject values;
        for (const auto &raw : contents(entry.filePath()).split('\n')) {
            const auto text = QString::fromUtf8(raw);
            values[text.section('=', 0, 0)] = text.section('=', 1);
        }
        const auto path = values["TryExec"].toString();
        const auto repository = values["X-UmbrellaStore-Repository"].toString();
        if (repository.isEmpty() || !QFileInfo(path).isFile())
            continue;
        QJsonArray categories;
        for (const auto &category : values["Categories"].toString().split(';', Qt::SkipEmptyParts))
            categories.append(category);
        rows.append(QJsonObject{{"name", values["Name"]}, {"summary", values["Comment"].toString()}, {"format", "AppImage"},
            {"operationId", entry.completeBaseName()}, {"upstream", repository}, {"remote", "GitHub"},
            {"version", values["X-UmbrellaStore-Version"]}, {"asset", values["X-UmbrellaStore-Asset"]},
            {"desktopEntry", entry.filePath()}, {"path", path}, {"iconName", values["Icon"]},
            {"categories", categories}, {"application", true}});
    }
    return rows;
}

QJsonObject appImageUpdate(const QJsonObject &installed, const QJsonArray &assets)
{
    const auto current = installed["version"].toString();
    const auto name = withoutVersion(installed["asset"].toString());
    for (const auto &value : assets) {
        const auto asset = value.toObject();
        const auto version = asset["version"].toString();
        if (version == current || number(version) < number(current))
            return {};
        if (assets.size() == 1 || withoutVersion(asset["name"].toString()) == name)
            return asset;
    }
    return {};
}
