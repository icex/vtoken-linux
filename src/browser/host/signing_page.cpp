// SPDX-License-Identifier: GPL-3.0-or-later
#include "signing_page.h"

#include "paths.h"

#include <QDeadlineTimer>
#include <QProcess>
#include <QRegularExpression>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

using namespace std::chrono_literals;

namespace {

constexpr auto kPatience = 30s;

/// Collects what vtoken-sign prints until it closes its output. Returns early
/// when the browser hangs up, because then nobody is left to open the page.
QByteArray readUntilClosed(int output)
{
    const QDeadlineTimer deadline(kPatience);
    QByteArray text;
    while (text.size() < 1024) {
        pollfd events[] = {{output, POLLIN, 0}, {STDIN_FILENO, 0, 0}};
        const int count = poll(events, 2, int(deadline.remainingTime()));
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0) {
            fputs("vtoken-browser-host: vtoken-sign does not answer\n", stderr);
            return {};
        }
        if (events[1].revents != 0)
            return {};
        char buffer[256];
        const ssize_t size = read(output, buffer, sizeof buffer);
        if (size < 0 && errno == EINTR)
            continue;
        if (size <= 0)
            return text;
        text.append(buffer, size);
    }
    return {};
}

/// Exactly one line with the address of a page on this computer.
bool isPageAddress(const QString &line)
{
    static const QRegularExpression pattern(
        QStringLiteral("\\Ahttp://127\\.0\\.0\\.1:([1-9][0-9]{0,4})/#[A-Za-z0-9_-]+\\z"));
    const QRegularExpressionMatch match = pattern.match(line);
    return match.hasMatch() && match.capturedView(1).toInt() <= 65535;
}

} // namespace

QString startSigningPage(const QStringList &arguments)
{
    // vtoken-sign prints the address from its detached half, possibly after the
    // process started here has ended. QProcess stops reading at that point, so
    // the output goes through a pipe of our own.
    int ends[2];
    if (pipe2(ends, O_CLOEXEC) != 0) {
        fprintf(stderr, "vtoken-browser-host: pipe: %s\n", strerror(errno));
        return {};
    }
    QProcess process;
    process.setProgram(vtoken::paths::program(QStringLiteral("vtoken-sign")));
    process.setArguments(QStringList{QStringLiteral("--print-url")} + arguments);
    // Our own stdin and stdout belong to the browser.
    process.setStandardInputFile(QProcess::nullDevice());
    process.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    process.setChildProcessModifier([output = ends[1]] { dup2(output, STDOUT_FILENO); });
    process.start(QIODevice::ReadOnly);
    close(ends[1]);

    QString line;
    if (process.waitForStarted()) {
        line = QString::fromUtf8(readUntilClosed(ends[0]));
        if (line.endsWith(u'\n'))
            line.chop(1);
    } else {
        fprintf(stderr, "vtoken-browser-host: %s: %s\n", qPrintable(process.program()),
                qPrintable(process.errorString()));
    }
    close(ends[0]);

    if (isPageAddress(line)) {
        process.waitForFinished();
        return line;
    }
    process.kill();
    process.waitForFinished();
    return {};
}
