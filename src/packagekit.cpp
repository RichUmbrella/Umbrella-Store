#include "packagekit.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusVariant>
#include <functional>

namespace {
const QString service = "org.freedesktop.PackageKit";
const QString root = "/org/freedesktop/PackageKit";
const QString transaction = service + ".Transaction";
const QString properties = "org.freedesktop.DBus.Properties";
constexpr uint notAuthorized = 48; // PK_ERROR_ENUM_NOT_AUTHORIZED

bool canRequestAuthorization(const QString &method, const QVariantList &arguments)
{
    if (method == "RefreshCache")
        return true;
    if (method != "InstallPackages" && method != "InstallFiles" && method != "RemovePackages"
        && method != "UpdatePackages" && method != "UpgradeSystem")
        return false;
    const auto flags = arguments.value(0).toULongLong();
    return !(flags & (PackageKit::Simulate | PackageKit::OnlyDownload));
}

bool requiresAuthorization(const QDBusMessage &reply)
{
    const auto name = reply.errorName();
    return name == transaction + ".RefusedByPolicy"
        || name == "org.freedesktop.DBus.Error.InteractiveAuthorizationRequired";
}
}

void PackageKit::call(QObject *context, const QString &destination, const QString &path,
                      const QString &interface, const QString &method, const QVariantList &arguments,
                      Reply reply, bool authorize)
{
    auto message = QDBusMessage::createMethodCall(destination, path, interface, method);
    message.setArguments(arguments);
    message.setInteractiveAuthorizationAllowed(authorize);
    const auto pending = QDBusConnection::systemBus().asyncCall(message, authorize ? 180000 : 30000);
    auto watcher = new QDBusPendingCallWatcher(pending, context);
    QObject::connect(watcher, &QDBusPendingCallWatcher::finished, context, [watcher, reply = std::move(reply)] {
        const auto response = watcher->reply();
        watcher->deleteLater();
        reply(response);
    });
}

namespace {
void requestRepositoryAuthorization(QObject *context, std::function<void(bool, const QString &)> complete)
{
    QDBusArgument subject;
    subject.beginStructure();
    subject << QStringLiteral("system-bus-name")
            << QVariantMap{{"name", QDBusConnection::systemBus().baseService()}};
    subject.endStructure();
    QDBusArgument details;
    details.beginMap(QMetaType::fromType<QString>(), QMetaType::fromType<QString>());
    details.endMap();
    const QString service = "org.freedesktop.PolicyKit1";
    const uint allowUserInteraction = 1;
    PackageKit::call(context, service, "/org/freedesktop/PolicyKit1/Authority", service + ".Authority", "CheckAuthorization",
         {QVariant::fromValue(subject), "io.github.FedoraMarketplace.install-repository-rpm",
          QVariant::fromValue(details), allowUserInteraction, QString()},
         [complete = std::move(complete)](const QDBusMessage &reply) {
        if (reply.type() == QDBusMessage::ErrorMessage || reply.arguments().isEmpty()) {
            complete(false, reply.errorMessage());
            return;
        }
        const auto result = qvariant_cast<QDBusArgument>(reply.arguments().constFirst());
        bool authorized = false;
        bool challenge = false;
        QMap<QString, QString> output;
        result.beginStructure();
        result >> authorized >> challenge >> output;
        result.endStructure();
        complete(authorized, {});
    }, true);
}

} // namespace

void PackageKit::authorizeRepositoryInstall(QObject *context, std::function<void(bool, const QString &)> complete)
{
    constexpr uint interactive = 3; // PK_AUTHORIZE_ENUM_INTERACTIVE
    call(context, service, root, service, "CanAuthorize", {"org.freedesktop.packagekit.package-install"},
         [context, complete = std::move(complete)](const QDBusMessage &reply) {
        if (reply.type() != QDBusMessage::ErrorMessage && !reply.arguments().isEmpty()
            && reply.arguments().constFirst().toUInt() == interactive) {
            // The backend will show its own password dialog.
            complete(true, {});
            return;
        }
        requestRepositoryAuthorization(context, complete);
    });
}

void PackageKit::offline(QObject *context, const QString &method, const QVariantList &arguments,
                         Reply reply, bool authorize)
{
    const auto interface = service + ".Offline";
    if (method == "GetAll")
        call(context, service, root, properties, method, {interface}, std::move(reply));
    else
        call(context, service, root, interface, method, arguments, std::move(reply), authorize);
}

