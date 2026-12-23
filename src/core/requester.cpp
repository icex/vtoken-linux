// SPDX-License-Identifier: GPL-3.0-or-later
#include "requester.h"

#include "displaytext.h"

#include <KDesktopFile>

#include <QFile>
#include <QStandardPaths>

namespace vtoken {

namespace {

enum Kind { Program, Browser, FirefoxFamily, FirefoxFamilyMail };

struct KnownProgram {
    const char *fileName;    // how it starts
    const char *name;
    const char *desktopFile; // tells which icon it has
    Kind kind;
};

constexpr KnownProgram knownPrograms[] = {
    {"brave", "Brave", "brave-browser", Browser},
    {"chromium", "Chromium", "chromium", Browser},
    {"chrome", "Google Chrome", "google-chrome", Browser},
    {"vivaldi", "Vivaldi", "vivaldi-stable", Browser},
    {"msedge", "Microsoft Edge", "microsoft-edge", Browser},
    {"opera", "Opera", "opera", Browser},
    {"firefox", "Firefox", "firefox", FirefoxFamily},
    {"librewolf", "LibreWolf", "librewolf", FirefoxFamily},
    {"waterfox", "Waterfox", "waterfox", FirefoxFamily},
    {"zen", "Zen Browser", "zen", FirefoxFamily},
    {"floorp", "Floorp", "floorp", FirefoxFamily},
    {"thunderbird", "Thunderbird", "thunderbird", FirefoxFamilyMail},
    {"soffice", "LibreOffice", "libreoffice-startcenter", Program},
    {"okular", "Okular", "org.kde.okular", Program},
    {"vtoken-sign", "vTOKEN", "vtoken", Program},
};

QString fileName(pid_t pid)
{
    const QString process = QStringLiteral("/proc/%1/").arg(pid);
    QString path = QFile::symLinkTarget(process + QStringLiteral("exe"));
    if (path.isEmpty()) {
        // Hidden, for example if the program protects itself. The name of the
        // process is not.
        QFile comm(process + QStringLiteral("comm"));
        return comm.open(QIODevice::ReadOnly) ? QString::fromLocal8Bit(comm.readAll()) : QString();
    }
    // The program was updated while it runs.
    const QLatin1StringView deleted(" (deleted)");
    if (path.endsWith(deleted))
        path.chop(deleted.size());
    return path.section(u'/', -1);
}

QString iconOf(const char *desktopFile)
{
    const QString path = QStandardPaths::locate(QStandardPaths::ApplicationsLocation,
                                                QLatin1StringView(desktopFile) + QStringLiteral(".desktop"));
    return path.isEmpty() ? QString() : KDesktopFile(path).readIcon();
}

} // namespace

Requester identifyRequester(pid_t pid)
{
    const QString file = fileName(pid);
    for (const KnownProgram &program : knownPrograms) {
        if (!file.startsWith(QLatin1StringView(program.fileName)))
            continue;
        return {
            .name = QLatin1StringView(program.name),
            .icon = iconOf(program.desktopFile),
            .isBrowser = program.kind == Browser || program.kind == FirefoxFamily,
            .isFirefoxFamily = program.kind == FirefoxFamily || program.kind == FirefoxFamilyMail,
        };
    }
    const QString name = displayText(file);
    return {.name = name.isEmpty() ? QStringLiteral("PID %1").arg(pid) : name};
}

} // namespace vtoken
