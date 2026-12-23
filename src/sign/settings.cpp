// SPDX-License-Identifier: GPL-3.0-or-later
#include "settings.h"

#include "http.h"
#include "logging.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLocale>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>

namespace vtoken::sign {

namespace {

QString configFile(const QString &name)
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QLatin1Char('/') + name;
}

QString prefsFile()
{
    return configFile(QStringLiteral("vtoken/sign.json"));
}

} // namespace

QString language()
{
    // QSettings leaves out the name of the group [General].
    QStringList wanted{QSettings(configFile(QStringLiteral("vtokenrc")), QSettings::IniFormat)
                           .value(QStringLiteral("Language"))
                           .toString()};
    wanted += QLocale::system().uiLanguages();
    for (const QString &name : std::as_const(wanted)) {
        for (const auto known : {QLatin1StringView("en"), QLatin1StringView("ro"), QLatin1StringView("fr"),
                                 QLatin1StringView("sq")}) {
            if (name == known || name.startsWith(known + QLatin1Char('-')))
                return known;
        }
    }
    return QStringLiteral("en");
}

QJsonObject loadPrefs()
{
    QFile file(prefsFile());
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

void savePrefs(const QJsonObject &prefs)
{
    const QString path = prefsFile();
    QSaveFile file(path);
    // They say where and why somebody signs.
    constexpr auto onlyForMe = QFileDevice::ReadOwner | QFileDevice::WriteOwner;
    if (!QDir().mkpath(QFileInfo(path).path()) || !file.open(QIODevice::WriteOnly) || !file.setPermissions(onlyForMe)
        || file.write(QJsonDocument(prefs).toJson()) < 0 || !file.commit()) {
        qCWarning(signLog, "Cannot save the preferences: %s", qPrintable(file.errorString()));
        throw errors::writeFailed;
    }
}

} // namespace vtoken::sign
