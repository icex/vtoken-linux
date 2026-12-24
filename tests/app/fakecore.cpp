// SPDX-License-Identifier: GPL-3.0-or-later
//
// Takes the place of src/core in vtoken-fake, which is otherwise the real
// program. test_program.py and test_desktop.py say over D-Bus what the agent
// does, and ask what has become of it.
//
// With FAKE_START_ERROR in the environment the agent does not start.
#include "fakeagent.h"
#include "startup.h"

#include <KColorScheme>

#include <QApplication>
#include <QDBusConnection>
#include <QMetaEnum>
#include <QWidget>

using namespace vtoken;

class RemoteControl : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "local.vtoken.test")

public:
    explicit RemoteControl(FakeAgent *agent)
        : QObject(agent)
        , m_agent(agent)
    {
        QDBusConnection::sessionBus().registerObject(QStringLiteral("/test"), this, QDBusConnection::ExportAllSlots);
    }

public Q_SLOTS:
    QStringList takeCalls() { return m_agent->takeCalls(); }

    void setPhase(const QString &name, const QString &requester)
    {
        const QMetaEnum phases = QMetaEnum::fromType<Phase>();
        LoginState state;
        state.phase = LoginState::Phase(phases.keyToValue(qPrintable(name)));
        state.requester = requester;
        if (state.phase == LoginState::Phase::SignedIn)
            m_agent->setCertificates({exampleCertificate()});
        if (state.phase == LoginState::Phase::Failed)
            state.problem = Problem::NoConnection;
        m_agent->setLogin(state);
    }

    void needSignIn(const QString &requester, bool mustRetry, bool isFileName = false)
    {
        Q_EMIT m_agent->signInNeeded(requester, mustRetry, isFileName);
    }

    void askForCode(qulonglong id)
    {
        CodePrompt prompt = examplePrompt();
        prompt.id = id;
        m_agent->setPrompt(prompt);
    }

    void withdrawPrompt() { m_agent->setPrompt({}); }

    void quit() { QMetaObject::invokeMethod(qApp, &QCoreApplication::quit, Qt::QueuedConnection); }

    void openUrl(const QString &url) { Q_EMIT m_agent->openUrlRequested(QUrl(url)); }

    void keepSession() { Q_EMIT m_agent->sessionNotRemoved(); }

    /// The objectNames of the windows on the screen.
    QStringList windows() const
    {
        QStringList names;
        const QWidgetList all = QApplication::topLevelWidgets();
        for (const QWidget *window : all) {
            if (window->isVisible())
                names << window->objectName();
        }
        return names;
    }

    void closeWindow(const QString &name)
    {
        const QWidgetList all = QApplication::topLevelWidgets();
        for (QWidget *window : all) {
            if (window->objectName() == name)
                window->close();
        }
    }

    /// Whether windows, and what KColorScheme paints in them, are "light" or "dark".
    QStringList colors() const
    {
        const auto describe = [](const QColor &background) {
            return background.lightness() < 128 ? QStringLiteral("dark") : QStringLiteral("light");
        };
        return {describe(QApplication::palette().color(QPalette::Window)),
                describe(KColorScheme(QPalette::Active, KColorScheme::Window).background().color())};
    }

    /// The objectName of the widget that gets the keys, if a window of this
    /// program has the focus.
    QString focus() const
    {
        const QWidget *widget = QApplication::focusWidget();
        return widget ? widget->objectName() : QString();
    }

private:
    /// The names of LoginState::Phase, for D-Bus.
    enum class Phase { Idle, Connecting, WaitingForApproval, LoadingCertificates, SignedIn, Failed };
    Q_ENUM(Phase)

    FakeAgent *m_agent;
};

namespace vtoken {

void prepareProcess() {}

QString logFilePath()
{
    return QStringLiteral("/tmp/vtoken.log");
}

Agent *createAgent(QObject *parent)
{
    auto *agent = new FakeAgent(parent);
    agent->failToStart(qEnvironmentVariable("FAKE_START_ERROR"));
    new RemoteControl(agent);
    return agent;
}

} // namespace vtoken

#include "fakecore.moc"
