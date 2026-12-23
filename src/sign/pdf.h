// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the program needs from Poppler to show a document. A Poppler document
// and what comes from it must stay on one thread, but each may have its own.
#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QRectF>
#include <QSizeF>
#include <QString>

#include <memory>

#include <poppler-qt6.h>

namespace vtoken::sign {

struct Signature {
    enum class Status {
        Valid,   ///< the signed part is what the signer has signed; says nothing about who that is
        Invalid, ///< it is not, or the signature is damaged
        Unknown, ///< of a kind that cannot be checked here
    };
    QString field;
    QString signer;
    QByteArray signerCertificate; ///< DER
    QDateTime time;               ///< may be invalid
    QString reason;
    QString location;
    Status status = Status::Unknown;
    bool coversWholeDocument = false;
};

/// A place that somebody has prepared for a signature.
struct EmptyField {
    QString name;
    int page = 0;
    QRectF rect;      ///< in fractions of the page as displayed, from the top left
    int rotation = 0; ///< how far text in it will be turned as displayed: clockwise, in degrees
};

struct PdfContent {
    QList<QSizeF> pages; ///< in points, as displayed: cropped and rotated
    QList<Signature> signatures;
    QList<EmptyField> emptyFields;
};

/// Prepares Poppler, and NSS for it. Call this first, before there are threads.
/// Throws std::runtime_error.
void initialisePoppler();

/// Null if this is not a PDF, or is damaged beyond repair. If the password is
/// missing or wrong, the document is returned locked.
std::unique_ptr<Poppler::Document> openPdf(const QByteArray &pdf, const QByteArray &password);

PdfContent readContent(const Poppler::Document &document);

/// The page as a PNG. Pages of extreme proportions come out narrower than
/// asked for. Empty if the page cannot be drawn.
QByteArray renderPage(const Poppler::Document &document, int index, int width);

} // namespace vtoken::sign
