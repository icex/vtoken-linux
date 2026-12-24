// SPDX-License-Identifier: GPL-3.0-or-later
#include "keychainstore.h"

#include "log.h"

#include <qt6keychain/keychain.h>

namespace vtoken {

namespace {

/// Gives the job its place in the store. KWallet shows the first name to the
/// user, as that of the program that asks for access and as that of a folder.
template<typename Job>
Job *createJob()
{
    auto *job = new Job(QStringLiteral("vTOKEN")); // deletes itself when it has finished
    job->setKey(QStringLiteral("webSIGN session"));
    return job;
}

} // namespace

KeychainStore::KeychainStore()
{
    if (m_settings.isSessionLeftOver())
        KeychainStore::remove({});
}

bool KeychainStore::isEmpty() const
{
    return m_isUnreadable || !m_settings.isSessionKept();
}

void KeychainStore::load(QObject *context, const std::function<void(const Secret &)> &done)
{
    auto *job = createJob<QKeychain::ReadPasswordJob>();
    QObject::connect(job, &QKeychain::Job::finished, context, [this, job, done] {
        if (job->error() == QKeychain::EntryNotFound) {
            m_settings.setSessionKept(false);
        } else if (job->error() != QKeychain::NoError) {
            qCWarning(lcCore, "The password store does not give us the session: %s", qUtf8Printable(job->errorString()));
            m_isUnreadable = true;
        } else if (job->binaryData().isEmpty()) {
            // KWallet does that if it cannot talk to its own wallet.
            qCWarning(lcCore, "The password store says that it has the session, but it does not give it to us");
        }
        done(Secret(job->binaryData()));
    });
    job->start();
}

void KeychainStore::save(const Secret &session)
{
    if (m_isUnwritable)
        return;
    const bool mayHaveOne = m_settings.isSessionKept() || m_settings.isSessionLeftOver();
    m_settings.setSessionKept(true);
    const int number = ++m_lastJob;
    auto *job = createJob<QKeychain::WritePasswordJob>();
    job->setBinaryData(detached(session.bytes())); // the job takes longer than a Secret lives
    QObject::connect(job, &QKeychain::Job::finished, &m_context, [this, job, number, mayHaveOne] {
        const bool isKept = job->error() == QKeychain::NoError;
        if (!isKept) {
            qCWarning(lcCore, "The session will end with vTOKEN, because the password store does not keep it: %s",
                      qUtf8Printable(job->errorString()));
            m_isUnwritable = true;
        }
        if (number != m_lastJob)
            return;
        m_settings.setSessionLeftOver(!isKept && mayHaveOne);
        m_settings.setSessionKept(isKept);
    });
    job->start();
}

void KeychainStore::remove(const std::function<void()> &failed)
{
    if (!m_settings.isSessionKept() && !m_settings.isSessionLeftOver())
        return;
    // Now, because the app may be about to exit, or the store may not be there.
    m_settings.setSessionLeftOver(true);
    m_settings.setSessionKept(false);
    const int number = ++m_lastJob;
    auto *job = createJob<QKeychain::DeletePasswordJob>();
    QObject::connect(job, &QKeychain::Job::finished, &m_context, [this, job, number, failed] {
        if (job->error() != QKeychain::NoError && job->error() != QKeychain::EntryNotFound) {
            qCWarning(lcCore, "The password store still has the old session, so the next start has to remove it: %s",
                      qUtf8Printable(job->errorString()));
            if (failed)
                failed();
        } else if (number == m_lastJob) {
            m_settings.setSessionLeftOver(false);
        }
    });
    job->start();
}

} // namespace vtoken
