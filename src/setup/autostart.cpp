// SPDX-License-Identifier: GPL-3.0-or-later
#include "autostart.h"

#include "files.h"
#include "paths.h"
#include "state.h"

#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

namespace vtoken::setup::autostart {
namespace {

QString desktopFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
        + QStringLiteral("/autostart/vtoken.desktop");
}

/// Quoted as the Desktop Entry Specification wants it in "Exec". A backslash
/// is written double there, on top of the one that quotes a character.
QString quoted(QString path)
{
    path.replace(QLatin1Char('\\'), QStringLiteral("\\\\\\\\"));
    path.replace(QRegularExpression(QStringLiteral("([\"`$])")), QStringLiteral("\\\\\\\\\\1"));
    path.replace(QLatin1Char('%'), QStringLiteral("%%"));
    return QLatin1Char('"') + path + QLatin1Char('"');
}

QString execLine()
{
    static const QRegularExpression unusual(QStringLiteral("[^\\w/.+-]"));
    const QString program = paths::program(QStringLiteral("vtoken"));
    return QStringLiteral("Exec=%1 --background").arg(program.contains(unusual) ? quoted(program) : program);
}

QStringList readLines()
{
    return QString::fromUtf8(readFile(desktopFile())).split(QLatin1Char('\n'));
}

/// Empty if it is not installed any more.
QString startedProgram()
{
    const QString key = QStringLiteral("Exec=");
    for (const QString &line : readLines()) {
        if (line.startsWith(key))
            return QStandardPaths::findExecutable(QProcess::splitCommand(line.sliced(key.size())).value(0));
    }
    return {};
}

} // namespace

bool isOn()
{
    if (!QFile::exists(desktopFile()))
        return false;
    // "Hidden" is how a desktop switches an entry off without deleting it.
    const QStringList lines = readLines();
    return lines.contains(execLine()) && !lines.contains(QStringLiteral("Hidden=true"));
}

void turnOn()
{
    const QString program = paths::program(QStringLiteral("vtoken"));
    if (!QFile::exists(program))
        throw Failure(QStringLiteral("%1 is missing. Install vTOKEN again.").arg(program));
    makeDirectory(QFileInfo(desktopFile()).path());
    writeFile(desktopFile(),
              QStringLiteral("[Desktop Entry]\n"
                             "Type=Application\n"
                             "Name=vTOKEN\n"
                             "Icon=vtoken\n"
                             "%1\n")
                  .arg(execLine())
                  .toUtf8());
}

bool turnOff()
{
    QFile file(desktopFile());
    if (!file.exists())
        return true;
    if (compare(startedProgram(), paths::program(QStringLiteral("vtoken"))) == State::OtherInstallation)
        return false;
    if (!file.remove())
        throw Failure(QStringLiteral("Cannot remove %1: %2").arg(file.fileName(), file.errorString()));
    return true;
}

} // namespace vtoken::setup::autostart
