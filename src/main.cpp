#include "controller.h"

#include <QStyleHints>
#include <QApplication>
#include <KLocalizedQmlContext>
#include <QCommandLineParser>
#include <QDir>
#include <QFileOpenEvent>
#include <QIcon>
#include <QNetworkAccessManager>
#include <QNetworkDiskCache>
#include <QQmlNetworkAccessManagerFactory>
#include <iostream>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QSettings>
#include <QStandardPaths>

class StoreImageCache final : public QQmlNetworkAccessManagerFactory
{
public:
    QNetworkAccessManager *create(QObject *parent) override
    {
        auto manager = new QNetworkAccessManager(parent);
        auto cache = new QNetworkDiskCache(manager);
        cache->setCacheDirectory(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/artwork");
        cache->setMaximumCacheSize(96 * 1024 * 1024);
        manager->setCache(cache);
        return manager;
    }
};

class Marketplace final : public QApplication
{
public:
    using QApplication::QApplication;
    Controller *controller = nullptr;
protected:
    bool event(QEvent *event) override
    {
        if (controller && event->type() == QEvent::FileOpen) {
            controller->enqueue({static_cast<QFileOpenEvent *>(event)->url().toString()});
            return true;
        }
        return QApplication::event(event);
    }
};

int main(int argc, char **argv)
{
    Marketplace app(argc, argv);
    app.setApplicationName("fedora-marketplace");
    app.setApplicationDisplayName("Umbrella Store");
    app.setOrganizationName("FedoraMarketplace");
    app.setDesktopFileName("io.github.FedoraMarketplace");
    auto iconPaths = QIcon::themeSearchPaths();
    for (const auto &location : QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation))
        iconPaths << location + "/icons";
    iconPaths.removeDuplicates();
    QIcon::setThemeSearchPaths(iconPaths);
    if (QIcon::fallbackThemeName().isEmpty())
        QIcon::setFallbackThemeName(activeDesktop() == DesktopEnvironment::Gnome ? "Adwaita" : "breeze");
    const QIcon bundledIcon(QStringLiteral(":" MARKETPLACE_UI_PREFIX "/assets/io.github.FedoraMarketplace.png"));
    app.setWindowIcon(QIcon::fromTheme("io.github.FedoraMarketplace.Blue", bundledIcon));
    app.setApplicationVersion(MARKETPLACE_VERSION);

    QCommandLineParser parser;
    parser.setApplicationDescription("Find and manage software on Fedora desktop systems.");
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument("files", "Local packages or AppStream URLs to open.", "[files…]");
    const QCommandLineOption smoke("smoke-test",
        "Open the interface and exit. With one local package, verify its review opens and report the verdict.");
    parser.addOption(smoke);
    const QCommandLineOption uiSmokeTest("ui-smoke-test", "Load every page without starting catalog services and exit.");
    parser.addOption(uiSmokeTest);
    parser.process(app);
    const bool uiSmoke = parser.isSet(uiSmokeTest);
    const bool standalone = parser.isSet(smoke) || uiSmoke;
    QStringList files;
    for (const auto &arg : parser.positionalArguments())
        files << QUrl::fromUserInput(arg, QDir::currentPath(), QUrl::AssumeLocalFile).toString();
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        QQuickStyle::setStyle("org.kde.desktop");

    const auto socketName = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + "/fedora-marketplace-" + app.applicationVersion();
    QLocalSocket existing;
    if (!standalone) {
        existing.connectToServer(socketName);
        if (existing.waitForConnected(150)) {
            QByteArray payload;
            QDataStream stream(&payload, QIODevice::WriteOnly);
            stream << files;
            existing.write(payload);
            existing.waitForBytesWritten();
            return 0;
        }
    }

