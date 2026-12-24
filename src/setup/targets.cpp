// SPDX-License-Identifier: GPL-3.0-or-later
#include "targets.h"

#include "files.h"
#include "modulecopy.h"
#include "nssdatabase.h"
#include "snapfolder.h"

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

bool isDirectory(const QString &path)
{
    return QFileInfo(path).isDir();
}

/// The Chromium-based browsers that have run at least once. Other programs may put
/// something into the folder of a browser that is not even installed.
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
    browsers.removeIf([](const Browser &browser) {
        return !exists(browser.directory + QStringLiteral("/Local State"));
    });
    return browsers;
}

struct Flatpak {
    const char *browser;
    const char *id;
    bool isChromium;
};

constexpr Flatpak flatpaks[] = {
    {"Brave", "com.brave.Browser", true},
    {"Chromium", "org.chromium.Chromium", true},
    {"Google Chrome", "com.google.Chrome", true},
    {"Vivaldi", "com.vivaldi.Vivaldi", true},
    {"Microsoft Edge", "com.microsoft.Edge", true},
    {"Opera", "com.opera.Opera", true},
    {"Firefox", "org.mozilla.firefox", false},
};

/// Flatpak makes the folder for the cache when it starts the browser. The one
/// around it proves nothing: Plasma makes one for each browser that it knows.
bool hasRun(const Flatpak &flatpak)
{
    return isDirectory(QDir::homePath() + QStringLiteral("/.var/app/%1/cache").arg(QLatin1StringView(flatpak.id)));
}

/// The databases all Chromium-based browsers with the same home directory share.
/// They use the first one if it exists, else the second, and create the second if
/// there is none.
QStringList sharedDatabases(const QString &home, const QString &dataHome)
{
    const QString legacy = home + QStringLiteral("/.pki/nssdb");
    const QString current = dataHome + QStringLiteral("/pki/nssdb");
    QStringList databases{legacy, current};
    databases.removeIf([](const QString &directory) { return !isDirectory(directory); });
    return databases.isEmpty() ? QStringList{current} : databases;
}

/// The folders that profiles.ini names. Not read with QSettings, which would
/// interpret commas, quotes and backslashes that Firefox takes literally.
QStringList namedProfiles(const QString &firefoxHome)
{
    const QString ini = firefoxHome + QStringLiteral("/profiles.ini");
    if (!exists(ini))
        return {};
    const QString text = QString::fromUtf8(readFile(ini));
    const QString pathKey = QStringLiteral("Path=");
    QStringList paths;
    for (const QStringView line : qTokenize(text, u'\n')) {
        const QStringView trimmed = line.trimmed();
        if (trimmed.startsWith(pathKey))
            paths.append(trimmed.sliced(pathKey.size()).toString());
    }
    return paths;
}

/// The folders of all profiles that Firefox has used. It makes a certificate
/// database when it opens a profile for the first time, and every new Firefox
/// comes with one profile that it never opens.
QStringList usedProfiles(const QString &home, const QString &configHome, QStringList *problems)
{
    QStringList used;
    for (const QString &firefoxHome : {home + QStringLiteral("/.mozilla/firefox"),
                                       configHome + QStringLiteral("/mozilla/firefox")}) {
        const QDir folder(firefoxHome);
        // Of the profiles from Firefox's own profile menu, profiles.ini names
        // only the one used last. The others are next to it.
        QStringList paths = folder.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        try {
            paths = namedProfiles(firefoxHome) + paths;
        } catch (const Failure &failure) {
            problems->append(QString::fromUtf8(failure.what()));
        }
        // Nobody has that many, but a browser from Snap could have us look for millions.
        constexpr qsizetype maxProfiles = 1000;
        if (paths.size() > maxProfiles) {
            problems->append(QStringLiteral("There are more than %1 profiles in %2").arg(maxProfiles).arg(firefoxHome));
            paths.resize(maxProfiles);
        }
        for (const QString &path : std::as_const(paths)) {
            const QString directory = QDir::cleanPath(folder.absoluteFilePath(path));
            if (exists(directory + QStringLiteral("/cert9.db")))
                used.append(snapfolder::contains(directory) ? directory : QFileInfo(directory).canonicalFilePath());
        }
    }
    used.removeDuplicates();
    return used;
}

/// None if the browser has never run.
QStringList snapDatabases(const snaps::Snap &snap, QStringList *problems)
{
    // The browser's home directory. Chromium's is another one after each update,
    // with a copy of everything in the last one, and snapd's "current" links to it.
    const QString folder = snaps::folder(snap) + QLatin1Char('/');
    const QString version = QFileInfo(QFile::symLinkTarget(folder + QStringLiteral("current"))).fileName();
    const QString home = folder + (snap.isChromium ? version : QStringLiteral("common"));
    if ((snap.isChromium && version.isEmpty()) || !isDirectory(home))
        return {};
    QStringList paths = snap.isChromium ? sharedDatabases(home, home + QStringLiteral("/.local/share"))
                                        : usedProfiles(home, home + QStringLiteral("/.config"), problems);
    // The browser may name any directory as a profile.
    paths.removeIf([&](const QString &path) { return !path.startsWith(folder); });
    return paths;
}

QList<Target> snapTargets()
{
    QList<Target> targets;
    for (const snaps::Snap &snap : snaps::browsers) {
        QStringList problems;
        const QStringList paths = snapDatabases(snap, &problems);
        // Whatever the app serves, the user can disconnect.
        if (paths.isEmpty() && problems.isEmpty() && !snaps::isConnected(snap))
            continue;
        targets.append({QLatin1StringView(snap.package) + QStringLiteral("-snap"),
                        QLatin1StringView(snap.browser) + QStringLiteral(" (Snap)"), paths, snaps::module(snap),
                        &snap, problems});
    }
    return targets;
}

