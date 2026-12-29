#include <gio/gdesktopappinfo.h>

#include "controller.h"
#include "appimage.h"
#include "flatpak.h"
#include <KColorScheme>
#include <KSharedConfig>

#include <QStyleHints>
#include <QClipboard>
#include <QColor>
#include <QGuiApplication>
#include <QIcon>
#include <QCryptographicHash>
#include <QDBusArgument>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QStringMatcher>
#include <QTemporaryFile>
#include <atomic>
#include <QJsonDocument>
#include <QLocale>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSemaphore>
#include <QSettings>
#include <QStandardPaths>
#include <QSysInfo>
#include <QtConcurrent>

namespace {
using SearchMask = std::array<quint64, 4>;

void includeTrigrams(SearchMask &mask, QStringView text)
{
    for (qsizetype i = 2; i < text.size(); ++i) {
        const uint code = ((text[i - 2].unicode() * 113U) ^ (text[i - 1].unicode() * 67U)
                           ^ (text[i].unicode() * 29U)) & 255U;
        mask[code / 64U] |= quint64(1) << (code % 64U);
    }
}

bool containsTrigrams(const SearchMask &mask, const SearchMask &required)
{
    return (mask[0] & required[0]) == required[0] && (mask[1] & required[1]) == required[1]
        && (mask[2] & required[2]) == required[2] && (mask[3] & required[3]) == required[3];
}

// Equally trusted copies of an RPM: the updates repository has the newer build, and testing builds go last.
int repositoryRank(const QJsonObject &row)
{
    const auto repository = row["operationId"].toString().section(';', 3);
    return row["format"] != "RPM" ? 1 : repository == "updates-testing" ? 2 : repository == "updates" || repository.endsWith("-updates") ? 0 : 1;
}

QString groupId(const QJsonObject &row)
{
    const auto id = row["id"].toString();
    if (!id.isEmpty())
        return id.endsWith(".desktop") ? id.chopped(8) : id;
    const auto package = row["package"].toString();
    const auto format = row["format"].toString();
    if (format == "RPM" && !package.isEmpty()) {
        // An updates repository carries newer builds of its base repository's packages.
        auto repository = row["operationId"].toString().section(';', 3);
        if (repository == "updates" || repository == "updates-testing")
            repository = "fedora";
        else if (repository.endsWith("-updates"))
            repository.chop(8);
        else if (repository.size() == 32 && std::ranges::all_of(repository, [](QChar c) { return c.isDigit() || (c >= 'a' && c <= 'f'); }))
            repository = "fedora"; // The Fedora installer records its media as a hash.
        return "RPM:" + repository + ':' + package;
    }
    return format + ':' + (package.isEmpty() ? row["name"].toString() : package);
}

QString variantKey(const QJsonObject &row)
{
    const auto format = row["format"].toString();
    const auto id = row["operationId"].toString();
    if (format == "RPM")
        return format + ':' + id.section(';', 0, 2);
    return format + ':' + row["scope"].toString() + ':' + id;
}

QString permissionKey(const QJsonObject &row, const QByteArray &overrideStamp)
{
    const auto commit = row["commit"].toString();
    static const QRegularExpression fullCommit(R"(\A[a-f0-9]{64}\z)");
    if (!fullCommit.match(commit).hasMatch())
        return {};
    return "permissionEvidenceV3/" + variantKey(row) + ':' + row["remote"].toString() + ':' + commit
        + (row["installed"].toBool() ? ":installed:" + QString::fromLatin1(overrideStamp) : ":remote")
        + (waylandSession() ? ":wayland" : ":other");
}

QVariantMap activityItem(const QString &action, const QVariantMap &variant)
{
    return {{"action", action}, {"name", variant.value("name")}, {"format", variant.value("format")},
            {"source", variant.value("source", variant.value("remote"))}, {"version", variant.value("version")}};
}

QString verificationKey(const QJsonObject &row)
{
    const auto identity = QStringList{row["format"].toString(), row["originalSource"].toString(row["source"].toString()), row["operationId"].toString(),
        row["scope"].toString(), row["remote"].toString(), row["version"].toString(),
        row["url"].toString(), row["commit"].toString()}.join('\n');
    return "verificationFailures/" + QCryptographicHash::hash(identity.toUtf8(), QCryptographicHash::Sha256).toHex();
}

bool integrityError(const QString &error)
{
    static const QRegularExpression failed(R"(bad signature|invalid signature|invalid gpg signatures?|digest mismatch|bad digest|checksum mismatch|checksum.+does not match|signature (?:verification|validation) failed|does not match checksum)",
                                           QRegularExpression::CaseInsensitiveOption);
    return failed.match(error).hasMatch();
}

QString readFailure(const CommandResult &result, const QString &fallback)
{
    return result.error.isEmpty() ? fallback : result.error;
}

bool isHttps(const QString &value)
{
    const QUrl url(value);
    return url.scheme() == "https" && !url.host().isEmpty() && url.userInfo().isEmpty();
}

QByteArray fileHash(const QString &path)
{
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file))
        return {};
    return hash.result();
}

struct LocalPreview {
    QVariantMap fields;
    std::shared_ptr<QTemporaryDir> stage;
    QByteArray digest;
    QString error;
};

LocalPreview inspectLocal(const QString &filename)
{
    LocalPreview result;
    const QFileInfo file(filename);
    const auto suffix = file.suffix().toLower();
    if (!file.isFile() || (suffix != "rpm" && suffix != "flatpak" && suffix != "flatpakref")) {
        result.error = "Choose a regular RPM, Flatpak bundle, or Flatpak reference file.";
        return result;
    }
    result.stage = std::make_shared<QTemporaryDir>(QDir::tempPath() + "/fedora-marketplace-XXXXXX");
    const auto staged = result.stage->filePath("package." + suffix);
    if (!result.stage->isValid() || !QFile::copy(filename, staged)
        || !QFile::setPermissions(staged, QFileDevice::ReadOwner)) {
        result.error = "Could not stage the selected file.";
        return result;
    }
    result.digest = fileHash(staged);
    if (result.digest.isEmpty()) {
        result.error = "Could not read the staged file.";
        return result;
    }
    result.fields = {{"path", staged}, {"name", file.fileName()}, {"fileName", file.fileName()},
                     {"format", suffix == "rpm" ? "RPM" : "Flatpak"},
                     {"arch", "Unknown"}, {"version", "Unknown"}, {"blocked", false}};
    if (suffix != "rpm") {
        result.fields["operation"] = suffix == "flatpak" ? "bundle" : "ref";
        result.fields["verification"] = "Review the publisher and resolved Flatpak transaction before installing.";
        if (suffix == "flatpakref") {
            QSettings ref(staged, QSettings::IniFormat);
            ref.beginGroup("Flatpak Ref");
            const auto remote = ref.value("Url").toString();
            result.fields["name"] = ref.value("Title", ref.value("Name", file.fileName())).toString();
            result.fields["version"] = ref.value("Branch", "stable").toString();
            result.fields["verification"] = "Remote: " + remote + "\nThe reference provides its own signing key.";
            if (!isHttps(remote) || ref.value("GPGKey").toString().isEmpty()) {
                result.fields["verification"] = "This Flatpak reference must name an HTTPS remote and supply a signing key.";
                result.fields["blocked"] = true;
            }
        }
        return result;
    }

    QFile header(staged);
    if (!header.open(QIODevice::ReadOnly) || header.read(4) != QByteArray::fromHex("edabeedb")) {
        result.fields["verification"] = "Malformed RPM. The file does not have an RPM header.";
        result.fields["blocked"] = true;
        return result;
    }
    header.close();
    const auto info = run("rpm", {"-qp", "--nosignature", "--qf",
        "%{NAME}\t%{VERSION}-%{RELEASE}\t%{ARCH}\t%{OS}\t%{SOURCEPACKAGE}\t%{SUMMARY}", staged});
    const auto fields = QString::fromUtf8(info.output).split('\t');
    if (!info.ok() || fields.size() < 6 || fields[0].isEmpty()) {
        result.fields["verification"] = "Malformed RPM. " + info.error;
        result.fields["blocked"] = true;
        return result;
    }
    result.fields["name"] = fields[0];
    result.fields["version"] = fields[1];
    result.fields["arch"] = fields[2];
    result.fields["summary"] = fields[5];
    const auto arch = QSysInfo::currentCpuArchitecture();
    const bool compatible = fields[2] == arch || fields[2] == "noarch"
        || (arch == "x86_64" && QStringList{"i386", "i486", "i586", "i686"}.contains(fields[2]));
    const auto digests = run("rpmkeys", {"--checksig", "--verbose", "--nosignature",
        "--define", "_pkgverify_level digest", staged}, 120000);
    const auto signatures = run("rpmkeys", {"--checksig", "--verbose",
        "--define", "_pkgverify_level all", staged}, 120000);
    const QString raw = QString::fromUtf8(signatures.output) + '\n' + signatures.error;
    const auto failure = QRegularExpression(R"((?:Signature|digest)[^\n]*:\s*(?:BAD|NOT OK|FAIL|INVALID|UNTRUSTED))",
                                            QRegularExpression::CaseInsensitiveOption).match(raw);
    const auto signature = QRegularExpression(R"(Signature[^\n]*:\s*OK\b)", QRegularExpression::CaseInsensitiveOption).match(raw);
    const auto noKey = QRegularExpression(R"(NOKEY|NOTTRUSTED|public key not available|missing (?:public )?key)",
                                         QRegularExpression::CaseInsensitiveOption).match(raw);
    const bool verificationFailed = failure.hasMatch() || (digests.code > 0 && !noKey.hasMatch());
    QString verification;
    QString signatureState;
    bool blocked = false;
    if (verificationFailed || !digests.ok() || signatures.code < 0) {
        verification = "RPM digest or signature validation failed.";
        blocked = true;
    } else if (fields[4] == "1") {
        verification = "This is a source RPM. Package installation requires a binary RPM.";
        blocked = true;
    } else if (!compatible || fields[3] != "linux") {
        verification = "This RPM targets an incompatible architecture or operating system.";
        blocked = true;
    } else if (signatures.ok() && signature.hasMatch()) {
        verification = "Package signature verified against the system RPM keyring.";
        result.fields["trusted"] = true;
        signatureState = "verified";
    } else if (noKey.hasMatch()) {
        signatureState = "unknown-key";
        verification = "The package digest passed. The signing key is unknown to the system.";
    } else if (!raw.contains(QRegularExpression(R"(Signature[^\n]*\bkey\b)", QRegularExpression::CaseInsensitiveOption))) {
        signatureState = "unsigned";
        verification = "The package digest passed. This RPM is unsigned.";
    } else {
        verification = "RPM signature verification did not return a recognized result.";
        blocked = true;
    }
    result.fields["verification"] = verification + "\n\n" + raw.trimmed();
    result.fields["blocked"] = blocked;
    const QJsonObject proof{{"format", "RPM"}, {"signatureState", signatureState},
                            {"verificationFailed", verificationFailed},
                            {"concern", verification}};
    result.fields["shield"] = shield(proof).toVariantMap();
    return result;
}
}

Controller::Controller(QObject *parent, bool loadCatalog) : QAbstractListModel(parent)
{
    QSettings settings;
    m_hidden = settings.value("hiddenSources").toStringList();
    m_showOtherDesktopApps = settings.value("showOtherDesktopApps", false).toBool();
    if (loadCatalog)
        m_activity = settings.value("activity").toList();
    m_sortOrder = settings.value("catalogSortOrder", "popular").toString();
    if (m_sortOrder != "name")
        m_sortOrder = "popular";
    m_rebuild.setSingleShot(true);
    m_rebuild.setInterval(400);
    m_githubDebounce.setSingleShot(true);
    m_githubDebounce.setInterval(500);
    m_snapDebounce.setSingleShot(true);
    m_snapDebounce.setInterval(500);
    connect(&m_snapDebounce, &QTimer::timeout, this, &Controller::submitSnapSearch);
    m_githubStatusTimer.setSingleShot(true);
    connect(&m_githubStatusTimer, &QTimer::timeout, this, &Controller::notifyGithubStatus);
    connect(&m_githubDebounce, &QTimer::timeout, this, &Controller::submitGithubSearch);
    m_cacheWrites.setMaxThreadCount(1);
    m_evidenceWorkers.setMaxThreadCount(3);
    connect(&m_rebuild, &QTimer::timeout, this, &Controller::rebuild);
    m_flatpakOverrideStamp = flatpakOverrideStamp();
    connect(&m_overrideCheck, &QTimer::timeout, this, [this] {
        auto stamp = flatpakOverrideStamp();
        if (stamp == m_flatpakOverrideStamp)
            return;
        m_flatpakOverrideStamp = std::move(stamp);
        if (!m_loadingCache && !m_rebuild.isActive())
            m_rebuild.start();
    });
    m_overrideCheck.start(3000);
    connect(this, &Controller::githubStatusChanged, this, &Controller::sourceHealthChanged);
    connect(this, &Controller::snapStatusChanged, this, &Controller::sourceHealthChanged);
    if (!loadCatalog)
        return;
    loadEvidence();
    m_snapAvailable = QFileInfo::exists("/run/snapd.socket");
    m_upgrade = QFileInfo::exists("/run/ostree-booted") ? QString()
        : releaseTarget("/usr/share/metainfo/org.fedoraproject.fedora.metainfo.xml", QSysInfo::productVersion().toInt());
    auto watcher = new QFutureWatcher<Batches>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        auto cache = watcher->result();
        watcher->deleteLater();
        for (auto it = cache.begin(); it != cache.end(); ++it)
            if (!m_batches.contains(it.key()))
                m_batches.insert(it.key(), std::move(it.value()));
        if (!m_batches.contains("github:featured"))
            m_batches.insert("github:featured", featuredGithub(false));
        m_loadingCache = false;
        updateGithubSearch();
        updateSnapSearch();
        refreshFeaturedGithub();
        m_initialRefresh = !m_batches.contains("rpm:enabled") && !m_batches.contains("flatpak:enabled");
        rebuild();
        refreshInstalled();
        refresh(false);
        refreshPopularity();
        updateOfflineState();
        if (!m_batches.contains("appimage") || m_batches.value("appimage").stale)
            refreshAppImages();
    });
    const auto path = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/sources";
    watcher->setFuture(QtConcurrent::run(loadCache, path));
}

int Controller::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_visible.size();
}

QHash<int, QByteArray> Controller::roleNames() const
{
    return {{Qt::UserRole + 1, "entry"}};
}

QVariant Controller::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || role != Qt::UserRole + 1 || index.row() >= m_visible.size())
        return {};
    const auto result = m_visible.at(index.row());
    const auto &group = m_catalog.groups.at(result.group);
    const auto &row = group.variants.at(result.variant).entry;
    QStringList variants, formats{row["format"].toString()};
    for (const auto &candidate : group.variants) {
        if (!detailVariantAvailable(candidate))
            continue;
        const auto key = candidate.format == "GitHub" ? candidate.entry["upstream"].toString()
            : candidate.format == "Snap" ? "Snap:" + candidate.entry["operationId"].toString() : QString();
        if (key.isEmpty() || !variants.contains(key))
            variants.append(key);
        if (!candidate.format.isEmpty() && !formats.contains(candidate.format))
            formats.append(candidate.format);
    }
    const auto *best = bestTrustVariant(group);
    const auto &rated = best ? best->entry : row;
    auto icon = row["icon"].toString();
    if (icon.isEmpty() && (row["format"] == "GitHub" || row["format"] == "AppImage"))
        icon = m_readmeArtwork.value(row["upstream"].toString())["icon"].toString();
    QString screenshot;
    for (const auto &candidate : group.variants) {
        screenshot = candidate.entry["screenshots"].toArray().at(0).toString();
        if (!screenshot.isEmpty())
            break;
    }
    return QVariantMap{{"group", group.id}, {"screenshot", screenshot}, {"name", row["name"].toString()}, {"summary", row["summary"].toString()},
        {"icon", icon}, {"iconFallback", row["iconFallback"].toString()}, {"iconName", row["iconName"].toString()},
        {"id", row["id"].toString()}, {"package", row["package"].toString()}, {"categories", row["categories"].toArray().toVariantList()},
        {"publisherIcon", row["publisherIcon"].toString()}, {"format", row["format"].toString()},
        {"source", row["source"].toString()}, {"installed", row["installed"].toBool()}, {"stale", row["stale"].toBool()},
        {"shield", rated["shield"].toObject().toVariantMap()},
        {"shieldSource", rated["source"].toString(rated["format"].toString())},
        {"variantCount", variants.size()}, {"formats", formats}};
}

QString Controller::cacheFile(const QString &key) const
{
    const auto dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/sources";
    return dir + '/' + QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha256).toHex() + ".json";
}

