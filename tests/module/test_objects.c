/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Certificates and keys, compared with what OpenSSL reads from the files.
 */
#include "harness.h"

#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/x509.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void expect_bytes(CK_SESSION_HANDLE session, CK_OBJECT_HANDLE object, CK_ATTRIBUTE_TYPE type,
                         const void *value, size_t size)
{
    unsigned char read[8192];
    if (get_attribute(session, object, type, read, sizeof read) != size || memcmp(read, value, size) != 0)
        check_failed(__FILE__, __LINE__, "attribute 0x%lx has another value", type);
}

static void expect_number(CK_SESSION_HANDLE session, CK_OBJECT_HANDLE object, CK_ATTRIBUTE_TYPE type, CK_ULONG value)
{
    expect_bytes(session, object, type, &value, sizeof value);
}

struct flag {
    CK_ATTRIBUTE_TYPE type;
    CK_BBOOL value;
};

static void expect_flags(CK_SESSION_HANDLE session, CK_OBJECT_HANDLE object, const struct flag *flags, size_t count)
{
    for (size_t i = 0; i < count; i++)
        expect_bytes(session, object, flags[i].type, &flags[i].value, sizeof flags[i].value);
}
#define EXPECT_FLAGS(session, object, flags) \
    expect_flags(session, object, flags, sizeof(flags) / sizeof *(flags))

static X509 *load_certificate(const char *name)
{
    char file[64];
    size_t size;
    snprintf(file, sizeof file, "%s.der", name);
    unsigned char *der = read_pki_file(file, &size);
    const unsigned char *position = der;
    X509 *certificate = d2i_X509(NULL, &position, (long)size);
    CHECK(certificate);
    free(der);
    return certificate;
}

static void expect_date(CK_SESSION_HANDLE session, CK_OBJECT_HANDLE object, CK_ATTRIBUTE_TYPE type,
                        const ASN1_TIME *time)
{
    struct tm fields;
    char text[32];
    CHECK(ASN1_TIME_to_tm(time, &fields) == 1);
    CHECK(strftime(text, sizeof text, "%Y%m%d", &fields) == sizeof(CK_DATE));
    expect_bytes(session, object, type, text, sizeof(CK_DATE));
}

static void expect_certificate(CK_SESSION_HANDLE session, const char *name, const char *label, CK_ULONG category)
{
    static const struct flag flags[] = { { CKA_TOKEN, CK_TRUE }, { CKA_PRIVATE, CK_FALSE },
                                         { CKA_TRUSTED, CK_FALSE }, { CKA_MODIFIABLE, CK_FALSE } };
    const CK_OBJECT_HANDLE object = find_object(session, CKO_CERTIFICATE, name);
    X509 *certificate = load_certificate(name);
    unsigned char *encoding = NULL;
    int size = i2d_X509(certificate, &encoding);
    expect_bytes(session, object, CKA_VALUE, encoding, (size_t)size);
    OPENSSL_free(encoding);
    encoding = NULL;
    size = i2d_ASN1_INTEGER(X509_get_serialNumber(certificate), &encoding);
    expect_bytes(session, object, CKA_SERIAL_NUMBER, encoding, (size_t)size);
    OPENSSL_free(encoding);
    encoding = NULL;
    size = i2d_X509_NAME(X509_get_issuer_name(certificate), &encoding);
    expect_bytes(session, object, CKA_ISSUER, encoding, (size_t)size);
    OPENSSL_free(encoding);
    encoding = NULL;
    size = i2d_X509_NAME(X509_get_subject_name(certificate), &encoding);
    expect_bytes(session, object, CKA_SUBJECT, encoding, (size_t)size);
    OPENSSL_free(encoding);
    expect_date(session, object, CKA_START_DATE, X509_get0_notBefore(certificate));
    expect_date(session, object, CKA_END_DATE, X509_get0_notAfter(certificate));
    expect_bytes(session, object, CKA_LABEL, label, strlen(label));
    expect_number(session, object, CKA_CERTIFICATE_TYPE, CKC_X_509);
    expect_number(session, object, CKA_CERTIFICATE_CATEGORY, category);
    EXPECT_FLAGS(session, object, flags);
    X509_free(certificate);
}

static void certificates_are_complete(void)
{
    app("certificates user other ca");
    const CK_SESSION_HANDLE session = open_session();
    expect_certificate(session, "user", "Ștefan Țăranu-Test", CK_CERTIFICATE_CATEGORY_TOKEN_USER);
    expect_certificate(session, "other", "Ioana Popescu  Test", CK_CERTIFICATE_CATEGORY_TOKEN_USER);
    expect_certificate(session, "ca", "vTOKEN Test Qualified CA", CK_CERTIFICATE_CATEGORY_AUTHORITY);
}

/* The parts of an RSA public key, without which NSS cannot tell how long a
 * signature gets. */
