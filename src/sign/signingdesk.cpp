// SPDX-License-Identifier: GPL-3.0-or-later
#include "signingdesk.h"

#include "http.h"
#include "logging.h"

namespace vtoken::sign {

using namespace std::chrono_literals;

namespace {

constexpr auto CancelInterval = 100ms;

} // namespace

SigningDesk::SigningDesk(const TokenControls &token) : m_token(token)
{
    m_cancelTimer.setInterval(CancelInterval);
    m_cancelTimer.callOnTimeout([this] { repeatCancellation(); });
}

SigningDesk::~SigningDesk()
{
    std::unique_lock lock(m_mutex);
    m_stop.request_stop();
    while (m_status.state == SigningStatus::State::Working) {
        m_token.cancelPending();
        m_finished.wait_for(lock, CancelInterval);
    }
}

QList<Certificate> SigningDesk::certificates()
{
    std::unique_lock lock(m_mutex);
    if (m_status.state == SigningStatus::State::Working)
        return m_certificates;
    // Posted before the lock is released, so no signature can get in front of
    // it and make us wait for the user.
    auto listed = m_worker.post(&listCertificates);
    lock.unlock();
    const QList<Certificate> certificates = listed.get();
    lock.lock();
    m_certificates = certificates;
    return certificates;
}

void SigningDesk::start(const SigningJob &job, const QString &resultName)
{
    const std::lock_guard lock(m_mutex);
    if (m_status.state == SigningStatus::State::Working)
        throw errors::busy;
    m_status = {SigningStatus::State::Working, {}, {}};
    m_stop = std::stop_source();
    m_worker.post([this, job, resultName, stop = m_stop.get_token()] { sign(job, resultName, stop); });
}

void SigningDesk::sign(const SigningJob &job, const QString &resultName, const std::stop_token &stop)
{
    SigningStatus status{SigningStatus::State::Failed, SigningProblem::Internal, {}};
    m_token.setDocument(job.document->name.toUtf8().constData());
    try {
        const auto outcome = signPdf(job, stop);
        if (const auto *copy = std::get_if<SignedPdf>(&outcome)) {
            const Result result{job.document, resultName, copy->pdf, copy->signature, {}};
            status = {SigningStatus::State::Done, {}, std::make_shared<Result>(result)};
        } else {
            status.failure = std::get<SigningFailure>(outcome);
        }
    } catch (const std::exception &error) {
        // Such as a lack of memory. Without this the page would wait for ever.
        qCCritical(signLog, "Signing failed: %s", error.what());
    }
    m_token.setDocument(nullptr);
    finish(status);
}

void SigningDesk::finish(const SigningStatus &status)
{
    {
        const std::lock_guard lock(m_mutex);
        m_status = status;
    }
    m_finished.notify_all();
}

void SigningDesk::cancel()
{
    {
        const std::lock_guard lock(m_mutex);
        if (m_status.state != SigningStatus::State::Working)
            return;
        m_stop.request_stop();
    }
    // The token may not have been asked yet, and then a single call would have
    // no effect.
    QMetaObject::invokeMethod(&m_cancelTimer, [this] {
        repeatCancellation();
        m_cancelTimer.start();
    });
}

void SigningDesk::repeatCancellation()
{
    const std::lock_guard lock(m_mutex);
    if (m_stop.stop_requested() && m_status.state == SigningStatus::State::Working)
        m_token.cancelPending();
    else
        m_cancelTimer.stop();
}

void SigningDesk::clear()
{
    const std::lock_guard lock(m_mutex);
    if (m_status.state == SigningStatus::State::Working)
        throw errors::busy;
    m_status = {};
}

SigningStatus SigningDesk::status() const
{
    const std::lock_guard lock(m_mutex);
    return m_status;
}

void SigningDesk::markSaved(const ResultPtr &result, const QString &path)
{
    const std::lock_guard lock(m_mutex);
    if (m_status.result != result)
        return;
    auto saved = std::make_shared<Result>(*result);
    saved->savedTo = path;
    m_status.result = saved;
}

} // namespace vtoken::sign