Controller::Batches Controller::loadCache(const QString &directory)
{
    Batches batches;
    const auto expired = QDateTime::currentSecsSinceEpoch() - 86400;
    for (const auto &name : QDir(directory).entryList({"*.json"}, QDir::Files)) {
        QFile file(directory + '/' + name);
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const auto data = QJsonDocument::fromJson(file.readAll()).object();
        const auto key = data["key"].toString();
        if (key.startsWith("github:") && data["schema"].toInt() < 3)
            continue;
        const auto schema = data["schema"].toInt();
        const bool needsCatalogRefresh = schema < 6 && (key.startsWith("flatpak:") || key.startsWith("rpm:") || key.startsWith("snap:"));
        const auto saved = needsCatalogRefresh ? 0 : data["saved"].toInteger();
        const auto error = data["error"].toString();
        if (!key.isEmpty())
            batches.insert(key, {key, data["label"].toString(), data["rows"].toArray(), error,
                data["stale"].toBool() || saved < expired || data["lastSuccess"].toInteger(saved) < expired, saved,
                data["lastSuccess"].toInteger(error.isEmpty() ? saved : 0)});
    }
    return batches;
}

void Controller::loadEvidence()
{
    QSettings settings;
    settings.beginGroup("verificationFailures");
    for (const auto &key : settings.childKeys())
        m_integrityFailures.insert("verificationFailures/" + key, settings.value(key).toString());
    settings.endGroup();
    settings.beginGroup("github/evidence");
    for (const auto &key : settings.childKeys()) {
        for (const auto &value : QJsonDocument::fromJson(settings.value(key).toByteArray()).array()) {
            const auto evidence = value.toObject();
            m_github.insert(evidence["upstream"].toString(), evidence);
        }
    }
}

bool Controller::sourceVisible(const QString &key) const
{
    return !m_hidden.contains(key) && !(key.startsWith("github:") && m_hidden.contains("github"))
        && !(key.startsWith("snap:") && m_hidden.contains("snap:catalog"));
}

void Controller::receive(CatalogBatch batch, bool rebuildIndex)
{
    if (!batch.error.isEmpty()) {
        const auto cached = m_batches.value(batch.key).rows;
        if (!cached.isEmpty()) {
            if (batch.key.startsWith("flatpak:") && !batch.rows.isEmpty()) {
                QHash<QString, QJsonObject> metadata;
                for (const auto &value : std::as_const(batch.rows)) {
                    const auto row = value.toObject();
                    metadata.insert(row["operationId"].toString(), row);
                }
                batch.rows = {};
                for (const auto &old : cached) {
                    auto row = old.toObject();
                    const auto current = metadata.constFind(row["operationId"].toString());
                    if (current != metadata.cend()) {
                        for (const auto &field : {"signedFlathub", "homepage", "publisher", "publisherState", "signatureState",
                                                  "integrity", "unverified", "icon", "iconFallback", "iconName",
                                                  "requiredDesktops", "desktopProject", "screenshots", "screenshotFallbacks"}) {
                            if (current->contains(field))
                                row[field] = current.value()[field];
                            else if (QByteArrayView(field) != "homepage" && !QByteArrayView(field).startsWith("icon"))
                                row.remove(field);
                        }
                        // A partial listing has no current commit for its publisher or manifest evidence.
                        if (current.value()["commit"].toString().isEmpty()
                            || current.value()["commit"] != row["commit"]) {
                            row.remove("publisherState");
                            row.remove("publisher");
                            row.remove("commit");
                        }
                    } else {
                        for (const auto field : {"signedFlathub", "signatureState", "publisherState", "integrity", "publisher"})
                            row.remove(field);
                    }
                    batch.rows.append(row);
                }
            } else if (batch.key.startsWith("github:")) {
                QSet<QString> updated;
                for (const auto &value : std::as_const(batch.rows))
                    updated.insert(value.toObject()["upstream"].toString());
                for (const auto &value : cached)
                    if (!updated.contains(value.toObject()["upstream"].toString()))
                        batch.rows.append(value);
            } else if (batch.key.startsWith("flatpak:") || batch.key.startsWith("rpm:") || batch.key.startsWith("snap:")) {
                batch.rows = {};
                for (const auto &old : cached) {
                    auto row = old.toObject();
                    if (row.isEmpty()) {
                        batch.rows.append(old);
                        continue;
                    }
                    if (row["signatureState"] == "enforced")
                        row.remove("signatureState");
                    for (const auto field : {"signedFlathub", "officialFedora", "publisherState", "integrity", "publisher"})
                        row.remove(field);
                    batch.rows.append(row);
                }
            } else {
                batch.rows = cached;
            }
        }
        batch.stale = true;
    }
    if (batch.stale && batch.error.isEmpty() && batch.rows.isEmpty() && m_batches.contains(batch.key))
        batch.rows = m_batches.value(batch.key).rows;
    const bool cacheOnly = batch.stale && batch.error.isEmpty();
    if (cacheOnly && m_batches.contains(batch.key) && !m_batches.value(batch.key).stale)
        batch.stale = false;
    const auto key = batch.key;
    const auto previous = m_batches.constFind(key);
    const bool unchanged = previous != m_batches.cend() && batch.rows.size() <= 4096
        && previous->label == batch.label && previous->stale == batch.stale && previous->error == batch.error
        && previous->rows == batch.rows;
    if (unchanged && previous->saved > QDateTime::currentSecsSinceEpoch() - 1800)
        return;
    batch.saved = QDateTime::currentSecsSinceEpoch();
    batch.lastSuccess = batch.error.isEmpty() && !cacheOnly ? batch.saved : m_batches.value(key).lastSuccess;
    const auto path = cacheFile(key);
    const QJsonObject document{{"key", key}, {"label", batch.label}, {"rows", batch.rows},
        {"saved", batch.saved}, {"lastSuccess", batch.lastSuccess},
        {"error", batch.error}, {"stale", batch.stale}, {"schema", 6}};
    m_cacheWrites.start([path, document] {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly))
            return;
        const auto bytes = QJsonDocument(document).toJson(QJsonDocument::Compact);
        if (file.write(bytes) == bytes.size())
            file.commit();
    });
    m_batches.insert(key, std::move(batch));
    emit sourceHealthChanged();
    if (rebuildIndex && !unchanged && !m_rebuild.isActive())
        m_rebuild.start(m_refreshing ? 700 : 200);
}

QVariantList Controller::sources() const
{
    QVariantList result;
    for (const auto &item : sourceSettings()) {
        const auto record = item.toMap();
        if (record.value("visible").toBool())
            result << QVariantMap{{"value", record.value("key")}, {"label", record.value("label")}};
    }
    return result;
}

QVariantList Controller::sourceSettings() const
{
    QMap<QString, QVariantMap> sources;
    const auto add = [&](const QString &key, const QString &label) {
        const auto batch = m_batches.value(key == "github" ? QString("github:featured") : key);
        const auto name = sourceLabel(key, label);
        const bool localRepo = key.startsWith("rpm:") || key.startsWith("flatpak:");
        const bool loading = m_retryingSources.contains(key) || (key == "appimage" && m_appImageRefreshing)
            || (key == "github" && m_featuredGithub && !m_featuredGithub->load())
            || (key == m_snapRequestKey) || (localRepo && m_refreshing && sourceVisible(key));
        const auto retryAt = key == "github" ? githubRetryAt(false) : 0;
        const bool rateLimited = retryAt > QDateTime::currentSecsSinceEpoch();
        const bool unavailable = key == "snap:catalog" && !m_snapAvailable;
        auto error = unavailable ? tr("Snap requires a running snapd service.") : batch.error;
        if (rateLimited)
            error = tr("GitHub rate limit resets at %1.")
                .arg(QLocale().toString(QDateTime::fromSecsSinceEpoch(retryAt).time(), QLocale::ShortFormat));
        QString status = tr("Waiting to load");
        if (loading)
            status = tr("Checking…");
        else if (!error.isEmpty())
            status = batch.rows.isEmpty() ? tr("Unavailable") : tr("Cached · check failed");
        else if (batch.stale)
            status = tr("Cached");
        else if (batch.saved)
            status = tr("Ready");
        sources.insert(name.toCaseFolded() + ' ' + key,
            {{"key", key}, {"label", name}, {"visible", sourceVisible(key)}, {"status", status},
             {"error", error}, {"loading", loading}, {"cached", batch.stale || (!error.isEmpty() && !batch.rows.isEmpty())},
             {"lastSuccess", batch.lastSuccess ? QDateTime::fromSecsSinceEpoch(batch.lastSuccess) : QVariant()},
             {"canRetry", !loading && !unavailable && !rateLimited && !error.isEmpty()}});
    };
    QSet<QString> enabled;
    for (const auto &key : {"rpm:enabled", "flatpak:enabled"}) {
        for (const auto &value : m_batches.value(key).rows)
            enabled.insert(value.toString());
    }
    for (const auto &key : enabled)
        add(key, m_batches.value(key).label.isEmpty() ? key.section(':', 1) : m_batches.value(key).label);
    add("appimage", "AppImageHub");
    add("github", "GitHub");
    add("snap:catalog", "Snap Store");
    QVariantList result;
    for (auto it = sources.cbegin(); it != sources.cend(); ++it)
        result << it.value();
    return result;
}

QVariantList Controller::catalogSourceAlerts() const
{
    QVariantList alerts;
    if (m_tab == "Installed") {
        for (const QString &format : {QString("RPM"), QString("Flatpak"), QString("Snap")}) {
            if ((format == "Snap" && !m_snapAvailable) || (!m_format.isEmpty() && m_format != format))
                continue;
            const auto key = "installed:" + format;
            const auto batch = m_batches.value(key);
            const bool checking = m_syncingInstalled || m_retryingSources.contains(key);
            const auto runtimeError = format == "Flatpak" && m_showSystemPackages
                ? m_batches.value("installed:Flatpak runtimes").error : QString();
            const bool failed = !batch.error.isEmpty() || !runtimeError.isEmpty();
            if (checking || failed || batch.stale)
                alerts << QVariantMap{{"key", key}, {"label", format}, {"canRetry", failed && !checking},
                    {"status", checking ? tr("Checking installed packages…") : failed
                        ? (batch.rows.isEmpty() ? tr("Unavailable") : tr("Cached · check failed")) : tr("Cached")}};
        }
        return alerts;
    }

    for (const auto &item : sourceSettings()) {
        const auto source = item.toMap();
        const auto key = source.value("key").toString();
        const auto format = key.startsWith("rpm:") ? QString("RPM") : key.startsWith("flatpak:") ? QString("Flatpak")
            : key == "appimage" ? QString("AppImage") : key == "snap:catalog" ? QString("Snap") : QString("GitHub");
        if (!source.value("visible").toBool() || (!m_source.isEmpty() && m_source != key)
            || (!m_format.isEmpty() && m_format != format) || key == "github" || key == "snap:catalog")
            continue;
        if (source.value("loading").toBool() || source.value("cached").toBool() || !source.value("error").toString().isEmpty())
            alerts << source;
    }
    return alerts;
}

void Controller::retrySource(const QString &key)
{
    if (m_loadingCache || m_retryingSources.contains(key))
        return;
    if (key == "github:search") {
        if (githubSearchRetryable()) {
            if (m_githubKey.isEmpty())
                retrySource("github");
            else
                submitGithubSearch();
        }
        return;
    }
    if (key == "snap:search") {
        if (!snapSearchRetryable())
            return;
        m_batches[m_snapKey].saved = 0;
        submitSnapSearch();
        return;
    }
    const bool installed = key == "installed:RPM" || key == "installed:Flatpak" || key == "installed:Snap";
    const auto sources = sourceSettings();
    const bool retryable = std::any_of(sources.cbegin(), sources.cend(), [&](const auto &item) {
        const auto source = item.toMap();
        return source.value("key") == key && source.value("canRetry").toBool();
    });
    if (installed ? (m_syncingInstalled || (key == "installed:Snap" && !m_snapAvailable)) : !retryable)
        return;

    m_retryingSources.insert(key);
    emit sourceHealthChanged();
    auto watcher = new QFutureWatcher<QList<CatalogBatch>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, key] {
        m_retryingSources.remove(key);
        for (auto batch : watcher->result())
            receive(std::move(batch));
        watcher->deleteLater();
        emit sourceHealthChanged();
        notifyGithubStatus();
        emit snapStatusChanged();
    });
    watcher->setFuture(QtConcurrent::run([key, installed] {
        if (key == "github")
            return QList<CatalogBatch>{featuredGithub(true)};
        if (key == "snap:catalog")
            return QList<CatalogBatch>{searchSnap({})};
        if (key == "appimage")
            return QList<CatalogBatch>{refreshAppImage()};
        QList<CatalogBatch> batches;
        const auto publish = [&](CatalogBatch batch) { batches.append(std::move(batch)); };
        if (installed)
            refreshInstalledCatalog(publish, key);
        else
            refreshCatalogSource(key, publish);
        if (!installed && std::none_of(batches.cbegin(), batches.cend(), [&](const CatalogBatch &batch) { return batch.key == key; }))
            batches.append({key, key, {}, "The source is no longer available in the system configuration."});
        return batches;
    }));
}

void Controller::copyDiagnostics()
{
    int enabled = 0, cached = 0, failed = 0;
    for (const auto &item : sourceSettings()) {
        const auto source = item.toMap();
        if (!source.value("visible").toBool())
            continue;
        ++enabled;
        cached += source.value("cached").toBool();
        failed += !source.value("error").toString().isEmpty();
    }
    const auto report = QStringList{
        "Umbrella Store " + QCoreApplication::applicationVersion(),
        QString("System: %1 (%2)").arg(QSysInfo::prettyProductName(), QSysInfo::currentCpuArchitecture()),
        QString("Desktop: %1").arg(desktopName().isEmpty() ? tr("Unknown") : desktopName()),
        QString("Qt: %1 (%2)").arg(QString::fromLatin1(qVersion()), QGuiApplication::platformName()),
        QString("Visible sources: %1, cached: %2, unavailable or failed: %3").arg(enabled).arg(cached).arg(failed),
        QString("Snap service: %1").arg(m_snapAvailable ? "available" : "unavailable")};
    QGuiApplication::clipboard()->setText(report.join('\n'));
}

void Controller::rebuild()
{
    if (m_buildingIndex) {
        m_indexQueued = true;
        return;
    }
    m_buildingIndex = true;
    emit stateChanged();
    const QSet<QString> hidden(m_hidden.cbegin(), m_hidden.cend());
    auto watcher = new QFutureWatcher<CatalogIndex>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        auto index = watcher->result();
        watcher->deleteLater();
        auto visible = filtered(index);
        const bool sameRows = std::equal(m_visible.cbegin(), m_visible.cend(), visible.cbegin(), visible.cend(),
            [&](const Result &oldRow, const Result &newRow) {
                return m_catalog.groups.at(oldRow.group).id == index.groups.at(newRow.group).id;
            });
        if (!sameRows)
            beginResetModel();
        m_catalog = std::move(index);
        m_visible = std::move(visible);
        m_categories = m_catalog.categories;
        if (!sameRows) {
            endResetModel();
            emit resultsChanged();
        } else if (!m_visible.isEmpty()) {
            emit dataChanged(this->index(0), this->index(m_visible.size() - 1), {Qt::UserRole + 1});
        }
        if (!m_group.isEmpty())
            showDetail();
        rebuildUpdates();
        emit catalogChanged();
        m_buildingIndex = false;
        scanInstalledEvidence();
        emit stateChanged();
        if (std::exchange(m_indexQueued, false) && !m_rebuild.isActive())
            m_rebuild.start(!m_githubPartial.rows.isEmpty() ? 0 : m_refreshing ? 700 : 200);
    });
    auto batches = m_batches;
    if (!m_githubPartial.rows.isEmpty()) {
        auto batch = m_githubPartial;
        // Keep previously confirmed results visible while a stale query is refreshing.
        QSet<QString> confirmed;
        for (const auto &value : std::as_const(batch.rows))
            confirmed.insert(value.toObject()["upstream"].toString());
        for (const auto &value : m_batches.value(m_githubKey).rows)
            if (!confirmed.contains(value.toObject()["upstream"].toString()))
                batch.rows.append(value);
        batches.insert(m_githubKey, std::move(batch));
    }
    watcher->setFuture(QtConcurrent::run(buildIndex, std::move(batches), hidden, m_github, m_integrityFailures, m_githubKey, m_snapKey, m_flatpakOverrideStamp));
}

