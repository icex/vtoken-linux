// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "signer.h"
#include "token.h"
#include "worker.h"

#include <QTimer>

#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>

namespace vtoken::sign {

/// The signed copy, until another document takes its place.
struct Result {
    DocumentPtr original;
    QString name;
    QByteArray pdf;
    Signature signature;
    QString savedTo; ///< empty until it was saved
};

using ResultPtr = std::shared_ptr<const Result>;

struct SigningStatus {
    enum class State { Idle, Working, Done, Failed };
    State state = State::Idle;
    std::optional<SigningFailure> failure; ///< if it failed
    ResultPtr result;                      ///< if it is done
};

/// Signs one document at a time, on a thread of its own that does everything
/// with NSS. No function waits for a signature. Create and destroy it on a
/// thread with an event loop; the other functions can be called from any.
class SigningDesk
{
public:
    explicit SigningDesk(const TokenControls &token);
    /// Gives up a signature that is under way.
    ~SigningDesk();

    /// What is on the token, or was when the signature under way began.
    QList<Certificate> certificates();

    /// Throws errors::busy if a signature is under way.
    void start(const SigningJob &job, const QString &resultName);
    /// Does nothing if there is no signature under way.
    void cancel();
    /// Forgets the last signature. Throws errors::busy.
    void clear();

    SigningStatus status() const;
    void markSaved(const ResultPtr &result, const QString &path);

private:
    void sign(const SigningJob &job, const QString &resultName, const std::stop_token &stop);
    void finish(const SigningStatus &status);
    void repeatCancellation();

    const TokenControls m_token;
    QTimer m_cancelTimer;

    mutable std::mutex m_mutex;
    std::condition_variable m_finished;
    SigningStatus m_status;
    std::stop_source m_stop; ///< of the signature under way
    QList<Certificate> m_certificates;

    Worker m_worker; ///< last, because its tasks use the others
};

} // namespace vtoken::sign
