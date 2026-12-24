// SPDX-License-Identifier: GPL-3.0-or-later
#include "logfile.h"

#include "log.h"
#include "privatefiles.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QRegularExpression>

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

namespace vtoken {

namespace {

constexpr qint64 maxLogSize = 1024 * 1024;

/// Written with system calls only: Qt's file classes can log, and would end up
/// here again.
class LogFile
{
public:
    explicit LogFile(const QString &path) : m_path(QFile::encodeName(path))
    {
        open();
        if (m_file < 0)
            fprintf(stderr, "vtoken: %s: %s\n", m_path.constData(), strerror(errno));
    }

    void append(const QByteArray &line)
    {
        const std::lock_guard guard(m_mutex);
        // Starting the app a second time writes here too before it hands over
        // to the first one, and may even be what fills the file up.
        struct stat ours = {};
        struct stat current = {};
        ::fstat(m_file, &ours);
        ::stat(m_path.constData(), &current);
        const bool isFull = current.st_size + line.size() > maxLogSize;
        if (isFull)
            ::rename(m_path.constData(), (m_path + ".1").constData());
        if (isFull || current.st_ino != ours.st_ino) {
            ::close(m_file);
            open();
        }
        // If this fails there is nobody left to tell.
        [[maybe_unused]] const ssize_t written = ::write(m_file, line.constData(), size_t(line.size()));
    }

private:
    void open() { m_file = ::open(m_path.constData(), O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600); }

    const QByteArray m_path;
    std::mutex m_mutex;
    int m_file = -1;
};

LogFile *logFile = nullptr;
QtMessageHandler printMessage = nullptr;

const char *levelName(QtMsgType type)
{
    switch (type) {
    case QtDebugMsg:
        return "debug";
    case QtInfoMsg:
        return "info";
    case QtWarningMsg:
        return "warning";
    case QtCriticalMsg:
        return "critical";
    case QtFatalMsg:
        return "fatal";
    }
    Q_UNREACHABLE_RETURN("");
}

/// The name of the user is usually in it, and people send logs to others.
QString withoutHome(QString text)
{
    static const QRegularExpression home(QRegularExpression::escape(QDir::homePath())
                                         + QStringLiteral("(?![\\w.-])"));
    return QDir::homePath() == QDir::rootPath() ? text : text.replace(home, QStringLiteral("~"));
}

void logMessage(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    // The libraries do not know what must not be in a log. Qt, for one, puts
    // whole URLs into its warnings. This is true for stderr as well: what a
    // desktop app writes there ends up in the system's journal.
    const bool ours = context.category && strncmp(context.category, "vtoken", 6) == 0;
    const QString text = withoutHome(ours ? message : masked(message));
    if (ours || (type != QtDebugMsg && type != QtInfoMsg)) {
        logFile->append(QStringLiteral("%1 %2 %3: %4\n")
                            .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")),
                                 QLatin1StringView(levelName(type)), QLatin1StringView(context.category), text)
                            .toUtf8());
    }
    // What is only worth knowing afterwards does not have to be there twice.
    if (!ours || type != QtInfoMsg)
        printMessage(type, context, text);
}

} // namespace

void startLog()
{
    // 0 would only prevent files: systemd-coredump gets the image through a
    // pipe, for which the kernel ignores the limit, unless it is exactly 1.
    const rlimit none = {1, 1};
    const bool withoutCoreDumps = setrlimit(RLIMIT_CORE, &none) == 0;

    logFile = new LogFile(logFilePath()); // lives as long as the process: messages come until the very end
    printMessage = qInstallMessageHandler(logMessage);
    if (!withoutCoreDumps)
        qCWarning(lcCore, "Core dumps cannot be disabled");
}

QString logFilePath()
{
    QString base = qEnvironmentVariable("XDG_STATE_HOME");
    if (!QDir::isAbsolutePath(base))
        base = QDir::homePath() + QStringLiteral("/.local/state");
    return privateDirectory(base) + QStringLiteral("/vtoken.log");
}

} // namespace vtoken
