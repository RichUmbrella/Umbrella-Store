#pragma once

#include <QJsonArray>
#include <QJsonObject>

// AppImages live in ~/Applications. Each one's menu entry also records where it came from,
// so there is no separate list that can disagree with what is on disk.
QString appImageLauncher(const QByteArray &embedded, const QString &path, const QString &icon,
                         const QJsonObject &app, bool fuse = true);
// Moves a verified download into place and adds it to the app menu. Returns an error, or nothing on success.
QString installAppImage(const QString &download, const QJsonObject &app);
QString removeAppImage(const QString &id);
QJsonArray installedAppImages();
// The asset that replaces the installed one, or an empty object if there is no newer release.
QJsonObject appImageUpdate(const QJsonObject &installed, const QJsonArray &assets);