Controller::CatalogIndex Controller::buildIndex(const Batches &batches, const QSet<QString> &hidden,
                                                const QHash<QString, QJsonObject> &github,
                                                const QHash<QString, QString> &failures,
                                                const QString &githubKey, const QString &snapKey,
                                                const QByteArray &overrideStamp)
{
    const auto sourceVisible = [&hidden](const QString &key) {
        return !hidden.contains(key) && !(key.startsWith("github:") && hidden.contains("github"))
            && !(key.startsWith("snap:") && hidden.contains("snap:catalog"));
    };
    QHash<QString, QJsonObject> installed;
    for (const auto &key : {"installed:RPM", "installed:Flatpak", "installed:Flatpak runtimes", "installed:Snap", "installed:AppImage"}) {
        const auto batch = batches.value(QLatin1String(key));
        for (const auto &value : batch.rows) {
            auto row = value.toObject();
            if (row.isEmpty())
                continue;
            row["installed"] = true;
            row["stale"] = batch.stale;
            const auto origin = row["format"] == "RPM" ? row["operationId"].toString().section(';', 3)
                                                       : row["remote"].toString();
            static const QRegularExpression opaqueOrigin("^[0-9a-f]{20,}$");
            const auto sourceKey = row["format"] == "Flatpak" ? "flatpak:" + row["scope"].toString() + ':' + origin
                : row["format"] == "RPM" && !origin.isEmpty() && !opaqueOrigin.match(origin).hasMatch() ? "rpm:" + origin
                : row["format"] == "Snap" ? QString("snap:catalog") : QString();
            row["sourceKey"] = sourceKey;
            row["source"] = sourceLabel(sourceKey, origin.isEmpty() || opaqueOrigin.match(origin).hasMatch()
                ? QString("Installed locally") : origin);
            if (row["format"] == "Flatpak" && row["iconName"].toString().isEmpty())
                row["iconName"] = row["id"];
            installed.insert(variantKey(row), row);
        }
    }
    QSet<QString> enabled;
    for (const auto &category : {"rpm:enabled", "flatpak:enabled"})
        for (const auto &key : batches.value(category).rows)
            enabled.insert(key.toString());

    QHash<QString, int> popularApps;
    for (const auto &value : batches.value("flathub:popularity").rows) {
        const auto row = value.toObject();
        popularApps.insert(row["id"].toString(), row["rank"].toInt());
    }
    QHash<QString, Group> groups;
    QHash<QString, QString> byUpstream;
    QSet<QString> categories;
    QSettings settings;
    struct Pending {
        QJsonObject row;
        QString onlineQueryKey;
        Variant variant;
        bool skipped = false;
    };
    QList<Pending> pending;
    auto insert = [&](QJsonObject row, const QString &onlineQueryKey = QString()) {
        if (row["format"] == "Flatpak") {
            const auto permission = permissionKey(row, overrideStamp);
            if (!permission.isEmpty()) {
                const auto cached = QJsonDocument::fromJson(settings.value(permission).toByteArray()).object();
                for (auto it = cached.begin(); it != cached.end(); ++it)
                    row[it.key()] = it.value();
            }
        }
        pending.append({std::move(row), onlineQueryKey, {}});
    };
    // Rating and classifying a row depends on that row alone, so this part runs on every core.
    const auto prepare = [&github, &failures, &sourceVisible](Pending &item) {
        auto &row = item.row;
        const bool compatible = supportsDesktop(row, activeDesktop());
        if (!compatible && !row["installed"].toBool()) {
            item.skipped = true;
            return;
        }
        if (!compatible)
            row["desktopCompatible"] = false;
        const auto key = row["upstream"].toString();
        const auto evidence = github.value(key);
        if (!key.startsWith("flathub/") && evidence["stars"].isDouble())
            row["stars"] = evidence["stars"];
        const auto fullSummary = row["summary"].toString();
        row["summary"] = catalogSummary(fullSummary);
        if (row["description"].toString().isEmpty() && fullSummary.size() > 200)
            row["description"] = plainCatalogText(fullSummary);
        if (row["format"] == "AppImage") {
            row["icon"] = appImageArtwork(row["icon"].toString());
            QJsonArray images;
            for (const auto &image : row["screenshots"].toArray()) {
                const auto url = appImageArtwork(image.toString());
                if (!url.isEmpty())
                    images.append(url);
            }
            row["screenshots"] = images;
        }
        if ((row["format"] == "GitHub" || row["format"] == "AppImage") && row["publisherIcon"].toString().isEmpty()
            && !key.isEmpty() && key.contains('/'))
            row["publisherIcon"] = "https://github.com/" + key.section('/', 0, 0) + ".png?size=96";
        if (row["license"].toString().isEmpty() && evidence["license"].isString())
            row["license"] = evidence["license"];
        if (row["format"] != "Snap" && (row.contains("operationId") || row.contains("url"))) {
            auto error = failures.isEmpty() ? QString() : failures.value(verificationKey(row));
            if (error.isEmpty() && !failures.isEmpty() && row["format"] == "Flatpak"
                && row["commit"].toString().size() == 64) {
                auto legacy = row;
                legacy["commit"] = row["commit"].toString().left(12);
                error = failures.value(verificationKey(legacy));
            }
            if (!error.isEmpty()) {
                row["verificationFailed"] = true;
                row["verificationError"] = error;
                row["concern"] = error;
            }
        }
        const auto rating = shield(row);
        row["shield"] = rating;
        if (row["format"] == "RPM") {
            auto tags = row["categories"].toArray();
            const auto package = row["package"].toString();
            const auto add = [&](const QString &tag) {
                if (!tags.contains(tag))
                    tags.append(tag);
            };
            if (package.endsWith("-fonts") || tags.contains("Font")) {
                add("Font");
                const auto parts = package.split('-');
                if (parts.contains("mono") || parts.contains("monospace"))
                    add("MonospaceFont");
                else if (parts.contains("sans"))
                    add("SansSerifFont");
                else if (parts.contains("serif"))
                    add("SerifFont");
            } else if (package == "linux-firmware" || package.endsWith("-firmware")) {
                add("Driver");
                add("Firmware");
            }
            if (!tags.isEmpty())
                row["categories"] = tags;
        }
        auto tags = row["categories"].toArray();
        if (tags.contains("Game") && !tags.contains("Emulator")) {
            static const QRegularExpression emulator(R"(\b(?:emulators?|emulation)\b)",
                QRegularExpression::CaseInsensitiveOption);
            if (emulator.match(row["name"].toString()).hasMatch()
                || emulator.match(row["summary"].toString()).hasMatch()) {
                tags.append("Emulator");
                row["categories"] = tags;
            }
        }
        auto &variant = item.variant;
        variant.installed = row["installed"].toBool();
        variant.desktopCompatible = compatible;
        variant.desktopPreferred = prefersDesktop(row, activeDesktop());
        variant.format = row["format"].toString();
        variant.source = row["sourceKey"].toString();
        variant.level = rating["level"].toString();
        // Unknown evidence ranks above a known verification failure.
        variant.trustRank = variant.level == "Red" ? -1 : rating["score"].toInt();
        variant.onlineQueryKey = item.onlineQueryKey;
        if (variant.format == "GitHub") {
            for (const auto &asset : row["assets"].toArray())
                variant.downloadFormats.insert(asset.toObject()["format"].toString());
        }
        variant.application = row["application"].toBool()
            || (variant.format == "RPM" && row["featured"].toBool())
            || (variant.format == "Flatpak" && row["operationId"].toString().startsWith("app/"));
        variant.sourceHidden = !sourceVisible(variant.source);
        for (const auto &category : row["categories"].toArray())
            variant.categories.append(category.toString());
        variant.searchText = QStringList{row["name"].toString(), row["id"].toString(),
            row["package"].toString(), row["summary"].toString(), key}.join(' ').toCaseFolded();
        includeTrigrams(variant.searchMask, variant.searchText);
    };

    QStringList keys = enabled.values();
    keys.sort();
    keys << "appimage";
    if (snapKey.startsWith("snap:query:"))
        keys << snapKey;
    keys << "snap:catalog";
    QSet<QString> matched;
    for (const auto &key : keys) {
        if (!sourceVisible(key) || !batches.contains(key))
            continue;
        const auto &batch = batches.value(key);
        for (const auto &value : batch.rows) {
            auto row = value.toObject();
            if (row.isEmpty())
                continue;
            const auto variant = variantKey(row);
            const auto local = installed.constFind(variant);
            const bool matchingSource = local != installed.cend()
                && (row["format"] != "Flatpak" || row["remote"] == local.value()["remote"])
                && (row["format"] != "RPM" || row["operationId"] == local.value()["operationId"]);
            const bool isInstalled = matchingSource;
            if (isInstalled) {
                row["installedId"] = local.value()["operationId"];
                for (const auto *field : {"desktopEntry", "onlyShowIn", "notShowIn", "iconName"}) {
                    if (local.value()[field].isString() || local.value()[field].isArray())
                        row[field] = local.value()[field];
                }
                if (row["categories"].toArray().isEmpty() && local.value()["categories"].isArray())
                    row["categories"] = local.value()["categories"];
                if (local.value()["application"].toBool() || (row["format"] == "RPM" && local.value()["featured"].toBool()))
                    row["application"] = true;
                if (row["format"] == "Flatpak") {
                    row["commit"] = local.value()["commit"];
                    row["version"] = local.value()["version"];
                } else if (row["format"] == "Snap") {
                    for (const auto field : {"version", "signatureState", "publisherState", "accessState", "integrity", "publisher"}) {
                        if (local.value().contains(field))
                            row[field] = local.value()[field];
                        else
                            row.remove(field);
                    }
                }
                matched.insert(variant);
            }
            row["installed"] = isInstalled;
            const bool snapResult = key.startsWith("snap:query:");
            const auto sourceKey = snapResult ? QString("snap:catalog") : key;
            row["originalSource"] = batch.label;
            row["source"] = sourceLabel(sourceKey, batch.label);
            row["sourceKey"] = sourceKey;
            row["stale"] = batch.stale;
            if (!row.contains("name") || row["name"].toString().isEmpty())
                continue;
            insert(row, snapResult ? key : QString());
        }
    }
    for (auto it = installed.cbegin(); it != installed.cend(); ++it) {
        if (!matched.contains(it.key()))
            insert(it.value());
    }
    if (sourceVisible("github")) {
        for (const auto &key : {githubKey, QString("github:featured")}) {
            if (key.isEmpty())
                continue;
            const auto &batch = batches.value(key);
            for (const auto &value : batch.rows) {
                auto row = value.toObject();
                const auto repository = row["upstream"].toString();
                const auto assets = eligibleReleaseAssets(row["assets"].toArray(), repository, row["version"].toString());
                if (assets.isEmpty())
                    continue;
                row["assets"] = assets;
                row["source"] = "GitHub";
                row["sourceKey"] = "github";
                row["originalSource"] = "GitHub";
                row["arch"] = QSysInfo::currentCpuArchitecture();
                row["stale"] = batch.stale;
                insert(row, key == githubKey ? githubKey : QString());
            }
        }
    }
    QtConcurrent::blockingMap(pending, prepare);
    for (auto &item : pending) {
        if (item.skipped)
            continue;
        auto &row = item.row;
        const auto key = row["upstream"].toString();
        for (const auto &category : std::as_const(item.variant.categories))
            categories.insert(category);
        // An installed AppImage shares its project's page, so installing it does not close that page.
        const bool project = row["format"] == "GitHub" || (row["format"] == "AppImage" && row["installed"].toBool());
        auto id = project ? "GitHub:" + key : groupId(row);
        if (!key.isEmpty() && byUpstream.contains(key) && (!groups.contains(id) || row["id"].toString().isEmpty()))
            id = byUpstream.value(key);
        auto &group = groups[id];
        group.id = id;
        auto component = row["id"].toString();
        if (component.endsWith(".desktop"))
            component.chop(8);
        const int rank = popularApps.value(component);
        if (rank > 0 && (group.popularityRank == 0 || rank < group.popularityRank))
            group.popularityRank = rank;
        group.upstreamStars = std::max(group.upstreamStars, row["stars"].toInt());
        item.variant.entry = std::move(row);
        group.variants.append(std::move(item.variant));
        if (!key.isEmpty())
            byUpstream.insert(key, id);
    }

    CatalogIndex index;
    index.groups.reserve(groups.size());
    index.ids.reserve(groups.size());
    for (auto &group : groups) {
        QStringList groupCategories;
        for (const auto &variant : std::as_const(group.variants)) {
            if (!variant.categories.isEmpty()) {
                groupCategories = variant.categories;
                break;
            }
        }
        for (auto &variant : group.variants) {
            if (variant.categories.isEmpty())
                variant.categories = groupCategories;
            if (variant.format != "GitHub")
                continue;
            const auto metadata = std::find_if(group.variants.cbegin(), group.variants.cend(), [&](const Variant &other) {
                return other.desktopCompatible && other.application && other.format != "GitHub" && other.format != "AppImage"
                    && other.entry["upstream"] == variant.entry["upstream"];
            });
            if (metadata == group.variants.cend())
                continue;
            for (const auto &field : {"summary", "description", "icon", "iconFallback", "iconName", "screenshots"}) {
                const auto value = metadata->entry[field];
                if (QLatin1StringView(field) == "screenshots") {
                    if (!variant.entry["screenshots"].toArray().isEmpty() || value.toArray().isEmpty())
                        continue;
                    variant.entry["screenshotSource"] = metadata->entry["source"];
                    variant.entry["screenshotFallbacks"] = metadata->entry["screenshotFallbacks"];
                }
                if (!value.isUndefined() && !value.isNull() && (!value.isString() || !value.toString().isEmpty())
                    && (!value.isArray() || !value.toArray().isEmpty()))
                    variant.entry[field] = value;
            }
        }
        if (group.variants.size() > 1) {
            std::stable_sort(group.variants.begin(), group.variants.end(), [](const auto &a, const auto &b) {
                if (a.installed != b.installed)
                    return a.installed;
                if (a.trustRank != b.trustRank)
                    return a.trustRank > b.trustRank;
                return repositoryRank(a.entry) < repositoryRank(b.entry);
            });
        }
        const auto local = std::find_if(group.variants.cbegin(), group.variants.cend(),
                                        [](const Variant &variant) { return variant.format != "GitHub"; });
        const auto &named = local == group.variants.cend() ? group.variants.constFirst() : *local;
        group.sortName = named.entry["name"].toString().toCaseFolded();
        index.groups.append(std::move(group));
    }
    std::sort(index.groups.begin(), index.groups.end(), [](const Group &a, const Group &b) {
        return a.sortName == b.sortName ? a.id < b.id : a.sortName < b.sortName;
    });
    for (int i = 0; i < index.groups.size(); ++i) {
        const auto &group = index.groups.at(i);
        index.ids.insert(group.id, i);
        const auto start = group.variants.cbegin();
        const auto end = group.variants.cend();
        if (std::any_of(start, end, [](const Variant &row) { return row.installed; }))
            index.installed.append(i);
        if (std::any_of(start, end, [](const Variant &row) { return row.installed && row.application; }))
            index.installedApps.append(i);
    }
    index.categories = categories.values();
    index.categories.sort(Qt::CaseInsensitive);
    return index;
}

void Controller::filter(QString tab, QString query, QString category, QString source, QString format, QString level, QString installed,
                        bool showSystemPackages)
{
    m_tab = tab;
    m_query = query.trimmed();
    m_category = category;
    m_source = source;
    m_format = format;
    m_level = level;
    m_installed = installed;
    m_showSystemPackages = showSystemPackages;
    emit sourceHealthChanged();
    updateGithubSearch();
    updateSnapSearch();
    applyFilter();
}

bool Controller::activeOnlineQuery(const Variant &row) const
{
    return row.onlineQueryKey.isEmpty() || row.onlineQueryKey == m_githubKey || row.onlineQueryKey == m_snapKey;
}

bool Controller::detailVariantAvailable(const Variant &variant) const
{
    return (m_tab == "Installed" || browseDesktopAllows(variant))
        && (variant.installed || (activeOnlineQuery(variant) && sourceVisible(variant.source)));
}

const Controller::Variant *Controller::bestTrustVariant(const Group &group) const
{
    const Variant *best = nullptr;
    for (const auto &variant : group.variants) {
        if ((!best || variant.trustRank > best->trustRank) && detailVariantAvailable(variant))
            best = &variant;
    }
    return best;
}

