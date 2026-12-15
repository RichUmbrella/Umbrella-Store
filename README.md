# Umbrella Store

Umbrella Store is a Qt 6 and Kirigami software manager for Fedora with KDE Plasma or GNOME. It finds, installs and updates software from Fedora RPMs, Flathub, the Snap Store, GitHub releases, firmware (fwupd) and Plasma add-ons, and hands the actual installs to PackageKit with DNF5, libflatpak, snapd, fwupd and KNewStuff.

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
- **Updates**, including offline RPM updates and Fedora release upgrades, with your desktop's normal authentication prompt.
- **Activity** keeps the last 300 installs, removals and downloads, searchable by date, package and outcome.
- Shows software made for your current desktop by default; Settings can widen this to apps made for the other desktop.

## Source code

The source code for this release was lost and is not in this repository. Only the binary RPM is published. If the source is recovered, it will be added here.

## License

GPL-3.0-or-later. See [LICENSE](LICENSE).