static void expect_rsa_key(CK_SESSION_HANDLE session, CK_OBJECT_HANDLE object, const char *name)
{
    X509 *certificate = load_certificate(name);
    BIGNUM *n = NULL, *e = NULL;
    unsigned char bytes[1024];
    EVP_PKEY *key = X509_get0_pubkey(certificate);
    CHECK(EVP_PKEY_get_bn_param(key, OSSL_PKEY_PARAM_RSA_N, &n) == 1);
    CHECK(EVP_PKEY_get_bn_param(key, OSSL_PKEY_PARAM_RSA_E, &e) == 1);
    expect_bytes(session, object, CKA_MODULUS, bytes, (size_t)BN_bn2bin(n, bytes));
    expect_bytes(session, object, CKA_PUBLIC_EXPONENT, bytes, (size_t)BN_bn2bin(e, bytes));
    expect_number(session, object, CKA_KEY_TYPE, CKK_RSA);
    BN_free(n);
    BN_free(e);
    X509_free(certificate);
}

static void private_key_signs_and_reveals_nothing(void)
{
    static const struct flag flags[] = {
        { CKA_TOKEN, CK_TRUE }, { CKA_PRIVATE, CK_FALSE }, { CKA_MODIFIABLE, CK_FALSE },
        { CKA_SENSITIVE, CK_TRUE }, { CKA_ALWAYS_SENSITIVE, CK_TRUE },
        { CKA_EXTRACTABLE, CK_FALSE }, { CKA_NEVER_EXTRACTABLE, CK_TRUE },
        { CKA_SIGN, CK_TRUE }, { CKA_SIGN_RECOVER, CK_FALSE }, { CKA_DECRYPT, CK_FALSE },
        { CKA_UNWRAP, CK_FALSE }, { CKA_DERIVE, CK_FALSE }, { CKA_ALWAYS_AUTHENTICATE, CK_FALSE },
    };
    static const CK_ATTRIBUTE_TYPE secrets[] = { CKA_PRIVATE_EXPONENT, CKA_PRIME_1, CKA_PRIME_2,
                                                 CKA_EXPONENT_1, CKA_EXPONENT_2, CKA_COEFFICIENT };
    const CK_SESSION_HANDLE session = open_session();
    const CK_OBJECT_HANDLE key = find_object(session, CKO_PRIVATE_KEY, "user");
    expect_rsa_key(session, key, "user");
    EXPECT_FLAGS(session, key, flags);
    for (size_t i = 0; i < sizeof secrets / sizeof *secrets; i++) {
        unsigned char buffer[512];
        CK_ATTRIBUTE secret = { secrets[i], buffer, sizeof buffer };
        CHECK_RV(p11->C_GetAttributeValue(session, key, &secret, 1), CKR_ATTRIBUTE_SENSITIVE);
        CHECK(secret.ulValueLen == CK_UNAVAILABLE_INFORMATION);
    }
}

static void public_key_is_for_reading_only(void)
{
    static const struct flag flags[] = {
        { CKA_TOKEN, CK_TRUE }, { CKA_PRIVATE, CK_FALSE }, { CKA_MODIFIABLE, CK_FALSE }, { CKA_VERIFY, CK_FALSE },
        { CKA_VERIFY_RECOVER, CK_FALSE }, { CKA_ENCRYPT, CK_FALSE }, { CKA_WRAP, CK_FALSE }, { CKA_DERIVE, CK_FALSE },
    };
    CK_MECHANISM mechanism = { CKM_RSA_PKCS, NULL, 0 };
    app("certificates user other ca");
    const CK_SESSION_HANDLE session = open_session();
    CK_OBJECT_HANDLE key = find_object(session, CKO_PUBLIC_KEY, "user");
    expect_rsa_key(session, key, "user");
    expect_number(session, key, CKA_MODULUS_BITS, 2048);
    EXPECT_FLAGS(session, key, flags);
    CHECK_RV(p11->C_VerifyInit(session, &mechanism, key), CKR_FUNCTION_NOT_SUPPORTED);
    key = find_object(session, CKO_PUBLIC_KEY, "other");
    expect_rsa_key(session, key, "other");
    expect_number(session, key, CKA_MODULUS_BITS, 3072);
}

static void every_requested_attribute_is_processed(void)
{
    unsigned char exponent[3] = { 0 }, secret[512], tiny = 0x55;
    const CK_SESSION_HANDLE session = open_session();
    const CK_OBJECT_HANDLE key = find_object(session, CKO_PRIVATE_KEY, "user");
    CK_ATTRIBUTE wanted[] = {
        { CKA_PRIVATE_EXPONENT, secret, sizeof secret }, /* will not be revealed */
        { CKA_VALUE, secret, sizeof secret },            /* a private key has none */
        { CKA_MODULUS, &tiny, sizeof tiny },             /* does not fit */
        { CKA_MODULUS, NULL, 0 },                        /* asks for the size */
        { CKA_PUBLIC_EXPONENT, exponent, sizeof exponent },
    };
    const CK_RV rv = p11->C_GetAttributeValue(session, key, wanted, 5);
    CHECK(rv == CKR_ATTRIBUTE_SENSITIVE || rv == CKR_ATTRIBUTE_TYPE_INVALID || rv == CKR_BUFFER_TOO_SMALL);
    for (int i = 0; i < 3; i++)
        CHECK(wanted[i].ulValueLen == CK_UNAVAILABLE_INFORMATION);
    CHECK(tiny == 0x55);
    CHECK(wanted[3].ulValueLen == 256);
    CHECK(wanted[4].ulValueLen == 3 && memcmp(exponent, "\x01\x00\x01", 3) == 0);

    wanted[1].ulValueLen = sizeof secret;
    CHECK_RV(p11->C_GetAttributeValue(session, key, &wanted[1], 1), CKR_ATTRIBUTE_TYPE_INVALID);
    wanted[2].ulValueLen = sizeof tiny;
    CHECK_RV(p11->C_GetAttributeValue(session, key, &wanted[2], 1), CKR_BUFFER_TOO_SMALL);
    CHECK_RV(p11->C_GetAttributeValue(session, key, NULL, 1), CKR_ARGUMENTS_BAD);
    CHECK_RV(p11->C_GetAttributeValue(session, 12345678, &wanted[4], 1), CKR_OBJECT_HANDLE_INVALID);
}

