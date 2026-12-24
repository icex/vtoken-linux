// SPDX-License-Identifier: GPL-3.0-or-later
#include "visitors.h"

#include "log.h"
#include "requester.h"
#include "token.h"

#include <QFile>

namespace vtoken {

ProcessId ProcessId::of(pid_t pid)
{
    QFile file(QStringLiteral("/proc/%1/stat").arg(pid));
    const QByteArray stat = file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    // The second field is a name in parentheses, which can contain spaces and
    // parentheses itself. The start time is the 20th after it.
    const QList<QByteArray> fields = stat.mid(stat.lastIndexOf(')') + 2).split(' ');
    return {.pid = pid, .startedAt = fields.value(19).toULongLong()};
}

Visitors::Visitors(const CoreOptions &options)
    : m_rateLimit(options)
{
}

void Visitors::hasAsked(const ProcessId &process, const snaps::Snap *snap)
{
    if (m_known.contains(process))
        return;
    // Nobody tells us when a program exits.
    std::erase_if(m_known, [](const auto &known) { return !known.first.isRunning(); });
    m_known.insert({process, {}});
    log(process, snap, QStringLiteral("has loaded the module"));
}

void Visitors::hasRead(const ProcessId &process, const Token &token, const snaps::Snap *snap)
{
    hasAsked(process, snap);
    std::optional<quint32> &generation = m_known.at(process);
    if (generation == token.generation())
        return;
    generation = token.generation();
    log(process, snap, QStringLiteral("read %1 certificates, generation %2")
                           .arg(token.entries().size())
                           .arg(token.generation(), 8, 16, QLatin1Char('0')));
}

/// A program could start one process after the other until there is nothing else in the log.
void Visitors::log(const ProcessId &process, const snaps::Snap *snap, const QString &news)
{
    const int excess = m_rateLimit.excess(programOf(process.pid, snap));
    if (excess > 1)
        return;
    qCInfo(lcCore, "%s, process %d: %s", qUtf8Printable(identifyRequester(process.pid, snap).name), int(process.pid),
           excess == 0 ? qUtf8Printable(news) : "one of too many, so the next ones get no line for up to a minute");
}

} // namespace vtoken
