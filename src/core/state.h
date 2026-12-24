// SPDX-License-Identifier: GPL-3.0-or-later
//
// Plain values that the core hands to the user interface. The core has no
// user-visible text: it reports enums, and the interface turns them into
// words in the user's language.
#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QMetaType>
#include <QString>
#include <QUrl>

namespace vtoken {

/// Why something did not work.
enum class Problem {
    None,
    NoConnection,        ///< webSIGN cannot be reached
    SignInFailed,        ///< sign-in was refused, or nobody approved it in time
    NoCertificate,       ///< signed in, but the account has no usable certificate
    UpdateRequired,      ///< webSIGN refuses this protocol version (HTTP 427)
    ServerError,         ///< any other unexpected answer, or webSIGN could not check the code
    WrongCode,           ///< webSIGN did not accept the code
    CodeAlreadyUsed,     ///< same code as the last accepted one: wait for a new one
    ResendFailed,        ///< a new code could not be sent
    CertificateMismatch, ///< the signature belongs to another certificate
    TimedOut,            ///< nobody typed a code in time
};

struct Certificate {
    QByteArray id;       ///< SHA-256 of der
    QByteArray der;
    QString label;       ///< unique within the token
    QString subjectName; ///< common name of the holder
    QString issuerName;  ///< common name of the issuer
    QDateTime notBefore;
    QDateTime notAfter;
};

/// What the server says about the version of the original app we stand in for.
struct UpdateNotice {
    enum class Need { None, Optional, Required };
    Need need = Need::None;
    QUrl url;
    QDateTime deadline; ///< when an optional update becomes required; may be invalid
};

/// Everything the sign-in window shows.
struct LoginState {
    enum class Phase {
        Idle,                ///< not signed in, nothing going on
        Connecting,          ///< asking webSIGN for a sign-in request
        WaitingForApproval,  ///< the browser is open, the user has to approve
        LoadingCertificates, ///< approved, fetching the certificates
        SignedIn,
        Failed,              ///< see problem; the user can try again
    };
    Phase phase = Phase::Idle;
    Problem problem = Problem::None;
    QString explanation;  ///< what webSIGN itself says about the problem; usually empty
    QString userCode;     ///< "1234-5678-9012", to compare with the browser page
    QUrl approvalUrl;     ///< page opened in the browser, to offer it again
    QDateTime expiresAt;  ///< end of WaitingForApproval
    QString requester;    ///< program that waits for this sign-in, e.g. "Brave"
    bool requesterIsFileName = false; ///< because we do not know the program; see programname.h
    UpdateNotice update;
};

/// Everything the 2FA popup shows. One popup at a time; further requests queue.
struct CodePrompt {
    enum class Phase {
        Preparing, ///< talking to webSIGN, no code can be entered yet
        EnterCode,
        Checking,  ///< the code has been sent
        Failed,    ///< over; see problem. The program has already been told.
    };
    enum class Method { Authenticator, Email, Sms, None, Unknown };

    quint64 id = 0;
    Phase phase = Phase::Preparing;
    Problem problem = Problem::None; ///< in EnterCode: what was wrong with the last try
    QString explanation;     ///< what webSIGN itself says about the problem; usually empty
    Method method = Method::Unknown;
    QString destination;     ///< censored phone number, for Method::Sms
    QDateTime codeExpiresAt; ///< for Email and Sms; invalid otherwise
    bool canResend = false;
    int attemptsLeft = 0;

    QString requester;       ///< program that asked, e.g. "Brave"
    bool requesterIsFileName = false;
    QString requesterIcon;   ///< icon theme name, may be empty
    bool requesterIsBrowser = false;
    bool requesterStandsStill = false; ///< does nothing else until it is answered, see "Firefox" in docs/design.md
    QString document;        ///< file being signed on our signing page; empty for all other programs
    QString certificate;     ///< label of the certificate in use
    QDateTime startedAt;     ///< when the program asked
    int waiting = 0;         ///< further requests behind this one
};

} // namespace vtoken

Q_DECLARE_METATYPE(vtoken::LoginState)
Q_DECLARE_METATYPE(vtoken::CodePrompt)
