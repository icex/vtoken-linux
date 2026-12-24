// SPDX-License-Identifier: GPL-3.0-or-later
//
// What a document looks like, to make sure that a signature changes nothing
// that can be seen, and that nothing was missing when the user looked at it.
#pragma once

#include "pdf.h"

#include <chrono>
#include <optional>
#include <stop_token>

namespace vtoken::sign {

/// Where a signature is, or will be.
struct SignaturePlace {
    int page = 0;
    QRectF rect;   ///< in fractions of the page as displayed, from the top left
    QString field; ///< its full name
};

struct PageLook {
    QSizeF size;     ///< in points
    QByteArray hash; ///< of its picture
};

/// Whether nobody can tell the pages apart. Programs round the size when they
/// write it.
bool operator==(const PageLook &one, const PageLook &other);

struct Looks {
    QList<PageLook> pages;
    /// The first page on which something may be missing or wrong.
    std::optional<int> incompletePage;
};

/// Draws all pages, on several threads. What the field of the signature shows
/// does not count, as long as it stays in its place. Nothing if this was
/// stopped or takes too long, or if the document cannot be opened.
std::optional<Looks> drawPages(const QByteArray &pdf, const QByteArray &password,
                               const std::optional<SignaturePlace> &signature, std::chrono::milliseconds limit,
                               const std::stop_token &stop);

} // namespace vtoken::sign
