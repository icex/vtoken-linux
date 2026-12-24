// SPDX-License-Identifier: GPL-3.0-or-later
#include "tofront.h"

#include "logging.h"
#include "paths.h"

#include <KWindowSystem>

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QTemporaryFile>
#include <QTimer>
#include <QWidget>

#include <chrono>

namespace vtoken {

namespace {

/// One run of a script inside KWin. Deletes itself when it is over.
class KWinScript : public QObject
{
public:
    KWinScript(const QString &code, QObject *parent);
    ~KWinScript() override;

private:
    void call(const QString &method, const QVariantList &arguments, void (KWinScript::*then)());
    void start();
    void leaveRunning();

    QTemporaryFile m_file; // KWin reads the script from here, some time after "start"
    QString m_name;
    bool m_loaded = false;
};

QDBusMessage scriptingCall(const QString &method, const QVariantList &arguments)
{
    QDBusMessage message = QDBusMessage::createMethodCall(QStringLiteral("org.kde.KWin"), QStringLiteral("/Scripting"),
                                                          QStringLiteral("org.kde.kwin.Scripting"), method);
    message.setArguments(arguments);
    return message;
}

KWinScript::KWinScript(const QString &code, QObject *parent)
    : QObject(parent)
{
    static int runs = 0;
    m_name = QStringLiteral("vtoken-%1-%2").arg(getpid()).arg(++runs); // KWin refuses a name that is in use

    const QString directory = paths::runtimeDir();
    m_file.setFileTemplate(directory + QStringLiteral("/kwin-XXXXXX.js"));
    if (directory.isEmpty() || !m_file.open() || m_file.write(code.toUtf8()) < 0 || !m_file.flush()) {
        qCWarning(lcApp, "Cannot write a script for KWin: %s", qPrintable(m_file.errorString()));
        deleteLater();
        return;
    }
    call(QStringLiteral("loadScript"), {m_file.fileName(), m_name}, &KWinScript::start);
}

KWinScript::~KWinScript()
{
    if (m_loaded)
        QDBusConnection::sessionBus().send(scriptingCall(QStringLiteral("unloadScript"), {m_name}));
}

void KWinScript::call(const QString &method, const QVariantList &arguments, void (KWinScript::*then)())
{
    const QDBusPendingCall pending = QDBusConnection::sessionBus().asyncCall(scriptingCall(method, arguments));
    auto *watcher = new QDBusPendingCallWatcher(pending, this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, method, then](QDBusPendingCallWatcher *answer) {
        if (answer->isError()) {
            qCInfo(lcApp, "KWin does not run scripts for us (%s): %s", qPrintable(method),
                   qPrintable(answer->error().message()));
            deleteLater();
        } else {
            (this->*then)();
        }
    });
}

void KWinScript::start()
{
    m_loaded = true;
    // This starts all scripts that are not running yet. Starting just ours by
    // its number does not work reliably: the number is the count of scripts, so
    // it may belong to another one after a script has been unloaded.
    call(QStringLiteral("start"), {}, &KWinScript::leaveRunning);
}

void KWinScript::leaveRunning()
{
    // "start" returns before KWin has read the file, and unloading a script
    // stops it. It also has to be there when the window appears.
    QTimer::singleShot(std::chrono::seconds(2), this, &QObject::deleteLater);
}

/// A JavaScript string literal. Escaping every character is the simple way to
/// be sure that nothing in the text can end the literal.
QString literal(const QString &text)
{
    QString result = QStringLiteral("\"");
    for (const QChar c : text)
        result += QStringLiteral("\\u%1").arg(uint(c.unicode()), 4, 16, QLatin1Char('0'));
    return result + QLatin1Char('"');
}

QString presentWindow(const QString &title, Stay stay)
{
    const QString placement = stay == Stay::OnTop
        ? QStringLiteral("window.keepAbove = true; window.onAllDesktops = true;")
        : QStringLiteral("if (!window.onAllDesktops) moveToCurrentDesktop(window);");
    return QStringLiteral(R"(
const pid = %1, caption = %2;
const plasma5 = workspace.windowList === undefined;
function moveToCurrentDesktop(window) {
    if (plasma5)
        window.desktop = workspace.currentDesktop;
    else
        window.desktops = [workspace.currentDesktop];
}
function present(window) {
    if (window.pid !== pid || window.caption !== caption)
        return;
    %3
    workspace[plasma5 ? "activeClient" : "activeWindow"] = window;
}
workspace[plasma5 ? "clientList" : "windowList"]().forEach(present);
workspace[plasma5 ? "clientAdded" : "windowAdded"].connect(present);
)").arg(QString::number(getpid()), literal(title), placement);
}

} // namespace

void bringToFront(QWidget *window, Stay stay)
{
    new KWinScript(presentWindow(window->windowTitle(), stay), window);
    window->setWindowState(window->windowState() & ~Qt::WindowMinimized);
    window->show();
    KWindowSystem::updateStartupId(window->windowHandle());
    KWindowSystem::activateWindow(window->windowHandle());
}

} // namespace vtoken
