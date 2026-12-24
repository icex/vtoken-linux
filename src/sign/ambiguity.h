// SPDX-License-Identifier: GPL-3.0-or-later
//
// PDF readers repair what is damaged, each in its own way. So a document can be
// made to show one thing here and another thing elsewhere, or once a signature
// has been appended. Nobody should sign such a document.
#pragma once

#include <QByteArray>

#include <optional>
#include <string>

namespace vtoken::sign {

/// Why programs could disagree about what the pages show, for the log. Nothing
/// if there is only one way to read them. Oddities that have no influence on
/// the pages do not count, because many programs write some.
///
/// The password is the one that opens the document, or empty.
std::optional<std::string> findAmbiguity(const QByteArray &pdf, const QByteArray &password);

} // namespace vtoken::sign