static void searching_compares_whole_values(void)
{
    CK_OBJECT_CLASS class = CKO_CERTIFICATE, no_class = CKO_DATA;
    CK_BBOOL yes = CK_TRUE;
    unsigned char modulus[256], zeros[256] = { 0 };
    char label[] = "Ștefan Țăranu-Test";
    CK_OBJECT_HANDLE found[MANY];
    app("certificates user other ca root");
    const CK_SESSION_HANDLE session = open_session();
    const CK_OBJECT_HANDLE key = find_object(session, CKO_PRIVATE_KEY, "user");
    get_attribute(session, key, CKA_MODULUS, modulus, sizeof modulus);

    CHECK(find(session, NULL, 0, found) == 8);
    CK_ATTRIBUTE by_class[] = { { CKA_CLASS, &class, sizeof class }, { CKA_LABEL, label, sizeof label - 1 } };
    CHECK(find(session, by_class, 1, found) == 4);
    CHECK(find(session, by_class, 2, found) == 1 && found[0] == find_object(session, CKO_CERTIFICATE, "user"));
    CHECK(find(session, &by_class[1], 1, found) == 3);
    by_class[1].ulValueLen--;
    CHECK(find(session, &by_class[1], 1, found) == 0);
    by_class[0].pValue = &no_class;
    CHECK(find(session, by_class, 1, found) == 0);

    CK_ATTRIBUTE by_modulus = { CKA_MODULUS, modulus, sizeof modulus };
    CHECK(find(session, &by_modulus, 1, found) == 2);
    CK_ATTRIBUTE secret = { CKA_PRIVATE_EXPONENT, zeros, sizeof zeros };
    CHECK(find(session, &secret, 1, found) == 0);
    CK_ATTRIBUTE without_value = { CKA_SIGN, NULL, 0 };
    CHECK(find(session, &without_value, 1, found) == 0);
    CK_ATTRIBUTE unknown = { CKA_VENDOR_DEFINED | 0x1234, &yes, sizeof yes };
    CHECK(find(session, &unknown, 1, found) == 0);
    CK_ATTRIBUTE missing = { CKA_LABEL, NULL, 5 };
    CHECK_RV(p11->C_FindObjectsInit(session, &missing, 1), CKR_ATTRIBUTE_VALUE_INVALID);
}

static void searching_returns_objects_in_portions(void)
{
    CK_OBJECT_HANDLE found[5];
    CK_ULONG count = 99;
    app("certificates user renewed expired other ca root");
    const CK_SESSION_HANDLE session = open_session();
    CHECK_RV(p11->C_FindObjects(session, found, 5, &count), CKR_OPERATION_NOT_INITIALIZED);
    CHECK_RV(p11->C_FindObjectsFinal(session), CKR_OPERATION_NOT_INITIALIZED);
    CHECK_RV(p11->C_FindObjectsInit(session, NULL, 0), CKR_OK);
    CHECK_RV(p11->C_FindObjectsInit(session, NULL, 0), CKR_OPERATION_ACTIVE);
    static const CK_ULONG portions[] = { 5, 5, 4, 0, 0 };
    for (size_t i = 0; i < sizeof portions / sizeof *portions; i++) {
        CHECK_RV(p11->C_FindObjects(session, found, 5, &count), CKR_OK);
        CHECK(count == portions[i]);
    }
    CHECK_RV(p11->C_FindObjectsFinal(session), CKR_OK);
    CHECK_RV(p11->C_FindObjects(session, found, 5, &count), CKR_OPERATION_NOT_INITIALIZED);
    CHECK_RV(p11->C_FindObjectsInit(session, NULL, 1), CKR_ARGUMENTS_BAD);
}

int main(int argc, char **argv)
{
    static const struct test tests[] = {
        TEST(certificates_are_complete),
        TEST(private_key_signs_and_reveals_nothing),
        TEST(public_key_is_for_reading_only),
        TEST(every_requested_attribute_is_processed),
        TEST(searching_compares_whole_values),
        TEST(searching_returns_objects_in_portions),
    };
    return RUN_TESTS(argc, argv, tests);
}
