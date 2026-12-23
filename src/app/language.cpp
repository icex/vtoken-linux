// SPDX-License-Identifier: GPL-3.0-or-later
#include "language.h"

#include "logging.h"

#include <KConfig>
#include <KConfigGroup>
#include <KLocalizedString>

#include <QCoreApplication>
#include <QDateTime>
#include <QEvent>
#include <QLocale>

#include <algorithm>

namespace vtoken::language {

namespace {

/// Opened for each use, because the core writes to the same file.
class Settings : public KConfig
{
public:
    Settings()
        : KConfig(QStringLiteral("vtokenrc"), KConfig::SimpleConfig)
    {
    }

    KConfigGroup general() { return group(QStringLiteral("General")); }
};

bool isAvailable(const QString &code)
{
    return std::ranges::any_of(available(), [&](const Language &language) { return language.code == code; });
}

void apply(const QString &code)
{
    // "en_US" is KI18n's name for the texts in the source code.
    KLocalizedString::setLanguages({code == QLatin1StringView("en") ? QStringLiteral("en_US") : code});
}

} // namespace

const QList<Language> &available()
{
    static const QList<Language> languages{
        {QStringLiteral("en"), QStringLiteral("English")},
        {QStringLiteral("ro"), QStringLiteral("Română")},
        {QStringLiteral("fr"), QStringLiteral("Français")},
        {QStringLiteral("sq"), QStringLiteral("Shqip")},
    };
    return languages;
}

void load()
{
    Settings settings;
    const QString code = settings.general().readEntry("Language", QString());
    if (isAvailable(code))
        apply(code);
    else if (!code.isEmpty())
        qCWarning(lcApp, "vtokenrc asks for the unknown language \"%s\", so the desktop's is used", qPrintable(code));
}

QString current()
{
    const QStringList wanted = KLocalizedString::languages();
    for (const QString &language : wanted) {
        const QString code = language.section(QLatin1Char('_'), 0, 0);
        if (isAvailable(code))
            return code;
    }
    return available().first().code;
}

void choose(const QString &code)
{
    apply(code);
    {
        Settings settings;
        if (!settings.isConfigWritable(false))
            qCWarning(lcApp, "vtokenrc cannot be written, so the choice of the language ends with this run");
        settings.general().writeEntry("Language", code); // saved when settings is destroyed
    }

    QEvent change(QEvent::LanguageChange);
    QCoreApplication::sendEvent(QCoreApplication::instance(), &change);
}

QString dayText(const QDateTime &time)
{
    return QLocale(current()).toString(time.toLocalTime().date(), QStringLiteral("d MMMM yyyy"));
}

} // namespace vtoken::language
