// SPDX-License-Identifier: GPL-3.0-or-later
//
// The language of the user interface: the desktop's, until the user picks
// another one on the sign-in window.
#pragma once

#include <QList>
#include <QString>

class QDateTime;

namespace vtoken::language {

struct Language {
    QString code; ///< as stored in vtokenrc
    QString name; ///< in the language itself
};

/// The languages that vTOKEN speaks.
const QList<Language> &available();

/// Applies the choice stored in vtokenrc, if there is one.
void load();

/// The code of the language in use, always one of available().
QString current();

/// Switches to another language and stores the choice. Every widget receives a
/// QEvent::LanguageChange, also those that are hidden.
void choose(const QString &code);

/// The day of a point in time, for use inside our texts: "23 December 2028".
QString dayText(const QDateTime &time);

} // namespace vtoken::language
