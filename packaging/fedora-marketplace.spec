Name:           fedora-marketplace
Version:        0.1.26
Release:        1%{?dist}
Summary:        Umbrella Store software manager for Fedora desktops
License:        GPL-3.0-or-later
Source0:        %{name}-%{version}.tar.gz

BuildRequires:  cmake
BuildRequires:  gcc-c++
BuildRequires:  cmake(Qt6Widgets)
BuildRequires:  cmake(Qt6Quick)
BuildRequires:  cmake(Qt6QuickControls2)
BuildRequires:  cmake(Qt6Network)
BuildRequires:  cmake(Qt6DBus)
BuildRequires:  cmake(Qt6Concurrent)
BuildRequires:  cmake(Qt6Xml)
BuildRequires:  cmake(KF6I18n)
BuildRequires:  cmake(KF6ColorScheme)
BuildRequires:  cmake(KF6Config)
BuildRequires:  cmake(KF6GuiAddons)
BuildRequires:  pkgconfig(zlib)
BuildRequires:  pkgconfig(gio-unix-2.0)
BuildRequires:  flatpak-libs
BuildRequires:  dbus-daemon
BuildRequires:  desktop-file-utils
BuildRequires:  appstream
BuildRequires:  kf6-kirigami
BuildRequires:  kf6-kcmutils
BuildRequires:  kf6-kitemmodels
BuildRequires:  kf6-knewstuff
BuildRequires:  kf6-qqc2-desktop-style
BuildRequires:  qt6-qtsvg
BuildRequires:  plasma-breeze-common
Requires:       PackageKit
Requires:       polkit
Requires:       polkit-kde
Requires:       rpm
Requires:       appstream
Requires:       dnf5
Requires:       fedora-appstream-metadata
Requires:       flatpak
Requires:       fwupd
Requires:       curl
Requires:       kf6-kirigami
Requires:       kf6-kcmutils
Requires:       kf6-kitemmodels
Requires:       kf6-knewstuff
Requires:       kf6-qqc2-desktop-style
Requires:       qt6-qtdeclarative
Requires:       qt6-qtsvg
Requires:       plasma-breeze-common
Recommends:     qt6-qtimageformats
Recommends:     kf6-kimageformats

%description
Browse and compare software from configured RPM repositories, Flatpak
remotes, and publisher catalogs. Manage installs and system updates
through Fedora desktop services.

%prep
%autosetup

%build
%cmake
%cmake_build

%install
%cmake_install

%check
%ctest
desktop-file-validate %{buildroot}%{_datadir}/applications/io.github.FedoraMarketplace.desktop
appstreamcli validate --no-net %{buildroot}%{_datadir}/metainfo/io.github.FedoraMarketplace.metainfo.xml
smoke_directory=$(mktemp -d)
trap 'rm -rf -- "$smoke_directory"' EXIT
for smoke_desktop in KDE GNOME; do
    XDG_CURRENT_DESKTOP="$smoke_desktop" XDG_CONFIG_HOME="$smoke_directory/config" XDG_CACHE_HOME="$smoke_directory/cache" \
        XDG_DATA_HOME="$smoke_directory/data" QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software \
        %{buildroot}%{_bindir}/fedora-marketplace --ui-smoke-test
done

%files
%license LICENSE
%doc README.md
%{_bindir}/fedora-marketplace
%{_datadir}/applications/io.github.FedoraMarketplace.desktop
%{_datadir}/metainfo/io.github.FedoraMarketplace.metainfo.xml
%{_datadir}/polkit-1/actions/io.github.FedoraMarketplace.policy
%{_datadir}/icons/hicolor/*/apps/io.github.FedoraMarketplace.Blue.png

%changelog
* Mon Nov 30 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.26-1
- Refine navigation, package details, update states, and source management.
- Request system authentication for authorization failures and add Games → Emulators.
- Exercise valid and invalid local RPM reviews from the built binary on Plasma and GNOME settings.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.25-1
- Keep portable apps visible when their only desktop-specific metadata is a launcher category tag.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.24-1
- Show the highest trust rating across available package variants and list variants in trust order.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.23-1
- Preserve category scope and sidebar position when browsing.
- Keep package review actions visible and simplify Fedora offline update actions.
- Improve source layout, support diagnostics and per-desktop file association backups.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.22-1
- Anchor the category scrollbar at the edge of narrow sidebars.
- Filter third-party GNOME apps and desktop packages using their intended desktop.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.21-1
- Add hierarchical category navigation and refine app icon fallbacks.
- Match Browse to the current desktop and redesign Activity with dates and outcome filters.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.20-1
- Improve GNOME detection using session metadata and logind fallbacks.
- Add local Activity history for package transactions and downloads.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.19-1
- Detect KDE Plasma and GNOME and filter incompatible desktop packages.
- Improve AppStream artwork and README galleries with image fallbacks.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.18-1
- Expose source health, per-source retries and support diagnostics.
- Explain blocked installs and allow individual GitHub file downloads.
- Group updates by format and check the packaged interface at build time.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.17-1
- Keep visible software results in place during background catalog changes.
- Retain scroll positions across tabs and keep update status changes from resetting the updates list.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.16-1
- Rate each package variant using verified provenance and reviewed permissions.
- Show missing evidence in gray and confirmed verification failures in red.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.15-1
- Include Snap Store catalog and search matches in Browse.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.14-1
- Anchor the details scrollbar to the viewport edge.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.13-1
- Improve icon spacing in Plasma add-on cards.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.12-1
- Improve navigation, source discovery, update status, and keyboard access across the app.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.11-1
- Redesign Settings and clarify RPM review, release files, and GitHub retry timing.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.10-1
- Install a selected compatible RPM directly from its GitHub release.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.9-1
- Provide native Plasma launcher icon sizes and start RPM installs directly through PackageKit.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.8-1
- Use the updated blue umbrella-and-package icon throughout the application and desktop launcher.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.7-1
- Show GitHub results as releases are confirmed and keep scroll thumbs visible in long lists.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.6-1
- Blend compatible GitHub releases into Browse and add a per-app file explorer setting.
- Make Browse format counts use the same catalog as All formats.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.5-1
- Separate source settings, filter installed support packages, and launch installed apps.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.4-1
- Prevent the QML disk cache from reusing stale UI after upgrades.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.3-1
- Polish navigation and dialogs, stabilize filter menus, and reveal installed files.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.2-1
- Improve rating evidence, transaction previews, source labels, artwork, and removal.

* Sun Nov 29 2026 Umbrella Store contributors <fedora-marketplace@localhost> - 0.1.1-1
- Rename the app, refine its interface, and index catalogs off the GUI thread.

* Sun Nov 29 2026 Fedora Marketplace contributors <fedora-marketplace@localhost> - 0.1.0-1
- Initial package.
