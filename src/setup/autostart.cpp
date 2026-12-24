// SPDX-License-Identifier: GPL-3.0-or-later
#include "autostart.h"

#include "files.h"
#include "paths.h"
#include "state.h"

#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>

namespace vtoken::setup::autostart {
namespace {

QString desktopFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
        + QStringLiteral("/autostart/vtoken.desktop");
}

/// As the Desktop Entry Specification wants an argument in "Exec".
QString quoted(QString argument)
{
    static const QRegularExpression special(QStringLiteral("([\\\\\"`$])"));
    argument.replace(special, QStringLiteral("\\\\1"));
    argument.replace(QLatin1Char('%'), QStringLiteral("%%"));
    return QLatin1Char('"') + argument + QLatin1Char('"');
}

QString execLine()
{
    static const QRegularExpression unusual(QStringLiteral("[^\\w/.+-]"));
    const QString program = paths::launcher();
    QString command = program.contains(unusual) ? quoted(program) : program;
    // Desktops do not find a program with one of these in its name, but as an argument they are fine.
    if (program.contains(QLatin1Char('%')) || program.contains(QLatin1Char('=')))
        command.prepend(QStringLiteral("nice -n 0 "));
    // In all values of such a file a backslash is written double, also the one that quotes.
    command.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    return QStringLiteral("Exec=%1 --background").arg(command);
}

QStringList readLines()
{
    return QString::fromUtf8(readFile(desktopFile())).split(QLatin1Char('\n'));
}

/// The reverse of execLine(). Empty if the program is not installed any more.
QString startedProgram()
{
    static const QRegularExpression inQuotes(QStringLiteral("\"(.*)\""));
    static const QRegularExpression escape(QStringLiteral("\\\\(.)"));
    const QString key = QStringLiteral("Exec=");
    for (const QString &line : readLines()) {
        if (!line.startsWith(key))
            continue;
        const QString command = line.sliced(key.size()).replace(QStringLiteral("\\\\"), QStringLiteral("\\"));
        QString program = command.section(QLatin1Char(' '), 0, 0);
        if (const auto match = inQuotes.match(command); match.hasMatch()) {
            program = match.captured(1);
            program.replace(QStringLiteral("%%"), QStringLiteral("%"));
            program.replace(escape, QStringLiteral("\\1"));
        }
        return QStandardPaths::findExecutable(program);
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
    const QString program = paths::launcher();
    if (!QFile::exists(program))
        throw Failure(QStringLiteral("%1 is missing. Install vTOKEN again.").arg(program));
    if (program.contains(QRegularExpression(QStringLiteral("[[:cntrl:]]"))))
        throw Failure(QStringLiteral("%1 cannot be started at login, because there is a line break or another "
                                     "control character in its name. Rename it.").arg(program));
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
    if (compare(startedProgram(), paths::launcher()) == State::OtherInstallation)
        return false;
    if (!file.remove())
        throw Failure(QStringLiteral("Cannot remove %1: %2").arg(file.fileName(), file.errorString()));
    return true;
}

} // namespace vtoken::setup::autostart
