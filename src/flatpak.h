#pragma once
#include <QHash>
#include <QJsonArray>
#include <QString>
#include <functional>

struct FlatpakResult {
    bool success;
    QString message;
    bool canceled = false;
};

FlatpakResult flatpakTransaction(const QString &action, const QString &scope, const QString &remote,
                                const QStringList &refs, const QString &file,
                                const std::function<bool(const QString &)> &confirm,
                                const std::function<void(int, const QString &)> &progress);
QJsonArray flatpakUpdates(QString *error);
QHash<QString, QString> cachedFlatpakCommits(const QString &scope, const QString &remote);
QJsonObject flatpakPermissions(const QJsonObject &variant);
bool waylandSession();
QJsonObject flatpakPermissionEvidence(const QByteArray &metadata, bool installed, bool wayland = false);
