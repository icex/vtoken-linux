// SPDX-License-Identifier: GPL-3.0-or-later
#include "fakeinstallation.h"

#include "paths.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace {

void write(const QString &path, const QByteArray &content)
{
    QFile file(path);
    if (!file.open(QFile::WriteOnly) || file.write(content) != content.size())
        qFatal("Cannot write %s", qPrintable(path));
}

QByteArray status(const char *chromium, const char *firefox)
{
    return QByteArray(R"json({"module": "/usr/lib/vtoken/libvtoken-pkcs11.so", "moduleExists": true, "autostart": false,
        "targets": [
          {"id": "chromium", "name": "Brave, Chrome, Chromium", "paths": [], %1},
          {"id": "firefox", "name": "Firefox", "paths": [], %2}]})json")
        .replace("%1", chromium)
        .replace("%2", firefox);
}

constexpr char Connected[] = R"("connected": true, "outdated": false)";
constexpr char NotConnected[] = R"("connected": false, "outdated": false)";
constexpr char Outdated[] = R"("connected": true, "outdated": true)";
constexpr char Incomplete[] = R"("connected": false, "outdated": false, "incomplete": true)";

} // namespace

FakeInstallation::FakeInstallation()
{
    qputenv("VTOKEN_PREFIX", QFile::encodeName(m_prefix.path()));
    const QString setup = vtoken::paths::program(QStringLiteral("vtoken-setup"));
    QDir().mkpath(QFileInfo(setup).path());
    QFile::copy(QStringLiteral(FAKE_SETUP), setup);
    setStatus(nothingConnected());
}

FakeInstallation::~FakeInstallation()
{
    qunsetenv("VTOKEN_PREFIX");
}

void FakeInstallation::setStatus(const QByteArray &json)
{
    write(path(QStringLiteral("status.json")), json);
}

void FakeInstallation::setComplaint(const QByteArray &message)
{
    write(path(QStringLiteral("complaint")), message);
}

QStringList FakeInstallation::takeCalls()
{
    QFile calls(path(QStringLiteral("calls")));
    if (!calls.open(QFile::ReadOnly))
        return {};
    const QString lines = QString::fromUtf8(calls.readAll()).trimmed();
    calls.remove();
    return lines.split(QLatin1Char('\n'));
}

void FakeInstallation::addProgram(const QString &name, const QByteArray &script)
{
    const QString program = vtoken::paths::program(name);
    write(program, "#!/bin/sh\n" + script);
    QFile::setPermissions(program, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
}

QByteArray nothingConnected()
{
    return status(NotConnected, NotConnected);
}

QByteArray someConnected()
{
    return status(Connected, Outdated);
}

QByteArray partlyConnected()
{
    return status(NotConnected, Incomplete);
}
