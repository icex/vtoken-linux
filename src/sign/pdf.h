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
#include <QStringList>

#include <functional>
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

struct PageLayout {
    QSizeF size;            ///< in points, as displayed: cropped and rotated
    bool isDamaged = false; ///< it cannot be read, and its size is a guess
};

/// Why a document that can be shown cannot be signed.
enum class Obstacle {
    None,
    ChangesForbidden, ///< the signature would invalidate an earlier one
    Ambiguous,        ///< other programs could show something else, because it is damaged or oddly built
};

struct PdfContent {
    QList<PageLayout> pages;
    QList<Signature> signatures;
    QList<EmptyField> emptyFields;
    QStringList attachments; ///< the names of files inside of the document
    bool isXfaForm = false;  ///< the pages may be only a substitute for its real content
    Obstacle obstacle = Obstacle::None;
};

/// Prepares Poppler, and NSS for it. Call this first, before there are threads.
/// Throws std::runtime_error.
void initialisePoppler();

/// Gets what Poppler complains about on this thread, as long as it exists.
class PopplerListener
{
public:
    using Function = std::function<void(const QString &complaint)>;

    explicit PopplerListener(const Function &function);
    ~PopplerListener();
    PopplerListener(const PopplerListener &) = delete;
    PopplerListener &operator=(const PopplerListener &) = delete;

private:
    const Function m_function;
};

/// Null if this is not a PDF, or so damaged that not a single page can be read.
/// If the password is missing or wrong, the document is returned locked.
///
/// Some documents have an index of their objects at the beginning, for browsers
/// that want to show a page before they have the rest, and another one at the
/// end. The two can lead to different pages. Poppler goes by the first only as
/// long as nothing is added to the file, so it would show one thing and sign
/// another. Here such a document gets one more byte, an empty line at the end.
std::unique_ptr<Poppler::Document> openPdf(const QByteArray &pdf, const QByteArray &password);

/// All signatures, checked. Empty if the document cannot be opened.
QList<Signature> readSignatures(const QByteArray &pdf, const QByteArray &password);

/// `document` is what openPdf() has returned for the others.
PdfContent readContent(const Poppler::Document &document, const QByteArray &pdf, const QByteArray &password);

/// The page as a PNG. Pages of extreme proportions come out narrower than
/// asked for. Empty if the page cannot be drawn.
QByteArray renderPage(const Poppler::Document &document, int index, int width);

} // namespace vtoken::sign
