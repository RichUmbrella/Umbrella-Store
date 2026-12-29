#include <gio/gio.h>

#include "flatpak.h"
#include "catalog.h"

#include <QDir>
#include <QFile>
#include <QJsonObject>
#include <QLocale>
#include <QSet>
#include <QRegularExpression>
#include <QUrl>
#include <QStringList>

#if __has_include(<flatpak/flatpak.h>)
#include <flatpak/flatpak.h>
#else
// Public libflatpak C ABI used when the Fedora runtime is installed without development headers.
extern "C" {
struct FlatpakInstallation;
struct FlatpakTransaction;
struct FlatpakTransactionOperation;
struct FlatpakTransactionProgress;
struct FlatpakRef;
struct FlatpakInstalledRef;
enum FlatpakQueryFlags { FLATPAK_QUERY_FLAGS_ONLY_CACHED = 1, FLATPAK_QUERY_FLAGS_ALL_ARCHES = 4 };
FlatpakInstallation *flatpak_installation_new_user(GCancellable *, GError **);
FlatpakInstallation *flatpak_installation_new_system(GCancellable *, GError **);
FlatpakInstallation *flatpak_installation_new_system_with_id(const char *, GCancellable *, GError **);
GPtrArray *flatpak_get_system_installations(GCancellable *, GError **);
const char *flatpak_installation_get_id(FlatpakInstallation *);
GPtrArray *flatpak_installation_list_installed_refs_for_update(FlatpakInstallation *, GCancellable *, GError **);
GPtrArray *flatpak_installation_list_remote_refs_sync_full(FlatpakInstallation *, const char *, FlatpakQueryFlags,
                                                          GCancellable *, GError **);
const char *flatpak_ref_get_commit(FlatpakRef *);
char *flatpak_ref_format_ref(FlatpakRef *);
const char *flatpak_installed_ref_get_origin(FlatpakInstalledRef *);
const char *flatpak_installed_ref_get_appdata_name(FlatpakInstalledRef *);
FlatpakTransaction *flatpak_transaction_new_for_installation(FlatpakInstallation *, GCancellable *, GError **);
void flatpak_transaction_add_default_dependency_sources(FlatpakTransaction *);
void flatpak_transaction_set_no_interaction(FlatpakTransaction *, gboolean);
gboolean flatpak_transaction_add_install(FlatpakTransaction *, const char *, const char *, const char **, GError **);
gboolean flatpak_transaction_add_update(FlatpakTransaction *, const char *, const char **, const char *, GError **);
gboolean flatpak_transaction_add_uninstall(FlatpakTransaction *, const char *, GError **);
gboolean flatpak_transaction_add_install_bundle(FlatpakTransaction *, GFile *, GBytes *, GError **);
gboolean flatpak_transaction_add_install_flatpakref(FlatpakTransaction *, GBytes *, GError **);
gboolean flatpak_transaction_run(FlatpakTransaction *, GCancellable *, GError **);
GList *flatpak_transaction_get_operations(FlatpakTransaction *);
int flatpak_transaction_operation_get_operation_type(FlatpakTransactionOperation *);
const char *flatpak_transaction_operation_type_to_string(int);
const char *flatpak_transaction_operation_get_ref(FlatpakTransactionOperation *);
const char *flatpak_transaction_operation_get_remote(FlatpakTransactionOperation *);
guint64 flatpak_transaction_operation_get_download_size(FlatpakTransactionOperation *);
int flatpak_transaction_progress_get_progress(FlatpakTransactionProgress *);
const char *flatpak_transaction_progress_get_status(FlatpakTransactionProgress *);
}
#endif