QList<Controller::Result> Controller::filtered(const CatalogIndex &catalog, bool greenCandidates) const
{
    static const QRegularExpression whitespace("\\s+");
    const auto repository = githubRepositoryQuery(m_query);
    const auto words = (repository.isEmpty() ? m_query.toCaseFolded() : repository).split(whitespace, Qt::SkipEmptyParts);
    SearchMask required{};
    QList<QStringMatcher> matchers;
    for (const auto &word : words) {
        includeTrigrams(required, word);
        matchers.emplaceBack(word);
    }
    const bool onlyInstalled = m_tab == "Installed" || m_installed == "Installed";
    const bool onlyAvailable = m_installed == "Available";
    const bool appsOnly = m_tab == "Installed" && !m_showSystemPackages;
    const bool popular = m_sortOrder == "popular";
    QList<Result> results;
    QList<Result> ranked;
    const auto category = m_category.section('/', 0, 0).split('|', Qt::SkipEmptyParts);
    const auto subcategories = m_category.section('/', 1).split('|', Qt::SkipEmptyParts);
    const auto match = [&](int i) {
        const auto &group = catalog.groups.at(i);
        const auto &variants = group.variants;
        for (int j = 0; j < variants.size(); ++j) {
            const auto &row = variants.at(j);
            const bool activeQuery = activeOnlineQuery(row);
            if ((!browseDesktopAllows(row) && m_tab != "Installed") || (!activeQuery && !row.installed)
                || ((row.format == "GitHub" || row.format == "Snap") && m_tab != "Installed" && !sourceVisible(row.source)))
                continue;
            if ((onlyInstalled && !row.installed) || (onlyAvailable && row.installed)
                || (m_tab != "Installed" && row.sourceHidden) || (appsOnly && !row.application)
                || (!m_source.isEmpty() && row.source != m_source)
                || (!m_format.isEmpty() && row.format != m_format && !row.downloadFormats.contains(m_format))
                || (!category.isEmpty() && std::none_of(category.cbegin(), category.cend(),
                        [&](const QString &tag) { return row.categories.contains(tag); }))
                || (!subcategories.isEmpty() && std::none_of(subcategories.cbegin(), subcategories.cend(),
                        [&](const QString &tag) { return row.categories.contains(tag); })))
                continue;
            if ((row.onlineQueryKey.isEmpty() || !activeQuery) && !matchers.isEmpty() && (!containsTrigrams(row.searchMask, required)
                || !std::all_of(matchers.cbegin(), matchers.cend(), [&](const auto &word) { return word.indexIn(row.searchText) >= 0; })))
                continue;
            int chosen = j;
            if (greenCandidates) {
                const auto pending = std::find_if(variants.cbegin(), variants.cend(), [&](const Variant &variant) {
                    return variant.entry["signedFlathub"].toBool() && !variant.entry.contains("accessState")
                        && detailVariantAvailable(variant);
                });
                if (pending == variants.cend())
                    return;
                chosen = int(std::distance(variants.cbegin(), pending));
            } else if (!m_level.isEmpty()) {
                const auto *best = bestTrustVariant(group);
                if (!best || best->level != m_level)
                    return;
            }
            (popular && (group.popularityRank > 0 || group.upstreamStars > 0) ? ranked : results).append({i, chosen});
            break;
        }
    };
    if (onlyInstalled) {
        const auto &candidates = appsOnly ? catalog.installedApps : catalog.installed;
        for (const int i : candidates)
            match(i);
    } else {
        for (int i = 0; i < catalog.groups.size(); ++i)
            match(i);
    }
    if (!ranked.isEmpty()) {
        // Only apps with source data need sorting. Keep the rest in name order.
        std::stable_sort(ranked.begin(), ranked.end(), [&](const Result &a, const Result &b) {
            const auto &first = catalog.groups.at(a.group);
            const auto &second = catalog.groups.at(b.group);
            if (first.popularityRank > 0 && second.popularityRank > 0)
                return first.popularityRank < second.popularityRank;
            if (first.popularityRank > 0 || second.popularityRank > 0)
                return first.popularityRank > 0;
            return first.upstreamStars > second.upstreamStars;
        });
        ranked.append(results);
        return ranked;
    }
    return results;
}

void Controller::setSortOrder(const QString &order)
{
    if ((order != "popular" && order != "name") || order == m_sortOrder)
        return;
    m_sortOrder = order;
    QSettings().setValue("catalogSortOrder", order);
    applyFilter();
    emit sortChanged();
}

void Controller::applyFilter()
{
    auto visible = filtered(m_catalog);
    if (visible == m_visible)
        return;
    beginResetModel();
    m_visible = std::move(visible);
    endResetModel();
    emit resultsChanged();
}

namespace {
QString detailKey(const QJsonObject &entry)
{
    return QStringList{entry["format"].toString(), entry["source"].toString(), entry["scope"].toString(),
        entry["operationId"].toString(), entry["url"].toString(), entry["version"].toString()}.join('|');
}
}

int Controller::resultIndex(const QString &id) const
{
    const auto group = m_catalog.ids.value(id, -1);
    for (int i = 0; i < m_visible.size(); ++i)
        if (m_visible[i].group == group)
            return i;
    return -1;
}

void Controller::openGroup(const QString &id)
{
    m_group = id;
    showDetail();
}

void Controller::showDetail()
{
    QVariantList detail;
    const int group = m_catalog.ids.value(m_group, -1);
    if (group >= 0) {
        const auto &variants = m_catalog.groups.at(group).variants;
        QList<const Variant *> ordered;
        for (const auto &variant : variants) {
            if (detailVariantAvailable(variant))
                ordered.append(&variant);
        }
        std::stable_sort(ordered.begin(), ordered.end(), [](const Variant *first, const Variant *second) {
            if (first->trustRank != second->trustRank)
                return first->trustRank > second->trustRank;
            return repositoryRank(first->entry) < repositoryRank(second->entry);
        });
        QJsonArray screenshots;
        QJsonObject screenshotFallbacks;
        QString screenshotSource;
        QJsonValue icon, iconFallback;
        for (const auto *variant : ordered) {
            const auto &row = variant->entry;
            if (screenshots.isEmpty() && !row["screenshots"].toArray().isEmpty()) {
                screenshots = row["screenshots"].toArray();
                screenshotFallbacks = row["screenshotFallbacks"].toObject();
                screenshotSource = row["screenshotSource"].toString(row["source"].toString());
            }
            if (!icon.isString() && row["icon"].isString()) {
                icon = row["icon"];
                iconFallback = row["iconFallback"];
            }
        }
        QSet<QString> included;
        const auto append = [&](const Variant &variant) {
            auto row = variant.entry;
            const auto selectionKey = detailKey(row);
            const auto identity = variant.format == "GitHub" ? "GitHub:" + row["upstream"].toString()
                : variant.format == "Snap" ? "Snap:" + row["operationId"].toString() : selectionKey;
            if (included.contains(identity))
                return;
            included.insert(identity);
            row["selectionKey"] = selectionKey;
            if (variant.format == "GitHub" || variant.format == "AppImage") {
                const auto artwork = m_readmeArtwork.value(row["upstream"].toString());
                if (row["icon"].toString().isEmpty() && artwork.contains("icon"))
                    row["icon"] = artwork["icon"];
                if (row["screenshots"].toArray().isEmpty() && artwork.contains("screenshots")) {
                    row["screenshots"] = artwork["screenshots"];
                    row["screenshotSource"] = tr("the GitHub README");
                }
            }
            if (row["screenshots"].toArray().isEmpty() && !screenshots.isEmpty()) {
                row["screenshots"] = screenshots;
                row["screenshotFallbacks"] = screenshotFallbacks;
                row["screenshotSource"] = screenshotSource;
            }
            if (!row["screenshots"].toArray().isEmpty() && row["screenshotSource"].toString().isEmpty())
                row["screenshotSource"] = row["source"];
            if (!row["icon"].isString() && icon.isString()) {
                row["icon"] = icon;
                row["iconFallback"] = iconFallback;
            }
            detail << row.toVariantMap();
        };
        for (const auto *variant : ordered)
            append(*variant);
    }
    if (m_detail != detail) {
        m_detail = std::move(detail);
        emit detailChanged();
    }
}

void Controller::inspectPermissions(int variant)
{
    if (variant < 0 || variant >= m_detail.size())
        return;
    const auto row = QJsonObject::fromVariantMap(m_detail.at(variant).toMap());
    if (row["format"] == "GitHub" || row["format"] == "AppImage")
        inspectGithubArtwork(row);
    else
        inspectVariant(row);
}

void Controller::scanVisibleEvidence(int first, int count)
{
    if (m_level == "Green" && !m_buildingIndex) {
        const auto candidates = filtered(m_catalog, true);
        for (int i = 0; i < qMin(24, int(candidates.size())) && m_permissionRequests.size() < 12; ++i) {
            const auto &result = candidates.at(i);
            inspectVariant(m_catalog.groups.at(result.group).variants.at(result.variant).entry);
        }
    }
    if (first < 0 || count <= 0 || first >= m_visible.size())
        return;
    const auto end = first + qMin(qMin(count, 24), int(m_visible.size()) - first);
    for (int i = first; i < end && m_permissionRequests.size() < 12; ++i) {
        const auto &result = m_visible.at(i);
        const auto &variants = m_catalog.groups.at(result.group).variants;
        inspectVariant(variants.at(result.variant).entry);
        for (const auto &variant : variants) {
            if (variant.entry["signedFlathub"].toBool() && detailVariantAvailable(variant))
                inspectVariant(variant.entry);
        }
    }
}

void Controller::scanInstalledEvidence()
{
    if (m_permissionRequests.size() >= 12)
        return;
    for (const int group : m_catalog.installed) {
        for (const auto &variant : m_catalog.groups.at(group).variants) {
            if (variant.installed)
                inspectVariant(variant.entry);
            if (m_permissionRequests.size() >= 12)
                return;
        }
    }
}

void Controller::inspectVariant(const QJsonObject &row)
{
    if (m_permissionRequests.size() >= 12 || row["format"] != "Flatpak"
        || !row["operationId"].toString().startsWith("app/") || row.contains("accessState")
        || (!row["installed"].toBool() && !row["signedFlathub"].toBool() && row["signatureState"] != "enforced"))
        return;
    const auto key = permissionKey(row, m_flatpakOverrideStamp);
    QSettings settings;
    if (key.isEmpty() || settings.contains(key) || m_permissionRequests.contains(key)
        || m_permissionRetry.value(key) > QDateTime::currentSecsSinceEpoch())
        return;
    m_permissionRequests.insert(key);
    auto watcher = new QFutureWatcher<QJsonObject>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, key, installed = row["installed"].toBool(),
                                                        overrides = m_flatpakOverrideStamp] {
        const auto evidence = watcher->result();
        watcher->deleteLater();
        m_permissionRequests.remove(key);
        if (installed && overrides != flatpakOverrideStamp())
            return;
        if (evidence.isEmpty()) {
            m_permissionRetry.insert(key, QDateTime::currentSecsSinceEpoch() + 300);
            return;
        }
        QSettings().setValue(key, QJsonDocument(evidence).toJson(QJsonDocument::Compact));
        m_rebuild.start(470);
    });
    watcher->setFuture(QtConcurrent::run(&m_evidenceWorkers, flatpakPermissions, row));
}

void Controller::refreshInstalled()
{
    if (m_syncingInstalled) {
        m_resyncInstalled = true;
        return;
    }
    m_syncingInstalled = true;
    emit sourceHealthChanged();
    emit stateChanged();
    auto watcher = new QFutureWatcher<void>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        m_syncingInstalled = false;
        emit sourceHealthChanged();
        if (std::exchange(m_resyncInstalled, false))
            refreshInstalled();
        else
            emit stateChanged();
    });
    const QPointer<Controller> self(this);
    watcher->setFuture(QtConcurrent::run([self] {
        refreshInstalledCatalog([self](CatalogBatch batch) {
            if (self)
                QMetaObject::invokeMethod(self, [self, batch = std::move(batch)]() mutable {
                    if (self) self->receive(std::move(batch));
                }, Qt::QueuedConnection);
        });
    }));
}

void Controller::refresh(bool network)
{
    if (m_loadingCache || m_refreshing || !m_retryingSources.isEmpty())
        return;
    if (network) {
        const bool snapAvailable = QFileInfo::exists("/run/snapd.socket");
        if (snapAvailable != m_snapAvailable) {
            m_snapAvailable = snapAvailable;
            updateSnapSearch();
            emit snapStatusChanged();
        }
        refreshInstalled();
        refreshAppImages();
        refreshPopularity();
        refreshFeaturedGithub();
    }
    m_refreshing = true;
    emit sourceHealthChanged();
    emit stateChanged();
    auto watcher = new QFutureWatcher<void>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, network] {
        watcher->deleteLater();
        m_refreshing = false;
        emit sourceHealthChanged();
        emit stateChanged();
        if (network)
            checkUpdates(true);
        else if (std::exchange(m_initialRefresh, false))
            refresh(true);
    });
    const QPointer<Controller> self(this);
    const auto hidden = m_hidden;
    const auto freshSince = QDateTime::currentSecsSinceEpoch() - 3600;
    QHash<QString, qint64> recent;
    if (!network) {
        for (auto it = m_batches.cbegin(); it != m_batches.cend(); ++it)
            if (it->saved > freshSince && it->error.isEmpty())
                recent.insert(it.key(), it->saved);
    }
    watcher->setFuture(QtConcurrent::run([self, network, hidden, recent] {
        refreshCatalog(network, hidden, recent, [self](CatalogBatch batch) {
            if (self)
                QMetaObject::invokeMethod(self, [self, batch = std::move(batch)]() mutable {
                    if (self) self->receive(std::move(batch));
                }, Qt::QueuedConnection);
        });
    }));
}

void Controller::refreshAppImages()
{
    if (m_appImageRefreshing || !sourceVisible("appimage"))
        return;
    m_appImageRefreshing = true;
    emit sourceHealthChanged();
    auto watcher = new QFutureWatcher<CatalogBatch>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        m_appImageRefreshing = false;
        emit sourceHealthChanged();
        receive(watcher->result());
        watcher->deleteLater();
    });
    watcher->setFuture(QtConcurrent::run(refreshAppImage));
}

void Controller::refreshPopularity()
{
    if (m_popularityRefreshing || (m_batches.contains("flathub:popularity") && !m_batches.value("flathub:popularity").stale))
        return;
    m_popularityRefreshing = true;
    auto watcher = new QFutureWatcher<CatalogBatch>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        m_popularityRefreshing = false;
        receive(watcher->result());
        watcher->deleteLater();
    });
    watcher->setFuture(QtConcurrent::run(refreshFlathubPopularity));
}

bool Controller::githubAllowed() const
{
    return !m_loadingCache && sourceVisible("github") && m_tab == "Browse"
        && (m_source.isEmpty() || m_source == "github")
        && m_format != "Snap" && m_installed != "Installed"
        && (m_level.isEmpty() || m_level == "Amber" || m_level == "Gray" || m_level == "Red");
}

qint64 Controller::githubStatusRetryAt() const
{
    return githubRetryAt(!m_githubKey.isEmpty() && githubRepositoryQuery(m_query).isEmpty());
}

void Controller::notifyGithubStatus()
{
    m_githubStatusTimer.stop();
    if (githubAllowed() && !m_githubSearch) {
        const auto batch = m_batches.value(m_githubKey.isEmpty() ? QString("github:featured") : m_githubKey);
        if (batch.error.contains("rate limit", Qt::CaseInsensitive)) {
            const auto remaining = githubStatusRetryAt() - QDateTime::currentSecsSinceEpoch();
            if (remaining > 0)
                m_githubStatusTimer.start(int(qMin<qint64>(remaining + 1, 86400) * 1000));
        }
    }
    emit githubStatusChanged();
}

bool Controller::githubSearchRetryable() const
{
    const auto key = m_githubKey.isEmpty() ? QString("github:featured") : m_githubKey;
    return githubAllowed() && !m_githubSearch && !m_retryingSources.contains("github")
        && (!m_featuredGithub || m_featuredGithub->load()) && !m_batches.value(key).error.isEmpty()
        && githubStatusRetryAt() <= QDateTime::currentSecsSinceEpoch();
}

bool Controller::snapSearchRetryable() const
{
    return m_snapAvailable && !m_snapKey.isEmpty() && m_snapRequestKey.isEmpty()
        && !m_retryingSources.contains("snap:catalog") && !m_batches.value(m_snapKey).error.isEmpty();
}

QString Controller::githubStatus() const
{
    if (!githubAllowed())
        return {};
    if (m_githubSearch || m_retryingSources.contains("github") || (m_featuredGithub && !m_featuredGithub->load()))
        return tr("Checking GitHub…");
    const auto batch = m_batches.value(m_githubKey.isEmpty() ? QString("github:featured") : m_githubKey);
    if (batch.error.isEmpty())
        return batch.stale ? tr("GitHub is showing cached results.") : QString();
    if (batch.error.contains("rate limit", Qt::CaseInsensitive)) {
        const auto retry = githubStatusRetryAt();
        if (retry > QDateTime::currentSecsSinceEpoch())
            return tr("GitHub is rate limited until %1. Local results are available.")
                .arg(QLocale().toString(QDateTime::fromSecsSinceEpoch(retry).time(), QLocale::ShortFormat));
        return tr("GitHub results may be incomplete. Repeat your search to try again.");
    }
    return tr("GitHub is unavailable. Cached results may still appear.");
}

void Controller::updateGithubSearch()
{
    const auto term = githubQueryKey(m_query);
    const auto key = githubAllowed() && term.size() >= 3 && term.size() <= 150
        ? "github:query:" + term : QString();
    if (!githubAllowed() && m_featuredGithub)
        m_featuredGithub->store(true);
    if (key == m_githubKey) {
        if (key.isEmpty())
            refreshFeaturedGithub();
        notifyGithubStatus();
        return;
    }
    if (m_githubSearch)
        m_githubSearch->store(true);
    m_githubSearch.reset();
    m_githubPartial = {};
    m_githubDebounce.stop();
    m_githubKey = key;
    if (key.isEmpty()) {
        refreshFeaturedGithub();
    } else {
        if (m_featuredGithub)
            m_featuredGithub->store(true);
        m_githubDebounce.start();
        if (m_batches.contains(key))
            rebuild();
    }
    notifyGithubStatus();
}

