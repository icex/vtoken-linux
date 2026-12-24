// SPDX-License-Identifier: GPL-3.0-or-later
//
// The form of a document, which lists its signature fields. Programs that check
// signatures go by this list. Poppler puts up with more, and in one case does
// not add to it, so this looks at the document without Poppler.
#pragma once

#include <QByteArray>
#include <QSet>
#include <QString>

#include <optional>

namespace vtoken::sign {

struct FormReport {
    /// Somebody has signed the document in a way that allows no further change:
    /// certified it, or locked it.
    bool forbidsChanges = false;
    /// The form lists a field whose signature covers the whole file.
    bool listsLastSignature = false;
    /// The full names of the signature fields that the form lists. Missing if
    /// that cannot be found out, because the document is damaged.
    std::optional<QSet<QString>> signatureFields;
};

/// The password is the one that opens the document, or empty, here and below.
/// What cannot be read is left out.
FormReport examineForm(const QByteArray &pdf, const QByteArray &password);

/// Whether the last revision, provided that Poppler has written it, adds the
/// field that it signs to the form. This can be found out even if the rest of
/// the document is damaged.
bool listsNewField(const QByteArray &pdf);

enum class SignedField { New, Existing };

/// The document as Poppler needs it, so that the form is right after signing.
/// This is the document itself, or if necessary with one more revision. The
/// revision says the same as before in another way, so earlier signatures stay
/// valid.
QByteArray withFormForSigning(const QByteArray &pdf, const QByteArray &password, SignedField field);

} // namespace vtoken::sign
