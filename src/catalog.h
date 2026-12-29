#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>
#include <QUrl>
#include <atomic>
#include <functional>

struct CommandResult {
    int code = -1;
    QByteArray output;
    QString error;
    bool ok() const { return code == 0; }
};

CommandResult run(const QString &program, const QStringList &arguments, int timeout = 45000,
                  const std::function<void()> &onProgress = {});
void stopBackgroundWork();
QString upstream(const QString &url);
bool validSha256Digest(const QString &digest);
QJsonObject shield(const QJsonObject &entry);
QByteArray flatpakOverrideStamp();
enum class DesktopEnvironment { Unknown, Plasma, Gnome };
DesktopEnvironment desktopEnvironment(const QString &current, const QString &session = {});
DesktopEnvironment activeDesktop();
bool prefersDesktop(const QJsonObject &entry, DesktopEnvironment desktop);
bool supportsDesktop(const QJsonObject &entry, DesktopEnvironment desktop);
QHash<QString, QJsonObject> appStreamCatalog(const QStringList &paths, bool rpm);
QString plainCatalogText(const QString &text);
QString catalogSummary(const QString &text);
QString sourceLabel(const QString &key, const QString &fallback);
QString installationLocation(const QJsonObject &variant);
QString installedRpmId(const QString &target, const QJsonArray &resolved);

QString releaseTarget(const QString &file, int current);

struct CatalogBatch {
    QString key;
    QString label;
    QJsonArray rows;
    QString error;
    bool stale = false;
    qint64 saved = 0;
    qint64 lastSuccess = 0;
};

using Publish = std::function<void(CatalogBatch)>;
void refreshInstalledCatalog(const Publish &publish, const QString &only = {});
void refreshCatalogSource(const QString &key, const Publish &publish);
void refreshCatalog(bool network, const QStringList &hidden, const QHash<QString, qint64> &recent,
                    const Publish &publish);
CatalogBatch searchSnap(const QString &query);
CatalogBatch refreshAppImage();
CatalogBatch refreshFlathubPopularity();
QJsonArray flathubPopularity(const QJsonArray &hits);
CatalogBatch snapUpdates();
struct SnapOperationResult {
    bool success = false;
    bool canceled = false;
    QString message;
};
SnapOperationResult snapOperation(const QString &action, const QString &name,
                                  const std::function<void(int, bool)> &progress,
                                  const QString &socket = QStringLiteral("/run/snapd.socket"));
QJsonArray releaseAssets(const QString &repository, QString *error, int maxAge = 3600);
QString githubRepositoryQuery(const QString &query);
QString githubQueryKey(const QString &query);
qint64 githubRetryAt(bool needsRepositorySearch);
QString releaseAssetArchitecture(const QString &name);
QJsonArray eligibleReleaseAssets(const QJsonArray &items, const QString &repository, const QString &tag);
QJsonArray eligibleReleaseAssets(const QJsonArray &items, const QString &repository, const QString &tag,
                                 QString architecture, int fedora);
CatalogBatch featuredGithub(bool refresh, const std::atomic_bool *canceled = nullptr);
CatalogBatch searchGithub(const QString &query, const std::atomic_bool *canceled, const Publish &publish);
QJsonObject githubArtwork(const QString &repository, const std::atomic_bool *canceled);
QJsonObject readmeArtwork(const QString &readme, const QUrl &base, const QString &readmePath = {});
QString appImageArtwork(const QString &reference);
QJsonArray appImages(const QJsonArray &items);
