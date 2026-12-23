// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QObject>
#include <QString>

#include <optional>

class QProcess;

namespace vtoken {

/// Runs vtoken-setup, which connects browsers and starts the app at login.
/// Commands run one after the other in the background.
class SetupTool : public QObject
{
    Q_OBJECT

public:
    /// Something that can be connected: a browser, or the button in browsers.
    struct Target {
        QString id;
        QString name;             ///< of the browser or browsers
        bool isExtension = false; ///< the button for signing PDFs
        bool connected = false;
        bool outdated = false;    ///< connected, but to another copy of vTOKEN
        QString folder;           ///< of the extension, to load it in the browser
    };
    /// From Flatpak or Snap, so it cannot be connected.
    struct SandboxedBrowser {
        QString name;
        QString system;
    };
    struct Status {
        bool moduleExists = false;
        bool autostart = false;
        QList<Target> targets;
        QList<SandboxedBrowser> sandboxed;
    };
    enum class Command { Status, Connect, Disconnect, Autostart };

    explicit SetupTool(QObject *parent = nullptr);
    /// Waits for a command that is running, but does not start those after it.
    ~SetupTool() override;

    /// As of the last answer; nothing before the first one.
    const std::optional<Status> &status() const { return m_status; }
    /// True once it is known that no browser can use the certificate yet.
    bool isNothingConnected() const;
    bool isBusy() const { return !m_waiting.isEmpty(); }

    void refresh();
    void connectTarget(const QString &id);
    void disconnectTarget(const QString &id);
    void setAutostart(bool on);

Q_SIGNALS:
    /// status() or isBusy() may be different now.
    void changed();
    void failed(vtoken::SetupTool::Command command, const QString &message);

private:
    struct Job {
        Command command;
        QStringList arguments;
    };

    void enqueue(const Job &job);
    void startNext();
    void finish(const QString &problem);
    QString readStatus(const QByteArray &json);

    QList<Job> m_waiting; ///< the first one is running
    QProcess *m_process;
    std::optional<Status> m_status;
};

} // namespace vtoken
