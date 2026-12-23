// SPDX-License-Identifier: GPL-3.0-or-later
#include "targets.h"

#include "files.h"
#include "hostmanifest.h"
#include "nssdatabase.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QStandardPaths>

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

struct Profile {
    QString name;
    QString directory;
};

/// Reads profiles.ini. Not with QSettings, which would interpret commas,
/// quotes and backslashes that Firefox takes literally.
QList<Profile> firefoxProfiles(const QString &firefoxHome)
{
    const QString ini = firefoxHome + QStringLiteral("/profiles.ini");
    if (!QFile::exists(ini))
        return {};

    QList<Profile> profiles;
    QHash<QString, QString> values;
    const auto finishSection = [&] {
        // Only [Profile…] sections have a path; [Install…] and [General] do not.
        if (const QString path = values.value(QStringLiteral("Path")); !path.isEmpty()) {
            const QString directory = QDir::cleanPath(QDir(firefoxHome).absoluteFilePath(path));
            if (QFileInfo(directory).isDir())
                profiles.append({values.value(QStringLiteral("Name")), directory});
        }
        values.clear();
    };
    for (const QString &line : QString::fromUtf8(readFile(ini)).split(QLatin1Char('\n'))) {
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(QLatin1Char('[')))
            finishSection();
        else if (const qsizetype equals = trimmed.indexOf(QLatin1Char('=')); equals > 0)
            values.insert(trimmed.first(equals), trimmed.sliced(equals + 1));
    }
    finishSection();
    return profiles;
}

QList<Target> firefoxTargets()
{
    QList<Target> targets;
    QSet<QString> ids;
    QSet<QString> directories;
    for (const QString &firefoxHome : {QDir::homePath() + QStringLiteral("/.mozilla/firefox"),
                                       configHome() + QStringLiteral("/mozilla/firefox")}) {
        for (const Profile &profile : firefoxProfiles(firefoxHome)) {
            // One location may be a symbolic link to the other.
            const QString canonical = QFileInfo(profile.directory).canonicalFilePath();
            if (directories.contains(canonical))
                continue;
            directories.insert(canonical);

            QString id = QStringLiteral("firefox:") + QFileInfo(profile.directory).fileName();
            if (ids.contains(id))
                id = QStringLiteral("firefox:") + profile.directory;
            ids.insert(id);
            targets.append(
                {id, QStringLiteral("Firefox (%1)").arg(profile.name), Target::Kind::Nss, {profile.directory}});
        }
    }
    return targets;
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

    QList<Target> targets{{QStringLiteral("chromium"), allNames, Target::Kind::Nss, sharedDatabases()}};
    targets += firefoxTargets();
    if (!browsers.isEmpty()) {
        Target extension{QStringLiteral("extension"), QStringLiteral("PDF signing button in %1").arg(allNames),
                         Target::Kind::Extension, {}};
        for (const Browser &browser : browsers) {
            extension.paths.append(browser.directory + QStringLiteral("/NativeMessagingHosts/")
                                   + hostmanifest::fileName());
        }
        targets.append(extension);
    }
    return targets;
}

State state(const Target &target)
{
    QList<State> states;
    for (const QString &path : target.paths)
        states.append(stateOf(target.kind, path));
    for (const State worst : {State::Outdated, State::NotConnected}) {
        if (states.contains(worst))
            return worst;
    }
    return State::Connected;
}

void setConnected(const Target &target, bool connected)
{
    QStringList failures;
    for (const QString &path : target.paths) {
        try {
            setPathConnected(target.kind, path, connected);
        } catch (const Failure &failure) {
            failures.append(QString::fromUtf8(failure.what()));
        }
    }
    failures.removeDuplicates();
    if (!failures.isEmpty())
        throw Failure(failures.join(QLatin1Char('\n')));
}

} // namespace vtoken::setup