void Controller::submitGithubSearch()
{
    m_githubDebounce.stop();
    if (!githubAllowed() || m_githubKey.isEmpty() || m_githubSearch)
        return;
    const auto key = m_githubKey;
    const auto cached = m_batches.value(key);
    if (cached.error.isEmpty() && cached.saved > QDateTime::currentSecsSinceEpoch() - 3600) {
        refreshFeaturedGithub();
        return;
    }
    const auto canceled = m_githubSearch = std::make_shared<std::atomic_bool>(false);
    notifyGithubStatus();
    auto watcher = new QFutureWatcher<CatalogBatch>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, key, canceled] {
        auto batch = watcher->result();
        watcher->deleteLater();
        if (canceled->load() || m_githubKey != key)
            return;
        const bool unchanged = !m_githubPartial.rows.isEmpty() && m_githubPartial.rows == batch.rows
            && m_batches.value(key).rows.isEmpty() && batch.error.isEmpty();
        m_githubSearch.reset();
        m_githubPartial = {};
        receive(std::move(batch), !unchanged);
        refreshFeaturedGithub();
        notifyGithubStatus();
    });
    const QPointer<Controller> self(this);
    const auto publish = [self, canceled](CatalogBatch batch) {
        if (self)
            QMetaObject::invokeMethod(self, [self, canceled, batch = std::move(batch)]() mutable {
                if (!self || canceled->load() || self->m_githubSearch != canceled)
                    return;
                const bool first = self->m_githubPartial.rows.isEmpty();
                self->m_githubPartial = std::move(batch);
                if (first)
                    self->rebuild();
                else if (!self->m_rebuild.isActive())
                    self->m_rebuild.start(80);
            }, Qt::QueuedConnection);
    };
    const auto query = m_query;
    watcher->setFuture(QtConcurrent::run([query, canceled, publish] { return searchGithub(query, canceled.get(), publish); }));
}

void Controller::refreshFeaturedGithub()
{
    const auto batch = m_batches.value("github:featured");
    if (!githubAllowed() || m_githubSearch || m_githubDebounce.isActive()
        || (m_featuredGithub && !m_featuredGithub->load())
        || (batch.saved > QDateTime::currentSecsSinceEpoch() - (batch.error.isEmpty() ? 86400 : 300)))
        return;
    const auto canceled = m_featuredGithub = std::make_shared<std::atomic_bool>(false);
    auto watcher = new QFutureWatcher<CatalogBatch>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, canceled] {
        auto batch = watcher->result();
        watcher->deleteLater();
        if (m_featuredGithub != canceled)
            return;
        m_featuredGithub.reset();
        if (!canceled->load())
            receive(std::move(batch));
        notifyGithubStatus();
    });
    watcher->setFuture(QtConcurrent::run([canceled] { return featuredGithub(true, canceled.get()); }));
    emit githubStatusChanged();
}

void Controller::inspectGithubArtwork(const QJsonObject &row)
{
    const auto repository = row["upstream"].toString();
    if (!sourceVisible(row["format"] == "AppImage" ? QString("appimage") : QString("github"))
        || repository.isEmpty() || m_readmeArtwork.contains(repository)
        || (m_readmeRequest && !m_readmeRequest->load() && repository == m_artworkRepository)
        || ((!row["icon"].toString().isEmpty() || !row["iconName"].toString().isEmpty())
            && !row["screenshots"].toArray().isEmpty()))
        return;
    if (m_readmeRequest)
        m_readmeRequest->store(true);
    const auto canceled = m_readmeRequest = std::make_shared<std::atomic_bool>(false);
    m_artworkRepository = repository;
    auto watcher = new QFutureWatcher<QJsonObject>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, repository, canceled] {
        const auto artwork = watcher->result();
        watcher->deleteLater();
        if (m_readmeRequest != canceled)
            return;
        m_readmeRequest.reset();
        if (!canceled->load()) {
            m_readmeArtwork.insert(repository, artwork);
            if (artwork.contains("icon")) {
                for (qsizetype i = 0; i < m_visible.size(); ++i) {
                    const auto &result = m_visible.at(i);
                    const auto &variant = m_catalog.groups.at(result.group).variants.at(result.variant);
                    if ((variant.format == "GitHub" || variant.format == "AppImage") && variant.entry["upstream"] == repository)
                        emit dataChanged(index(i), index(i), {Qt::UserRole + 1});
                }
            }
            showDetail();
        }
    });
    watcher->setFuture(QtConcurrent::run([repository, canceled] { return githubArtwork(repository, canceled.get()); }));
}

QString Controller::snapStatus() const
{
    if (!m_snapAvailable && (m_format == "Snap" || m_source == "snap:catalog"))
        return tr("Snap Store is unavailable because snapd is inactive.");
    if (m_snapKey.isEmpty())
        return {};
    if (m_snapKey == m_snapRequestKey || m_retryingSources.contains("snap:catalog"))
        return tr("Checking Snap Store…");
    const auto batch = m_batches.value(m_snapKey);
    if (!batch.error.isEmpty())
        return batch.rows.isEmpty() ? tr("Snap Store is unavailable.")
            : tr("Snap Store is unavailable. Cached results are available.");
    return batch.stale ? tr("Snap Store is showing cached results.") : QString();
}

void Controller::updateSnapSearch()
{
    const bool allowed = !m_loadingCache && m_snapAvailable && snapVisible() && m_tab == "Browse"
        && (m_source.isEmpty() || m_source == "snap:catalog") && (m_format.isEmpty() || m_format == "Snap")
        && m_installed != "Installed";
    const auto term = m_query.simplified().toCaseFolded();
    const auto key = !allowed || term.size() > 150 ? QString()
        : term.isEmpty() ? QString("snap:catalog") : "snap:query:" + term;
    if (key == m_snapKey)
        return;
    m_snapKey = key;
    m_snapDebounce.stop();
    if (key == "snap:catalog") {
        submitSnapSearch();
    } else if (!key.isEmpty()) {
        if (m_batches.contains(key))
            rebuild();
        m_snapDebounce.start();
    }
    emit snapStatusChanged();
}

void Controller::submitSnapSearch()
{
    m_snapDebounce.stop();
    if (m_snapKey.isEmpty() || !m_snapRequestKey.isEmpty())
        return;
    const auto key = m_snapKey;
    const auto cached = m_batches.value(key);
    if (cached.saved > QDateTime::currentSecsSinceEpoch() - (cached.error.isEmpty() ? 3600 : 30))
        return;
    m_snapRequestKey = key;
    emit snapStatusChanged();
    auto watcher = new QFutureWatcher<CatalogBatch>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, key] {
        auto batch = watcher->result();
        watcher->deleteLater();
        m_snapRequestKey.clear();
        if (key == m_snapKey || (key == "snap:catalog" && snapVisible()))
            receive(std::move(batch));
        if (key != m_snapKey && !m_snapDebounce.isActive())
            submitSnapSearch();
        emit snapStatusChanged();
    });
    watcher->setFuture(QtConcurrent::run(searchSnap, key == "snap:catalog" ? QString() : key.sliced(11)));
}

void Controller::setSourceVisible(const QString &key, bool visible)
{
    if (visible)
        m_hidden.removeAll(key);
    else if (!m_hidden.contains(key))
        m_hidden << key;
    QSettings().setValue("hiddenSources", m_hidden);
    emit sourceHealthChanged();
    if (key == "snap:catalog") {
        updateSnapSearch();
        applyFilter();
    }
    if (key == "github") {
        updateGithubSearch();
        if (visible)
            refreshFeaturedGithub();
        else {
            if (m_featuredGithub)
                m_featuredGithub->store(true);
            if (m_readmeRequest)
                m_readmeRequest->store(true);
        }
        applyFilter();
        notifyGithubStatus();
    }
    if (visible && !m_batches.contains(key)) {
        if (key == "appimage")
            refreshAppImages();
        else if (key.startsWith("rpm:") || key.startsWith("flatpak:"))
            refresh(false);
    }
    m_rebuild.start(150);
}

QString Controller::theme() const
{
    return QSettings().value("theme", "System").toString();
}

void Controller::applyColors()
{
    const auto chosen = theme();
    const bool light = chosen == "Light"
        || (chosen == "System" && QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Light);
    const QString scheme = QStringLiteral(":/schemes/assets/Umbrella%1.colors").arg(light ? "Light" : "Dark");
    // KDE's style, icons and dialogs all read this property, so every control gets the store's colors.
    qApp->setProperty("KDE_COLOR_SCHEME_PATH", scheme);
    QGuiApplication::setPalette(KColorScheme::createApplicationPalette(KSharedConfig::openConfig(scheme)));
}

void Controller::setTheme(const QString &value)
{
    if (!QStringList{"System", "Light", "Dark"}.contains(value))
        return;
    QSettings().setValue("theme", value);
    applyColors();
    emit themeChanged();
}

QString Controller::status() const
{
    if (!m_updateAllTotal)
        return m_status;
    const int current = qMax(1, m_updateAllTotal - int(m_updateQueue.size()));
    return tr("Update %1 of %2 · %3").arg(current).arg(m_updateAllTotal).arg(m_status);
}

void Controller::setState(QString status, bool busy, int progress)
{
    m_status = std::move(status);
    m_busy = busy;
    m_progress = progress;
    emit stateChanged();
}

void Controller::ask(const QString &title, const QString &details, const QString &action, std::function<void()> accepted,
                     std::function<void()> rejected)
{
    m_accept = std::move(accepted);
    m_reject = std::move(rejected);
    emit confirmation(title, details, action);
}

void Controller::confirm(bool accepted)
{
    auto callback = accepted ? std::move(m_accept) : std::move(m_reject);
    m_accept = {};
    m_reject = {};
    if (callback)
        callback();
}

void Controller::pk(const QString &method, const QVariantList &arguments, Complete complete, bool track)
{
    auto transaction = new PackageTransaction(this);
    auto packages = std::make_shared<QJsonArray>();
    connect(transaction, &PackageTransaction::package, this, [packages](uint info, const QString &id, const QString &summary) {
        packages->append(QJsonObject{{"info", int(info)}, {"operationId", id}, {"summary", summary}});
    });
    if (track) {
        m_transaction = transaction;
        connect(transaction, &PackageTransaction::progress, this, [this](int value) { m_progress = value; emit stateChanged(); });
        connect(transaction, &PackageTransaction::authorizationRequested, this, [this] {
            setState(tr("Waiting for your desktop’s authentication prompt…"), true);
        });
    }
    connect(transaction, &PackageTransaction::completed, this, [this, track, complete = std::move(complete), packages]
            (bool success, const QString &error) {
        if (track) m_transaction.clear();
        complete(success, error, *packages);
    });
    transaction->start(method, arguments);
}

void Controller::saveActivity()
{
    QSettings().setValue("activity", m_activity);
    emit activityChanged();
}

void Controller::recordActivity(const QVariantMap &item, const QString &outcome, const QString &details)
{
    auto entry = item;
    entry["outcome"] = outcome;
    if (outcome == "scheduled")
        entry["offline"] = true;
    entry["details"] = details.trimmed().left(1000);
    entry["time"] = QDateTime::currentDateTime();
    m_activity.prepend(entry);
    while (m_activity.size() > 300)
        m_activity.removeLast();
    saveActivity();
}

void Controller::finishOfflineActivity(const QString &outcome, const QString &details, qint64 timestamp)
{
    for (auto &value : m_activity) {
        auto entry = value.toMap();
        if (!entry.value("offline").toBool())
            continue;
        if (entry.value("outcome") != "scheduled")
            return;
        if (timestamp && timestamp < entry.value("time").toDateTime().toSecsSinceEpoch())
            return;
        entry["outcome"] = outcome;
        entry["details"] = details.trimmed().left(1000);
        value = entry;
        saveActivity();
        return;
    }
}

void Controller::rpmOperation(const QString &title, const QString &action, const QString &method, qulonglong flags,
                              const QVariantList &arguments, std::function<void()> success, const QVariantMap &activity)
{
    if (QFileInfo::exists("/run/ostree-booted")) {
        setState("RPM transactions require Fedora with a conventional RPM installation.", false);
        return;
    }
    setState("Preparing " + title + "…", true);
    pk(method, QVariantList{flags | PackageKit::Simulate} + arguments,
       [this, title, action, method, flags, arguments, success = std::move(success), activity]
       (bool ok, const QString &error, const QJsonArray &items) {
        if (!ok) {
            const auto message = error.isEmpty() ? QString("PackageKit could not prepare the transaction.") : error;
            recordActivity(activity, "failed", message);
            setState(message, false);
            return;
        }
        QStringList packages;
        for (const auto &item : items) {
            const auto id = item.toObject()["operationId"].toString();
            if (!id.isEmpty())
                packages << QString("%1 · %2 · %3").arg(id.section(';', 0, 0), id.section(';', 1, 1), id.section(';', 2, 2));
        }
        packages.removeDuplicates();
        QString preview;
        if (flags & PackageKit::OnlyDownload)
            preview = tr("Packages will be downloaded now. You can schedule installation for a restart once the download finishes.");
        if (!packages.isEmpty()) {
            if (!preview.isEmpty())
                preview += "\n\n";
            preview += packages.join('\n');
        }
        ask(title, preview, action, [this, title, method, flags, arguments, success, activity] {
            setState(title + "…", true);
            pk(method, QVariantList{flags} + arguments, [this, success, activity](bool ok, const QString &error, const QJsonArray &) {
                if (ok) {
                    if (activity.value("action") == "remove")
                        recordActivity(activity, "completed");
                    success();
                } else {
                    const auto message = error.isEmpty() ? QString("PackageKit transaction failed.") : error;
                    recordActivity(activity, "failed", message);
                    setState(message, false);
                }
            }, true);
        }, [this, activity] {
            recordActivity(activity, "canceled");
            setState("Transaction canceled.", false);
        });
    }, true);
}

void Controller::installRpm(const QString &name, const QString &method, qulonglong flags, const QStringList &targets,
                            const QJsonObject &variant, std::shared_ptr<QTemporaryDir> stage)
{
    auto activity = activityItem("install", variant.toVariantMap());
    activity["name"] = name;
    activity["format"] = "RPM";
    if (QFileInfo::exists("/run/ostree-booted")) {
        setState(tr("RPM transactions require Fedora with a conventional RPM installation."), false);
        if (stage)
            emit localChanged();
        return;
    }
    const auto start = [this, name, method, flags, targets, variant, stage, activity] {
        setState(tr("Installing %1…").arg(name), true);
        pk(method, {flags, targets}, [this, name, variant, stage, activity](bool ok, const QString &error, const QJsonArray &) {
            if (!ok) {
                const auto message = error.isEmpty() ? tr("PackageKit could not install %1.").arg(name) : error;
                recordActivity(activity, "failed", message);
                setState(message, false);
                if (!stage && !variant.isEmpty() && integrityError(error))
                    flagIntegrity(variant, error);
                if (stage)
                    emit localChanged();
                return;
            }
            recordActivity(activity, "completed");
            setState(tr("Installed %1.").arg(name), false);
            if (stage)
                discardLocal();
            refreshInstalled();
        }, true);
    };
    if (method == "InstallFiles") {
        start();
        return;
    }
    // Fedora can pre-authorize trusted PackageKit requests for wheel users.
    // Require a fresh app-specific authorization without altering PackageKit policy.
    setState(tr("Waiting for authorization to install %1…").arg(name), true);
    PackageKit::authorizeRepositoryInstall(this, [this, start, activity](bool authorized, const QString &error) {
        if (authorized)
            start();
        else {
            const auto message = error.isEmpty() ? tr("RPM installation was not authorized.") : error;
            recordActivity(activity, "failed", message);
            setState(message, false);
        }
    });
}

