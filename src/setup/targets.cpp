// SPDX-License-Identifier: GPL-3.0-or-later
#include "targets.h"

#include "files.h"
#include "hostmanifest.h"
#include "nssdatabase.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>

namespace vtoken::setup {
namespace {

QString configHome()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
}

struct Browser {
    QString name;
    QString directory;
};

/// The Chromium-based browsers that have run at least once.
QList<Browser> chromiumBrowsers()
{
    QList<Browser> browsers{
        {QStringLiteral("Brave"), QStringLiteral("BraveSoftware/Brave-Browser")},
        {QStringLiteral("Chromium"), QStringLiteral("chromium")},
        {QStringLiteral("Google Chrome"), QStringLiteral("google-chrome")},
        {QStringLiteral("Vivaldi"), QStringLiteral("vivaldi")},
        {QStringLiteral("Microsoft Edge"), QStringLiteral("microsoft-edge")},
        {QStringLiteral("Opera"), QStringLiteral("opera")},
    };
    for (Browser &browser : browsers)
        browser.directory = configHome() + QLatin1Char('/') + browser.directory;
    browsers.removeIf([](const Browser &browser) { return !QFileInfo(browser.directory).isDir(); });
    return browsers;
}

struct KnownSandbox {
    const char *name;
    const char *system;
    const char *folder; ///< in the home directory
    bool isChromium;
};

constexpr KnownSandbox knownSandboxes[] = {
    {"Brave", "Flatpak", ".var/app/com.brave.Browser", true},
    {"Chromium", "Flatpak", ".var/app/org.chromium.Chromium", true},
    {"Google Chrome", "Flatpak", ".var/app/com.google.Chrome", true},
    {"Vivaldi", "Flatpak", ".var/app/com.vivaldi.Vivaldi", true},
    {"Microsoft Edge", "Flatpak", ".var/app/com.microsoft.Edge", true},
    {"Opera", "Flatpak", ".var/app/com.opera.Opera", true},
    {"Firefox", "Flatpak", ".var/app/org.mozilla.firefox", false},
    {"Brave", "Snap", "snap/brave", true},
    {"Chromium", "Snap", "snap/chromium", true},
    {"Opera", "Snap", "snap/opera", true},
    {"Firefox", "Snap", "snap/firefox", false},
};

bool hasRun(const KnownSandbox &sandbox)
{
    return QFileInfo(QDir::home(), QLatin1StringView(sandbox.folder)).isDir();
}

/// The databases all Chromium-based browsers share. They use the first one if
/// it exists, else the second, and create the second if there is none.
QStringList sharedDatabases()
{
    const QString legacy = QDir::homePath() + QStringLiteral("/.pki/nssdb");
    const QString current =
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/pki/nssdb");
    QStringList databases{legacy, current};
    databases.removeIf([](const QString &directory) { return !QFileInfo(directory).isDir(); });
    return databases.isEmpty() ? QStringList{current} : databases;
}

/// The folders that profiles.ini names. Not read with QSettings, which would
/// interpret commas, quotes and backslashes that Firefox takes literally.
QStringList namedProfiles(const QString &firefoxHome)
{
    const QString ini = firefoxHome + QStringLiteral("/profiles.ini");
    if (!QFile::exists(ini))
        return {};
    const QString pathKey = QStringLiteral("Path=");
    QStringList paths;
    for (const QString &line : QString::fromUtf8(readFile(ini)).split(QLatin1Char('\n'))) {
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(pathKey))
            paths.append(trimmed.sliced(pathKey.size()));
    }
    return paths;
}

/// The folders of all profiles that Firefox has used. It makes a certificate
/// database when it opens a profile for the first time, and every new Firefox
/// comes with one profile that it never opens.
QStringList usedProfiles()
{
    QStringList used;
    for (const QString &firefoxHome : {QDir::homePath() + QStringLiteral("/.mozilla/firefox"),
                                       configHome() + QStringLiteral("/mozilla/firefox")}) {
        const QDir home(firefoxHome);
        // Of the profiles from Firefox's own profile menu, profiles.ini names
        // only the one used last. The others are next to it.
        for (const QString &path : namedProfiles(firefoxHome) + home.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            const QString directory = home.absoluteFilePath(path);
            if (QFile::exists(directory + QStringLiteral("/cert9.db")))
                used.append(QFileInfo(directory).canonicalFilePath());
        }
    }
    used.removeDuplicates();
    return used;
}

State stateOf(Target::Kind kind, const QString &path)
{
    return kind == Target::Kind::Nss ? nssdatabase::state(path) : hostmanifest::state(path);
}

void setPathConnected(Target::Kind kind, const QString &path, bool connected)
{
    if (kind == Target::Kind::Nss)
        connected ? nssdatabase::connect(path) : nssdatabase::disconnect(path);
    else
        connected ? hostmanifest::connect(path) : hostmanifest::disconnect(path);

    if (stateOf(kind, path) != (connected ? State::Connected : State::NotConnected))
        throw Failure(QStringLiteral("Another program changed %1 at the same time. Try again.").arg(path));
}

} // namespace

QList<Target> targets()
{
    const QList<Browser> browsers = chromiumBrowsers();
    QStringList names;
    for (const Browser &browser : browsers)
        names.append(browser.name);
    const QString allNames = names.isEmpty() ? QStringLiteral("Brave, Chromium") : names.join(QStringLiteral(", "));

    QList<Target> targets;
    const Target chromium{QStringLiteral("chromium"), allNames, Target::Kind::Nss, sharedDatabases()};
    // The user may connect first and start the browser later. But if all that has
    // run is a browser that cannot be connected, this would look as if it could.
    const bool isMisleading = browsers.isEmpty() && std::ranges::any_of(knownSandboxes, [](const auto &sandbox) {
        return sandbox.isChromium && hasRun(sandbox);
    });
    if (!isMisleading || state(chromium) != State::NotConnected)
        targets.append(chromium);
    if (const QStringList profiles = usedProfiles(); !profiles.isEmpty())
        targets.append({QStringLiteral("firefox"), QStringLiteral("Firefox"), Target::Kind::Nss, profiles});
    if (!browsers.isEmpty()) {
        Target extension{QStringLiteral("extension"), allNames, Target::Kind::Extension, {}};
        for (const Browser &browser : browsers) {
            extension.paths.append(browser.directory + QStringLiteral("/NativeMessagingHosts/")
                                   + hostmanifest::fileName());
        }
        targets.append(extension);
    }
    return targets;
}

QList<SandboxedBrowser> sandboxedBrowsers()
{
    QList<SandboxedBrowser> browsers;
    for (const KnownSandbox &sandbox : knownSandboxes) {
        if (hasRun(sandbox))
            browsers.append({QLatin1StringView(sandbox.name), QLatin1StringView(sandbox.system)});
    }
    return browsers;
}

State state(const Target &target)
{
    QSet<State> states;
    for (const QString &path : target.paths)
        states.insert(stateOf(target.kind, path));
    return states.size() == 1 ? *states.cbegin() : State::NotConnected;
}

bool apply(Change change, const Target &target)
{
    QStringList failures;
    bool complete = true;
    for (const QString &path : target.paths) {
        try {
            if (change == Change::DisconnectOurs && stateOf(target.kind, path) == State::OtherInstallation)
                complete = false;
            else
                setPathConnected(target.kind, path, change == Change::Connect);
        } catch (const Failure &failure) {
            failures.append(QString::fromUtf8(failure.what()));
        }
    }
    failures.removeDuplicates();
    if (!failures.isEmpty())
        throw Failure(failures.join(QLatin1Char('\n')));
    return complete;
}

} // namespace vtoken::setup