void setPathConnected(const QString &path, const QString &module, bool connected)
{
    connected ? nssdatabase::connect(path, module) : nssdatabase::disconnect(path);
    if (nssdatabase::state(path, module) != (connected ? State::Connected : State::NotConnected))
        throw Failure(QStringLiteral("Another program changed %1 at the same time. Try again.").arg(path));
}

/// If the database cannot be read, the module may well be in there.
State presumedState(const QString &path, const QString &module)
{
    try {
        return nssdatabase::state(path, module);
    } catch (const Failure &) {
        return State::Connected;
    }
}

/// Another target may have the same one.
bool isInUse(const QString &module)
{
    return std::ranges::any_of(targets(), [&](const Target &target) {
        return target.module == module && std::ranges::any_of(target.paths, [&](const QString &path) {
            return presumedState(path, module) == State::Connected;
        });
    });
}

} // namespace

QList<Target> targets()
{
    const QString module = modulecopy::forEverybody();
    const QList<Browser> browsers = chromiumBrowsers();
    QStringList names;
    for (const Browser &browser : browsers)
        names.append(browser.name);
    const QString allNames = names.isEmpty() ? QStringLiteral("Brave, Chrome, Chromium")
                                             : names.join(QStringLiteral(", "));

    Target chromium{QStringLiteral("chromium"), allNames,
                    sharedDatabases(QDir::homePath(),
                                    QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)),
                    module};
    // The user may connect first and start the browser later. But if all that has
    // run is a browser from Flatpak or Snap, this would look as if it was meant.
    const bool isMisleading = browsers.isEmpty()
        && (std::ranges::any_of(flatpaks, [](const auto &flatpak) { return flatpak.isChromium && hasRun(flatpak); })
            || std::ranges::any_of(snaps::browsers, [](const auto &snap) {
                   return snap.isChromium && isDirectory(snaps::folder(snap));
               }));
    // It can still be connected for Okular, which must not use a database from the folder
    // of such a browser.
    chromium.isHidden = isMisleading && std::ranges::all_of(chromium.paths, [&](const QString &path) {
        return presumedState(path, module) == State::NotConnected;
    });

    QList<Target> targets{chromium};
    QStringList problems;
    const QStringList profiles = usedProfiles(QDir::homePath(), configHome(), &problems);
    if (!profiles.isEmpty() || !problems.isEmpty())
        targets.append({QStringLiteral("firefox"), QStringLiteral("Firefox"), profiles, module, nullptr, problems});
    return targets + snapTargets();
}

QList<SandboxedBrowser> sandboxedBrowsers()
{
    QList<SandboxedBrowser> browsers;
    for (const Flatpak &flatpak : flatpaks) {
        if (hasRun(flatpak))
            browsers.append({QLatin1StringView(flatpak.browser), QStringLiteral("Flatpak")});
    }
    return browsers;
}

State state(const Target &target)
{
    if (!target.problems.isEmpty())
        throw Failure(target.problems);
    QSet<State> states;
    for (const QString &path : target.paths)
        states.insert(nssdatabase::state(path, target.module));
    const State common = states.size() == 1 ? *states.cbegin() : State::NotConnected;
    const bool isGone = modulecopy::isCopy(target.module) && !exists(target.module);
    const State found = common == State::Connected && isGone ? State::Outdated : common;
    if (!target.snap)
        return found;
    // The browser can change everything but the record, and must not be able to hide that it is served.
    if (!snaps::isConnected(*target.snap))
        return State::NotConnected;
    return found == State::Connected ? State::Connected : State::Incomplete;
}

bool apply(Change change, const Target &target)
{
    if (change == Change::Connect && target.paths.isEmpty() && target.problems.isEmpty())
        throw Failure(QStringLiteral("There is no profile to connect. Start the browser once, and try again."));
    // The app goes by the record, so that is the first to go and the last to come.
    if (change != Change::Connect && target.snap)
        removeFile(snaps::record(*target.snap));
    if (change == Change::Connect && modulecopy::isCopy(target.module))
        modulecopy::provide(target.module);

    QStringList failures = target.problems;
    bool complete = true;
    for (const QString &path : target.paths) {
        try {
            if (change == Change::DisconnectOurs && nssdatabase::state(path, target.module) == State::OtherInstallation)
                complete = false;
            else
                setPathConnected(path, target.module, change == Change::Connect);
        } catch (const Failure &failure) {
            failures.append(QString::fromUtf8(failure.what()));
        }
    }
    failures.removeDuplicates();
    if (!failures.isEmpty())
        throw Failure(failures);
    if (change != Change::Connect && modulecopy::isCopy(target.module) && !isInUse(target.module))
        modulecopy::remove(target.module);
    if (change == Change::Connect && target.snap) {
        makeDirectory(paths::dataDir());
        writeFile(snaps::record(*target.snap), {});
    }
    return complete;
}

void updateCopies()
{
    QStringList failures;
    for (const Target &target : targets()) {
        if (target.snap && !snaps::isConnected(*target.snap))
            continue;
        try {
            if (modulecopy::isCopy(target.module) && exists(target.module))
                modulecopy::provide(target.module);
        } catch (const Failure &failure) {
            failures.append(target.name + QStringLiteral(": ") + QString::fromUtf8(failure.what()));
        }
    }
    if (!failures.isEmpty())
        throw Failure(failures);
}

void forgetRemovedSnaps()
{
    for (const snaps::Snap &snap : snaps::browsers) {
        if (snaps::isConnected(snap) && !isDirectory(snaps::folder(snap) + QStringLiteral("/common")))
            removeFile(snaps::record(snap));
    }
}

} // namespace vtoken::setup