namespace {
FlatpakInstallation *installation(const QString &scope, GError **error)
{
    if (scope == "user")
        return flatpak_installation_new_user(nullptr, error);
    if (scope == "system")
        return flatpak_installation_new_system(nullptr, error);
    return flatpak_installation_new_system_with_id(scope.toUtf8().constData(), nullptr, error);
}

QString takeError(GError *error)
{
    if (!error)
        return "Flatpak transaction failed";
    const auto message = QString::fromUtf8(error->message);
    g_error_free(error);
    return message;
}

struct Signals {
    const std::function<bool(const QString &)> &confirm;
    const std::function<void(int, const QString &)> &progress;
    bool declined = false;
};

gboolean ready(FlatpakTransaction *transaction, gpointer data)
{
    auto &callbacks = *static_cast<Signals *>(data);
    QStringList changes;
    auto operations = flatpak_transaction_get_operations(transaction);
    for (auto item = operations; item; item = item->next) {
        auto operation = static_cast<FlatpakTransactionOperation *>(item->data);
        const auto ref = QString::fromUtf8(flatpak_transaction_operation_get_ref(operation));
        const auto remote = QString::fromUtf8(flatpak_transaction_operation_get_remote(operation));
        const auto size = flatpak_transaction_operation_get_download_size(operation);
        const QString action = QString::fromUtf8(flatpak_transaction_operation_type_to_string(
            flatpak_transaction_operation_get_operation_type(operation)));
        const auto identity = ref.split('/');
        const auto name = identity.size() == 4 ? identity[1] : ref;
        const auto version = identity.size() == 4 ? " · " + identity[3] + " · " + identity[2] : QString();
        const auto label = action == "uninstall" ? QString("Remove") : action.left(1).toUpper() + action.sliced(1);
        changes << label + " " + name + version
                    + (remote.isEmpty() ? QString() : " · " + remote)
                    + (size ? " · " + QLocale().formattedDataSize(size) : QString());
    }
    g_list_free_full(operations, g_object_unref);
    callbacks.declined = !callbacks.confirm(changes.isEmpty() ? QString("No Flatpak changes are required.")
                                                            : changes.join('\n'));
    return !callbacks.declined;
}

void progressChanged(FlatpakTransactionProgress *progress, gpointer data)
{
    static_cast<Signals *>(data)->progress(flatpak_transaction_progress_get_progress(progress),
                                           QString::fromUtf8(flatpak_transaction_progress_get_status(progress)));
}

void newOperation(FlatpakTransaction *, FlatpakTransactionOperation *, FlatpakTransactionProgress *progress, gpointer data)
{
    g_signal_connect(progress, "changed", G_CALLBACK(progressChanged), data);
}
}

FlatpakResult flatpakTransaction(const QString &action, const QString &scope, const QString &remote,
                                const QStringList &refs, const QString &file,
                                const std::function<bool(const QString &)> &confirm,
                                const std::function<void(int, const QString &)> &progress)
{
    GError *error = nullptr;
    auto target = installation(scope, &error);
    if (!target)
        return {false, takeError(error)};
    auto transaction = flatpak_transaction_new_for_installation(target, nullptr, &error);
    g_object_unref(target);
    if (!transaction)
        return {false, takeError(error)};

    flatpak_transaction_set_no_interaction(transaction, false);
    if (action != "remove")
        flatpak_transaction_add_default_dependency_sources(transaction);
    bool added = true;
    if (action == "bundle") {
        auto local = g_file_new_for_path(QFile::encodeName(file).constData());
        added = flatpak_transaction_add_install_bundle(transaction, local, nullptr, &error);
        g_object_unref(local);
    } else if (action == "ref") {
        QFile input(file);
        if (!input.open(QIODevice::ReadOnly) || input.size() > 1024 * 1024) {
            g_object_unref(transaction);
            return {false, "Could not read the Flatpak reference file"};
        }
        const auto bytes = input.readAll();
        auto data = g_bytes_new(bytes.constData(), bytes.size());
        added = flatpak_transaction_add_install_flatpakref(transaction, data, &error);
        g_bytes_unref(data);
    } else {
        for (const auto &ref : refs) {
            const auto value = ref.toUtf8();
            if (action == "install")
                added = flatpak_transaction_add_install(transaction, remote.toUtf8().constData(), value.constData(), nullptr, &error);
            else if (action == "remove")
                added = flatpak_transaction_add_uninstall(transaction, value.constData(), &error);
            else
                added = flatpak_transaction_add_update(transaction, value.constData(), nullptr, nullptr, &error);
            if (!added)
                break;
        }
    }
    Signals callbacks{confirm, progress};
    g_signal_connect(transaction, "ready-pre-auth", G_CALLBACK(ready), &callbacks);
    g_signal_connect(transaction, "new-operation", G_CALLBACK(newOperation), &callbacks);
    // A .flatpakref can ask libflatpak to add a runtime remote. Explicitly allow only signed HTTPS references
    // via the file preview; dependency remotes requiring a separate decision are left to configured sources.
    const bool success = added && flatpak_transaction_run(transaction, nullptr, &error);
    g_object_unref(transaction);
    if (callbacks.declined) {
        g_clear_error(&error);
        return {false, "Flatpak transaction canceled", true};
    }
    return {success, success ? QString() : takeError(error)};
}

