// SPDX-License-Identifier: GPL-3.0-or-later
#include "signdata.h"

#include "opensslptr.h"

#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>

#include <string_view>

namespace vtoken {

namespace {

using namespace std::string_view_literals;

struct Hash {
    vtk_hash id;
    const char *name; // the same for webSIGN and OpenSSL
    qsizetype size;
    std::string_view digestInfo; // DER up to the hash itself
};

constexpr Hash hashes[] = {
    {VTK_HASH_SHA1, "sha1", 20, "\x30\x21\x30\x09\x06\x05\x2b\x0e\x03\x02\x1a\x05\x00\x04\x14"sv},
    {VTK_HASH_SHA256, "sha256", 32,
     "\x30\x31\x30\x0d\x06\x09\x60\x86\x48\x01\x65\x03\x04\x02\x01\x05\x00\x04\x20"sv},
    {VTK_HASH_SHA384, "sha384", 48,
     "\x30\x41\x30\x0d\x06\x09\x60\x86\x48\x01\x65\x03\x04\x02\x02\x05\x00\x04\x30"sv},
    {VTK_HASH_SHA512, "sha512", 64,
     "\x30\x51\x30\x0d\x06\x09\x60\x86\x48\x01\x65\x03\x04\x02\x03\x05\x00\x04\x40"sv},
};

/// Of a PSS request the one it names, otherwise the one the DigestInfo names.
const Hash *findHash(const wire::SignRequest &request)
{
    for (const Hash &hash : hashes) {
        const bool found = request.mechanism == VTK_MECH_RSA_PSS
            ? request.hash == hash.id && request.data.size() == hash.size
            : request.data.startsWith(hash.digestInfo)
                && request.data.size() == qsizetype(hash.digestInfo.size()) + hash.size;
        if (found)
            return &hash;
    }
    return nullptr;
}

using KeyContext = OpenSslPtr<EVP_PKEY_CTX, EVP_PKEY_CTX_free>;

KeyContext verification(const X509Certificate &certificate)
{
    return KeyContext(EVP_PKEY_CTX_new_from_pkey(nullptr, X509_get0_pubkey(certificate.x509.get()), nullptr));
}

const unsigned char *bytes(const QByteArray &array)
{
    return reinterpret_cast<const unsigned char *>(array.constData());
}

bool verifyWithSalt(const QByteArray &signature, const wire::SignRequest &request,
                    const X509Certificate &certificate, int saltLength)
{
    const EVP_MD *digest = EVP_get_digestbyname(findHash(request)->name);
    const KeyContext context = verification(certificate);
    return EVP_PKEY_verify_init(context.get()) == 1
        && EVP_PKEY_CTX_set_rsa_padding(context.get(), RSA_PKCS1_PSS_PADDING) == 1
        && EVP_PKEY_CTX_set_signature_md(context.get(), digest) == 1
        && EVP_PKEY_CTX_set_rsa_mgf1_md(context.get(), digest) == 1
        && EVP_PKEY_CTX_set_rsa_pss_saltlen(context.get(), saltLength) == 1
        && EVP_PKEY_verify(context.get(), bytes(signature), size_t(signature.size()), bytes(request.data),
                           size_t(request.data.size()))
        == 1;
}

/// The DigestInfo inside a PKCS#1 v1.5 signature. Empty if another key made it.
QByteArray recoverDigestInfo(const QByteArray &signature, const X509Certificate &certificate)
{
    const KeyContext context = verification(certificate);
    QByteArray data(certificate.modulus.size(), Qt::Uninitialized);
    size_t length = size_t(data.size());
    if (EVP_PKEY_verify_recover_init(context.get()) != 1
        || EVP_PKEY_CTX_set_rsa_padding(context.get(), RSA_PKCS1_PADDING) != 1
        || EVP_PKEY_verify_recover(context.get(), reinterpret_cast<unsigned char *>(data.data()), &length,
                                   bytes(signature), size_t(signature.size()))
            != 1)
        return {};
    data.truncate(qsizetype(length));
    return data;
}

} // namespace

bool isSignable(const wire::SignRequest &request, const X509Certificate &certificate)
{
    const Hash *hash = findHash(request);
    if (!hash)
        return false;
    switch (request.mechanism) {
    case VTK_MECH_RSA_PKCS:
        return request.hash == VTK_HASH_NONE && request.mgfHash == VTK_HASH_NONE && request.saltLength == 0;
    case VTK_MECH_RSA_PSS:
        // RFC 8017, 9.1.1: hash, salt and two more bytes have to fit into the modulus.
        return request.mgfHash == request.hash
            && qint64(request.saltLength) <= certificate.modulus.size() - hash->size - 2;
    default:
        return false;
    }
}

QString hashName(const wire::SignRequest &request)
{
    return QLatin1StringView(findHash(request)->name);
}

bool verifies(const QByteArray &signature, const wire::SignRequest &request, const X509Certificate &certificate)
{
    // OpenSSL would accept a PKCS#1 v1.5 signature without its leading zeros,
    // but the receiver need not.
    const bool good = signature.size() == certificate.modulus.size()
        && (request.mechanism == VTK_MECH_RSA_PSS
                ? verifyWithSalt(signature, request, certificate, int(request.saltLength))
                : recoverDigestInfo(signature, certificate) == request.data);
    ERR_clear_error();
    return good;
}

bool madeByKeyOf(const X509Certificate &certificate, const QByteArray &signature, const wire::SignRequest &request)
{
    const bool made = request.mechanism == VTK_MECH_RSA_PSS
        ? verifyWithSalt(signature, request, certificate, RSA_PSS_SALTLEN_AUTO)
        : !recoverDigestInfo(signature, certificate).isEmpty();
    ERR_clear_error();
    return made;
}

} // namespace vtoken
