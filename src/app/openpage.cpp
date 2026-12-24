// SPDX-License-Identifier: GPL-3.0-or-later
#include "openpage.h"

#include "dialogs.h"

#include <KLocalizedString>
#include <KWaylandExtras>
#include <KWindowSystem>

#include <QDir>
#include <QGuiApplication>
#include <QProcess>

namespace vtoken {

namespace {

/// Not with QDesktopServices: that asks the desktop portal, which shows a list of
/// programs instead of the page if the user has never chosen a browser. On Kubuntu
/// 24.04 this is so from the start.
void open(const QUrl &url, const QString &activationToken)
{
    QProcess process;
    process.setProgram(QStringLiteral("xdg-open"));
    process.setArguments({url.toString(QUrl::FullyEncoded)});
    process.setWorkingDirectory(QDir::homePath());
    // This may become the browser itself, and what it says does not belong into our log.
    process.setStandardInputFile(QProcess::nullDevice());
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    if (!activationToken.isEmpty()) {
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QStringLiteral("XDG_ACTIVATION_TOKEN"), activationToken);
        process.setProcessEnvironment(environment);
    }
    if (!process.startDetached())
        showError(i18nc("@info", "This page could not be opened. Please open it yourself: %1", url.toDisplayString()));
}

} // namespace

void openPage(const QUrl &url)
{
    // On Wayland a browser that is already running comes to the front only if the window
    // that the user is in agrees. If it was the tray icon, the token is already there.
    QWindow *window = QGuiApplication::focusWindow();
    if (!window || !KWindowSystem::isPlatformWayland())
        return open(url, {});
    KWaylandExtras::xdgActivationToken(window, {}).then(qApp, [url](const QString &token) { open(url, token); });
}

} // namespace vtoken