QJsonArray flatpakUpdates(QString *error)
{
    GError *failure = nullptr;
    auto systems = flatpak_get_system_installations(nullptr, &failure);
    QJsonArray result;
    if (!systems) {
        *error = takeError(failure);
        failure = nullptr;
        systems = g_ptr_array_new_with_free_func(g_object_unref);
    }
    auto user = flatpak_installation_new_user(nullptr, &failure);
    if (user)
        g_ptr_array_add(systems, user);
    else {
        *error = takeError(failure);
        failure = nullptr;
    }
    for (guint i = 0; i < systems->len; ++i) {
        auto scope = static_cast<FlatpakInstallation *>(g_ptr_array_index(systems, i));
        const auto id = QString::fromUtf8(flatpak_installation_get_id(scope));
        auto updates = flatpak_installation_list_installed_refs_for_update(scope, nullptr, &failure);
        if (!updates) {
            *error = takeError(failure);
            failure = nullptr;
            continue;
        }
        for (guint j = 0; j < updates->len; ++j) {
            auto ref = static_cast<FlatpakRef *>(g_ptr_array_index(updates, j));
            auto formatted = flatpak_ref_format_ref(ref);
            const auto full = QString::fromUtf8(formatted);
            g_free(formatted);
            const auto parts = full.split('/');
            if (parts.size() != 4)
                continue;
            auto installed = reinterpret_cast<FlatpakInstalledRef *>(ref);
            const auto name = QString::fromUtf8(flatpak_installed_ref_get_appdata_name(installed));
            result.append(QJsonObject{{"name", name.isEmpty() ? parts[1] : name}, {"iconName", parts[1]},
                {"format", "Flatpak"}, {"operationId", full}, {"arch", parts[2]}, {"branch", parts[3]},
                {"scope", scope == user ? QString("user") : (id.isEmpty() ? QString("system") : id)},
                {"source", QString::fromUtf8(flatpak_installed_ref_get_origin(installed))}});
        }
        g_ptr_array_unref(updates);
    }
    g_ptr_array_unref(systems);
    return result;
}

namespace {
QString keyString(GKeyFile *parsed, const char *group, const char *key)
{
    auto value = g_key_file_get_string(parsed, group, key, nullptr);
    const auto text = QString::fromUtf8(value);
    g_free(value);
    return text;
}

bool fromDomain(const QUrl &url, const QString &domain)
{
    return url.scheme() == "https" && url.userInfo().isEmpty()
        && (url.host() == domain || url.host().endsWith('.' + domain));
}
}

bool waylandSession()
{
    return qEnvironmentVariable("XDG_SESSION_TYPE") == "wayland" && !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY");
}

QHash<QString, QString> cachedFlatpakCommits(const QString &scope, const QString &remote)
{
    QHash<QString, QString> commits;
    auto target = installation(scope, nullptr);
    if (!target)
        return commits;
    const auto flags = static_cast<FlatpakQueryFlags>(FLATPAK_QUERY_FLAGS_ONLY_CACHED | FLATPAK_QUERY_FLAGS_ALL_ARCHES);
    auto refs = flatpak_installation_list_remote_refs_sync_full(target, remote.toUtf8().constData(), flags, nullptr, nullptr);
    if (refs) {
        for (guint i = 0; i < refs->len; ++i) {
            auto ref = static_cast<FlatpakRef *>(g_ptr_array_index(refs, i));
            auto name = flatpak_ref_format_ref(ref);
            commits.insert(QString::fromUtf8(name), QString::fromUtf8(flatpak_ref_get_commit(ref)));
            g_free(name);
        }
        g_ptr_array_unref(refs);
    }
    g_object_unref(target);
    return commits;
}