void Controller::act(const QString &action, const QVariantMap &variant)
{
    if (m_busy)
        return;
    const auto activity = activityItem(action, variant);
    if (action != "remove" && (variant.value("verificationFailed").toBool()
        || (!m_integrityFailures.isEmpty() && m_integrityFailures.contains(verificationKey(QJsonObject::fromVariantMap(variant)))))) {
        const auto message = tr("Verification failed. Installation blocked.");
        recordActivity(activity, "failed", message);
        setState(message, false);
        return;
    }
    const auto format = variant.value("format").toString();
    const auto name = variant.value("name").toString();
    const auto operation = variant.value("operationId").toString();
    if (format == "RPM" && !operation.isEmpty()) {
        if (action == "install" && variant.value("unverified").toBool()) {
            const auto message = tr("Enable package signature verification for this repository before installing.");
            recordActivity(activity, "failed", message);
            setState(message, false);
            return;
        }
        if (action == "remove") {
            const auto done = [this, name] {
                setState("Removed " + name + ".", false);
                refreshInstalled();
            };
            const auto target = variant.value("installedId", operation).toString();
            setState("Finding the installed package…", true);
            pk("Resolve", {PackageKit::Installed, QStringList{target.section(';', 0, 0)}},
               [this, name, target, done, activity](bool ok, const QString &error, const QJsonArray &resolved) {
                const auto id = ok ? installedRpmId(target, resolved) : QString();
                if (id.isEmpty()) {
                    const auto message = ok ? QString("This version is no longer installed.") : error;
                    recordActivity(activity, "failed", message);
                    setState(message, false);
                    refreshInstalled();
                    return;
                }
                rpmOperation(tr("Remove %1").arg(name), tr("Remove"), "RemovePackages", 0, {QStringList{id}, true, false}, done, activity);
            }, true);
        } else {
            installRpm(name, "InstallPackages", PackageKit::OnlyTrusted, {operation},
                       QJsonObject::fromVariantMap(variant));
        }
    } else if (format == "Flatpak" && !operation.isEmpty()) {
        flatpakOperation(action, variant);
    } else if (format == "Snap" && !operation.isEmpty()) {
        static const QRegularExpression snapName("^[a-z0-9](?:[a-z0-9-]*[a-z0-9])?$");
        if (!snapName.match(operation).hasMatch())
            return;
        const auto title = action == "remove" ? tr("Remove %1").arg(name)
            : action == "update" ? tr("Update %1").arg(name) : tr("Install %1").arg(name);
        const auto verb = action == "remove" ? tr("Remove") : action == "update" ? tr("Update") : tr("Install");
        ask(title, "Snap Store · " + operation, verb, [this, action, operation, title, activity] {
            runSnapOperation(title, action == "update" ? "refresh" : action, operation, activity);
        }, [this, activity] { recordActivity(activity, "canceled"); });
    } else if (format == "AppImage" && !operation.isEmpty()) {
        const auto canceled = [this, activity] { recordActivity(activity, "canceled"); };
        if (action == "update") {
            ask(tr("Update %1").arg(name), tr("Download %1 from GitHub and replace the installed version.").arg(variant.value("version").toString()),
                tr("Update"), [this, variant] { fetchPublisherFiles(QJsonObject::fromVariantMap(variant), {}, true); }, canceled);
        } else if (action == "remove") {
            ask(tr("Remove %1").arg(name), tr("The AppImage moves to the trash and its menu entry is removed. The app’s own settings are kept."),
                tr("Remove"), [this, operation, name, activity] {
                    const auto error = removeAppImage(operation);
                    recordActivity(activity, error.isEmpty() ? "completed" : "failed", error);
                    setState(error.isEmpty() ? tr("Removed %1.").arg(name) : error, false);
                    refreshInstalled();
                    checkUpdates();
                }, canceled);
        }
    } else if (format == "Firmware" && !operation.isEmpty()) {
        const auto instructions = tr("Keep the device connected during the update.");
        const auto summary = plainCatalogText(variant.value("summary").toString());
        ask(tr("Update %1").arg(name), summary.isEmpty() ? instructions : summary + "\n\n" + instructions,
            tr("Update"), [this, operation, name, activity] {
                processOperation("Update " + name, "fwupdmgr", {"--assume-yes", "--no-reboot-check", "update", operation}, activity);
            }, [this, activity] { recordActivity(activity, "canceled"); });
    }
}

void Controller::flatpakOperation(const QString &action, const QVariantMap &variant, const QString &file, const UpdateDone &done)
{
    auto activity = activityItem(file.isEmpty() ? action : QString("install"), variant);
    activity["format"] = "Flatpak";
    auto stage = file.isEmpty() ? nullptr : m_stage;
    if (stage && fileHash(file) != m_digest) {
        const auto message = tr("The staged Flatpak changed after preview.");
        recordActivity(activity, "failed", message);
        setState(message, false);
        return;
    }
    auto scope = variant.value("scope", "user").toString();
    if (scope.isEmpty()) scope = "system";
    const auto remote = variant.value("remote").toString();
    const auto ref = variant.value("operationId").toString();
    setState("Resolving Flatpak transaction…", true);
    auto watcher = new QFutureWatcher<FlatpakResult>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, stage, variant, action, activity, done] {
        const auto result = watcher->result();
        watcher->deleteLater();
        recordActivity(activity, result.success ? "completed" : result.canceled ? "canceled" : "failed",
                       result.success ? QString() : result.message);
        if (done) {
            done(result.success);
            return;
        }
        setState(result.success ? (action == "remove" ? "Flatpak removed." : "Flatpak transaction completed.") : result.message, false);
        if (stage) {
            if (result.success) discardLocal();
            else emit localChanged();
        }
        if (!result.success && action == "install" && integrityError(result.message))
            flagIntegrity(QJsonObject::fromVariantMap(variant), result.message);
        if (result.success) { refreshInstalled(); checkUpdates(); }
    });
    const QPointer<Controller> self(this);
    watcher->setFuture(QtConcurrent::run([self, action, scope, remote, ref, file, stage, batch = bool(done)] {
        auto confirm = [self, action, scope, batch](const QString &preview) {
            if (batch)
                return bool(self);
            auto response = std::make_shared<QSemaphore>();
            auto accepted = std::make_shared<std::atomic_bool>(false);
            if (!self)
                return false;
            QMetaObject::invokeMethod(self, [self, action, scope, preview, response, accepted] {
                if (self) {
                    const auto title = action == "remove" ? tr("Remove Flatpak")
                        : action == "update" ? tr("Update Flatpak") : tr("Install Flatpak");
                    const auto verb = action == "remove" ? tr("Remove") : action == "update" ? tr("Update") : tr("Install");
                    const auto target = scope == "user" ? tr("This user") : tr("System-wide");
                    self->ask(title, tr("Installation scope: %1").arg(target) + "\n\n" + preview, verb,
                              [response, accepted] { accepted->store(true); response->release(); },
                              [response] { response->release(); });
                }
            });
            while (self && !response->tryAcquire(1, 250)) {}
            return accepted->load();
        };
        auto progress = [self](int value, const QString &message) {
            if (self)
                QMetaObject::invokeMethod(self, [self, value, message] {
                    if (self) self->setState(message, true, value);
                });
        };
        return flatpakTransaction(action, scope, remote, ref.isEmpty() ? QStringList{} : QStringList{ref},
                                  file, confirm, progress);
    }));
}

void Controller::runSnapOperation(const QString &title, const QString &action, const QString &name, const QVariantMap &activity, const UpdateDone &done)
{
    setState(title + "…", true);
    auto watcher = new QFutureWatcher<SnapOperationResult>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, title, activity, done] {
        const auto result = watcher->result();
        watcher->deleteLater();
        recordActivity(activity, result.success ? "completed" : result.canceled ? "canceled" : "failed", result.message);
        if (done) {
            done(result.success);
            return;
        }
        setState(result.success ? tr("%1 completed.").arg(title) : result.message, false);
        if (result.success) {
            refreshInstalled();
            checkUpdates();
        }
    });
    const QPointer<Controller> self(this);
    watcher->setFuture(QtConcurrent::run([self, title, action, name] {
        return snapOperation(action, name, [self, title](int value, bool authorizing) {
            if (!self)
                return;
            QMetaObject::invokeMethod(self, [self, title, value, authorizing] {
                if (self)
                    self->setState(authorizing ? tr("Waiting for your desktop’s authentication prompt…") : title + "…", true, value);
            });
        });
    }));
}

void Controller::processOperation(const QString &title, const QString &command, const QStringList &arguments, const QVariantMap &activity, const UpdateDone &done)
{
    setState(title + "…", true);
    auto process = new QProcess(this);
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("LC_ALL", "C");
    process->setProcessEnvironment(env);
    process->setProcessChannelMode(QProcess::MergedChannels);
    auto output = std::make_shared<QByteArray>();
    connect(process, &QProcess::readyRead, this, [this, process, output] {
        output->append(process->readAll());
        static const QRegularExpression percentage(R"((\d{1,3})%)");
        const auto progress = percentage.match(QString::fromUtf8(output->right(512)));
        if (progress.hasMatch())
            setState(m_status, true, qBound(0, progress.captured(1).toInt(), 100));
    });
    connect(process, &QProcess::errorOccurred, this, [this, process, activity, done](QProcess::ProcessError failure) {
        if (failure == QProcess::FailedToStart) {
            recordActivity(activity, "failed", process->errorString());
            if (done) done(false);
            else setState(process->errorString(), false);
            process->deleteLater();
        }
    });
    connect(process, &QProcess::finished, this, [this, process, output, title, activity, command, done]
            (int code, QProcess::ExitStatus status) {
        output->append(process->readAll());
        const bool ok = code == 0 && status == QProcess::NormalExit;
        auto error = ok ? QString() : QString::fromUtf8(output->right(6000)).trimmed();
        if (!ok && error.isEmpty())
            error = tr("%1 exited with code %2.").arg(command).arg(code);
        recordActivity(activity, ok ? "completed" : "failed", error);
        process->deleteLater();
        if (ok && command == "fwupdmgr") {
            m_firmwareRestart = m_firmwareRestart || QString::fromUtf8(*output).contains("reboot", Qt::CaseInsensitive)
                || QString::fromUtf8(*output).contains("restart", Qt::CaseInsensitive);
            m_restart = m_offlineTriggered || m_firmwareRestart;
            emit updatesChanged();
        }
        if (done) {
            done(ok);
            return;
        }
        setState(ok ? tr("%1 completed.").arg(title) : error, false);
        if (ok) {
            refreshInstalled();
            checkUpdates();
        }
    });
    process->start(command, arguments);
}

void Controller::updateAll()
{
    if (m_busy || m_downloading || checkingUpdates() || m_accept)
        return;

    QList<QVariantMap> queue;
    QStringList rpmIds;
    QSet<QStringList> seen;
    bool firmware = false;
    for (const auto &value : m_updates) {
        const auto job = value.toMap();
        const auto format = job.value("format").toString();
        const auto id = job.value("operationId").toString();
        const auto scope = job.value("scope").toString();
        if (id.isEmpty() || seen.contains({format, scope, id}))
            continue;
        seen.insert({format, scope, id});
        if (format == "RPM") {
            if (!m_offlineTriggered)
                rpmIds << id;
        } else {
            firmware |= format == "Firmware";
            queue.append(job);
        }
    }
    if (!rpmIds.isEmpty()) {
        queue.append({{"format", "RPM"}, {"name", tr("Fedora RPM updates")}, {"ids", rpmIds}});
    }
    if (queue.isEmpty())
        return;

    QString details = tr("Install the available updates one at a time. If an update fails, the remaining updates will continue.");
    if (!rpmIds.isEmpty())
        details += "\n\n" + tr("RPM updates are downloaded and scheduled for the next restart.");
    if (firmware)
        details += "\n\n" + tr("Keep devices connected during firmware updates. A restart may be required.");
    ask(tr("Update all software"), details, tr("Update All"), [this, queue] {
        if (m_busy || m_downloading || checkingUpdates())
            return;
        m_updateQueue = queue;
        m_updateAllTotal = int(queue.size());
        m_updateAllFailures.clear();
        advanceUpdateAll();
    });
}

void Controller::advanceUpdateAll()
{
    if (m_updateQueue.isEmpty()) {
        m_updateAllTotal = 0;
        QString summary = m_updateAllFailures.isEmpty()
            ? tr("Update All finished.")
            : tr("Update All finished. Couldn’t update: %1. See Activity for details.").arg(m_updateAllFailures.join(", "));
        if (m_restart)
            summary += " " + tr("Restart required to finish.");
        setState(summary, false);
        refreshInstalled();
        checkUpdates();
        return;
    }

    const auto job = m_updateQueue.takeFirst();
    const auto format = job.value("format").toString();
    const auto name = job.value("name").toString();
    const auto operation = job.value("operationId").toString();
    const auto activity = activityItem("update", job);
    const auto title = tr("Updating %1").arg(name);
    setState(title + "…", true);
    const auto done = [this, name](bool ok) {
        if (!ok)
            m_updateAllFailures << name;
        QTimer::singleShot(0, this, &Controller::advanceUpdateAll);
    };
    if (job.value("verificationFailed").toBool()
        || m_integrityFailures.contains(verificationKey(QJsonObject::fromVariantMap(job)))) {
        recordActivity(activity, "failed", tr("Verification failed."));
        done(false);
    } else if (format == "RPM") {
        updateAllRpm(job, done);
    } else if (format == "Flatpak") {
        flatpakOperation("update", job, {}, done);
    } else if (format == "Snap" && QRegularExpression("^[a-z0-9](?:[a-z0-9-]*[a-z0-9])?$").match(operation).hasMatch()) {
        runSnapOperation(title, "refresh", operation, activity, done);
    } else if (format == "AppImage") {
        fetchPublisherFiles(QJsonObject::fromVariantMap(job), {}, true, done);
    } else if (format == "Firmware") {
        processOperation(title, "fwupdmgr", {"--assume-yes", "--no-reboot-check", "update", operation}, activity, done);
    } else {
        recordActivity(activity, "failed", tr("No update method is available for this item."));
        done(false);
    }
}

void Controller::updateAllRpm(const QVariantMap &job, const UpdateDone &done)
{
    const auto activity = activityItem("update", job);
    if (m_offlineTriggered) {
        done(true);
        return;
    }
    if (m_preparedUpgrade) {
        recordActivity(activity, "failed", tr("A Fedora release upgrade is already downloaded. Resolve it in Updates before scheduling RPM updates."));
        done(false);
        return;
    }
    if (m_preparedRpm) {
        scheduleOffline(false, activity, done);
        return;
    }
    setState(tr("Downloading RPM updates…"), true);
    pk("UpdatePackages", {PackageKit::OnlyTrusted | PackageKit::OnlyDownload, job.value("ids")},
        [this, activity, done](bool ok, const QString &error, const QJsonArray &) {
            if (ok) {
                scheduleOffline(false, activity, done);
                return;
            }
            recordActivity(activity, "failed", error.isEmpty() ? tr("PackageKit could not download RPM updates.") : error);
            done(false);
        }, true);
}

void Controller::checkUpdates(bool refreshMetadata)
{
    if (checkingUpdates() || m_busy)
        return;
    m_checking = true;
    const bool rpm = !QFileInfo::exists("/run/ostree-booted");
    if (rpm) {
        m_checkingRpm = true;
        m_upgrade = releaseTarget("/usr/share/metainfo/org.fedoraproject.fedora.metainfo.xml", QSysInfo::productVersion().toInt());
        emit updatesChanged();
        const auto getUpdates = [this](const QString &refreshError) {
            pk("GetUpdates", {PackageKit::NoFilter}, [this, refreshError](bool ok, const QString &error, const QJsonArray &rows) {
                m_checkingRpm = false;
                m_rpmUpdateError = ok ? refreshError : error;
                if (ok) m_rpmUpdates = rows;
                if (!checkingUpdates())
                    m_updateCheckedAt = QDateTime::currentDateTime();
                rebuildUpdates();
            });
        };
        if (refreshMetadata)
            pk("RefreshCache", {false}, [getUpdates](bool ok, const QString &error, const QJsonArray &) {
                getUpdates(ok ? QString() : error);
            });
        else
            getUpdates({});
    }
    emit updatesChanged();
    updateOfflineState();
    struct Results {
        QJsonArray flatpak, firmware, appImage;
        CatalogBatch snap;
        QString flatpakError, firmwareError, appImageError;
        bool firmwareRestart = false;
    };
    auto watcher = new QFutureWatcher<Results>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        auto result = watcher->result();
        watcher->deleteLater();
        m_checking = false;
        if (result.flatpakError.isEmpty() || !result.flatpak.isEmpty())
            m_flatpakUpdates = result.flatpak;
        if (result.firmwareError.isEmpty() || !result.firmware.isEmpty())
            m_firmwareUpdates = result.firmware;
        m_appImageUpdates = result.appImage;
        m_appImageUpdateError = result.appImageError;
        m_flatpakUpdateError = result.flatpakError;
        m_firmwareError = result.firmwareError;
        m_firmwareRestart = result.firmwareRestart;
        m_restart = m_offlineTriggered || m_firmwareRestart;
        if (!result.snap.key.isEmpty())
            receive(std::move(result.snap));
        if (!checkingUpdates())
            m_updateCheckedAt = QDateTime::currentDateTime();
        rebuildUpdates();
    });
    const bool snap = sourceVisible("snap:catalog") && m_snapAvailable;
    watcher->setFuture(QtConcurrent::run([snap, refreshMetadata] {
        Results result;
        if (refreshMetadata) {
            const auto refreshed = run("fwupdmgr", {"refresh", "--assume-yes", "--no-reboot-check"}, 35000);
            if (!refreshed.ok() && refreshed.code != 2)
                result.firmwareError = readFailure(refreshed, "Firmware metadata refresh is unavailable.");
        }
        result.flatpak = flatpakUpdates(&result.flatpakError);
        const auto update = run("fwupdmgr", {"get-updates", "--json"}, 35000);
        const auto fw = QJsonDocument::fromJson(update.output);
        if (!fw.isObject() && update.code != 2)
            result.firmwareError = readFailure(update, "Firmware update service unavailable.");
        for (const auto &item : fw.object()["Devices"].toArray()) {
            const auto device = item.toObject();
            const auto id = device["DeviceId"].toString();
            const auto releases = device["Releases"].toArray();
            if (id.isEmpty() || releases.isEmpty())
                continue;
            const auto release = releases.first().toObject();
            result.firmware.append(QJsonObject{{"name", device["Name"]}, {"version", release["Version"]},
                {"summary", release["Description"].toString(release["Summary"].toString())},
                {"format", "Firmware"}, {"operationId", id}, {"source", release["RemoteId"]}});
        }
        const auto reboot = run("fwupdmgr", {"check-reboot-needed"}, 8000);
        result.firmwareRestart = (QString::fromUtf8(reboot.output) + reboot.error).contains(
            QRegularExpression("(reboot is required|reboot required|reboot is needed|needs a reboot|requires a reboot)",
                               QRegularExpression::CaseInsensitiveOption));
        if (snap)
            result.snap = snapUpdates();
        QStringList unchecked;
        for (const auto &value : installedAppImages()) {
            auto row = value.toObject();
            QString error;
            const auto assets = releaseAssets(row["upstream"].toString(), &error, refreshMetadata ? 60 : 3600);
            const auto asset = appImageUpdate(row, assets);
            if (assets.isEmpty())
                unchecked << row["name"].toString() + ": " + error;
            if (asset.isEmpty())
                continue;
            row["version"] = asset["version"];
            row["source"] = "GitHub";
            row["assets"] = QJsonArray{asset};
            result.appImage.append(row);
        }
        result.appImageError = unchecked.join('\n');
        return result;
    }));
}

