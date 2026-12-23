// SPDX-License-Identifier: GPL-3.0-or-later
//
// Starts vtoken. This is the only file that needs the real core.
#include "agent.h"
#include "commandline.h"
#include "language.h"
#include "links.h"
#include "logging.h"
#include "paths.h"
#include "startup.h"
#include "userinterface.h"

#include <KDBusService>
#include <KLocalizedString>
#include <KMessageBox>

#include <QApplication>

#include <memory>

int main(int argc, char *argv[])
{
    vtoken::prepareProcess();

    QApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("vtoken"));
    QCoreApplication::setApplicationVersion(QStringLiteral(VTOKEN_VERSION));
    QCoreApplication::setOrganizationDomain(QStringLiteral("vtoken.local")); // gives the D-Bus name local.vtoken.vtoken
    QGuiApplication::setDesktopFileName(QStringLiteral("vtoken"));
    QApplication::setWindowIcon(vtoken::appIcon());

    // The app lives in the tray, so it ends only when it is told to.
    QApplication::setQuitOnLastWindowClosed(false);

    KLocalizedString::setApplicationDomain("vtoken");
    KLocalizedString::addDomainLocaleDir("vtoken", vtoken::paths::prefix() + QStringLiteral("/share/locale"));
    vtoken::language::load();

    const vtoken::Command command = vtoken::readOwnCommandLine();
    const KDBusService service(KDBusService::Unique); // a second start hands over its arguments and ends here

    const std::unique_ptr<vtoken::Agent> agent(vtoken::createAgent());
    QString reason;
    if (!agent->start(&reason)) {
        qCCritical(vtoken::lcApp, "vTOKEN cannot start: %s", qPrintable(reason));
        KMessageBox::error(nullptr,
                           i18nc("@info %1 is a file name", "vTOKEN cannot start, so browsers cannot use your "
                                                            "certificate. The reason is in the log file %1.",
                                 vtoken::logFilePath()),
                           i18nc("@title:window", "vTOKEN: error"));
        return 1;
    }

    vtoken::UserInterface userInterface(*agent, vtoken::logFilePath());
    QObject::connect(&service, &KDBusService::activateRequested, &userInterface,
                     [&](const QStringList &arguments, const QString &workingDirectory) {
                         userInterface.run(vtoken::readCommandLine(arguments, workingDirectory));
                     });
    userInterface.run(command);
    return QCoreApplication::exec();
}