QJsonObject flatpakPermissionEvidence(const QByteArray &metadata, bool installed, bool wayland)
{
    auto parsed = g_key_file_new();
    if (!g_key_file_load_from_data(parsed, metadata.constData(), metadata.size(), G_KEY_FILE_NONE, nullptr) ||
        (!g_key_file_has_group(parsed, "Application") && !g_key_file_has_group(parsed, "Context"))) {
        g_key_file_unref(parsed);
        return {};
    }
    const auto values = [&](const char *key) {
        return keyString(parsed, "Context", key).split(';', Qt::SkipEmptyParts);
    };
    const auto possibleGrants = [&](const char *key) {
        QStringList grants;
        for (const auto &value : values(key)) {
            const auto grant = value.startsWith("if:") ? value.section(':', 1, 1) : value;
            if (!grant.isEmpty() && !grant.startsWith('!'))
                grants << grant;
        }
        return grants;
    };
    const auto fs = values("filesystems");
    const auto devices = possibleGrants("devices");
    const auto sockets = possibleGrants("sockets");
    const auto shared = values("shared");
    const auto features = possibleGrants("features");
    QStringList broad, limited, grants;
    bool hostExecution = false;
    if (devices.contains("all")) broad << "all devices";
    if (sockets.contains("x11")) broad << "direct X11 access";
    if (sockets.contains("session-bus") || sockets.contains("system-bus")) broad << "unrestricted D-Bus";
    if (sockets.contains("ssh-auth") || sockets.contains("gpg-agent")) broad << "host signing or authentication agent";
    if (sockets.contains("fallback-x11")) {
        if (wayland && values("sockets").contains("wayland") && values("sockets").contains("fallback-x11"))
            grants << "The X11 fallback is inactive when the Wayland socket is available.";
        else
            broad << "X11 fallback may give direct access to the display server";
    }
    if (devices.contains("input") || devices.contains("usb") || devices.contains("kvm"))
        limited << "access to selected host devices";
    if (features.contains("devel")) limited << "debugging capability";
    for (const auto &entry : fs) {
        if (entry.startsWith('!'))
            continue;
        const auto location = QDir::cleanPath(entry.section(':', 0, 0));
        const auto home = QDir::homePath();
        const auto withinHome = location.startsWith(home + '/') ? "~" + location.sliced(home.size()) : location;
        if (location == "host" || location == "host-os" || location == "host-etc" ||
            location == "home" || location == "~" || location == home || location == "xdg-config" ||
            location == "xdg-data" || location == "xdg-cache" || withinHome == "~/.config" ||
            withinHome == "~/.local/share" || withinHome == "~/.ssh" || withinHome.startsWith("~/.ssh/") ||
            withinHome == "~/.gnupg" || withinHome.startsWith("~/.gnupg/") ||
            location == "/" || location == "/home" || location == "xdg-run/gvfs" ||
            location == "xdg-run/gvfsd" || location == "xdg-run/docker.sock" ||
            location == "/run/docker.sock" || location.startsWith("/var/lib/containers"))
            broad << "broad filesystem access (" + location + ')';
        else
            limited << "access to selected paths";
    }
    for (const auto *bus : {"Session Bus Policy", "System Bus Policy"}) {
        gsize count = 0;
        auto policies = g_key_file_get_keys(parsed, bus, &count, nullptr);
        for (gsize i = 0; i < count; ++i) {
            const auto name = QString::fromUtf8(policies[i]);
            const auto grant = keyString(parsed, bus, policies[i]);
            if (grant != "talk")
                continue;
            if (name == "org.freedesktop.Flatpak" && QByteArrayView(bus) == "Session Bus Policy") {
                hostExecution = true;
                grants << "The Flatpak D-Bus service allows commands to run outside the sandbox.";
            } else if (name.contains('*') || name.startsWith("org.freedesktop.systemd1") || name == "org.freedesktop.secrets")
                broad << "sensitive D-Bus access (" + name + ')';
            else if (!name.startsWith("org.freedesktop.portal."))
                limited << "access to named D-Bus services";
        }
        g_strfreev(policies);
    }
    if (!fs.isEmpty()) grants << "Filesystem: " + fs.join(", ");
    if (!devices.isEmpty()) grants << "Devices: " + values("devices").join(", ");
    if (!sockets.isEmpty()) grants << "Sockets: " + values("sockets").join(", ");
    if (!shared.isEmpty()) grants << "Shared: " + shared.join(", ");
    g_key_file_unref(parsed);
    broad.removeDuplicates();
    limited.removeDuplicates();
    if (!broad.isEmpty())
        grants << "Broad grants: " + broad.join(", ");
    else if (!limited.isEmpty())
        grants << "Scoped grants: " + limited.join(", ");
    const auto context = installed ? QString("Installed Flatpak") : QString("Flatpak manifest");
    const QString access = hostExecution ? "bypass" : !broad.isEmpty() ? "broad" : limited.isEmpty() ? "restricted" : "scoped";
    return {{"concern", context + (grants.isEmpty() ? QString() : "\n" + grants.join('\n'))}, {"accessState", access}};
}