void Controller::rebuildUpdates()
{
    QVariantList updates;
    for (const auto &item : m_rpmUpdates) {
        auto row = item.toObject();
        const auto id = row["operationId"].toString();
        row["name"] = id.section(';', 0, 0);
        row["version"] = id.section(';', 1, 1);
        row["arch"] = id.section(';', 2, 2);
        row["source"] = id.section(';', 3);
        row["format"] = "RPM";
        updates << row.toVariantMap();
    }
    for (const auto &item : m_flatpakUpdates) updates << item.toObject().toVariantMap();
    if (sourceVisible("snap:catalog"))
        for (const auto &item : m_batches.value("snap:updates").rows)
            updates << item.toObject().toVariantMap();
    for (const auto &item : m_appImageUpdates) updates << item.toObject().toVariantMap();
    for (const auto &item : m_firmwareUpdates) updates << item.toObject().toVariantMap();
    if (updates != m_updates) {
        m_updates = std::move(updates);
        emit updateRowsChanged();
    }
    emit updatesChanged();
}

QMap<QString, QString> Controller::updateErrorsBySource() const
{
    QMap<QString, QString> errors;
    if (!m_rpmUpdateError.isEmpty()) errors.insert(tr("RPM"), m_rpmUpdateError);
    if (!m_flatpakUpdateError.isEmpty()) errors.insert(tr("Flatpak"), m_flatpakUpdateError);
    if (!m_firmwareError.isEmpty()) errors.insert(tr("Firmware"), m_firmwareError);
    if (!m_appImageUpdateError.isEmpty()) errors.insert(tr("AppImage"), m_appImageUpdateError);
    const auto snapError = m_batches.value("snap:updates").error;
    if (m_snapAvailable && sourceVisible("snap:catalog") && !snapError.isEmpty())
        errors.insert(tr("Snap"), snapError);
    return errors;
}

QStringList Controller::updateFailedSources() const
{
    return updateErrorsBySource().keys();
}

QString Controller::updateErrors() const
{
    QStringList lines;
    const auto errors = updateErrorsBySource();
    for (auto it = errors.cbegin(); it != errors.cend(); ++it)
        lines << it.key() + " · " + it.value();
    return lines.join('\n');
}

void Controller::updateOfflineState()
{
    if (QFileInfo::exists("/run/ostree-booted"))
        return;
    PackageKit::offline(this, "GetAll", {}, [this](const QDBusMessage &reply) {
        if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
            return;
        const auto state = qdbus_cast<QVariantMap>(reply.arguments().first());
        const bool upgrade = state.value("UpgradeTriggered").toBool();
        const bool update = state.value("UpdateTriggered").toBool();
        m_offlineTriggered = upgrade || update;
        m_restart = m_offlineTriggered || m_firmwareRestart;
        if (m_offlineTriggered) {
            m_preparedRpm = m_preparedUpgrade = false;
            m_offlineState = upgrade ? "Fedora upgrade scheduled for the next restart." : "RPM updates scheduled for the next restart.";
            emit updatesChanged();
            return;
        }
        m_preparedUpgrade = state.value("UpgradePrepared").toBool();
        m_preparedRpm = state.value("UpdatePrepared").toBool();
        if (m_preparedUpgrade)
            m_offlineState = "Fedora upgrade downloaded. Schedule it for the next restart.";
        else if (m_preparedRpm)
            m_offlineState = "RPM updates downloaded. Schedule them for the next restart.";
        else
            m_offlineState.clear();
        emit updatesChanged();
        PackageKit::offline(this, "GetResults", {}, [this](const QDBusMessage &response) {
            const auto args = response.arguments();
            if (response.type() != QDBusMessage::ReplyMessage || args.size() != 6 || m_offlineTriggered)
                return;
            const auto timestamp = args[3].toLongLong();
            if (timestamp > 0)
                finishOfflineActivity(args[0].toBool() ? "completed" : "failed",
                                      args[0].toBool() ? QString() : args[5].toString(), timestamp);
            if (timestamp && m_offlineState.isEmpty()) {
                m_offlineState = args[0].toBool() ? "The last offline transaction completed."
                                                : "The last offline transaction failed. " + args[5].toString();
                emit updatesChanged();
            }
        });
    });
}

void Controller::prepareRpm(const QString &version)
{
    if (m_busy || m_offlineTriggered || offlinePrepared())
        return;
    const auto downloaded = [this](const QVariantMap &operation) {
        auto download = operation;
        download["action"] = "download";
        recordActivity(download, "completed");
        setState(tr("Download complete. Schedule installation for a restart in Updates."), false);
        updateOfflineState();
    };
    if (!version.isEmpty()) {
        if (version != m_upgrade)
            return;
        const auto activity = activityItem("upgrade", {{"name", "Fedora " + version}, {"format", "RPM"}, {"version", version}});
        rpmOperation(tr("Download upgrade to Fedora %1").arg(version), tr("Download"), "UpgradeSystem",
                     PackageKit::OnlyTrusted | PackageKit::OnlyDownload,
                     {version, PackageKit::CompleteUpgrade}, [downloaded, activity] { downloaded(activity); }, activity);
        return;
    }
    QStringList ids;
    for (const auto &item : m_rpmUpdates) {
        const auto id = item.toObject()["operationId"].toString();
        if (!id.isEmpty()) ids << id;
    }
    ids.removeDuplicates();
    if (!ids.isEmpty()) {
        const auto activity = activityItem("update", {{"name", tr("Fedora RPM updates")}, {"format", "RPM"}});
        rpmOperation(tr("Download RPM updates"), tr("Download"), "UpdatePackages", PackageKit::OnlyTrusted | PackageKit::OnlyDownload,
                     {ids}, [downloaded, activity] { downloaded(activity); }, activity);
    }
}

void Controller::scheduleOffline(bool upgrade, const QVariantMap &activity, const UpdateDone &done)
{
    setState("Scheduling the offline transaction…", true);
    PackageKit::offline(this, upgrade ? "TriggerUpgrade" : "Trigger", {QString("reboot")},
        [this, activity, done](const QDBusMessage &result) {
            const bool ok = result.type() == QDBusMessage::ReplyMessage;
            recordActivity(activity, ok ? "scheduled" : "failed", ok ? QString() : result.errorMessage());
            if (done) {
                if (ok) {
                    m_offlineTriggered = true;
                    m_restart = true;
                    m_preparedRpm = false;
                    m_offlineState = tr("RPM updates scheduled for the next restart.");
                    emit updatesChanged();
                }
                done(ok);
                return;
            }
            setState(ok ? "Scheduled for the next restart." : result.errorMessage(), false);
            updateOfflineState();
        }, true);
}

void Controller::queuePrepared()
{
    const bool upgrade = m_preparedUpgrade;
    const auto activity = activityItem(upgrade ? "upgrade" : "update", {
        {"name", upgrade ? tr("Fedora release upgrade") : tr("Fedora RPM updates")}, {"format", "RPM"}});
    if (!m_busy && !m_offlineTriggered && offlinePrepared())
        ask(upgrade ? tr("Schedule Fedora upgrade") : tr("Schedule RPM updates"),
            tr("Installation will start the next time you restart. You can keep working until then."),
            tr("Schedule"), [this, upgrade, activity] { scheduleOffline(upgrade, activity); },
            [this, activity] { recordActivity(activity, "canceled"); });
}

void Controller::cancelOffline()
{
    if (m_busy || !m_offlineTriggered)
        return;
    ask(tr("Unschedule Fedora installation"), tr("The queued Fedora installation will be removed from the next restart."),
        tr("Unschedule"), [this] {
            setState(tr("Unscheduling the Fedora installation…"), true);
            PackageKit::offline(this, "Cancel", {}, [this](const QDBusMessage &result) {
                if (result.type() == QDBusMessage::ReplyMessage)
                    finishOfflineActivity("canceled", {});
                setState(result.type() == QDBusMessage::ReplyMessage ? "Offline transaction canceled." : result.errorMessage(), false);
                updateOfflineState();
            }, true);
        });
}

void Controller::reboot()
{
    if (m_busy || !m_restart)
        return;
    ask(tr("Restart this computer?"), m_offlineTriggered
        ? tr("Save your work before restarting. The scheduled Fedora installation will run during restart.")
        : tr("Save your work before restarting to finish the firmware update."),
        tr("Restart"), [this] {
            PackageKit::call(this, "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager",
                "Reboot", {true}, [this](const QDBusMessage &reply) {
                    if (reply.type() == QDBusMessage::ErrorMessage)
                        setState(reply.errorMessage(), false);
                }, true);
        });
}

void Controller::previewFile(const QUrl &url)
{
    if (url.isLocalFile() && !m_busy)
        previewLocalFile(url.toLocalFile());
}

void Controller::previewLocalFile(const QString &path, std::shared_ptr<QTemporaryDir> download,
                                  const QJsonObject &publisher, bool checksumVerified)
{
    setState("Checking local package…", true);
    m_local.clear();
    m_stage.reset();
    emit localChanged();
    auto watcher = new QFutureWatcher<LocalPreview>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, publisher, checksumVerified] {
        auto result = watcher->result();
        watcher->deleteLater();
        if (!publisher.isEmpty() && result.fields.value("shield").toMap().value("level") == "Red")
            flagIntegrity(publisher, tr("A downloaded RPM failed signature or digest verification."));
        if (checksumVerified)
            result.fields["verification"] = result.fields.value("verification").toString()
                + "\n\n" + tr("The downloaded file matched its published SHA-256 digest.");
        m_local = result.fields;
        if (!m_local.isEmpty())
            m_local["source"] = publisher.isEmpty() ? tr("Local file") : publisher["source"].toString("GitHub");
        m_stage = std::move(result.stage);
        m_digest = std::move(result.digest);
        setState(result.error, false);
        emit localChanged();
    });
    watcher->setFuture(QtConcurrent::run([path, download = std::move(download)] { return inspectLocal(path); }));
}

void Controller::discardLocal()
{
    if (m_busy)
        return;
    m_local.clear();
    m_stage.reset();
    m_digest.clear();
    emit localChanged();
}

void Controller::installLocal()
{
    if (m_busy || !m_stage || m_local.isEmpty() || m_local.value("blocked").toBool())
        return;
    const auto path = m_local.value("path").toString();
    const auto name = m_local.value("name").toString();
    if (m_local.value("format") == "Flatpak") {
        auto local = m_local;
        local["scope"] = "user";
        flatpakOperation(m_local.value("operation").toString(), local, path);
        return;
    }
    // Keep the reviewed copy alive and verify it off the GUI thread before handing it to PackageKit.
    const auto stage = m_stage;
    const auto digest = m_digest;
    setState(tr("Checking the reviewed RPM…"), true);
    auto watcher = new QFutureWatcher<QByteArray>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, stage, digest, path, name, local = m_local] {
        const auto verified = !digest.isEmpty() && watcher->result() == digest;
        watcher->deleteLater();
        if (!verified) {
            const auto message = tr("The staged RPM changed after review. Open the original file again.");
            recordActivity(activityItem("install", local), "failed", message);
            setState(message, false);
            discardLocal();
            return;
        }
        // PackageKit uses its one-time untrusted-package authorization for command-line RPMs.
        installRpm(name, "InstallFiles", 0, {path}, QJsonObject::fromVariantMap(local), stage);
    });
    watcher->setFuture(QtConcurrent::run(fileHash, path));
}

namespace {
const QString desktopFile = "io.github.FedoraMarketplace.desktop";
const QStringList supportedTypes{"application/x-rpm", "application/vnd.flatpak",
    "application/vnd.flatpak.ref", "x-scheme-handler/appstream"};

QString mimeFileName()
{
    return activeDesktop() == DesktopEnvironment::Plasma ? "kde-mimeapps.list" : "mimeapps.list";
}

QString otherMimeFileName(const QString &fileName)
{
    return fileName == "mimeapps.list" ? "kde-mimeapps.list" : "mimeapps.list";
}

QString defaultKey(const QString &mime, const QString &fileName = {})
{
    const auto prefix = fileName.isEmpty() ? QString("mimeBackups/") : "mimeBackups/" + fileName + '/';
    return prefix + QString::fromLatin1(QUrl::toPercentEncoding(mime));
}

struct MimeFile {
    QString path;
    QStringList lines;
    int group = -1;
    int line = -1;
    int end = -1;
};

MimeFile readMime(const QString &mime, const QString &fileName)
{
    MimeFile result;
    result.path = QDir(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)).filePath(fileName);
    QFile file(result.path);
    if (file.open(QIODevice::ReadOnly))
        result.lines = QString::fromUtf8(file.readAll()).split('\n');
    for (int i = 0; i < result.lines.size(); ++i) {
        const auto value = result.lines[i].trimmed();
        if (value == "[Default Applications]")
            result.group = i;
        else if (result.group >= 0 && value.startsWith('[')) {
            result.end = i;
            break;
        } else if (result.group >= 0 && value.section('=', 0, 0).trimmed() == mime && value.contains('='))
            result.line = i;
    }
    if (result.end == -1)
        result.end = result.lines.size();
    return result;
}

bool hasStoreOverride(const MimeFile &file)
{
    return file.line >= 0 && file.lines[file.line].section('=', 1).trimmed() == desktopFile + ';';
}

QString restorableDefaultKey(const QSettings &settings, const QString &mime, const QString &fileName)
{
    const auto scopedKey = defaultKey(mime, fileName);
    if (settings.contains(scopedKey))
        return scopedKey;

    const auto legacyKey = defaultKey(mime);
    if (!settings.contains(legacyKey))
        return {};

    // A legacy backup did not record its desktop. Reuse it only if exactly
    // one of the two files still contains the override written by the store.
    if (hasStoreOverride(readMime(mime, fileName)) && !hasStoreOverride(readMime(mime, otherMimeFileName(fileName))))
        return legacyKey;
    return {};
}
}

bool Controller::hasDefaultBackup(const QString &mime) const
{
    return supportedTypes.contains(mime) && !restorableDefaultKey(QSettings(), mime, mimeFileName()).isEmpty();
}

QVariantMap Controller::defaultFileHandler(const QString &mime) const
{
    if (!supportedTypes.contains(mime))
        return {};
    auto *handler = g_app_info_get_default_for_type(mime.toUtf8().constData(), false);
    if (!handler)
        return {};
    const QVariantMap result{
        {"isStore", QString::fromUtf8(g_app_info_get_id(handler)) == desktopFile},
        {"name", QString::fromUtf8(g_app_info_get_display_name(handler))}
    };
    g_object_unref(handler);
    return result;
}

void Controller::setDefault(const QString &mime, bool enabled)
{
    if (!supportedTypes.contains(mime))
        return;
    QSettings settings;
    const auto fileName = mimeFileName();
    const auto key = defaultKey(mime, fileName);
    const auto savedKey = restorableDefaultKey(settings, mime, fileName);
    auto config = readMime(mime, fileName);
    const auto originalLine = config.line >= 0 ? config.lines[config.line] : QString();
    const auto legacyKey = defaultKey(mime);
    const auto otherFileName = otherMimeFileName(fileName);
    const bool migrateOtherBackup = enabled && settings.contains(legacyKey)
        && restorableDefaultKey(settings, mime, otherFileName) == legacyKey;
    if (enabled) {
        if (!QStandardPaths::locate(QStandardPaths::ApplicationsLocation, desktopFile).size()) {
            setState("Install the Umbrella Store RPM before making it a default application.", false);
            return;
        }
        if (config.group == -1) {
            config.lines << "[Default Applications]";
            config.group = config.lines.size() - 1;
            config.end = config.lines.size();
        }
        const auto line = mime + '=' + desktopFile + ';';
        if (config.line >= 0)
            config.lines[config.line] = line;
        else
            config.lines.insert(config.end, line);
    } else {
        if (savedKey.isEmpty())
            return;
        if (hasStoreOverride(config)) {
            const auto original = settings.value(savedKey).toString();
            if (original.isEmpty()) config.lines.removeAt(config.line);
            else config.lines[config.line] = original;
        }
    }
    QDir().mkpath(QFileInfo(config.path).absolutePath());
    QSaveFile target(config.path);
    auto bytes = config.lines.join('\n').toUtf8();
    if (!bytes.isEmpty() && !bytes.endsWith('\n'))
        bytes.append('\n');
    const bool saved = target.open(QIODevice::WriteOnly) && target.write(bytes) == bytes.size() && target.commit();
    if (saved && migrateOtherBackup) {
        settings.setValue(defaultKey(mime, otherFileName), settings.value(legacyKey));
        settings.remove(legacyKey);
    }
    if (saved && enabled && savedKey != key) {
        settings.setValue(key, savedKey.isEmpty() ? QVariant(originalLine) : settings.value(savedKey));
        if (!savedKey.isEmpty())
            settings.remove(savedKey);
    } else if (saved && !enabled) {
        settings.remove(savedKey);
    }
    if (saved)
        emit fileHandlingChanged();
    setState(saved ? (enabled ? "Umbrella Store is set as the per-user default." : "Previous file handling restored.")
                   : "Could not save the per-user file association.", false);
    emit catalogChanged();
}

