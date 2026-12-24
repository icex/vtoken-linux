// SPDX-License-Identifier: GPL-3.0-or-later
#include "x509certificate.h"

#include "displaytext.h"
#include "opensslptr.h"

#include <QCryptographicHash>
#include <QTimeZone>

#include <openssl/bio.h>
#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509v3.h>

namespace vtoken {

namespace {

X509 *readDer(const QByteArray &bytes)
{
    const auto *position = reinterpret_cast<const unsigned char *>(bytes.constData());
    const auto *end = position + bytes.size();
    OpenSslPtr<X509, X509_free> x509(d2i_X509(nullptr, &position, long(bytes.size())));
    return x509 && position == end ? x509.release() : nullptr;
}

X509 *readPem(const QByteArray &bytes)
{
    const OpenSslPtr<BIO, BIO_free> input(BIO_new_mem_buf(bytes.constData(), int(bytes.size())));
    // PEM can be encrypted, and by default OpenSSL asks for the password on the terminal.
    const auto noPassword = [](char *, int, int, void *) { return -1; };
    return input ? PEM_read_bio_X509(input.get(), nullptr, noPassword, nullptr) : nullptr;
}

/// Calls one of OpenSSL's i2d functions, which write DER.
template<typename Encode, typename Object>
QByteArray toDer(Encode encode, Object *object)
{
    const int length = encode(object, nullptr);
    if (length <= 0)
        return {};
    QByteArray der(length, Qt::Uninitialized);
    auto *position = reinterpret_cast<unsigned char *>(der.data());
    encode(object, &position);
    return der;
}

QByteArray toDer(const X509_NAME *name)
{
    const unsigned char *der = nullptr;
    size_t length = 0;
    if (X509_NAME_get0_der(name, &der, &length) != 1)
        return {};
    return QByteArray(reinterpret_cast<const char *>(der), qsizetype(length));
}

QByteArray toUtf8(const ASN1_STRING *string)
{
    unsigned char *utf8 = nullptr;
    const int length = ASN1_STRING_to_UTF8(&utf8, string);
    if (length < 0)
        return {};
    const QByteArray copy(reinterpret_cast<const char *>(utf8), length);
    OPENSSL_free(utf8);
    return copy;
}

QString nameEntry(const X509_NAME *name, int nid)
{
    // The last one is the most specific, and the one NSS shows.
    int index = -1;
    for (int next = index; (next = X509_NAME_get_index_by_NID(name, nid, next)) >= 0;)
        index = next;
    if (index < 0)
        return {};
    return displayText(QString::fromUtf8(toUtf8(X509_NAME_ENTRY_get_data(X509_NAME_get_entry(name, index)))));
}

QString shownName(const X509_NAME *name)
{
    const QString commonName = nameEntry(name, NID_commonName);
    return commonName.isEmpty() ? nameEntry(name, NID_organizationName) : commonName;
}

QDateTime toDateTime(const ASN1_TIME *time)
{
    tm parts = {};
    if (ASN1_TIME_to_tm(time, &parts) != 1)
        return {};
    return QDateTime(QDate(parts.tm_year + 1900, parts.tm_mon + 1, parts.tm_mday),
                     QTime(parts.tm_hour, parts.tm_min, parts.tm_sec), QTimeZone::UTC);
}

QByteArray keyNumber(const EVP_PKEY *key, const char *parameter)
{
    BIGNUM *raw = nullptr;
    if (EVP_PKEY_get_bn_param(key, parameter, &raw) != 1)
        return {};
    const OpenSslPtr<BIGNUM, BN_free> number(raw);
    QByteArray bytes(BN_num_bytes(raw), Qt::Uninitialized);
    BN_bn2bin(raw, reinterpret_cast<unsigned char *>(bytes.data()));
    return bytes;
}

QList<QUrl> caIssuersUrls(const X509 *x509)
{
    const OpenSslPtr<AUTHORITY_INFO_ACCESS, AUTHORITY_INFO_ACCESS_free> access(
        static_cast<AUTHORITY_INFO_ACCESS *>(X509_get_ext_d2i(x509, NID_info_access, nullptr, nullptr)));
    QList<QUrl> urls;
    for (int i = 0; access && i < sk_ACCESS_DESCRIPTION_num(access.get()); ++i) {
        const ACCESS_DESCRIPTION *entry = sk_ACCESS_DESCRIPTION_value(access.get(), i);
        int type = 0;
        const void *location = GENERAL_NAME_get0_value(entry->location, &type);
        if (OBJ_obj2nid(entry->method) != NID_ad_ca_issuers || type != GEN_URI)
            continue;
        const QUrl url = QUrl::fromEncoded(toUtf8(static_cast<const ASN1_STRING *>(location)), QUrl::StrictMode);
        if (url.scheme() == QLatin1StringView("http") || url.scheme() == QLatin1StringView("https"))
            urls.append(url);
    }
    return urls;
}

} // namespace

std::optional<X509Certificate> X509Certificate::parse(const QByteArray &bytes)
{
    X509 *raw = readDer(bytes);
    if (!raw)
        raw = readPem(bytes);
    ERR_clear_error(); // the queue is shared with Qt's TLS code
    if (!raw)
        return {};

    X509Certificate result;
    result.x509 = std::shared_ptr<X509>(raw, X509_free);
    result.der = toDer(i2d_X509, raw);
    result.id = QCryptographicHash::hash(result.der, QCryptographicHash::Sha256);
    result.issuer = toDer(X509_get_issuer_name(raw));
    result.serial = toDer(i2d_ASN1_INTEGER, X509_get0_serialNumber(raw));
    result.subject = toDer(X509_get_subject_name(raw));
    result.subjectName = shownName(X509_get_subject_name(raw));
    if (result.subjectName.isEmpty())
        result.subjectName = QString::fromLatin1(result.shortId());
    result.issuerName = shownName(X509_get_issuer_name(raw));
    result.notBefore = toDateTime(X509_get0_notBefore(raw));
    result.notAfter = toDateTime(X509_get0_notAfter(raw));
    result.issuerUrls = caIssuersUrls(raw);
    if (const EVP_PKEY *key = X509_get0_pubkey(raw); key && EVP_PKEY_is_a(key, "RSA")) {
        result.modulus = keyNumber(key, OSSL_PKEY_PARAM_RSA_N);
        result.exponent = keyNumber(key, OSSL_PKEY_PARAM_RSA_E);
    }
    ERR_clear_error();
    if (!result.notBefore.isValid() || !result.notAfter.isValid())
        return {};
    return result;
}

bool X509Certificate::isIssuedBy(const X509Certificate &other) const
{
    const bool issued = X509_check_issued(other.x509.get(), x509.get()) == X509_V_OK
        && X509_verify(x509.get(), X509_get0_pubkey(other.x509.get())) == 1;
    ERR_clear_error();
    return issued;
}

} // namespace vtoken
