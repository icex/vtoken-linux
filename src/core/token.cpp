// SPDX-License-Identifier: GPL-3.0-or-later
#include "token.h"

#include "log.h"
#include "wire.h"

#include <QCryptographicHash>
#include <QtEndian>

#include <algorithm>

namespace vtoken {

namespace {

constexpr int mostDetailed = 3;
constexpr int derHeader = 2; // tag and length

/// The more detailed, the more certainly unique. ':' would confuse NSS, which
/// writes "token:certificate".
QString label(const X509Certificate &certificate, int detail)
{
    const QString name = QString(certificate.subjectName).replace(u':', u' ').simplified();
    const QString year = certificate.notAfter.toString(QStringLiteral("yyyy"));
    switch (detail) {
    case 0:
        return name;
    case 1:
        return QStringLiteral("%1 (%2)").arg(name, year);
    case 2:
        return QStringLiteral("%1 (%2, %3)")
            .arg(name, year, QString::fromLatin1(certificate.serial.sliced(derHeader).right(4).toHex()));
    default:
        return QStringLiteral("%1 (%2)").arg(name, QString::fromLatin1(certificate.id.toHex()));
    }
}

QStringList uniqueLabels(const QList<X509Certificate> &certificates)
{
    QList<int> details(certificates.size(), 0);
    for (;;) {
        QStringList labels;
        for (qsizetype i = 0; i < certificates.size(); ++i)
            labels.append(label(certificates.at(i), details.at(i)));
        bool unique = true;
        for (qsizetype i = 0; i < labels.size(); ++i) {
            if (labels.count(labels.at(i)) > 1 && details.at(i) < mostDetailed) {
                ++details[i];
                unique = false;
            }
        }
        if (unique)
            return labels;
    }
}

quint32 generationOf(const QList<Token::Entry> &entries)
{
    QByteArrayList ids;
    for (const Token::Entry &entry : entries)
        ids.append(entry.certificate.id);
    // webSIGN may list the same certificates in another order.
    std::sort(ids.begin(), ids.end());
    const QByteArray hash = QCryptographicHash::hash(ids.join(), QCryptographicHash::Sha256);
    return qMax(qFromBigEndian<quint32>(hash.constData()), 1u); // 0 means that there is no token
}

QByteArray describe(const Token::Entry &entry)
{
    const X509Certificate &certificate = entry.certificate;
    const bool hasKey = entry.kind == VTK_CERT_USER;
    const QString date = QStringLiteral("yyyyMMdd");
    return wire::Writer()
        .blob(certificate.id)
        .number(entry.kind)
        .blob(entry.label.toUtf8())
        .blob(certificate.der)
        .blob(certificate.issuer)
        .blob(certificate.serial)
        .blob(certificate.subject)
        .blob(certificate.notBefore.toString(date).toLatin1())
        .blob(certificate.notAfter.toString(date).toLatin1())
        .blob(hasKey ? certificate.modulus : QByteArray())
        .blob(hasKey ? certificate.exponent : QByteArray())
        .payload();
}

} // namespace

Token::Token(const QList<X509Certificate> &holders, const QList<X509Certificate> &issuers)
{
    const QList<X509Certificate> certificates = holders + issuers;
    const QStringList labels = uniqueLabels(certificates);
    QByteArray descriptions;
    for (qsizetype i = 0; i < certificates.size(); ++i) {
        const Entry entry = {i < holders.size() ? VTK_CERT_USER : VTK_CERT_CA, labels.at(i), certificates.at(i)};
        const QByteArray description = describe(entry);
        const qsizetype size = 2 * sizeof(quint32) + descriptions.size() + description.size();
        if (m_entries.size() == VTK_MAX_CERTS || size > VTK_MAX_PAYLOAD) {
            qCWarning(lcCore, "Only %lld of %lld certificates fit on the token", qlonglong(m_entries.size()),
                      qlonglong(certificates.size()));
            break;
        }
        m_entries.append(entry);
        descriptions += description;
    }
    if (m_entries.isEmpty())
        return;
    m_generation = generationOf(m_entries);
    m_listing = wire::Writer().number(m_generation).number(quint32(m_entries.size())).payload() + descriptions;
}

const Token::Entry *Token::findKey(const QByteArray &keyId) const
{
    for (const Entry &entry : m_entries) {
        if (entry.kind == VTK_CERT_USER && entry.certificate.id == keyId)
            return &entry;
    }
    return nullptr;
}

} // namespace vtoken
