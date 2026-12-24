// SPDX-License-Identifier: GPL-3.0-or-later
//
// Makes one signature, with Poppler and NSS.
#pragma once

#include "documentstore.h"
#include "token.h"

#include <optional>
#include <stop_token>
#include <variant>

namespace vtoken::sign {

enum class SignatureFormat {
    Pkcs7, ///< adbe.pkcs7.detached
    Pades, ///< ETSI.CAdES.detached
};

struct Appearance {
    int page = 0;
    QRectF rect; ///< in fractions of the page as displayed, from the top left
    QString text;
    double fontSize = 0;
};

struct SigningJob {
    DocumentPtr document;
    Certificate certificate;
    SignatureFormat format = SignatureFormat::Pkcs7;
    QString reason;
    QString location;
    /// The empty field to sign. Without it a new field is made.
    std::optional<EmptyField> field;
    /// Without it nothing can be seen. Page and rect are for new fields only.
    std::optional<Appearance> appearance;
};

struct SignedPdf {
    QByteArray pdf;
    Signature signature;
};

/// Why there is no signature.
enum class SigningProblem {
    Cancelled,
    SignInRequired,
    NotRunning,
    CertificateGone,
    Refused, ///< the app could not get the signature, or not in time
    UnsupportedForm, ///< the signature was made, but other programs would not find it in the document
    Incomplete,      ///< something may be missing on a page, so the user cannot know what they sign
    Altered,         ///< nobody can be sure that the signed copy looks like the document
    WriteFailed,
    Internal,
};

struct SigningFailure {
    SigningFailure(SigningProblem theProblem, std::optional<int> thePage = {}) : problem(theProblem), page(thePage) {}

    SigningProblem problem;
    std::optional<int> page; ///< of an incomplete document, the first one that could not be drawn reliably
};

/// Asks the token for exactly one signature, and does not return before the
/// user has typed the code or given up. What it returns has been checked: the
/// original document followed by one valid signature of the wanted certificate,
/// and all pages look as before, except where the signature is.
///
/// `stop` has no influence on the token, which has to be told separately.
std::variant<SignedPdf, SigningFailure> signPdf(const SigningJob &job, const std::stop_token &stop);

} // namespace vtoken::sign