PackageTransaction::PackageTransaction(QObject *parent) : QObject(parent) {}

void PackageTransaction::start(const QString &method, const QVariantList &arguments)
{
    m_method = method;
    m_arguments = arguments;
    startAttempt();
}

void PackageTransaction::startAttempt()
{
    PackageKit::call(this, service, root, service, "CreateTransaction", {}, [this](const QDBusMessage &reply) {
        if (reply.type() == QDBusMessage::ErrorMessage || reply.arguments().isEmpty()) {
            conclude(false, reply.errorMessage());
            return;
        }
        m_path = qvariant_cast<QDBusObjectPath>(reply.arguments().first()).path();
        if (m_path.isEmpty()) {
            conclude(false, "PackageKit returned an invalid transaction");
            return;
        }
        auto bus = QDBusConnection::systemBus();
        bus.connect(service, m_path, transaction, "Package", this, SLOT(reportPackage(uint,QString,QString)));
        bus.connect(service, m_path, transaction, "ErrorCode", this, SLOT(errorCode(uint,QString)));
        bus.connect(service, m_path, transaction, "Finished", this, SLOT(finished(uint,uint)));
        bus.connect(service, m_path, properties, "PropertiesChanged", this, SLOT(changed(QString,QVariantMap,QStringList)));
        if (m_canceled) {
            cancel();
            conclude(false, tr("Transaction canceled."));
            return;
        }
        const auto path = m_path;
        const QStringList hints{m_interactive ? "interactive=true" : "interactive=false"};
        PackageKit::call(this, service, path, transaction, "SetHints", {hints}, [this, path](const QDBusMessage &reply) {
            if (m_path != path || m_finished)
                return;
            if (m_canceled) {
                conclude(false, tr("Transaction canceled."));
                return;
            }
            if (reply.type() == QDBusMessage::ErrorMessage) {
                conclude(false, reply.errorMessage());
                return;
            }
            PackageKit::call(this, service, path, transaction, m_method, m_arguments, [this, path](const QDBusMessage &result) {
                if (m_path == path && !m_finished && result.type() == QDBusMessage::ErrorMessage)
                    conclude(false, result.errorMessage(), requiresAuthorization(result));
            }, m_interactive);
        });
    });
}

void PackageTransaction::disconnectAttempt()
{
    if (m_path.isEmpty())
        return;
    auto bus = QDBusConnection::systemBus();
    bus.disconnect(service, m_path, transaction, "Package", this, SLOT(reportPackage(uint,QString,QString)));
    bus.disconnect(service, m_path, transaction, "ErrorCode", this, SLOT(errorCode(uint,QString)));
    bus.disconnect(service, m_path, transaction, "Finished", this, SLOT(finished(uint,uint)));
    bus.disconnect(service, m_path, properties, "PropertiesChanged", this, SLOT(changed(QString,QVariantMap,QStringList)));
    m_path.clear();
}

void PackageTransaction::cancel()
{
    m_canceled = true;
    if (!m_path.isEmpty())
        PackageKit::call(this, service, m_path, transaction, "Cancel", {}, [](const auto &) {});
}

void PackageTransaction::changed(const QString &interface, const QVariantMap &values, const QStringList &)
{
    if (interface == transaction && values.contains("Percentage")) {
        const auto value = values.value("Percentage").toInt();
        emit progress(value <= 100 ? value : -1);
    }
}

void PackageTransaction::reportPackage(uint info, const QString &id, const QString &summary)
{
    emit package(info, id, summary);
}

void PackageTransaction::errorCode(uint code, const QString &message)
{
    m_error = message;
    m_authorizationRequired = code == notAuthorized;
}

void PackageTransaction::finished(uint exit, uint)
{
    conclude(exit == 1, m_error.isEmpty() && exit != 1 ? QString("PackageKit ended with status %1").arg(exit) : m_error,
             m_authorizationRequired);
}

void PackageTransaction::conclude(bool success, const QString &message, bool authorizationRequired)
{
    if (m_finished)
        return;
    disconnectAttempt();
    if (!success && authorizationRequired && !m_interactive && !m_canceled
        && canRequestAuthorization(m_method, m_arguments)) {
        m_interactive = true;
        m_authorizationRequired = false;
        m_error.clear();
        emit authorizationRequested();
        startAttempt();
        return;
    }
    m_finished = true;
    emit completed(success, message);
    deleteLater();
}
