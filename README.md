# Umbrella Store

One place to find, compare, install and update software on Fedora, for KDE Plasma and GNOME.

Umbrella Store brings Fedora RPMs, Flatpaks, Snaps, AppImages and GitHub releases into one catalog, shows how trustworthy each package is before you install it, and also handles firmware updates and Plasma add-ons. It is a native C++20, Qt 6 and Kirigami app. The installs themselves go through PackageKit with DNF5, Flatpak, snapd, fwupd and KNewStuff.

![The Browse page, with a featured app, popular apps and the full catalog](docs/screenshots/browse.webp)

| | |
|---|---|
| ![An app page comparing RPM and Flatpak versions, each with its own trust rating](docs/screenshots/details.webp) | ![The Games category with its subcategories](docs/screenshots/games.webp) |
| ![The Sources page, where each repository can be switched on or off](docs/screenshots/sources.webp) | ![The Browse page in the light theme](docs/screenshots/light.webp) |

The screenshots show the current source code. Its redesigned interface is newer than the 0.1.26 RPM below.

## Install

The x86-64 RPM targets Fedora 45 Workstation (GNOME) and Fedora 45 KDE Plasma Desktop. Download it from [Releases](https://github.com/RichUmbrella/Umbrella-Store/releases), then run this from the folder that holds it:

```sh
sudo dnf install ./umbrella-store-0.1.26-1.fc45.x86_64.rpm
```

Open **Umbrella Store** from the application launcher.

## Features

- **Browse** all sources in one catalog, sorted by popularity or name, with categories such as **Games → Emulators**. Search by app name, `owner/repo`, or a GitHub URL.
- **Shields** rate every package variant from its source, signature checks, publisher evidence and permissions: green (official or verified), blue, amber, gray (no evidence) and red (failed check, install blocked).
- **Open package…**, drag-and-drop or **Open With** installs local RPMs, Flatpak bundles and Flatpak references after a review.
- **Downloads** of GitHub release files are checked against published SHA-256 digests when available.
- **Updates** for every format in one list, with **Update all**, offline RPM updates and Fedora release upgrades, using your desktop's normal authentication prompt.
- **Activity** keeps the last 300 installs, removals and downloads, searchable by date, package and outcome.
- Shows software made for your current desktop by default; Settings can widen this to apps made for the other desktop.

## Build from source

On Fedora 45, from a clone of this repository:

```sh
sudo dnf install rpm-build dnf5-plugins cpio
sudo dnf builddep packaging/fedora-marketplace.spec
packaging/build-rpm.sh
```

The script builds the RPM, runs the tests and puts the packages in `dist/`. The package and command are called `fedora-marketplace`.

For development, build and test in place:

```sh
cmake -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
```

| Folder | Contents |
|---|---|
| `src/` | Catalog, trust checks, installs and updates (C++) |
| `qml/` | Interface (Qt Quick, Kirigami) |
| `tests/` | Catalog and PackageKit authorization tests |
| `packaging/` | RPM spec, desktop entry, AppStream data and build script |

## License

GPL-3.0-or-later. See [LICENSE](LICENSE).
