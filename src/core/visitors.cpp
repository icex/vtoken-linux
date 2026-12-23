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

void Visitors::hasAsked(const ProcessId &process)
{
    if (m_known.contains(process))
        return;
    // Nobody tells us when a program exits.
    std::erase_if(m_known, [](const auto &known) { return !known.first.isRunning(); });
    m_known.insert({process, {}});
    qCInfo(lcCore, "%s, process %d: has loaded the module", qUtf8Printable(identifyRequester(process.pid).name),
           int(process.pid));
}

void Visitors::hasRead(const ProcessId &process, const Token &token)
{
    hasAsked(process);
    std::optional<quint32> &generation = m_known.at(process);
    if (generation == token.generation())
        return;
    generation = token.generation();
    qCInfo(lcCore, "%s, process %d: read %lld certificates, generation %08x",
           qUtf8Printable(identifyRequester(process.pid).name), int(process.pid), qlonglong(token.entries().size()),
           token.generation());
}

} // namespace vtoken
