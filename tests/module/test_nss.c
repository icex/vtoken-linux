/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The module under NSS, with the calls that Chromium and Firefox make to find a
 * client certificate and to sign with it, while the token goes and comes back.
 *
 *     module-nss MODULE PKI_DIR
 */
#include "testing.h"

#include <cert.h>
#include <keyhi.h>
#include <nss.h>
#include <pk11pub.h>
#include <prerror.h>
#include <secerr.h>
#include <secmod.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK_NSS(condition) \
    ((condition) ? (void)0 \
                 : check_failed(__FILE__, __LINE__, "%s (%s)", #condition, PR_ErrorToName(PR_GetError())))

static SECMODModule *load_module(const char *path)
{
    char configuration[4096];
    CHECK(snprintf(configuration, sizeof configuration, "library=\"%s\" name=\"vTOKEN\"", path)
          < (int)sizeof configuration);
    SECMODModule *module = SECMOD_LoadUserModule(configuration, NULL, PR_FALSE);
    CHECK_NSS(module && module->loaded);
    return module;
}

static bool is_certificate(const CERTCertificate *certificate, const char *name)
{
    char file[64];
    size_t size;
    snprintf(file, sizeof file, "%s.der", name);
    unsigned char *der = read_pki_file(file, &size);
    const bool same = certificate->derCert.len == size && memcmp(certificate->derCert.data, der, size) == 0;
    free(der);
    return same;
}

/* The certificates a browser offers to the user. NULL if there are none. */
static CERTCertList *client_certificates(void)
{
    return CERT_FindUserCertsByUsage(CERT_GetDefaultCertDB(), certUsageSSLClient, PR_FALSE, PR_FALSE, NULL);
}

static bool only_client_certificate_is(const char *name)
{
    CERTCertList *list = client_certificates();
    if (!list)
        return name == NULL;
    CERTCertListNode *first = CERT_LIST_HEAD(list);
    const bool result = name && !CERT_LIST_END(first, list) && CERT_LIST_END(CERT_LIST_NEXT(first), list)
        && is_certificate(first->cert, name);
    CERT_DestroyCertList(list);
    return result;
}

/* NSS looks after a token about once a second. */
static void wait_for_client_certificate(const char *name)
{
    const double limit = now() + 10;
    while (!only_client_certificate_is(name)) {
        if (now() > limit)
            check_failed(__FILE__, __LINE__, "NSS has not noticed that %s is on the token", name ? name : "nothing");
        usleep(50000);
    }
}

static CERTCertificate *client_certificate(void)
{
    CERTCertList *list = client_certificates();
    CHECK_NSS(list);
    CERTCertificate *certificate = CERT_DupCertificate(CERT_LIST_HEAD(list)->cert);
    CERT_DestroyCertList(list);
    return certificate;
}

enum { SIGNATURE_SIZE = 256 };

static SECStatus sign(SECKEYPrivateKey *key, CK_MECHANISM_TYPE mechanism, SECItem *parameters, unsigned char *data,
                      unsigned size, unsigned char signature[SIGNATURE_SIZE])
{
    const SECItem hash = { siBuffer, data, size };
    SECItem result = { siBuffer, signature, SIGNATURE_SIZE };
    const int length = PK11_SignatureLen(key);
    if (length <= 0) /* the key has gone */
        return SECFailure;
    CHECK(length == SIGNATURE_SIZE);
    const SECStatus status = PK11_SignWithMechanism(key, mechanism, parameters, &result, &hash);
    CHECK(status != SECSuccess || result.len == SIGNATURE_SIZE);
    return status;
}

static SECStatus sign_pkcs1(SECKEYPrivateKey *key, const unsigned char hash[SHA256_SIZE],
                            unsigned char signature[SIGNATURE_SIZE])
{
    unsigned char info[SHA256_INFO_SIZE];
    sha256_info(hash, info);
    return sign(key, CKM_RSA_PKCS, NULL, info, sizeof info, signature);
}

/* TLS 1.2 uses the first of these two, TLS 1.3 the second. */
static void expect_signatures(const char *name)
{
    unsigned char hash[SHA256_SIZE], signature[SIGNATURE_SIZE];
    CK_RSA_PKCS_PSS_PARAMS pss = { CKM_SHA256, CKG_MGF1_SHA256, SHA256_SIZE };
    SECItem parameters = { siBuffer, (unsigned char *)&pss, sizeof pss };
    memset(hash, 0x17, sizeof hash);

    CERTCertificate *certificate = client_certificate();
    CHECK(is_certificate(certificate, name));
    SECKEYPrivateKey *key = PK11_FindKeyByAnyCert(certificate, NULL);
    CHECK_NSS(key && SECKEY_GetPrivateKeyType(key) == rsaKey);
    CHECK(PK11_DoesMechanism(key->pkcs11Slot, CKM_RSA_PKCS_PSS));

    CHECK_NSS(sign_pkcs1(key, hash, signature) == SECSuccess);
    CHECK(signature_is_valid(name, "SHA256", -1, hash, sizeof hash, signature, sizeof signature));
    CHECK_NSS(sign(key, CKM_RSA_PKCS_PSS, &parameters, hash, sizeof hash, signature) == SECSuccess);
    CHECK(signature_is_valid(name, "SHA256", SHA256_SIZE, hash, sizeof hash, signature, sizeof signature));

    SECKEY_DestroyPrivateKey(key);
    CERT_DestroyCertificate(certificate);
}

/* A browser sends the issuers along, and picks certificates by them. */
static void expect_issuer(void)
{
    CERTCertificate *certificate = client_certificate();
    CERTCertificate *issuer = CERT_FindCertIssuer(certificate, PR_Now(), certUsageAnyCA);
    CHECK_NSS(issuer && is_certificate(issuer, "ca"));
    CERT_DestroyCertificate(issuer);
    CERT_DestroyCertificate(certificate);
}

/* The token must not be a way to bring in a trusted root. */
static void expect_no_trust_in_root(void)
{
    CERTCertificate *certificate = client_certificate();
    CHECK(CERT_VerifyCertificateNow(CERT_GetDefaultCertDB(), certificate, PR_TRUE, certificateUsageSSLClient, NULL,
                                    NULL) == SECFailure);
    CHECK_NSS(PR_GetError() == SEC_ERROR_UNTRUSTED_ISSUER);
    CERT_DestroyCertificate(certificate);
}

/* Firefox starts from the keys. */
static void expect_firefox_finds_it(PK11SlotInfo *slot, const char *name)
{
    CHECK(PK11_IsPresent(slot) && !PK11_NeedLogin(slot));
    SECKEYPrivateKeyList *keys = PK11_ListPrivKeysInSlot(slot, NULL, NULL);
    CHECK_NSS(keys);
    SECKEYPrivateKeyListNode *node = PRIVKEY_LIST_HEAD(keys);
    CHECK(!PRIVKEY_LIST_END(node, keys) && PRIVKEY_LIST_END(PRIVKEY_LIST_NEXT(node), keys));
    CERTCertList *certificates = PK11_GetCertsMatchingPrivateKey(node->key);
    CHECK_NSS(certificates && is_certificate(CERT_LIST_HEAD(certificates)->cert, name));
    CERT_DestroyCertList(certificates);
    SECKEY_DestroyPrivateKeyList(keys);
}

/* vtoken-sign tells these cases apart to explain what went wrong. */
static void expect_errors(void)
{
    static const struct {
        int status; /* enum vtk_status */
        PRErrorCode error;
    } cases[] = {
        { 2, SEC_ERROR_NO_TOKEN },
        { 3, SEC_ERROR_INVALID_KEY },
        { 5, SEC_ERROR_LIBRARY_FAILURE }, /* cancelled; NSS has nothing better */
        { 6, SEC_ERROR_TOKEN_NOT_LOGGED_IN },
        { 8, SEC_ERROR_PKCS11_FUNCTION_FAILED },
    };
    unsigned char hash[SHA256_SIZE] = { 0 }, signature[SIGNATURE_SIZE];
    CERTCertificate *certificate = client_certificate();
    SECKEYPrivateKey *key = PK11_FindKeyByAnyCert(certificate, NULL);
    CHECK_NSS(key);
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        app("on sign error %d", cases[i].status);
        CHECK(sign_pkcs1(key, hash, signature) == SECFailure);
        CHECK_NSS(PR_GetError() == cases[i].error);
    }
    app("on sign normally");
    CHECK_NSS(sign_pkcs1(key, hash, signature) == SECSuccess);
    SECKEY_DestroyPrivateKey(key);
    CERT_DestroyCertificate(certificate);
}

static void expect_key_of_a_removed_certificate_to_fail(void)
{
    unsigned char hash[SHA256_SIZE] = { 0 }, signature[SIGNATURE_SIZE];
    CERTCertificate *certificate = client_certificate();
    SECKEYPrivateKey *key = PK11_FindKeyByAnyCert(certificate, NULL);
    CHECK_NSS(key);
    app("certificates renewed ca");
    CHECK(sign_pkcs1(key, hash, signature) == SECFailure);
    wait_for_client_certificate("renewed");
    CHECK(sign_pkcs1(key, hash, signature) == SECFailure);
    SECKEY_DestroyPrivateKey(key);
    CERT_DestroyCertificate(certificate);
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: %s MODULE PKI_DIR\n", argv[0]);
        return 2;
    }
    pki = argv[2];
    app_start();
    app("certificates user ca");
    CHECK_NSS(NSS_NoDB_Init(NULL) == SECSuccess);
    SECMODModule *module = load_module(argv[1]);
    CHECK(module->slotCount == 1);
    PK11SlotInfo *slot = module->slots[0];

    CHECK(only_client_certificate_is("user"));
    expect_signatures("user");
    expect_issuer();
    expect_firefox_finds_it(slot, "user");
    expect_errors();

    expect_key_of_a_removed_certificate_to_fail();
    expect_signatures("renewed");
    expect_firefox_finds_it(slot, "renewed");
    app("certificates");
    wait_for_client_certificate(NULL);
    app("certificates user ca");
    wait_for_client_certificate("user");
    app("stop");
    wait_for_client_certificate(NULL);
    app("start");
    wait_for_client_certificate("user");
    expect_signatures("user");

    /* C_Finalize, dlclose, and all over again. */
    CHECK_NSS(SECMOD_UnloadUserModule(module) == SECSuccess);
    SECMOD_DestroyModule(module);
    CHECK(only_client_certificate_is(NULL));
    app("certificates user ca root");
    module = load_module(argv[1]);
    expect_signatures("user");
    /* Comes last: NSS keeps the issuer in a cache afterwards, and with it the
     * module, until it shuts down. */
    expect_no_trust_in_root();
    CHECK_NSS(SECMOD_UnloadUserModule(module) == SECSuccess);
    SECMOD_DestroyModule(module);
    CHECK_NSS(NSS_Shutdown() == SECSuccess);

    const char *violations = app("violations");
    if (*violations)
        check_failed(__FILE__, __LINE__, "the module broke the protocol: %s", violations);
    return 0;
}
