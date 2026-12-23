// SPDX-License-Identifier: GPL-3.0-or-later
#include "setuptool.h"

#include "logging.h"
#include "paths.h"

#include <KLocalizedString>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>

#include <algorithm>

namespace vtoken {

SetupTool::SetupTool(QObject *parent)
    : QObject(parent)
    , m_process(new QProcess(this))
{
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return; // finished() follows
        qCWarning(lcApp, "vtoken-setup cannot be started: %s", qPrintable(m_process->errorString()));
        finish(i18nc("@info", "The program vtoken-setup cannot be started. Please install vTOKEN again. (%1: %2)",
                     m_process->program(), m_process->errorString()));
    });
    connect(m_process, &QProcess::finished, this, [this](int exitCode, QProcess::ExitStatus exitStatus) {
        const QString complaint = QString::fromLocal8Bit(m_process->readAllStandardError()).trimmed();
        if (exitCode != 0 || exitStatus == QProcess::CrashExit)
            qCWarning(lcApp, "vtoken-setup %s failed (exit status %d): %s", qPrintable(m_process->arguments().value(0)),
                      exitCode, qPrintable(complaint));
        if (exitStatus == QProcess::CrashExit)
            finish(i18nc("@info", "The program vtoken-setup has crashed."));
        else if (exitCode != 0 && complaint.isEmpty())
            finish(i18nc("@info", "The program vtoken-setup failed and gave no reason (exit status %1).", exitCode));
        else if (exitCode != 0)
            finish(complaint);
        else if (m_waiting.first().command == Command::Status)
            finish(readStatus(m_process->readAllStandardOutput()));
        else
            finish({});
    });
}

SetupTool::~SetupTool()
{
    // It may be in the middle of changing a browser's settings, and ~QProcess
    // would kill it.
    m_process->disconnect(this);
    m_process->waitForFinished();
}

bool SetupTool::isNothingConnected() const
{
    return m_status && std::ranges::none_of(m_status->targets, [](const Target &target) {
        return !target.isExtension && target.connected && !target.outdated;
    });
}

void SetupTool::refresh()
{
    enqueue({Command::Status, {QStringLiteral("status"), QStringLiteral("--json")}});
}

void SetupTool::connectTarget(const QString &id)
{
    enqueue({Command::Connect, {QStringLiteral("connect"), id}});
    refresh();
}

void SetupTool::disconnectTarget(const QString &id)
{
    enqueue({Command::Disconnect, {QStringLiteral("disconnect"), id}});
    refresh();
}

void SetupTool::setAutostart(bool on)
{
    enqueue({Command::Autostart, {QStringLiteral("autostart"), on ? QStringLiteral("on") : QStringLiteral("off")}});
    refresh();
}

void SetupTool::enqueue(const Job &job)
{
    m_waiting.append(job);
    if (m_waiting.size() == 1)
        startNext();
}

void SetupTool::startNext()
{
    m_process->start(paths::program(QStringLiteral("vtoken-setup")), m_waiting.first().arguments);
    Q_EMIT changed();
}

void SetupTool::finish(const QString &problem)
{
    const Command command = m_waiting.takeFirst().command;
    if (!problem.isEmpty())
        Q_EMIT failed(command, problem);
    // Later, because QProcess still has to clean up after a program that did not start.
    if (!m_waiting.isEmpty())
        QMetaObject::invokeMethod(this, &SetupTool::startNext, Qt::QueuedConnection);
    Q_EMIT changed();
}

/// Takes over the answer, or returns what is wrong with it.
QString SetupTool::readStatus(const QByteArray &json)
{
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    const QJsonValue targets = root.value(QLatin1StringView("targets"));
    if (!targets.isArray()) {
        qCWarning(lcApp, "vtoken-setup status gave an answer without targets");
        return i18nc("@info", "The program vtoken-setup gave an answer that vTOKEN does not understand. "
                              "Please install vTOKEN again.");
    }

    Status status;
    status.moduleExists = root.value(QLatin1StringView("moduleExists")).toBool();
    status.autostart = root.value(QLatin1StringView("autostart")).toBool();
    for (const QJsonValue &value : targets.toArray()) {
        const QJsonObject target = value.toObject();
        status.targets.append({
            .id = target.value(QLatin1StringView("id")).toString(),
            .name = target.value(QLatin1StringView("name")).toString(),
            .isExtension = target.value(QLatin1StringView("kind")).toString() == QLatin1StringView("extension"),
            .connected = target.value(QLatin1StringView("connected")).toBool(),
            .outdated = target.value(QLatin1StringView("outdated")).toBool(),
            .folder = target.value(QLatin1StringView("folder")).toString(),
        });
    }
    for (const QJsonValue &value : root.value(QLatin1StringView("sandboxed")).toArray()) {
        const QJsonObject browser = value.toObject();
        status.sandboxed.append({.name = browser.value(QLatin1StringView("name")).toString(),
                                 .system = browser.value(QLatin1StringView("system")).toString()});
    }
    m_status = status;
    return {};
}

} // namespace vtoken
