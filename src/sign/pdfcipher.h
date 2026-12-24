// SPDX-License-Identifier: GPL-3.0-or-later
//
// The encryption of PDF documents with a password: from the password to the key
// of the document, and from there to what is in its objects. Only what real
// documents use is supported, and only if all programs understand it alike.
#pragma once

#include "pdfvalue.h"

#include <optional>

namespace vtoken::sign {

/// Needs NSS. All functions may throw UnreadablePdf.
class PdfCipher
{
public:
    /// From what the document says at /Encrypt, the first string at /ID, and
    /// either of its two passwords.
    PdfCipher(const PdfValue &encryption, const QByteArray &documentId, const QByteArray &password);

    /// The data of a stream or a string that is in this object.
    QByteArray decrypted(PdfReference object, QByteArrayView data) const;
    QByteArray encrypted(PdfReference object, const QByteArray &data) const;
    /// Throws if decrypted() would, because programs find different ends of the
    /// data then. That can be seen from the last bytes.
    void check(PdfReference object, QByteArrayView data) const;
    /// The same for a string, which some programs only decrypt if it is longer
    /// than one block.
    void checkString(PdfReference object, QByteArrayView data) const;

private:
    enum class Method { Rc4, Aes128, Aes256 };

    static Method readMethod(const PdfValue &encryption);
    QByteArray keyOf(PdfReference object) const;

    const Method m_method;
    QByteArray m_key; ///< of the document
};

} // namespace vtoken::sign