QJsonObject flatpakPermissions(const QJsonObject &variant)
{
    const auto scope = variant["scope"].toString();
    const auto remote = variant["remote"].toString();
    const auto ref = variant["operationId"].toString();
    const bool installed = variant["installed"].toBool();
    const auto option = scope == "system" || scope == "user" ? "--" + scope : "--installation=" + scope;
    const auto manifest = installed
        ? run("flatpak", {option, "info", "--show-commit", "--show-permissions", ref}, 12000)
        : run("flatpak", {option, "remote-info", "--show-commit", "--show-metadata", remote, ref}, 12000);
    if (!manifest.ok())
        return {};
    const auto newline = manifest.output.indexOf('\n');
    if (newline < 0)
        return {};
    const auto commit = QString::fromLatin1(manifest.output.first(newline)).trimmed();
    const auto expected = variant["commit"].toString();
    static const QRegularExpression fullCommit("^[a-f0-9]{64}$");
    if (!fullCommit.match(commit).hasMatch() || expected != commit)
        return {};
    const auto metadata = manifest.output.sliced(newline + 1);
    auto result = flatpakPermissionEvidence(metadata, installed, waylandSession());
    if (!variant["signedFlathub"].toBool() || result.isEmpty())
        return result;

    const auto app = ref.section('/', 1, 1);
    static const QRegularExpression vendorId(R"(^(com|org|net)\.([a-z0-9-]+)\.)");
    const auto vendor = vendorId.match(app);
    if (!vendor.hasMatch())
        return result;
    const QString domain = vendor.captured(2) + '.' + vendor.captured(1);
    if (!fromDomain(QUrl(variant["homepage"].toString()), domain))
        return result;
    auto payloadMetadata = metadata;
    if (installed) {
        const auto deployed = run("flatpak", {option, "info", "--show-commit", "--show-metadata", ref}, 12000);
        const auto end = deployed.output.indexOf('\n');
        if (!deployed.ok() || end < 0 || QString::fromLatin1(deployed.output.first(end)).trimmed() != commit)
            return result;
        payloadMetadata = deployed.output.sliced(end + 1);
    }
    auto parsed = g_key_file_new();
    if (g_key_file_load_from_data(parsed, payloadMetadata.constData(), payloadMetadata.size(), G_KEY_FILE_NONE, nullptr)) {
        const QUrl artifact(keyString(parsed, "Extra Data", "uri"));
        const auto checksum = keyString(parsed, "Extra Data", "checksum");
        if (keyString(parsed, "Application", "name") == app && fromDomain(artifact, domain)
            && fullCommit.match(checksum).hasMatch()) {
            result["publisherState"] = "flathub-vendor";
            result["publisher"] = "The signed Flathub manifest pins a SHA-256 payload from " + artifact.host()
                + ", the listed publisher’s domain";
        }
    }
    g_key_file_unref(parsed);
    return result;
}
