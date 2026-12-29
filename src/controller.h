#pragma once

#include "catalog.h"
#include "packagekit.h"
#include <QAbstractListModel>
#include <QDateTime>
#include <QPointer>
#include <QSet>
#include <QTemporaryDir>
#include <QTimer>
#include <QThreadPool>
#include <array>
#include <functional>
#include <memory>

class Controller final : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int resultCount READ resultCount NOTIFY resultsChanged)
    Q_PROPERTY(bool indexing READ indexing NOTIFY stateChanged)
    Q_PROPERTY(QString sortOrder READ sortOrder NOTIFY sortChanged)
    Q_PROPERTY(QVariantList sources READ sources NOTIFY catalogChanged)
    Q_PROPERTY(int installedCount READ installedCount NOTIFY catalogChanged)
    Q_PROPERTY(QStringList categories READ categories NOTIFY catalogChanged)
    Q_PROPERTY(QVariantList sourceSettings READ sourceSettings NOTIFY sourceHealthChanged)
    Q_PROPERTY(QVariantList catalogSourceAlerts READ catalogSourceAlerts NOTIFY sourceHealthChanged)
    Q_PROPERTY(QVariantList activity READ activity NOTIFY activityChanged)
    Q_PROPERTY(QVariantList updates READ updates NOTIFY updateRowsChanged)
    Q_PROPERTY(QVariantList detail READ detail NOTIFY detailChanged)
    Q_PROPERTY(QVariantMap localPackage READ localPackage NOTIFY localChanged)
    Q_PROPERTY(QString status READ status NOTIFY stateChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(bool downloading READ downloading NOTIFY downloadChanged)
    Q_PROPERTY(QString downloadMessage READ downloadMessage NOTIFY downloadChanged)
    Q_PROPERTY(int downloadProgress READ downloadProgress NOTIFY downloadChanged)
    Q_PROPERTY(bool refreshing READ refreshing NOTIFY stateChanged)
    Q_PROPERTY(bool syncingInstalled READ syncingInstalled NOTIFY stateChanged)
    Q_PROPERTY(bool checkingUpdates READ checkingUpdates NOTIFY updatesChanged)
    Q_PROPERTY(QDateTime updateCheckedAt READ updateCheckedAt NOTIFY updatesChanged)
    Q_PROPERTY(int progress READ progress NOTIFY stateChanged)
    Q_PROPERTY(bool firmwareRestartPending READ firmwareRestartPending NOTIFY updatesChanged)
    Q_PROPERTY(bool restartPending READ restartPending NOTIFY updatesChanged)
    Q_PROPERTY(QString offlineState READ offlineState NOTIFY updatesChanged)
    Q_PROPERTY(bool offlineScheduled READ offlineScheduled NOTIFY updatesChanged)
    Q_PROPERTY(bool offlinePrepared READ offlinePrepared NOTIFY updatesChanged)
    Q_PROPERTY(QString upgrade READ upgrade NOTIFY updatesChanged)
    Q_PROPERTY(QString updateErrors READ updateErrors NOTIFY updatesChanged)
    Q_PROPERTY(QStringList updateFailedSources READ updateFailedSources NOTIFY updatesChanged)
    Q_PROPERTY(QString theme READ theme NOTIFY themeChanged)
    Q_PROPERTY(QString desktopName READ desktopName CONSTANT)
    Q_PROPERTY(bool showOtherDesktopApps READ showOtherDesktopApps NOTIFY desktopPreferenceChanged)
    Q_PROPERTY(bool plasmaSession READ plasmaSession CONSTANT)
    Q_PROPERTY(bool snapAvailable READ snapAvailable NOTIFY catalogChanged)
    Q_PROPERTY(bool snapVisible READ snapVisible NOTIFY catalogChanged)
    Q_PROPERTY(bool githubSearchRetryable READ githubSearchRetryable NOTIFY sourceHealthChanged)
    Q_PROPERTY(bool snapSearchRetryable READ snapSearchRetryable NOTIFY sourceHealthChanged)
    Q_PROPERTY(QString githubStatus READ githubStatus NOTIFY githubStatusChanged)
    Q_PROPERTY(QString snapStatus READ snapStatus NOTIFY snapStatusChanged)
    Q_PROPERTY(QStringList fileExplorers READ fileExplorers CONSTANT)
    Q_PROPERTY(QString fileExplorer READ fileExplorer NOTIFY fileExplorerChanged)
    Q_PROPERTY(QStringList pendingUrls READ pendingUrls NOTIFY urlsChanged)
public:
    explicit Controller(QObject *parent = nullptr, bool loadCatalog = true);
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int resultCount() const { return m_visible.size(); }
    bool indexing() const { return m_loadingCache || m_buildingIndex; }
    QString sortOrder() const { return m_sortOrder; }
    QVariantList sources() const;
    int installedCount() const { return m_catalog.installedApps.size(); }
    QStringList categories() const { return m_categories; }
    QVariantList sourceSettings() const;
    QVariantList catalogSourceAlerts() const;
    QVariantList activity() const { return m_activity; }
    QVariantList updates() const { return m_updates; }
    QVariantList detail() const { return m_detail; }
    QVariantMap localPackage() const { return m_local; }
    QString status() const;
    bool busy() const { return m_busy; }
    bool downloading() const { return m_downloading; }
    QString downloadMessage() const { return m_downloadMessage; }
    int downloadProgress() const { return m_downloadProgress; }
    bool refreshing() const { return m_refreshing; }
    bool syncingInstalled() const { return m_syncingInstalled; }
    bool checkingUpdates() const { return m_checking || m_checkingRpm; }
    QDateTime updateCheckedAt() const { return m_updateCheckedAt; }
    int progress() const { return m_progress; }
    bool firmwareRestartPending() const { return m_firmwareRestart; }
    bool restartPending() const { return m_restart; }
    QString offlineState() const { return m_offlineState; }
    bool offlineScheduled() const { return m_offlineTriggered; }
    bool offlinePrepared() const { return m_preparedUpgrade || m_preparedRpm; }
    QString upgrade() const { return m_upgrade; }
    QString updateErrors() const;
    QStringList updateFailedSources() const;
    QString theme() const;
    QString desktopName() const;
    bool showOtherDesktopApps() const { return m_showOtherDesktopApps; }
    bool plasmaSession() const { return activeDesktop() == DesktopEnvironment::Plasma; }
    bool snapAvailable() const { return m_snapAvailable; }
    bool snapVisible() const { return sourceVisible("snap:catalog"); }
    bool githubSearchRetryable() const;
    bool snapSearchRetryable() const;
    QString githubStatus() const;
    QString snapStatus() const;
    QStringList fileExplorers() const;
    QString fileExplorer() const;
    QStringList pendingUrls() const { return m_urls; }

    Q_INVOKABLE void filter(QString tab, QString query, QString category, QString source, QString format, QString level, QString installed, bool showSystemPackages = false);
    Q_INVOKABLE void setSortOrder(const QString &order);
    Q_INVOKABLE void openGroup(const QString &id);
    Q_INVOKABLE QVariant entryAt(int row) const { return data(index(row), Qt::UserRole + 1); }
    Q_INVOKABLE void inspectPermissions(int variant);
    Q_INVOKABLE void scanVisibleEvidence(int first, int count);
    Q_INVOKABLE void refreshInstalled();
    Q_INVOKABLE void refresh(bool network = true);
    Q_INVOKABLE void checkUpdates(bool refreshMetadata = false);
    Q_INVOKABLE void updateAll();
    Q_INVOKABLE int resultIndex(const QString &group) const;
    Q_INVOKABLE void submitGithubSearch();
    Q_INVOKABLE void submitSnapSearch();
    Q_INVOKABLE void setFileExplorer(const QString &value);
    Q_INVOKABLE void setSourceVisible(const QString &key, bool visible);
    Q_INVOKABLE void setShowOtherDesktopApps(bool enabled);
    Q_INVOKABLE void setTheme(const QString &theme);
    Q_INVOKABLE void act(const QString &action, const QVariantMap &variant);
    Q_INVOKABLE void prepareRpm(const QString &version = {});
    Q_INVOKABLE void cancelOffline();
    Q_INVOKABLE void queuePrepared();
    Q_INVOKABLE void reboot();
    Q_INVOKABLE void previewFile(const QUrl &file);
    Q_INVOKABLE void installLocal();
    Q_INVOKABLE void confirm(bool accepted);
    Q_INVOKABLE void setDefault(const QString &mime, bool enabled);
    Q_INVOKABLE bool hasDefaultBackup(const QString &mime) const;
    Q_INVOKABLE QVariantMap defaultFileHandler(const QString &mime) const;
    Q_INVOKABLE void launchInstalledApp(const QString &selectionKey);
    Q_INVOKABLE void openInstallLocation(const QVariantMap &variant);
    Q_INVOKABLE void openUrl(const QUrl &url);
    Q_INVOKABLE QString resolveAppIcon(const QString &declared, const QString &id, const QString &package) const;
    Q_INVOKABLE bool hasAddonCatalog(const QString &file) const;
    Q_INVOKABLE void download(const QVariantMap &variant);
    Q_INVOKABLE void downloadGithubFile(const QString &selectionKey, const QString &filename);
    Q_INVOKABLE void retrySource(const QString &key);
    Q_INVOKABLE void copyDiagnostics();
    Q_INVOKABLE void installPublisherFile(const QVariantMap &variant, const QString &filename);
    Q_INVOKABLE void discardLocal();
    Q_INVOKABLE void clearUrls();
    Q_INVOKABLE void removeFirstUrl();
    Q_INVOKABLE void enqueueFiles(const QStringList &urls) { enqueue(urls); }
    Q_INVOKABLE bool openComponent(const QString &id);
    void enqueue(const QStringList &urls);

signals:
    void resultsChanged();
    void sortChanged();
    void catalogChanged();
    void sourceHealthChanged();
    void updatesChanged();
    void activityChanged();
    void updateRowsChanged();
    void detailChanged();
    void localChanged();
    void stateChanged();
    void downloadChanged();
    void themeChanged();
    void desktopPreferenceChanged();
    void githubStatusChanged();
    void snapStatusChanged();
    void fileExplorerChanged();
    void fileHandlingChanged();
    void urlsChanged();
    void confirmation(const QString &title, const QString &details, const QString &action);

private:
    void applyColors();
    struct Variant {
        QJsonObject entry;
        QString searchText, source, format, level, onlineQueryKey;
        QSet<QString> downloadFormats;
        QStringList categories;
        std::array<quint64, 4> searchMask{};
        int trustRank = 0;
        bool installed = false;
        bool application = false;
        bool sourceHidden = false;
        bool desktopCompatible = true;
        bool desktopPreferred = true;
    };
    struct Group {
        QString id;
        QString sortName;
        int popularityRank = 0;
        int upstreamStars = 0;
        QList<Variant> variants;
    };
    struct CatalogIndex {
        QList<Group> groups;
        QList<int> installed, installedApps;
        QHash<QString, int> ids;
        QStringList categories;
    };
    struct Result {
        int group;
        int variant;
        bool operator==(const Result &) const = default;
    };
    using Batches = QHash<QString, CatalogBatch>;
    using Complete = std::function<void(bool, const QString &, const QJsonArray &)>;
    static Batches loadCache(const QString &directory);
    void loadEvidence();
    void flagIntegrity(const QJsonObject &row, const QString &reason);
    void fetchGithubFile(const QString &selectionKey, const QString &filename, bool install);
    void previewLocalFile(const QString &path, std::shared_ptr<QTemporaryDir> download = {},
                          const QJsonObject &publisher = {}, bool checksumVerified = false);
    void refreshAppImages();
    bool githubAllowed() const;
    qint64 githubStatusRetryAt() const;
    void notifyGithubStatus();
    void updateGithubSearch();
    void updateSnapSearch();
    bool activeOnlineQuery(const Variant &row) const;
    bool detailVariantAvailable(const Variant &variant) const;
    const Variant *bestTrustVariant(const Group &group) const;
    void refreshFeaturedGithub();
    void inspectGithubArtwork(const QJsonObject &row);
    void refreshPopularity();

    void scanInstalledEvidence();
    void inspectVariant(const QJsonObject &row);
    void receive(CatalogBatch batch, bool rebuildIndex = true);
    void rebuild();
    static CatalogIndex buildIndex(const Batches &batches, const QSet<QString> &hidden,
                                   const QHash<QString, QJsonObject> &github,
                                   const QHash<QString, QString> &failures,
                                   const QString &githubKey, const QString &snapKey, const QByteArray &overrideStamp);
    void showDetail();
    void rebuildUpdates();
    void updateOfflineState();
    QMap<QString, QString> updateErrorsBySource() const;
    void setState(QString status, bool busy, int progress = -1);
    void ask(const QString &title, const QString &details, const QString &action, std::function<void()> accepted,
             std::function<void()> rejected = {});
    void rpmOperation(const QString &title, const QString &action, const QString &method, qulonglong flags,
                      const QVariantList &arguments, std::function<void()> success, const QVariantMap &activity);
    void installRpm(const QString &name, const QString &method, qulonglong flags, const QStringList &targets,
                    const QJsonObject &variant = {}, std::shared_ptr<QTemporaryDir> stage = {});
    void pk(const QString &method, const QVariantList &arguments, Complete complete, bool track = false);
    using UpdateDone = std::function<void(bool)>;
    void fetchPublisherFiles(const QJsonObject &row, const QString &filename = {}, bool install = false, const UpdateDone &done = {});
    void advanceUpdateAll();
    void updateAllRpm(const QVariantMap &job, const UpdateDone &done);
    void scheduleOffline(bool upgrade, const QVariantMap &activity, const UpdateDone &done = {});
    void flatpakOperation(const QString &action, const QVariantMap &variant, const QString &file = {}, const UpdateDone &done = {});
    void runSnapOperation(const QString &title, const QString &action, const QString &name, const QVariantMap &activity, const UpdateDone &done = {});
    void processOperation(const QString &title, const QString &command, const QStringList &arguments, const QVariantMap &activity, const UpdateDone &done = {});
    void recordActivity(const QVariantMap &item, const QString &outcome, const QString &details = {});
    void finishOfflineActivity(const QString &outcome, const QString &details, qint64 timestamp = 0);
    void saveActivity();
    void applyFilter();
    QList<Result> filtered(const CatalogIndex &catalog, bool greenCandidates = false) const;
    bool browseDesktopAllows(const Variant &variant) const;
    bool sourceVisible(const QString &key) const;
    QString cacheFile(const QString &key) const;

    Batches m_batches;
    CatalogBatch m_githubPartial;
    CatalogIndex m_catalog;
    QThreadPool m_cacheWrites;
    QThreadPool m_evidenceWorkers;
    QHash<QString, QJsonObject> m_github;
    QHash<QString, QString> m_integrityFailures;
    QSet<QString> m_permissionRequests, m_retryingSources;
    QHash<QString, qint64> m_permissionRetry;
    QPointer<PackageTransaction> m_transaction;
    QList<Result> m_visible;
    QJsonArray m_rpmUpdates, m_flatpakUpdates, m_firmwareUpdates, m_appImageUpdates;
    QVariantList m_detail, m_updates;
    QList<QVariantMap> m_updateQueue;
    QStringList m_updateAllFailures;
    int m_updateAllTotal = 0;
    QStringList m_categories, m_hidden, m_urls;
    QString m_group, m_status, m_upgrade, m_offlineState, m_githubKey, m_snapKey, m_snapRequestKey;
    QString m_rpmUpdateError, m_flatpakUpdateError, m_firmwareError, m_appImageUpdateError;
    QString m_tab, m_query, m_category, m_source, m_format, m_level, m_installed;
    QVariantMap m_local;
    QVariantList m_activity;
    bool m_showOtherDesktopApps = false;
    std::shared_ptr<QTemporaryDir> m_stage;
    QByteArray m_digest, m_flatpakOverrideStamp;
    QTimer m_rebuild, m_githubDebounce, m_githubStatusTimer, m_snapDebounce, m_overrideCheck;
    std::shared_ptr<std::atomic_bool> m_githubSearch, m_featuredGithub, m_readmeRequest;
    QString m_artworkRepository;
    QHash<QString, QJsonObject> m_readmeArtwork;
    std::function<void()> m_accept, m_reject;
    bool m_busy = false, m_refreshing = false, m_checking = false;
    bool m_snapAvailable = false, m_restart = false, m_offlineTriggered = false, m_firmwareRestart = false;
    bool m_checkingRpm = false;
    QDateTime m_updateCheckedAt;
    bool m_preparedUpgrade = false, m_preparedRpm = false;
    bool m_showSystemPackages = false;
    bool m_initialRefresh = false;
    bool m_loadingCache = true;
    bool m_buildingIndex = false;
    bool m_indexQueued = false;
    bool m_appImageRefreshing = false;
    bool m_syncingInstalled = false;
    bool m_resyncInstalled = false;
    bool m_popularityRefreshing = false;
    QString m_sortOrder;
    bool m_downloading = false;
    QString m_downloadMessage;
    int m_progress = -1, m_downloadProgress = -1;
};
