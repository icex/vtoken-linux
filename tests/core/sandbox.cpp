// SPDX-License-Identifier: GPL-3.0-or-later
#include "sandbox.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTimer>

namespace vtoken {

namespace {

constexpr const char *baseDirectories[] = {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME",
                                           "XDG_RUNTIME_DIR"};

} // namespace

Sandbox::Sandbox()
    : m_dir(QDir::tempPath() + QStringLiteral("/vt-XXXXXX")) // short, because a socket's path has to be
{
    if (!m_dir.isValid())
        qFatal("There is no temporary directory");
    const QByteArray home = QFile::encodeName(m_dir.path());
    qputenv("HOME", home);
    for (const char *variable : baseDirectories)
        qputenv(variable, home + '/' + QByteArray(variable).sliced(4, 3).toLower()); // "con", "dat", …
    qputenv("XDG_CONFIG_DIRS", home + "/none");
    qputenv("XDG_DATA_DIRS", home + "/none");
    for (const char *variable : {"VTOKEN_SOCKET", "VTOKEN_PREFIX", "QT_LOGGING_RULES", "http_proxy", "https_proxy",
                                 "all_proxy", "HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY"})
        qunsetenv(variable);
    clear();
}

void Sandbox::clear()
{
    for (const char *variable : baseDirectories) {
        const QString path = qEnvironmentVariable(variable);
        QDir(path).removeRecursively();
        QDir().mkpath(path);
    }
}

QString Sandbox::config()
{
    return qEnvironmentVariable("XDG_CONFIG_HOME");
}

QString Sandbox::data()
{
    return qEnvironmentVariable("XDG_DATA_HOME");
}

QString Sandbox::state()
{
    return qEnvironmentVariable("XDG_STATE_HOME");
}

QString Sandbox::cache()
{
    return qEnvironmentVariable("XDG_CACHE_HOME");
}

QString Sandbox::runtime()
{
    return qEnvironmentVariable("XDG_RUNTIME_DIR");
}

void Sandbox::writeSettings(const QString &rootUrl, const QString &caFile, const QString &clientId)
{
    write(config() + QStringLiteral("/vtokenrc"),
          QStringLiteral("[Server]\nRootUrl=%1\nCaFile=%2\n[Session]\nClientId=%3\n")
              .arg(rootUrl, caFile, clientId)
              .toUtf8());
}

void Sandbox::write(const QString &path, const QByteArray &content)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size())
        qFatal("%s: %s", qPrintable(path), qPrintable(file.errorString()));
}

QByteArray Sandbox::read(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

void Sandbox::connectSnap(const QString &name)
{
    write(data() + QStringLiteral("/vtoken/snap.") + name, {});
}

void Sandbox::disconnectSnap(const QString &name)
{
    if (!QFile::remove(data() + QStringLiteral("/vtoken/snap.") + name))
        qFatal("%s is not connected", qPrintable(name));
}

bool waitFor(const std::function<bool()> &condition)
{
    QTimer patience;
    patience.setSingleShot(true);
    patience.start(std::chrono::seconds(5));
    while (!condition()) {
        if (!patience.isActive())
            return false;
        QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); // which only a real loop would do
    }
    return true;
}

} // namespace vtoken
