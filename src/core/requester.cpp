// SPDX-License-Identifier: GPL-3.0-or-later
#include "requester.h"

#include "displaytext.h"

#include <KDesktopFile>

#include <QFile>
#include <QStandardPaths>

namespace vtoken {

namespace {

enum Kind { Program, SigningPage, Browser, FirefoxFamily, FirefoxFamilyMail };

struct KnownProgram {
    const char *fileName;    // or its beginning; for browsers from Snap also the name of the snap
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
    {"vtoken-sign", "vTOKEN", "vtoken", SigningPage},
};

/// Empty if it is hidden, for example because the program protects itself.
QString pathOf(pid_t pid)
{
    QString path = QFile::symLinkTarget(QStringLiteral("/proc/%1/exe").arg(pid));
    // The program was updated while it runs.
    const QLatin1StringView deleted(" (deleted)");
    if (path.endsWith(deleted))
        path.chop(deleted.size());
    return path;
}

/// Never hidden, but the process can change it.
QString processName(pid_t pid)
{
    QFile comm(QStringLiteral("/proc/%1/comm").arg(pid));
    return comm.open(QIODevice::ReadOnly) ? QString::fromLocal8Bit(comm.readAll().trimmed()) : QString();
}

/// There is "firefox-esr" and "soffice.bin", but "zenity" is not Zen Browser.
bool isFileOf(const KnownProgram &program, const QString &file)
{
    const QLatin1StringView name(program.fileName);
    return file == name || file.startsWith(name + u'-') || file.startsWith(name + u'.');
}

/// The file name or, for a program from Snap, the name of the snap: Chromium's file
/// is called "chrome" there.
QString identifyingName(const QString &executable)
{
    for (const auto mountPoint : {QLatin1StringView("/snap/"), QLatin1StringView("/var/lib/snapd/snap/")}) {
        if (executable.startsWith(mountPoint))
            return executable.sliced(mountPoint.size()).section(u'/', 0, 0);
    }
    return executable.section(u'/', -1);
}

QString iconOf(const KnownProgram &program)
{
    // Snap has a naming scheme of its own.
    const QString snap = QStringLiteral("%1_%1").arg(QLatin1StringView(program.fileName));
    for (const QString &name : {QString(QLatin1StringView(program.desktopFile)), snap}) {
        const QString path =
            QStandardPaths::locate(QStandardPaths::ApplicationsLocation, name + QStringLiteral(".desktop"));
        if (!path.isEmpty())
            return KDesktopFile(path).readIcon();
    }
    return {};
}

} // namespace

Requester identifyRequester(pid_t pid, const snaps::Snap *snap)
{
    if (snap)
        return describeProgram(QLatin1StringView(snap->package));
    const QString path = pathOf(pid);
    Requester requester = describeProgram(path.isEmpty() ? processName(pid) : path);
    if (requester.name.isEmpty())
        return {.name = QStringLiteral("PID %1").arg(pid)};
    return requester;
}

Requester describeProgram(const QString &executable)
{
    const QString file = identifyingName(executable);
    for (const KnownProgram &program : knownPrograms) {
        if (!isFileOf(program, file))
            continue;
        return {
            .name = QLatin1StringView(program.name),
            .icon = iconOf(program),
            .isBrowser = program.kind == Browser || program.kind == FirefoxFamily,
            .isFirefoxFamily = program.kind == FirefoxFamily || program.kind == FirefoxFamilyMail,
            .isSigningPage = program.kind == SigningPage,
        };
    }
    return {.name = displayText(file), .isFileName = true};
}

QString programOf(pid_t pid, const snaps::Snap *snap)
{
    if (snap)
        return QLatin1StringView(snap->package);
    const QString path = pathOf(pid);
    return path.isEmpty() ? QString::number(pid) : path;
}

} // namespace vtoken
