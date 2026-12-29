#pragma once

#include <QDBusMessage>
#include <QObject>
#include <QVariant>
#include <functional>

namespace PackageKit {
constexpr qulonglong OnlyTrusted = 1ULL << 1;
constexpr qulonglong Simulate = 1ULL << 2;
constexpr qulonglong OnlyDownload = 1ULL << 3;
constexpr qulonglong NoFilter = 1ULL << 1;
constexpr qulonglong Installed = 1ULL << 2;
constexpr uint CompleteUpgrade = 3;

using Reply = std::function<void(const QDBusMessage &)>;
void authorizeRepositoryInstall(QObject *context, std::function<void(bool, const QString &)> complete);
void call(QObject *context, const QString &service, const QString &path, const QString &interface,
          const QString &method, const QVariantList &arguments, Reply reply, bool authorize = false);
void offline(QObject *context, const QString &method, const QVariantList &arguments, Reply reply, bool authorize = false);
}

class PackageTransaction final : public QObject
{
    Q_OBJECT
public:
    explicit PackageTransaction(QObject *parent);
    void start(const QString &method, const QVariantList &arguments);
    void cancel();
signals:
    void package(uint info, const QString &id, const QString &summary);
    void progress(int percentage);
    void authorizationRequested();
    void completed(bool success, const QString &error);

private slots:
    void reportPackage(uint info, const QString &id, const QString &summary);
    void changed(const QString &interface, const QVariantMap &properties, const QStringList &invalidated);
    void errorCode(uint code, const QString &message);
    void finished(uint exit, uint elapsed);

private:
    void startAttempt();
    void disconnectAttempt();
    void conclude(bool success, const QString &message, bool authorizationRequired = false);
    QString m_method;
    QVariantList m_arguments;
    QString m_path;
    QString m_error;
    bool m_interactive = false;
    bool m_authorizationRequired = false;
    bool m_canceled = false;
    bool m_finished = false;
};
