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
    m_settings.setSessionKept(true);
    auto *job = createJob<QKeychain::WritePasswordJob>();
    job->setBinaryData(detached(session.bytes())); // the job takes longer than a Secret lives
    QObject::connect(job, &QKeychain::Job::finished, &m_context, [this, job] {
        if (job->error() == QKeychain::NoError)
            return;
        qCWarning(lcCore, "The session will end with vTOKEN, because the password store does not keep it: %s",
                  qUtf8Printable(job->errorString()));
        m_isUnwritable = true;
        m_settings.setSessionKept(false);
    });
    job->start();
}

void KeychainStore::remove()
{
    if (!m_settings.isSessionKept())
        return;
    m_settings.setSessionKept(false);
    auto *job = createJob<QKeychain::DeletePasswordJob>();
    QObject::connect(job, &QKeychain::Job::finished, &m_context, [this, job] {
        if (job->error() != QKeychain::NoError && job->error() != QKeychain::EntryNotFound)
            qCWarning(lcCore, "The password store still has the old session: %s", qUtf8Printable(job->errorString()));
    });
    job->start();
}

} // namespace vtoken
