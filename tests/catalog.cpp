#include "../src/appimage.h"
#include "../src/catalog.h"
#include "../src/flatpak.h"
#include <QGuiApplication>
#include <QDate>
#include <QDir>
#include <QTemporaryDir>
#include <QSysInfo>
#include <QTemporaryFile>
#include <iostream>

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    int failures = 0;
    auto expect = [&](bool result, const char *message) {
        if (!result) {
            std::cerr << message << '\n';
            ++failures;
        }
    };
    const auto expectRating = [&](const QJsonObject &evidence, const QString &level, QJsonValue score, const char *message) {
        const auto rating = shield(evidence);
        expect(rating["level"] == level && rating["score"] == score, message);
    };
    expectRating({}, "Gray", QJsonValue::Null, "Missing evidence is gray without a numeric score");
    expectRating({{"stars", 150000}, {"license", "MIT"}, {"integrity", "Legacy cached text"}},
                 "Gray", QJsonValue::Null, "Popularity, licensing and legacy text carry no trust points");
    const QJsonObject fedora{{"format", "RPM"}, {"signatureState", "enforced"}, {"officialFedora", true}};
    expectRating(fedora, "Green", 9, "An official Fedora RPM is green with native desktop access");
    QJsonObject untrustedRepo = fedora;
    untrustedRepo["officialFedora"] = false;
    expectRating(untrustedRepo, "Blue", 6, "Another RPM repository with signing enforced is blue");
    untrustedRepo["signatureState"] = "disabled";
    expectRating(untrustedRepo, "Amber", 2, "Disabled repository signing is low trust");
    expectRating({{"format", "RPM"}, {"signatureState", "verified"}}, "Blue", 6, "A locally verified RPM is blue");
    expectRating({{"format", "RPM"}, {"signatureState", "unsigned"}}, "Amber", 3, "An unsigned RPM is amber");
    expectRating({{"format", "RPM"}, {"signatureState", "unknown-key"}}, "Amber", 2, "An unknown signer is amber");
    using Desktop = DesktopEnvironment;
    expect(desktopEnvironment("KDE") == Desktop::Plasma && desktopEnvironment({}, "/usr/share/wayland-sessions/plasma.desktop") == Desktop::Plasma,
           "KDE session is detected from XDG names and launchers");
    expect(desktopEnvironment("ubuntu:GNOME") == Desktop::Gnome && desktopEnvironment({}, "gnome-classic") == Desktop::Gnome,
           "GNOME variants and composite session names are recognized");
    expect(desktopEnvironment("X-Cinnamon:GNOME", "gnome") == Desktop::Unknown,
           "A separate desktop does not inherit GNOME's shell compatibility");
    expect(desktopEnvironment("Vendor session", "gnome-wayland") == Desktop::Gnome
        && desktopEnvironment(" Fedora ; GNOME-Classic ") == Desktop::Gnome,
        "Unrecognized branding and alternate desktop name separators still allow GNOME detection");
    expect(desktopEnvironment("Budgie:GNOME", "gnome") == Desktop::Unknown
        && desktopEnvironment("KDE", "gnome") == Desktop::Plasma,
        "Explicit desktop identity takes precedence over fallback session names");
    expect(!supportsDesktop({{"format", "RPM"}, {"package", "plasma-welcome"}}, Desktop::Gnome)
        && supportsDesktop({{"format", "RPM"}, {"package", "plasma-discover"}}, Desktop::Gnome),
        "Session-specific Plasma helpers are distinguished from portable applications");
    const QJsonObject shellExtension{{"format", "RPM"}, {"package", "gnome-shell-extension-dash-to-dock"}};
    const QJsonObject widget{{"format", "RPM"}, {"package", "plasma-applet-weather-widget"}};
    expect(supportsDesktop(shellExtension, Desktop::Gnome) && !supportsDesktop(shellExtension, Desktop::Plasma)
        && supportsDesktop(widget, Desktop::Plasma) && !supportsDesktop(widget, Desktop::Gnome),
        "Shell-specific integration packages are filtered on the other desktop");
    expect(supportsDesktop(shellExtension, Desktop::Unknown)
        && supportsDesktop({{"id", "org.gnome.Calculator"}, {"package", "gnome-calculator"}, {"format", "RPM"}}, Desktop::Plasma)
        && supportsDesktop({{"id", "org.kde.krita"}, {"package", "krita"}, {"format", "RPM"}}, Desktop::Gnome),
        "Unknown sessions and cross-desktop apps remain visible");
    expect(!supportsDesktop({{"onlyShowIn", QJsonArray{"gnome"}}}, Desktop::Plasma)
        && !supportsDesktop({{"notShowIn", QJsonArray{"gnome"}}}, Desktop::Gnome),
        "Installed desktop entry restrictions are respected");
    expect(!supportsDesktop({{"id", "com.mattjakeman.ExtensionManager"}, {"format", "Flatpak"}}, Desktop::Plasma),
           "Flatpak Extension Manager requires GNOME even without a GNOME category");
    expect(!prefersDesktop({{"id", "org.gnome.Snapshot"}}, Desktop::Plasma)
        && !prefersDesktop({{"id", "org.gnome.Boxes.desktop"}}, Desktop::Plasma)
        && !prefersDesktop({{"id", "org.gnome.Calculator.desktop"}}, Desktop::Plasma)
        && prefersDesktop({{"id", "org.gnome.Calculator.desktop"}}, Desktop::Gnome),
        "Native GNOME apps are recognized for desktop-specific browsing");
    expect(!prefersDesktop({{"id", "org.kde.kalk"}}, Desktop::Gnome)
        && prefersDesktop({{"id", "org.example.Player"}, {"categories", QJsonArray{"GTK", "Qt"}}}, Desktop::Plasma),
        "The chosen desktop changes targeting while toolkits alone do not");
    expect(!prefersDesktop({{"package", "gnome-new-project"}}, Desktop::Plasma)
        && !prefersDesktop({{"format", "Snap"}, {"desktopProject", "gnome"}}, Desktop::Plasma)
        && !prefersDesktop({{"homepage", "https://apps.gnome.org/example"}}, Desktop::Plasma)
        && !prefersDesktop({{"upstream", "gnome/new-app"}}, Desktop::Plasma),
        "GNOME affiliation uses broad package, publisher, website and upstream metadata");
    expect(!prefersDesktop({{"id", "page.tesk.Refine"}, {"summary", "Tweak various aspects of GNOME"}}, Desktop::Plasma)
        && !prefersDesktop({{"id", "app.drey.Biblioteca"}, {"summary", "Read GNOME documentation offline"}}, Desktop::Plasma)
        && !prefersDesktop({{"id", "org.example.Player"}, {"summary", "GNOME-native audio player"}}, Desktop::Plasma)
        && !prefersDesktop({{"package", "libgnomecanvas-devel"}}, Desktop::Plasma)
        && !prefersDesktop({{"package", "rust-gtk4+gnome_42-devel"}}, Desktop::Plasma),
        "Unknown publishers can target GNOME through their descriptions or package markers");
    expect(!prefersDesktop({{"summary", "GNOME Crosswords Thumbnailer"}}, Desktop::Plasma)
        && !prefersDesktop({{"summary", "A gnome camera application for phones"}}, Desktop::Plasma)
        && !prefersDesktop({{"summary", "Loginized Gnome GDM Login Theme Manager"}}, Desktop::Plasma),
        "GNOME-targeted summaries do not need a literal 'for GNOME' suffix");
    expect(prefersDesktop({{"summary", "Screenshot tool. Works on GNOME and KDE Plasma."}}, Desktop::Plasma)
        && prefersDesktop({{"summary", "Wallpapers for GNOME and KDE"}}, Desktop::Plasma)
        && prefersDesktop({{"summary", "GTK-based PDF viewer"}}, Desktop::Plasma),
        "Cross-desktop announcements and GTK alone do not select the GNOME catalog");
    const QJsonObject sober{{"id", "org.vinegarhq.Sober"}, {"upstream", "vinegarhq/sober"},
        {"summary", "Play, chat & explore on Roblox"}, {"categories", QJsonArray{"GNOME", "GTK", "Game"}}};
    const QJsonObject qtUtility{{"id", "org.example.Utility"}, {"categories", QJsonArray{"KDE", "Qt", "Utility"}}};
    expect(prefersDesktop(sober, Desktop::Plasma) && prefersDesktop(qtUtility, Desktop::Gnome),
        "Launcher category tags alone do not hide portable software on another desktop");
    auto integration = sober;
    integration["requiredDesktops"] = QJsonArray{"gnome"};
    expect(!supportsDesktop(integration, Desktop::Plasma) && supportsDesktop(integration, Desktop::Gnome),
        "Explicit GNOME requirements still restrict software to GNOME");
    const QString digest = "sha256:" + QString(64, 'a');
    QJsonObject github{{"format", "GitHub"}, {"stars", 1500000}, {"assets", QJsonArray{QJsonObject{{"digest", digest}}}}};
    expectRating(github, "Amber", 4, "Complete GitHub digest coverage stays amber");
    github["assets"] = QJsonArray{QJsonObject{{"digest", digest}}, QJsonObject{{"digest", "sha256:1234"}}};
    expectRating(github, "Amber", 3, "An incomplete or malformed GitHub digest lowers its score");
    github["verificationFailed"] = true;
    expectRating(github, "Red", 0, "A confirmed GitHub digest mismatch overrides other evidence");
    QJsonObject snap{{"format", "Snap"}, {"signatureState", "enforced"},
                     {"publisherState", "snap-verified"}, {"accessState", "strict"}};
    expectRating(snap, "Blue", 7, "A verified strict Snap is blue");
    snap["accessState"] = "broad";
    expectRating(snap, "Amber", 4, "Classic Snap confinement lowers the score");
    snap["accessState"] = "bypass";
    expectRating(snap, "Amber", 3, "Snap devmode lowers the score further");
    expect(upstream("https://github.com/KDE/discover/issues") == "kde/discover", "Explicit GitHub repository link");
    expect(upstream("https://github.com.example.org/KDE/discover").isEmpty(), "GitHub host must match");
    expect(githubRepositoryQuery(" Owner/Project ") == "owner/project"
        && githubRepositoryQuery("https://github.com/Owner/Project.git/releases") == "owner/project"
        && githubRepositoryQuery("https://github.com.example.org/Owner/Project").isEmpty(),
        "Search accepts repository slugs and GitHub URLs");
    const auto asset = [](const QString &name, const QString &tag = "v1") {
        return QJsonObject{{"name", name}, {"url", "https://api.github.com/repos/Owner/Project/releases/assets/1"}, {"browser_download_url", "https://github.com/Owner/Project/releases/download/" + tag + '/' + name},
                           {"state", "uploaded"}, {"digest", "sha256:abcd"}};
    };
    auto supportsFedora = asset("project-1.x86_64.rpm");
    supportsFedora["label"] = "RPM for all supported Fedora releases";
    const QJsonArray mixedAssets{
        asset("project-1.fc45.x86_64.rpm"), asset("project-1.fc44.x86_64.rpm"),
        asset("project-1.fc45.aarch64.rpm"), asset("project-1.fc45.src.rpm"),
        asset("project-debuginfo-1.fc45.x86_64.rpm"), asset("project-1.x86_64.rpm"), supportsFedora,
        asset("project-1.fc45.noarch.rpm"), asset("project-linux-x86-64.AppImage"),
        asset("project-linux-x86_64.AppImage", "v2"), asset("project-linux.AppImage"),
        asset("project-linux-aarch64.AppImage"), asset("project-windows-x64.AppImage"),
        asset("project-x86_64.flatpak"), asset("project-x86_64.flatpakref"),
        asset("project-x86_64.deb"), asset("project-linux-x86_64.tar.gz"), asset("project-linux-x86_64.AppImage.zsync")};
    const auto eligible = eligibleReleaseAssets(mixedAssets, "owner/project", "v1", "x86_64", 45);
    expect(eligible.size() == 5, "Mixed assets keep compatible Fedora RPMs, AppImages, and Flatpak bundles only");
    expect(eligible.first().toObject()["digest"] == "sha256:abcd"
        && eligibleReleaseAssets(eligible, "owner/project", "v1", "x86_64", 45) == eligible,
        "Downloads revalidate the displayed files and retain their digests");
    expect(eligibleReleaseAssets(mixedAssets, "owner/project", "v1", "aarch64", 45).size() == 3,
        "An alternate host architecture gets its own files and the compatible noarch RPM");
    expect(eligibleReleaseAssets(mixedAssets, "owner/project", "v1", "x86_64", 44).size() == 4,
        "An RPM target uses the current Fedora release");
    const auto firstLaunch = featuredGithub(false);
    if (QSysInfo::currentCpuArchitecture() == "x86_64")
        expect(firstLaunch.rows.size() == 3, "The bundled first-launch list has all three x86-64 featured apps");
    const auto artworkFromReadme = readmeArtwork(
        "![badge](https://img.shields.io/foo.png)\n<img alt='App logo' src='/assets/logo.svg'>\n"
        "![Screenshot](doc/screenshot.webp)\n![Sponsor logo](https://publisher.example/sponsor.svg)",
        QUrl("https://raw.githubusercontent.com/owner/project/main/README.md"));
    expect(artworkFromReadme["icon"] == "https://raw.githubusercontent.com/owner/project/main/assets/logo.svg"
        && artworkFromReadme["screenshots"].toArray() == QJsonArray{"https://raw.githubusercontent.com/owner/project/main/doc/screenshot.webp"},
        "Publisher README artwork resolves relative links and skips badges and sponsor logos");
    expect(readmeArtwork("![build status](https://img.shields.io/build.svg)",
        QUrl("https://raw.githubusercontent.com/owner/project/main/README.md")).isEmpty(),
        "Missing publisher artwork leaves the fallback icon and an empty screenshot section");
    const auto gallery = readmeArtwork(
        "## Screenshots\n![Main window][gallery]\n"
        "<img data-src='https://github.com/user-attachments/assets/fixture' alt='Settings window'>\n"
        "```md\n![fake preview](example.png)\n```\n"
        "## Sponsors\n![Sponsor logo](donors.png)\n"
        "[gallery]: /media/window.webp\n",
        QUrl("https://raw.githubusercontent.com/owner/project/feature/ui/docs/README.md"), "docs/README.md");
    expect(gallery["screenshots"] == QJsonArray{"https://raw.githubusercontent.com/owner/project/feature/ui/media/window.webp",
        "https://github.com/user-attachments/assets/fixture"} && !gallery.contains("icon"),
        "README galleries resolve reference links and uploads while ignoring code and sponsor images");

    QTemporaryDir catalogFixture;
    if (catalogFixture.isValid()) {
        const auto path = catalogFixture.filePath("catalog.xml");
        const auto iconPath = catalogFixture.filePath("icons/64x64@2/sample.png");
        QDir().mkpath(QFileInfo(iconPath).absolutePath());
        QFile icon(iconPath);
        QFile catalog(path);
        if (icon.open(QIODevice::WriteOnly) && catalog.open(QIODevice::WriteOnly)) {
            icon.close();
            catalog.write(R"(<components media_baseurl="https://media.example.org/catalog">
                <component type="desktop-application"><id>org.example.App</id><name>Sample</name>
                    <requires><id>org.gnome.Shell</id></requires>
                    <icon type="cached" width="64" height="64" scale="2">sample.png</icon>
                    <icon type="remote" width="128" height="128">icons/sample.png</icon>
                    <screenshots>
                        <screenshot><image type="source">images/second.png</image></screenshot>
                        <screenshot type="default">
                            <image type="source">images/main.png</image>
                            <image type="thumbnail" width="720">images/main-720.png</image>
                            <image type="thumbnail" width="360">images/main-360.png</image>
                        </screenshot>
                        <screenshot><image type="source">images/second.png</image></screenshot>
                    </screenshots>
                </component></components>)");
            catalog.close();
            const auto row = appStreamCatalog({path}, false).value("org.example.App");
            const QString firstShot = "https://media.example.org/catalog/images/main.png";
            expect(row["icon"] == QUrl::fromLocalFile(iconPath).toString()
                && row["iconFallback"] == "https://media.example.org/catalog/icons/sample.png",
                "AppStream loads HiDPI icons and keeps a remote alternate");
            expect(row["screenshots"] == QJsonArray{firstShot, "https://media.example.org/catalog/images/second.png"}
                && row["screenshotFallbacks"].toObject().value(firstShot).toArray() == QJsonArray{
                    "https://media.example.org/catalog/images/main-720.png", "https://media.example.org/catalog/images/main-360.png"},
                "AppStream orders and deduplicates screenshots with their alternatives");
            expect(supportsDesktop(row, Desktop::Gnome) && !supportsDesktop(row, Desktop::Plasma),
                "AppStream shell requirements constrain the desktop");
        } else {
            expect(false, "AppStream fixture files must be writable");
        }
    } else {
        expect(false, "AppStream fixture directory must be writable");
    }
    const auto rows = appImages({QJsonObject{{"name", "Sample"}, {"links", QJsonArray{
        QJsonObject{{"type", "GitHub"}, {"url", "owner/sample"}}}}}});
    expect(rows.size() == 1 && rows.at(0).toObject()["url"] == "https://github.com/owner/sample/releases",
           "AppImage listing works without artwork or a direct asset");
    const auto popular = flathubPopularity(QJsonArray{QJsonObject{{"app_id", "org.example.Top"}},
        QJsonObject{}, QJsonObject{{"app_id", "org.example.Top"}}, QJsonObject{{"app_id", "org.example.Other"}}});
    expect(popular.size() == 2 && popular.at(0).toObject()["id"] == "org.example.Top"
        && popular.at(1).toObject()["rank"] == 2, "Flathub ordering survives missing and duplicate entries");
    expect(catalogSummary("<p>Lift off</p><ul><li>Land safely &amp; refuel</li></ul>") == "Lift off Land safely & refuel",
           "Catalog rows convert external HTML to a single plain-text line");
    const auto artwork = QString("https://appimage.github.io/database/Example/icons/64x64/logo.png");
    expect(appImageArtwork("Example/icons/64x64/logo.png") == artwork &&
           appImageArtwork("https://appimage.github.io/Example/icons/64x64/logo.png") == artwork,
           "AppImageHub artwork resolves relative and previously cached links to the catalog assets");
    expect(sourceLabel("rpm:copr:copr.fedorainfracloud.org:owner:Project", {}) == "COPR · owner/Project",
           "COPR labels hide the repeated service domain");
    expect(sourceLabel("flatpak:system:fedora", {}) != sourceLabel("rpm:fedora", {}),
           "Sources with similar names identify RPM and Flatpak distinctly");
    QJsonArray resolved{QJsonObject{{"operationId", "sample;2-1.fc45;i686;installed:updates"}},
                        QJsonObject{{"operationId", "sample;1-1.fc45;x86_64;installed:updates"}},
                        QJsonObject{{"operationId", "sample;2-1.fc45;x86_64;installed:updates"}}};
    expect(installedRpmId("sample;0:2-1.fc45;x86_64;updates", resolved) == "sample;2-1.fc45;x86_64;installed:updates",
           "Removal resolves the exact version and architecture to the PackageKit ID");
    expect(installedRpmId("sample;3-1.fc45;x86_64;updates", resolved).isEmpty(),
           "A vanished version cannot be replaced with another version during removal");
    const auto restricted = flatpakPermissionEvidence("[Context]\nsockets=wayland;\ndevices=dri;\n", false);
    expect(restricted["accessState"] == "restricted", "Wayland and graphics access can be restricted");
    const auto scoped = flatpakPermissionEvidence(
        "[Context]\nsockets=wayland;fallback-x11;\nfilesystems=xdg-download:ro;\n[System Bus Policy]\norg.freedesktop.UPower=talk\n", false, true);
    expect(scoped["accessState"] == "scoped", "Limited D-Bus and scoped file access remain scoped with an inactive X11 fallback");
    const auto onWayland = flatpakPermissionEvidence("[Context]\nsockets=wayland;fallback-x11;\ndevices=dri;\n", false, true);
    expect(onWayland["accessState"] == "restricted", "A Wayland app can earn full confinement credit when its X11 fallback is inactive");
    const auto broad = flatpakPermissionEvidence(
        "[Context]\nsockets=x11;\ndevices=all;\nfilesystems=home;\n", false);
    expect(flatpakPermissionEvidence("[Context]\nsockets=fallback-x11;wayland;\n", true)["accessState"] == "broad",
           "A possible direct X11 fallback counts as broad access");
    expect(flatpakPermissionEvidence("[Context]\nfilesystems=~/.ssh:ro;\n", false)["accessState"] == "broad",
           "Reading host SSH credentials counts as broad access");
    const auto conditional = flatpakPermissionEvidence(
        "[Context]\nsockets=wayland;if:x11:has-settings-key;\ndevices=if:all:feature-enabled;\n", false, true);
    expect(conditional["accessState"] == "broad", "Potential conditional host grants are assessed");
    QJsonObject flathub{{"format", "Flatpak"}, {"signatureState", "enforced"}, {"signedFlathub", true},
                         {"publisherState", "flathub-verified"}};
    expectRating(flathub, "Blue", 7, "A verified Flathub publisher stays blue until permissions are reviewed");
    flathub["accessState"] = restricted["accessState"];
    expectRating(flathub, "Green", 10, "A verified Flathub publisher with restrictive grants reaches ten");
    flathub["accessState"] = scoped["accessState"];
    expectRating(flathub, "Green", 8, "A verified Flathub publisher with scoped grants is green");
    flathub["accessState"] = broad["accessState"];
    expectRating(flathub, "Blue", 6, "Broad grants lower a verified Flatpak rating");
    expectRating({{"format", "Flatpak"}, {"accessState", "broad"}}, "Amber", 1,
                 "Known risky permissions can be rated even if provenance is unavailable");
    const auto hostExecution = flatpakPermissionEvidence(
        "[Application]\nname=org.example.App\n[Session Bus Policy]\norg.freedesktop.Flatpak=talk\n", false);
    flathub["accessState"] = hostExecution["accessState"];
    expectRating(flathub, "Amber", 4, "An explicit Flatpak sandbox bypass caps the rating at four");
    flathub["verificationFailed"] = true;
    expectRating(flathub, "Red", 0, "A confirmed signature failure overrides verification and permissions");
    QTemporaryFile described;
    if (described.open()) {
        described.write("<components><component type=\"desktop-application\"><id>org.example.App</id><name>App</name>"
                        "<description><p>First\n    line.</p><p>Second.</p><ul><li>One</li><li>Two</li></ul></description></component></components>");
        described.flush();
        expect(appStreamCatalog({described.fileName()}, false).value("org.example.App")["description"].toString()
                   == QString::fromUtf8("First line.\n\nSecond.\n\n• One\n• Two"),
               "Descriptions keep their paragraphs and lists");
    }
    QTemporaryFile metadata;
    if (metadata.open()) {
        metadata.write("<component><releases><release version=\"46\" type=\"stable\" date=\"2999-01-01\"/>"
                       "<release version=\"45\" type=\"stable\" date=\"2026-11-03\"/>"
                       "<release version=\"44\" type=\"stable\" date=\"2026-04-28\"/>"
                       "</releases></component>");
        metadata.flush();
        expect(releaseTarget(metadata.fileName(), 44) == "45" || QDate::currentDate() < QDate(2026, 11, 3),
               "Fedora 44 can detect Fedora 45 after the release date");
        expect(releaseTarget(metadata.fileName(), 45).isEmpty(), "Future releases are not offered");
    }
    QTemporaryDir home;
    qputenv("HOME", QFile::encodeName(home.path()));
    qputenv("XDG_DATA_HOME", QFile::encodeName(home.path() + "/data"));
    const auto launcher = appImageLauncher("[Desktop Entry]\nName=Tool\nExec=\"my app\" --flag %U\nTryExec=tool\nHidden=true\n"
                                           "[Desktop Action New]\nName=Other\nExec=evil\n", "/a b/100%.AppImage", "", {{"upstream", "o/r"}});
    expect(launcher.contains("\nExec=\"/a b/100%%.AppImage\" --flag %U\n") && launcher.contains("\nName=Tool\n")
               && !launcher.contains("evil") && !launcher.contains("Hidden"),
           "An AppImage launcher runs the installed file with the app's own options");
    QDir().mkpath(home.path() + "/Applications");
    const auto put = [&](const QString &path, const QByteArray &data) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
    };
    const auto existing = home.path() + "/Applications/tool.AppImage", staged = home.path() + "/Applications/staged";
    const QByteArray image("\x7f" "ELF\2\1\1\0AI\2not runnable", 24);
    QJsonObject tool{{"name", "Tool"}, {"upstream", "owner/tool"}, {"version", "v1.9"}, {"asset", "tool-1.9-x86_64.AppImage"}};
    expect(put(existing, "mine") && put(staged, "<html>") && !installAppImage(staged, tool).isEmpty() && installedAppImages().isEmpty(),
           "A download that is not an AppImage is not reported as installed");
    expect(put(staged, image) && installAppImage(staged, tool).isEmpty(), "An AppImage without a menu entry still installs");
    auto apps = installedAppImages();
    auto app0 = apps.at(0).toObject();
    expect(apps.size() == 1 && app0["path"] == home.path() + "/Applications/tool-2.AppImage" && app0["name"] == "Tool"
               && QFileInfo(app0["path"].toString()).isExecutable() && QFileInfo(existing).size() == 4,
           "Installing makes the file executable and keeps an unrelated file with the same name");
    const auto release = [](const QString &version, const QString &name) { return QJsonObject{{"version", version}, {"name", name}}; };
    expect(appImageUpdate(app0, {release("v1.10", "tool-gtk-1.10-x86_64.AppImage"), release("v1.10", "tool-1.10-x86_64.AppImage")})["name"]
                   == "tool-1.10-x86_64.AppImage"
               && appImageUpdate(app0, {release("v1.9", "tool-1.9-x86_64.AppImage")}).isEmpty()
               && appImageUpdate(app0, {release("v1.8", "tool-1.8-x86_64.AppImage")}).isEmpty(),
           "AppImage updates pick the matching newer file and never downgrade");
    tool["version"] = "v1.10";
    expect(put(staged, image) && installAppImage(staged, tool).isEmpty() && installedAppImages().size() == 1
               && installedAppImages().at(0).toObject()["version"] == "v1.10"
               && installedAppImages().at(0).toObject()["path"] == app0["path"],
           "An update replaces the installed AppImage in place");
    return failures ? 1 : 0;
}