    const bool reviewSmoke = parser.isSet(smoke) && files.size() == 1 && QUrl(files.constFirst()).isLocalFile();
    Controller backend(nullptr, !uiSmoke && !reviewSmoke);
    app.controller = &backend;
    backend.setTheme(backend.theme());
    QObject::connect(app.styleHints(), &QStyleHints::colorSchemeChanged, &backend, [&backend] { backend.setTheme(backend.theme()); });
    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!standalone) {
        if (!server.listen(socketName) && existing.error() == QLocalSocket::ConnectionRefusedError) {
            QLocalServer::removeServer(socketName);
            server.listen(socketName);
        }
        QObject::connect(&server, &QLocalServer::newConnection, &backend, [&] {
            while (auto connection = server.nextPendingConnection()) {
                auto read = [connection, &backend] {
                    if (connection->bytesAvailable() > 256 * 1024) {
                        connection->disconnectFromServer();
                        return;
                    }
                    QDataStream stream(connection);
                    stream.startTransaction();
                    QStringList files;
                    stream >> files;
                    if (stream.commitTransaction()) {
                        backend.enqueue(files);
                        connection->disconnectFromServer();
                    }
                };
                QObject::connect(connection, &QLocalSocket::readyRead, connection, read);
                QObject::connect(connection, &QLocalSocket::disconnected, connection, &QObject::deleteLater);
                read();
            }
        });
    }

    StoreImageCache artwork;
    QQmlApplicationEngine engine;
    engine.setNetworkAccessManagerFactory(&artwork);
    engine.rootContext()->setContextProperty("market", &backend);
    KLocalization::setupLocalizedContext(&engine);
    bool qmlWarnings = false;
    QObject::connect(&engine, &QQmlEngine::warnings, &app, [&](const QList<QQmlError> &warnings) {
        qmlWarnings = qmlWarnings || !warnings.isEmpty();
        for (const auto &warning : warnings)
            std::cerr << warning.toString().toStdString() << '\n';
    });
    engine.setOutputWarningsToStandardError(false);
    engine.load(QUrl(QStringLiteral("qrc:" MARKETPLACE_UI_PREFIX "/qml/Main.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;
    if (standalone && engine.rootObjects().first()->property("title").toString() != app.applicationDisplayName()) {
        std::cerr << "Unexpected title in packaged UI\n";
        return 1;
    }
    if (uiSmoke) {
        const auto window = engine.rootObjects().first();
        window->setProperty("width", 720);
        window->setProperty("height", 560);
        QCoreApplication::processEvents();
        const auto sidebar = window->findChild<QQuickItem *>("browse-categories");
        const auto scrollbar = window->findChild<QQuickItem *>("category-scrollbar");
        if (!sidebar || !scrollbar || scrollbar->parentItem() != sidebar || scrollbar->height() <= 0
            || (!sidebar->property("mirrored").toBool()
                && qAbs(scrollbar->x() + scrollbar->width() - sidebar->width()) > 1)) {
            std::cerr << "Unexpected category scrollbar layout at minimum window size\n";
            return 1;
        }
        const auto addons = window->findChild<QObject *>("nav-plasma-addons");
        if (!addons || addons->property("visible").toBool() != backend.plasmaSession()) {
            std::cerr << "Unexpected Plasma add-ons navigation visibility\n";
            return 1;
        }
        QList<QPair<QString, QString>> tabs{{"Installed", "catalog-results"}, {"Browse", "catalog-results"},
            {"Settings", "preferences"}, {"Sources", "source-settings"}, {"Activity", "activity-page"}};
        if (backend.plasmaSession())
            tabs.emplaceBack("Plasma add-ons", "plasma-addons-page");
        const auto visible = [window](const QString &object) {
            const auto page = window->findChild<QQuickItem *>(object);
            return page && page->isVisible();
        };
        for (const auto &[tab, object] : tabs) {
            const auto navigated = QMetaObject::invokeMethod(window, "navigate", Q_ARG(QVariant, QVariant(tab)));
            QCoreApplication::processEvents();
            if (!navigated || window->property("activeTab") != tab || !visible(object)) {
                std::cerr << "Could not show tab: " << tab.toStdString() << '\n';
                return 1;
            }
        }
        // Load these views without fetching updates or creating a catalog result.
        const QList<QPair<QString, QString>> pages{{"detail", "package-details"}, {"updates", "software-updates"}};
        for (const auto &[view, object] : pages) {
            window->setProperty("layoutView", view);
            QCoreApplication::processEvents();
            if (!visible(object)) {
                std::cerr << "Missing page: " << view.toStdString() << '\n';
                return 1;
            }
        }
        stopBackgroundWork();
        return qmlWarnings ? 1 : 0;
    }
    if (reviewSmoke) {
        const auto dialog = engine.rootObjects().first()->findChild<QObject *>("local-package-review");
        QObject::connect(&backend, &Controller::localChanged, &app, [&, dialog] {
            if (backend.busy())
                return;
            const auto local = backend.localPackage();
            if (local.isEmpty()) {
                std::cerr << backend.status().toStdString() << '\n';
                app.exit(1);
                return;
            }
            std::cout << local.value("name").toString().toStdString() << '\n'
                      << local.value("verification").toString().section('\n', 0, 0).toStdString() << '\n';
            if (!dialog || !dialog->property("visible").toBool()) {
                std::cerr << "Package review dialog failed to open\n";
                app.exit(1);
                return;
            }
            app.exit(qmlWarnings || local.value("blocked").toBool() ? 1 : 0);
        });
        QTimer::singleShot(15000, &app, [&] {
            std::cerr << "Package review timed out\n";
            app.exit(1);
        });
    } else if (parser.isSet(smoke)) {
        QTimer::singleShot(7000, &app, &QApplication::quit);
    }
    backend.enqueue(files);
    const int result = app.exec();
    stopBackgroundWork();
    app.controller = nullptr;
    return result;
}
