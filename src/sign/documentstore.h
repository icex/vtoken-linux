// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pdf.h"
#include "worker.h"

#include <memory>
#include <mutex>
#include <optional>

namespace vtoken::sign {

constexpr qsizetype LargestPdf = 200 * 1024 * 1024;

/// The document on the page. Never changes; another document replaces it.
struct Document {
    /// Different for every document that was opened. Whoever asks for a page or
    /// a signature has to give it, because the page may be open twice: nobody
    /// may look at one document and sign another.
    int id;
    QString name;
    QString savingPath;      ///< the original's path, if the result may be saved next to it
    bool wasRefetched = false; ///< a web site has sent it again, and it may be another one than before
    QByteArray pdf;
    QByteArray password;
    /// Missing until the password is known.
    std::optional<PdfContent> content;
};

using DocumentPtr = std::shared_ptr<const Document>;

/// Holds the one document that this process works on, and draws its pages on a
/// thread of its own, so that they can be looked at while a signature waits
/// for the user's code.
class DocumentStore
{
public:
    DocumentStore() = default;
    ~DocumentStore();

    /// Null if there is none.
    DocumentPtr current() const;

    /// Replaces the document. The parameters are explained above. Throws
    /// errors::notAPdf or errors::damaged, and then keeps the old one.
    DocumentPtr open(const QByteArray &file, const QString &name, const QString &savingPath = {},
                     bool wasRefetched = false);
    /// Throws errors::wrongPassword and errors::noDocument.
    DocumentPtr unlock(const QString &password);
    void close();

    /// A PNG. Throws errors::otherDocument if this is not the current one any
    /// more, errors::notFound if there is no such page, and
    /// errors::damagedPage.
    QByteArray renderPage(int documentId, int index, int width);

private:
    void replace(const DocumentPtr &document, std::unique_ptr<Poppler::Document> poppler);

    mutable std::mutex m_mutex;
    DocumentPtr m_current;                       ///< guarded by m_mutex
    std::unique_ptr<Poppler::Document> m_poppler; ///< of m_current; used on m_worker only
    int m_lastId = 0;                            ///< used on m_worker only
    Worker m_worker;
};

} // namespace vtoken::sign
