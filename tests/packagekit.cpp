#include "packagekit.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusObjectPath>
#include <QDBusVirtualObject>
#include <QEventLoop>
#include <QTimer>
#include <iostream>

namespace {
const QString service = "org.freedesktop.PackageKit";
const QString root = "/org/freedesktop/PackageKit";
const QString transaction = service + ".Transaction";

enum class Outcome { Success, Authorization, AuthorizationAgain, AuthorizationReply, OrdinaryFailure };

class TestPackageKit final : public QDBusVirtualObject
{
public:
    QString introspect(const QString &) const override { return {}; }

    bool handleMessage(const QDBusMessage &request, const QDBusConnection &bus) override
    {
        if (request.member() == "CreateTransaction") {
            const auto path = root + "/transaction_" + QString::number(++pathNumber);
            bus.send(request.createReply(QVariant::fromValue(QDBusObjectPath(path))));
            return true;
        }
        if (request.member() == "SetHints") {
            hints.append(request.arguments().at(0).toStringList().contains("interactive=true"));
            bus.send(request.createReply());
            return true;
        }
        if (request.member() != method)
            return false;

        flags.append(request.isInteractiveAuthorizationAllowed());
        const bool first = flags.size() == 1;
        const bool authorized = outcome == Outcome::Success || (!first && outcome != Outcome::AuthorizationAgain);
        if (outcome == Outcome::AuthorizationReply && first) {
            bus.send(request.createErrorReply(transaction + ".RefusedByPolicy", "Test authorization refusal"));
            return true;
        }
        bus.send(request.createReply());
        if (!authorized) {
            auto error = QDBusMessage::createSignal(request.path(), transaction, "ErrorCode");
            error.setArguments({outcome == Outcome::OrdinaryFailure ? 5U : 48U, "Test failure"});
            bus.send(error);
        }
        auto finished = QDBusMessage::createSignal(request.path(), transaction, "Finished");
        finished.setArguments({authorized ? 1U : 2U, 0U});
        bus.send(finished);
        return true;
    }

    QString method;
    Outcome outcome = Outcome::Success;
    QList<bool> hints, flags;
private:
    int pathNumber = 0;
};
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const auto address = qgetenv("DBUS_SESSION_BUS_ADDRESS");
    if (address.isEmpty())
        return 1;
    qputenv("DBUS_SYSTEM_BUS_ADDRESS", address);
    auto bus = QDBusConnection::connectToBus(QString::fromUtf8(address), "packagekit-test-backend");
    TestPackageKit serviceObject;
    if (!bus.registerService(service) || !bus.registerVirtualObject(root, &serviceObject, QDBusConnection::SubPath))
        return 1;

    const auto run = [&](const QString &method, Outcome outcome, qulonglong flags, bool retry, bool success) {
        serviceObject.method = method;
        serviceObject.outcome = outcome;
        serviceObject.hints.clear();
        serviceObject.flags.clear();

        QEventLoop loop;
        auto client = new PackageTransaction(&loop);
        int prompts = 0;
        bool finished = false;
        bool result = false;
        QObject::connect(client, &PackageTransaction::authorizationRequested, &loop, [&] { ++prompts; });
        QObject::connect(client, &PackageTransaction::completed, &loop, [&](bool ok, const QString &) {
            finished = true;
            result = ok;
            loop.quit();
        });
        QTimer::singleShot(3000, &loop, &QEventLoop::quit);
        client->start(method, {flags, QStringList{"fixture;1;x86_64;test"}});
        loop.exec();
        const auto expected = retry ? QList<bool>{false, true} : QList<bool>{false};
        const bool passed = finished && result == success && prompts == (retry ? 1 : 0)
            && serviceObject.hints == expected && serviceObject.flags == expected;
        if (!passed)
            std::cerr << "Unexpected authorization handling for " << method.toStdString()
                      << " in scenario " << static_cast<int>(outcome) << '\n';
        return passed;
    };

    const bool passed = run("InstallFiles", Outcome::Success, 0, false, true)
        && run("InstallFiles", Outcome::Authorization, 0, true, true)
        && run("RemovePackages", Outcome::AuthorizationAgain, 0, true, false)
        && run("InstallPackages", Outcome::AuthorizationReply, 0, true, true)
        && run("InstallFiles", Outcome::OrdinaryFailure, 0, false, false)
        && run("RemovePackages", Outcome::Authorization, PackageKit::Simulate, false, false)
        && run("UpdatePackages", Outcome::Authorization, PackageKit::OnlyDownload, false, false)
        && run("Resolve", Outcome::Authorization, PackageKit::Installed, false, false);
    return passed ? 0 : 1;
}
