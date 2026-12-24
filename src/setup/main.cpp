// SPDX-License-Identifier: GPL-3.0-or-later
//
// vtoken-setup: connects vTOKEN to browsers, and undoes it.
#include "autostart.h"
#include "files.h"
#include "paths.h"
#include "targets.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

#include <algorithm>

#include <sys/stat.h>

using namespace vtoken;
using namespace vtoken::setup;

namespace {

enum ExitStatus { Success = 0, Failed = 1, WrongUsage = 2, SomethingLeft = 3 };

const QString allTargets = QStringLiteral("--all");

QTextStream out(stdout);
QTextStream err(stderr);

QList<Target> visibleTargets()
{
    QList<Target> visible = targets();
    visible.removeIf([](const Target &target) { return target.isHidden; });
    return visible;
}

/// A browser cannot use a database that this user is not allowed to read, so
/// "not connected" is the truth, but the user should know why. One from Snap may
/// have made it unreadable only for us.
State stateOrWarning(const Target &target)
{
    try {
        return state(target);
    } catch (const Failure &failure) {
        err << target.name << ": " << failure.what() << '\n';
        return target.snap && snaps::isConnected(*target.snap) ? State::Incomplete : State::NotConnected;
    }
}

void printStatusAsJson()
{
    QJsonArray list;
    for (const Target &target : visibleTargets()) {
        const State state = stateOrWarning(target);
        list.append(QJsonObject{
            {QStringLiteral("id"), target.id},
            {QStringLiteral("name"), target.name},
            {QStringLiteral("paths"), QJsonArray::fromStringList(target.paths)},
            {QStringLiteral("connected"), state == State::Connected},
            {QStringLiteral("outdated"), state == State::Outdated || state == State::OtherInstallation},
            {QStringLiteral("incomplete"), state == State::Incomplete},
        });
    }
    QJsonArray sandboxed;
    for (const SandboxedBrowser &browser : sandboxedBrowsers())
        sandboxed.append(QJsonObject{{QStringLiteral("name"), browser.name}, {QStringLiteral("system"), browser.system}});
    const QJsonObject status{
        {QStringLiteral("module"), paths::module()},
        {QStringLiteral("moduleExists"), QFile::exists(paths::module())},
        {QStringLiteral("autostart"), autostart::isOn()},
        {QStringLiteral("targets"), list},
        {QStringLiteral("sandboxed"), sandboxed},
    };
    out << QJsonDocument(status).toJson();
}

QString describe(State state)
{
    switch (state) {
    case State::Connected:
        return QStringLiteral("connected");
    case State::Outdated:
    case State::OtherInstallation:
        return QStringLiteral("connected to another installation of vTOKEN");
    case State::Incomplete:
        return QStringLiteral("partly connected");
    case State::NotConnected:
        break;
    }
    return QStringLiteral("not connected");
}

void printStatus()
{
    out << "Module: " << paths::module() << (QFile::exists(paths::module()) ? "" : " (missing)") << '\n'
        << "Start at login: " << (autostart::isOn() ? "on" : "off") << '\n';
    for (const Target &target : visibleTargets()) {
        out << '\n' << target.id << '\n' << "    " << target.name << ": " << describe(stateOrWarning(target)) << '\n';
        for (const QString &path : target.paths) {
            // Another program that uses it would run what a browser from Snap has put there.
            if (target.snap)
                out << "    " << printable(path) << " (only for this browser)\n";
            else
                out << "    " << path << '\n';
        }
    }
    for (const SandboxedBrowser &browser : sandboxedBrowsers()) {
        out << '\n' << browser.name << " from " << browser.system
            << " cannot be connected. Install it from your distribution's packages instead.\n";
    }
}

ExitStatus changeConnections(const QStringList &ids, bool connected)
{
    const bool all = ids == QStringList{allTargets};
    QList<Target> chosen = all ? visibleTargets() : targets();
    if (!all) {
        QStringList known;
        for (const Target &target : std::as_const(chosen))
            known.append(target.id);
        for (const QString &id : ids) {
            if (!known.contains(id)) {
                err << "There is no browser with the ID " << id
                    << ", or it has never been started. Known IDs: " << known.join(QStringLiteral(", ")) << '\n';
                return Failed;
            }
        }
        chosen.removeIf([&](const Target &target) { return !ids.contains(target.id); });
    }

    // uninstall.sh disconnects all, and must not break another installation.
    const Change change = connected ? Change::Connect : all ? Change::DisconnectOurs : Change::Disconnect;
    ExitStatus result = Success;
    bool changed = false;
    for (const Target &target : std::as_const(chosen)) {
        try {
            if (!apply(change, target)) {
                out << target.name << ": still connected to another installation of vTOKEN\n";
                continue;
            }
        } catch (const Failure &failure) {
            // The app does not answer this browser any more. Only its own files are not as they
            // were, and with those it must not be able to keep vTOKEN from being removed.
            const bool isCutOff = !connected && target.snap && !snaps::isConnected(*target.snap);
            err << target.name << ": " << (isCutOff ? "disconnected, but something may be left in its folder: " : "")
                << failure.what() << '\n';
            if (!isCutOff)
                result = Failed;
            else if (result == Success)
                result = SomethingLeft;
            continue;
        }
        changed = true;
        out << target.name << ": " << (connected ? "connected" : "disconnected") << '\n';
    }
    if (changed)
        out << "Browsers that are running notice this when they are restarted.\n";
    return result;
}

constexpr char usage[] =
    "Usage:\n"
    "  vtoken-setup status [--json]            show what is connected\n"
    "  vtoken-setup connect --all | ID...      let browsers use the certificate\n"
    "  vtoken-setup disconnect --all | ID...   undo that\n"
    "  vtoken-setup autostart on | off         start vTOKEN at login, or not\n"
    "  vtoken-setup update                     what vTOKEN does when it starts: gives browsers\n"
    "                                          that have a copy of the module this version of it\n"
    "\"disconnect --all\" and \"autostart off\" leave another installation of vTOKEN alone.\n"
    "\n"
    "IDs:\n"
    "  chromium    Brave, Chrome, Chromium and other browsers based on it\n"
    "  firefox     Firefox, in all profiles that it has used\n"
    "  brave-snap, chromium-snap, firefox-snap, opera-snap\n"
    "              the ones from the Snap store\n";

ExitStatus wrongUsage()
{
    err << usage;
    return WrongUsage;
}

bool isOption(const QString &argument)
{
    return argument.startsWith(QLatin1Char('-'));
}

ExitStatus run(QStringList arguments)
{
    const QString command = arguments.isEmpty() ? QString() : arguments.takeFirst();

    if (command == QLatin1StringView("--help")) {
        out << usage;
        return Success;
    }
    if (command == QLatin1StringView("status")) {
        if (arguments.isEmpty())
            printStatus();
        else if (arguments == QStringList{QStringLiteral("--json")})
            printStatusAsJson();
        else
            return wrongUsage();
        return Success;
    }
    if (command == QLatin1StringView("connect") || command == QLatin1StringView("disconnect")) {
        const bool all = arguments == QStringList{allTargets};
        if (arguments.isEmpty() || (!all && std::ranges::any_of(arguments, isOption)))
            return wrongUsage();
        return changeConnections(arguments, command == QLatin1StringView("connect"));
    }
    if (command == QLatin1StringView("autostart")) {
        if (arguments == QStringList{QStringLiteral("on")}) {
            autostart::turnOn();
        } else if (arguments == QStringList{QStringLiteral("off")}) {
            if (!autostart::turnOff())
                out << "Start at login: unchanged, because it belongs to another installation of vTOKEN\n";
        } else {
            return wrongUsage();
        }
        return Success;
    }
    if (command == QLatin1StringView("update") && arguments.isEmpty()) {
        forgetRemovedSnaps();
        updateCopies();
        return Success;
    }
    return wrongUsage();
}

} // namespace

int main(int argc, char *argv[])
{
    // Whatever this program creates is for this user only, as browsers do it.
    umask(077);

    const QCoreApplication app(argc, argv);
    try {
        return run(QCoreApplication::arguments().sliced(1));
    } catch (const Failure &failure) {
        err << failure.what() << '\n';
        return Failed;
    }
}