void Controller::launchInstalledApp(const QString &selectionKey)
{
    for (const auto &value : std::as_const(m_detail)) {
        const auto variant = value.toMap();
        if (!variant.value("installed").toBool() || !variant.value("desktopCompatible", true).toBool()
            || variant.value("selectionKey").toString() != selectionKey)
            continue;
        const auto path = variant.value("desktopEntry").toString();
        const QFileInfo launcher(path);
        if (!launcher.isAbsolute() || launcher.suffix() != "desktop" || !launcher.isFile())
            break;
        auto *app = g_desktop_app_info_new_from_filename(QFile::encodeName(path).constData());
        if (!app)
            break;

        GError *error = nullptr;
        if (!g_app_info_launch(G_APP_INFO(app), nullptr, nullptr, &error))
            setState(tr("Could not open %1. %2").arg(variant.value("name").toString(),
                error ? QString::fromUtf8(error->message) : QString()), m_busy, m_progress);
        g_clear_error(&error);
        g_object_unref(app);
        return;
    }
    setState(tr("The installed app’s launcher could not be found."), m_busy, m_progress);
}

QStringList Controller::fileExplorers() const
{
    QStringList options{"System default"};
    if (auto *nemo = g_desktop_app_info_new("nemo.desktop")) {
        options.append("Nemo");
        g_object_unref(nemo);
    }
    return options;
}

QString Controller::fileExplorer() const
{
    const auto value = QSettings().value("fileExplorer").toString();
    return fileExplorers().contains(value) ? value : QString("System default");
}

void Controller::setFileExplorer(const QString &value)
{
    if (!fileExplorers().contains(value))
        return;
    QSettings().setValue("fileExplorer", value);
    emit fileExplorerChanged();
}

void Controller::openInstallLocation(const QVariantMap &variant)
{
    if (!variant.value("installed").toBool())
        return;
    auto watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        const auto path = watcher->result();
        watcher->deleteLater();
        if (path.isEmpty()) {
            setState(tr("Could not find the installed files for this package."), m_busy, m_progress);
            return;
        }

        const QFileInfo target(path);
        const auto folder = target.isDir() ? path : target.absolutePath();
        const bool useNemo = fileExplorer() == "Nemo";
        auto *manager = useNemo ? G_APP_INFO(g_desktop_app_info_new("nemo.desktop"))
                                : g_app_info_get_default_for_type("inode/directory", false);
        if (manager) {
            auto *directory = g_file_new_for_path(QFile::encodeName(folder).constData());
            GList files{directory, nullptr, nullptr};
            const bool launched = g_app_info_launch(manager, &files, nullptr, nullptr);
            g_object_unref(directory);
            g_object_unref(manager);
            if (launched)
                return;
        }
        if (useNemo || !QDesktopServices::openUrl(QUrl::fromLocalFile(folder)))
            setState(tr("Could not open the installation folder."), m_busy, m_progress);
    });
    watcher->setFuture(QtConcurrent::run(installationLocation, QJsonObject::fromVariantMap(variant)));
}

bool Controller::browseDesktopAllows(const Variant &variant) const
{
    return variant.desktopCompatible && (m_showOtherDesktopApps || variant.desktopPreferred);
}

void Controller::setShowOtherDesktopApps(bool enabled)
{
    if (enabled == m_showOtherDesktopApps)
        return;
    m_showOtherDesktopApps = enabled;
    QSettings().setValue("showOtherDesktopApps", enabled);
    applyFilter();
    if (!m_group.isEmpty())
        showDetail();
    emit desktopPreferenceChanged();
}

QString Controller::desktopName() const
{
    switch (activeDesktop()) {
    case DesktopEnvironment::Plasma: return tr("KDE Plasma");
    case DesktopEnvironment::Gnome: return tr("GNOME");
    default: return {};
    }
}

QString Controller::resolveAppIcon(const QString &declared, const QString &id, const QString &package) const
{
    const QFileInfo local(declared);
    if (local.isAbsolute() && local.isFile())
        return QUrl::fromLocalFile(local.absoluteFilePath()).toString();

    const auto appId = id.endsWith(".desktop") ? id.chopped(8) : id;
    for (const auto &name : {appId, declared, package}) {
        if (!name.isEmpty() && QFileInfo(name).fileName() == name && QIcon::hasThemeIcon(name))
            return name;
    }
    return {};
}

bool Controller::hasAddonCatalog(const QString &file) const
{
    return file.endsWith(".knsrc") && QFileInfo(file).fileName() == file
        && !QStandardPaths::locate(QStandardPaths::GenericDataLocation, "knsrcfiles/" + file).isEmpty();
}

void Controller::openUrl(const QUrl &url)
{
    if ((url.scheme() == "https" || url.scheme() == "http") && !url.host().isEmpty() && url.userInfo().isEmpty())
        QDesktopServices::openUrl(url);
    else if (url.isLocalFile())
        previewFile(url);
}

void Controller::enqueue(const QStringList &urls)
{
    if (!urls.isEmpty()) {
        m_urls << urls;
        emit urlsChanged();
    }
}

void Controller::clearUrls()
{
    m_urls.clear();
    emit urlsChanged();
}

void Controller::flagIntegrity(const QJsonObject &row, const QString &reason)
{
    const auto key = verificationKey(row);
    m_integrityFailures.insert(key, reason);
    QSettings().setValue(key, reason);
    m_rebuild.start(150);
}

namespace {
struct PublisherDownload {
    QString message, rpmPath;
    std::shared_ptr<QTemporaryDir> directory;
    bool checksumVerified = false;
    bool checksumFailed = false;
    QString outcome = "failed";
};
}

void Controller::download(const QVariantMap &variant)
{
    const auto row = QJsonObject::fromVariantMap(variant);
    if (row["format"] == "GitHub" || row["format"] == "AppImage")
        fetchPublisherFiles(row);
    else
        act("install", variant);
}

void Controller::installPublisherFile(const QVariantMap &variant, const QString &filename)
{
    const auto row = QJsonObject::fromVariantMap(variant);
    if (m_busy || m_downloading || m_accept || !m_local.isEmpty())
        return;
    if (filename.endsWith(".rpm", Qt::CaseInsensitive)) {
        fetchGithubFile(row["selectionKey"].toString(), filename, true); // The RPM is reviewed after it downloads.
        return;
    }
    const auto name = row["name"].toString();
    ask(tr("Install %1").arg(name),
        tr("Download the AppImage published by %1 on GitHub, add it to your Applications folder and create a menu entry.\n\nAppImages are not sandboxed. The app can use everything your account can.")
            .arg(row["upstream"].toString()),
        tr("Install"), [this, row, filename] { fetchPublisherFiles(row, filename, true); },
        [this, variant] { recordActivity(activityItem("install", variant), "canceled"); });
}

void Controller::downloadGithubFile(const QString &selectionKey, const QString &filename)
{
    fetchGithubFile(selectionKey, filename, false);
}

void Controller::fetchGithubFile(const QString &selectionKey, const QString &filename, bool install)
{
    if (m_busy || m_downloading || !m_local.isEmpty() || selectionKey.isEmpty() || filename.isEmpty())
        return;
    for (const auto &value : std::as_const(m_detail)) {
        const auto row = QJsonObject::fromVariantMap(value.toMap());
        if (row["format"] == "GitHub" && row["selectionKey"] == selectionKey) {
            fetchPublisherFiles(row, filename, install);
            return;
        }
    }
}

void Controller::fetchPublisherFiles(const QJsonObject &row, const QString &filename, bool install, const UpdateDone &done)
{
    if (m_downloading || row["verificationFailed"].toBool() || m_integrityFailures.contains(verificationKey(row))) {
        if (done) done(false);
        return;
    }
    const auto format = row["format"].toString();
    m_downloading = true;
    m_downloadProgress = -1;
    m_downloadMessage = tr("Downloading %1…").arg(filename.isEmpty() ? row["name"].toString() : filename);
    if (install)
        setState(done ? m_status : QString(), true);
    emit downloadChanged();
    auto watcher = new QFutureWatcher<PublisherDownload>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, row, install, filename, done] {
        auto result = watcher->result();
        m_downloadMessage = result.message;
        const bool update = install && row["installed"].isUndefined() && row.contains("path");
        const bool app = install && result.rpmPath.isEmpty() && !filename.endsWith(".rpm", Qt::CaseInsensitive);
        auto activity = activityItem(update ? "update" : app ? "install" : "download", row.toVariantMap());
        if (!filename.isEmpty() && !app)
            activity["name"] = filename;
        recordActivity(activity, result.outcome, result.message);
        if (result.checksumFailed)
            flagIntegrity(row, "A downloaded file failed its publisher-provided SHA-256 check.");
        watcher->deleteLater();
        m_downloading = false;
        emit downloadChanged();
        if (!result.rpmPath.isEmpty())
            previewLocalFile(result.rpmPath, std::move(result.directory), row, result.checksumVerified);
        else if (done)
            done(result.outcome == "completed");
        else if (install) {
            setState({}, false);
            refreshInstalled();
            if (update)
                checkUpdates();
        }
    });
    const QPointer<Controller> self(this);
    const auto reportProgress = [self](const QString &name, int progress) {
        if (self)
            QMetaObject::invokeMethod(self, [self, name, progress] {
                if (!self || !self->m_downloading)
                    return;
                self->m_downloadMessage = tr("Downloading %1…").arg(name);
                self->m_downloadProgress = progress;
                emit self->downloadChanged();
            }, Qt::QueuedConnection);
    };
    watcher->setFuture(QtConcurrent::run([row, format, filename, install, reportProgress]() -> PublisherDownload {
        auto assets = row["assets"].toArray();
        QString error;
        if (format == "GitHub") {
            assets = eligibleReleaseAssets(assets, row["upstream"].toString(), row["version"].toString());
            error = "No compatible files in this release.";
        } else if (assets.isEmpty()) {
            assets = releaseAssets(row["upstream"].toString(), &error);
        }
        std::shared_ptr<QTemporaryDir> staging;
        if (!filename.isEmpty()) {
            QJsonArray selected;
            for (const auto &value : std::as_const(assets)) {
                const auto asset = value.toObject();
                if (asset["name"] == filename && (!install || asset["format"] == "RPM" || asset["format"] == "AppImage"))
                    selected.append(asset);
            }
            assets = std::move(selected);
            if (assets.isEmpty())
                return {"This file is unavailable or incompatible.", {}, {}};
        }
        const bool rpm = filename.endsWith(".rpm", Qt::CaseInsensitive);
        if (install) {
            // An AppImage is staged next to its destination, so it can run there and move in one step.
            const auto applications = QDir::homePath() + "/Applications";
            if (!rpm)
                QDir().mkpath(applications);
            staging = std::make_shared<QTemporaryDir>(rpm ? QDir::tempPath() + "/marketplace-publisher-XXXXXX"
                                                          : applications + "/.umbrella-store-XXXXXX");
        }
        if (assets.isEmpty())
            return {error, {}, {}};
        const auto dir = install ? staging->path() : QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
        if (dir.isEmpty() || (install ? !staging->isValid() : !QDir().mkpath(dir)))
            return {install ? QString("Could not prepare a folder for the download.") : QString("Could not open the Downloads folder."), {}, {}};
        QStringList saved, failures, verified;
        bool checksumFailed = false;
        const auto arch = QSysInfo::currentCpuArchitecture();
        const int count = assets.size();
        int position = 0;
        for (const auto &value : std::as_const(assets)) {
            const int current = position++;
            const auto asset = value.toObject();
            const auto name = asset["name"].toString();
            const auto url = asset["url"].toString();
            if (name.isEmpty() || QFileInfo(name).fileName() != name || name.startsWith('.') || !isHttps(url))
                continue;
            if (format == "AppImage") {
                const auto inferred = releaseAssetArchitecture(name);
                if (!inferred.isEmpty() && inferred != (arch == "arm64" ? QString("aarch64") : arch))
                    continue;
            }
            QTemporaryFile destination(dir + "/.marketplace-download-XXXXXX");
            if (!destination.open()) {
                failures << "Could not create a download for " + name;
                continue;
            }
            destination.close();
            const auto size = asset["size"].toInteger();
            const auto label = count == 1 ? name : QString("%1 (%2/%3)").arg(name).arg(current + 1).arg(count);
            const auto update = [&] {
                const auto fraction = size > 0 ? qMin(1.0, double(QFileInfo(destination.fileName()).size()) / size) : 0.0;
                reportProgress(label, size > 0 ? int(100 * (current + fraction) / count) : -1);
            };
            update();
            const auto fetch = run("curl", {"--silent", "--show-error", "--fail", "--location", "--globoff", "--max-redirs", "8",
                "--proto", "=https", "--proto-redir", "=https", "--connect-timeout", "12", "--retry", "3", "--retry-all-errors", "--speed-limit", "1", "--speed-time", "60",
                "--output", destination.fileName(), "--", url}, 7200000, update);
            const auto digest = asset["digest"].toString();
            if (!fetch.ok()) {
                failures << name + " · " + readFailure(fetch, "Publisher download failed");
                continue;
            }
            const bool hasDigest = validSha256Digest(digest);
            if (digest.startsWith("sha256:") && !hasDigest) {
                failures << name + " · Published SHA-256 digest is malformed";
                continue;
            }
            if (hasDigest) {
                const auto actual = fileHash(destination.fileName());
                if (actual.isEmpty()) {
                    failures << name + " · Could not read the downloaded file for SHA-256 verification";
                    continue;
                }
                if (QString::fromLatin1(actual.toHex()) != digest.sliced(7).toLower()) {
                    checksumFailed = true;
                    failures << name + " · Published SHA-256 digest did not match";
                    continue;
                }
            }
            if (size > 0 && QFileInfo(destination.fileName()).size() != size) {
                failures << name + " · Publisher file size did not match";
                continue;
            }
            auto target = dir + '/' + name;
            unsigned counter = 1;
            while (QFileInfo::exists(target))
                target = dir + '/' + QString::number(counter++) + '-' + name;
            if (!destination.rename(target)) {
                failures << "Could not save " + name;
                continue;
            }
            destination.setAutoRemove(false);
            if (install && rpm)
                return {{}, target, staging, hasDigest, checksumFailed, "completed"};
            if (install) {
                const QJsonObject app{{"name", row["name"]}, {"upstream", row["upstream"]}, {"asset", name},
                                      {"version", asset["version"].toString(row["version"].toString())}};
                const auto problem = installAppImage(target, app);
                if (!problem.isEmpty())
                    return {name + " · " + problem, {}, {}};
                return {QString("%1 is installed. Open it here or from your app menu.").arg(row["name"].toString()), {}, {}, hasDigest, false, "completed"};
            }
            const auto savedName = QFileInfo(target).fileName();
            saved << savedName;
            if (hasDigest)
                verified << savedName;
        }
        if (saved.isEmpty() && failures.isEmpty())
            return {"No matching Linux assets for this computer.", {}, {}};
        if (saved.isEmpty())
            return {failures.join('\n'), {}, {}, false, checksumFailed};
        auto result = "Saved to " + QDir::toNativeSeparators(dir) + ": " + saved.join(", ");
        if (!verified.isEmpty())
            result += "\nMatched published SHA-256: " + verified.join(", ");
        if (!failures.isEmpty())
            result += '\n' + failures.join('\n');
        return {result, {}, {}, false, checksumFailed, failures.isEmpty() ? "completed" : "partial"};
    }));
}

void Controller::removeFirstUrl()
{
    if (!m_urls.isEmpty())
        m_urls.removeFirst();
}

bool Controller::openComponent(const QString &id)
{
    const auto normalized = id.endsWith(".desktop") ? id.chopped(8) : id;
    const auto openCompatible = [&](const Group &group) {
        if (std::none_of(group.variants.cbegin(), group.variants.cend(), [&](const Variant &variant) {
                return browseDesktopAllows(variant)
                    && (variant.installed || (activeOnlineQuery(variant) && sourceVisible(variant.source)));
            }))
            return false;
        openGroup(group.id);
        return !m_detail.isEmpty();
    };
    if (const auto i = m_catalog.ids.value(normalized, -1); i >= 0)
        return openCompatible(m_catalog.groups.at(i));
    for (const auto &group : std::as_const(m_catalog.groups)) {
        for (const auto &variant : group.variants) {
            const auto component = variant.entry["id"].toString();
            if ((component == id || component == normalized || component == normalized + ".desktop") && openCompatible(group))
                return true;
        }
    }
    return false;
}
