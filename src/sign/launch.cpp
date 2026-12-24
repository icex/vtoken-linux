// SPDX-License-Identifier: GPL-3.0-or-later
#include "launch.h"

#include "logging.h"

#include <QDir>
#include <QProcess>

namespace vtoken::sign {

bool launch(const QString &program, const QStringList &arguments, const QProcessEnvironment &environment)
{
    QProcess process;
    process.setProgram(program);
    process.setArguments(arguments);
    process.setProcessEnvironment(environment);
    process.setWorkingDirectory(QDir::homePath());
    process.setStandardInputFile(QProcess::nullDevice());
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    if (process.startDetached())
        return true;
    qCWarning(signLog, "Cannot start %s: %s", qPrintable(program), qPrintable(process.errorString()));
    return false;
}

} // namespace vtoken::sign
