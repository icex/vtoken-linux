/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * C_SignInit and C_Sign: the rules of the specification, what reaches the app,
 * and what becomes of its answers.
 */
#include "harness.h"

#include <string.h>

static CK_RV init(CK_SESSION_HANDLE session, CK_MECHANISM_TYPE type, void *parameters, CK_ULONG size,
                  CK_OBJECT_HANDLE key)
{
    CK_MECHANISM mechanism = { type, parameters, size };
    return p11->C_SignInit(session, &mechanism, key);
}

static void pkcs1_signature_is_valid(void)
{
    unsigned char hash[SHA256_SIZE], signature[SIGNATURE_SIZE];
    const CK_SESSION_HANDLE session = open_session();
    make_hash(1, hash);
    sign_init(session);
    CHECK_RV(sign_hash(session, hash, signature), CKR_OK);
    CHECK(signature_is_valid("user", "SHA256", -1, hash, sizeof hash, signature, sizeof signature));
    CHECK(app_number("signed mechanism") == 1);
    CHECK(app_number("signed size") == SHA256_INFO_SIZE);
}

/* The limit of 2 seconds is for the app, not for the user. */
static void user_may_take_longer_than_the_app(void)
{
    unsigned char hash[SHA256_SIZE], signature[SIGNATURE_SIZE];
    const CK_SESSION_HANDLE session = open_session();
    make_hash(1, hash);
    sign_init(session);
    app("on sign after 3");
    CHECK_RV(sign_hash(session, hash, signature), CKR_OK);
}

static void pss_signatures_are_valid(void)
{
    static const struct {
        CK_RSA_PKCS_PSS_PARAMS parameters;
        const char *digest;
        CK_ULONG size;
        long hash; /* enum vtk_hash */
    } cases[] = {
        { { CKM_SHA_1, CKG_MGF1_SHA1, 20 }, "SHA1", 20, 1 },
        { { CKM_SHA256, CKG_MGF1_SHA256, 32 }, "SHA256", 32, 2 },
        { { CKM_SHA384, CKG_MGF1_SHA384, 48 }, "SHA384", 48, 3 },
        { { CKM_SHA512, CKG_MGF1_SHA512, 64 }, "SHA512", 64, 4 },
        { { CKM_SHA256, CKG_MGF1_SHA256, 0 }, "SHA256", 32, 2 },
        { { CKM_SHA256, CKG_MGF1_SHA256, 222 }, "SHA256", 32, 2 }, /* the most a 2048-bit key can take */
    };
    unsigned char hash[64], signature[SIGNATURE_SIZE];
    memset(hash, 0x5a, sizeof hash);
    const CK_SESSION_HANDLE session = open_session();
    const CK_OBJECT_HANDLE key = find_object(session, CKO_PRIVATE_KEY, "user");
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        CK_RSA_PKCS_PSS_PARAMS parameters = cases[i].parameters;
        CK_ULONG size = sizeof signature;
        CHECK_RV(init(session, CKM_RSA_PKCS_PSS, &parameters, sizeof parameters, key), CKR_OK);
        CHECK_RV(p11->C_Sign(session, hash, cases[i].size, signature, &size), CKR_OK);
        CHECK(size == sizeof signature);
        CHECK(signature_is_valid("user", cases[i].digest, (int)parameters.sLen, hash, cases[i].size,
                                 signature, size));
        CHECK(app_number("signed mechanism") == 2);
        CHECK(app_number("signed hash") == cases[i].hash && app_number("signed mgf-hash") == cases[i].hash);
        CHECK(app_number("signed salt") == (long)parameters.sLen);
    }
}

/* Whether the two hashes may differ is for the app to decide, so it has to know. */
static void other_mask_hash_is_left_to_the_app(void)
{
    CK_RSA_PKCS_PSS_PARAMS parameters = { CKM_SHA256, CKG_MGF1_SHA1, 32 };
    unsigned char hash[SHA256_SIZE], signature[SIGNATURE_SIZE];
    CK_ULONG size = sizeof signature;
    const CK_SESSION_HANDLE session = open_session();
    const CK_OBJECT_HANDLE key = find_object(session, CKO_PRIVATE_KEY, "user");
    make_hash(1, hash);
    CHECK_RV(init(session, CKM_RSA_PKCS_PSS, &parameters, sizeof parameters, key), CKR_OK);
    CHECK_RV(p11->C_Sign(session, hash, sizeof hash, signature, &size), CKR_DATA_INVALID);
    CHECK(app_number("signed hash") == 2 && app_number("signed mgf-hash") == 1);
}

static void the_right_key_signs(void)
{
    CK_MECHANISM mechanism = { CKM_RSA_PKCS, NULL, 0 };
    unsigned char hash[SHA256_SIZE], info[SHA256_INFO_SIZE], signature[384];
    CK_ULONG size = sizeof signature;
    app("certificates user other renewed ca");
    const CK_SESSION_HANDLE session = open_session();
    make_hash(2, hash);
    sha256_info(hash, info);
    CHECK_RV(p11->C_SignInit(session, &mechanism, find_object(session, CKO_PRIVATE_KEY, "other")), CKR_OK);
    CHECK_RV(p11->C_Sign(session, info, sizeof info, signature, &size), CKR_OK);
    CHECK(size == 384);
    CHECK(signature_is_valid("other", "SHA256", -1, hash, sizeof hash, signature, size));
}

static void asking_for_the_length_keeps_the_operation(void)
{
    unsigned char hash[SHA256_SIZE], signature[SIGNATURE_SIZE] = { 0 };
    const CK_SESSION_HANDLE session = open_session();
    const long signatures = app_number("count sign");
    CK_ULONG size = 0;
    make_hash(3, hash);

    CHECK_RV(p11->C_Sign(session, hash, sizeof hash, NULL, &size), CKR_OPERATION_NOT_INITIALIZED);
    sign_init(session);
    CHECK_RV(p11->C_Sign(session, hash, sizeof hash, NULL, &size), CKR_OK);
    CHECK(size == SIGNATURE_SIZE);
    size = SIGNATURE_SIZE - 1;
    CHECK_RV(p11->C_Sign(session, hash, sizeof hash, signature, &size), CKR_BUFFER_TOO_SMALL);
    CHECK(size == SIGNATURE_SIZE && signature[0] == 0);
    CHECK(app_number("count sign") == signatures);

    CHECK_RV(sign_hash(session, hash, signature), CKR_OK);
    CHECK_RV(sign_hash(session, hash, signature), CKR_OPERATION_NOT_INITIALIZED);
    CHECK(app_number("count sign") == signatures + 1);
}

static void data_that_cannot_be_signed_never_reaches_the_app(void)
{
    unsigned char data[SIGNATURE_SIZE] = { 0 }, signature[SIGNATURE_SIZE];
    CK_RSA_PKCS_PSS_PARAMS pss = { CKM_SHA256, CKG_MGF1_SHA256, 32 };
    CK_ULONG size = sizeof signature;
    const CK_SESSION_HANDLE session = open_session();
    const CK_OBJECT_HANDLE key = find_object(session, CKO_PRIVATE_KEY, "user");
    const long signatures = app_number("count sign");

    /* PKCS#1 v1.5 needs 11 bytes for its padding. */
    sign_init(session);
    CHECK_RV(p11->C_Sign(session, data, SIGNATURE_SIZE - 10, signature, &size), CKR_DATA_LEN_RANGE);
    CHECK_RV(p11->C_Sign(session, data, 32, signature, &size), CKR_OPERATION_NOT_INITIALIZED);
    sign_init(session);
    CHECK_RV(p11->C_Sign(session, data, (CK_ULONG)-1, signature, &size), CKR_DATA_LEN_RANGE);
    CHECK_RV(init(session, CKM_RSA_PKCS_PSS, &pss, sizeof pss, key), CKR_OK);
    CHECK_RV(p11->C_Sign(session, data, 20, signature, &size), CKR_DATA_LEN_RANGE);
    sign_init(session);
    CHECK_RV(p11->C_Sign(session, NULL, 32, signature, &size), CKR_ARGUMENTS_BAD);
    CHECK_RV(p11->C_Sign(session, data, 32, signature, &size), CKR_OPERATION_NOT_INITIALIZED);
    sign_init(session);
    CHECK_RV(p11->C_Sign(session, data, 32, signature, NULL), CKR_ARGUMENTS_BAD);
    CHECK_RV(p11->C_Sign(session, data, 32, signature, &size), CKR_OPERATION_NOT_INITIALIZED);
    CHECK(app_number("count sign") == signatures);

    sign_init(session);
    CHECK_RV(p11->C_Sign(session, data, SIGNATURE_SIZE - 11, signature, &size), CKR_OK);
    CHECK(app_number("signed size") == SIGNATURE_SIZE - 11);
}

static void c_signinit_checks_key_and_mechanism(void)
{
    CK_RSA_PKCS_PSS_PARAMS pss = { CKM_SHA256, CKG_MGF1_SHA256, 32 };
    CK_RSA_PKCS_PSS_PARAMS bad_hash = { CKM_SHA224, CKG_MGF1_SHA256, 32 };
    CK_RSA_PKCS_PSS_PARAMS bad_mgf = { CKM_SHA256, CKG_MGF1_SHA224, 32 };
    CK_RSA_PKCS_PSS_PARAMS long_salt = { CKM_SHA256, CKG_MGF1_SHA256, 223 };
    CK_RSA_PKCS_PSS_PARAMS endless_salt = { CKM_SHA256, CKG_MGF1_SHA256, (CK_ULONG)-1 };
    const CK_SESSION_HANDLE session = open_session();
    const CK_OBJECT_HANDLE key = find_object(session, CKO_PRIVATE_KEY, "user");

    CHECK_RV(init(session, CKM_SHA256_RSA_PKCS, NULL, 0, key), CKR_MECHANISM_INVALID);
    CHECK_RV(init(session, CKM_RSA_X_509, NULL, 0, key), CKR_MECHANISM_INVALID);
    CHECK_RV(init(session, CKM_RSA_PKCS, &pss, sizeof pss, key), CKR_MECHANISM_PARAM_INVALID);
    CHECK_RV(init(session, CKM_RSA_PKCS_PSS, NULL, 0, key), CKR_MECHANISM_PARAM_INVALID);
    CHECK_RV(init(session, CKM_RSA_PKCS_PSS, NULL, sizeof pss, key), CKR_MECHANISM_PARAM_INVALID);
    CHECK_RV(init(session, CKM_RSA_PKCS_PSS, &pss, sizeof pss - 1, key), CKR_MECHANISM_PARAM_INVALID);
    CHECK_RV(init(session, CKM_RSA_PKCS_PSS, &bad_hash, sizeof bad_hash, key), CKR_MECHANISM_PARAM_INVALID);
    CHECK_RV(init(session, CKM_RSA_PKCS_PSS, &bad_mgf, sizeof bad_mgf, key), CKR_MECHANISM_PARAM_INVALID);
    CHECK_RV(init(session, CKM_RSA_PKCS_PSS, &long_salt, sizeof long_salt, key), CKR_MECHANISM_PARAM_INVALID);
    CHECK_RV(init(session, CKM_RSA_PKCS_PSS, &endless_salt, sizeof endless_salt, key), CKR_MECHANISM_PARAM_INVALID);
    CHECK_RV(p11->C_SignInit(session, NULL, key), CKR_ARGUMENTS_BAD);
    CHECK_RV(init(session, CKM_RSA_PKCS, NULL, 0, 0), CKR_KEY_HANDLE_INVALID);
    CHECK_RV(init(session, CKM_RSA_PKCS, NULL, 0, find_object(session, CKO_CERTIFICATE, "user")),
             CKR_KEY_HANDLE_INVALID);
    CHECK_RV(init(session, CKM_RSA_PKCS, NULL, 0, find_object(session, CKO_PUBLIC_KEY, "user")),
             CKR_KEY_HANDLE_INVALID);
    CHECK_RV(init(session, CKM_RSA_PKCS, NULL, 0, key), CKR_OK); /* none of the above has started anything */
}

static void a_session_does_one_thing_at_a_time(void)
{
    const CK_SESSION_HANDLE session = open_session(), other = open_session();
    const CK_OBJECT_HANDLE key = find_object(session, CKO_PRIVATE_KEY, "user");
    sign_init(session);
    CHECK_RV(init(session, CKM_RSA_PKCS, NULL, 0, key), CKR_OPERATION_ACTIVE);
    CHECK_RV(p11->C_FindObjectsInit(session, NULL, 0), CKR_OPERATION_ACTIVE);
    CHECK_RV(p11->C_FindObjectsInit(other, NULL, 0), CKR_OK);
    CHECK_RV(init(other, CKM_RSA_PKCS, NULL, 0, key), CKR_OPERATION_ACTIVE);
}

static void errors_of_the_app_are_translated(void)
{
    static const CK_RV expected[] = {
        [1] = CKR_DEVICE_ERROR,            /* VTK_ERR_PROTOCOL */
        [2] = CKR_DEVICE_REMOVED,          /* VTK_ERR_NO_TOKEN */
        [3] = CKR_KEY_HANDLE_INVALID,      /* VTK_ERR_UNKNOWN_KEY */
        [4] = CKR_DATA_INVALID,            /* VTK_ERR_BAD_DATA */
        [5] = CKR_FUNCTION_CANCELED,       /* VTK_ERR_CANCELLED */
        [6] = CKR_USER_NOT_LOGGED_IN,      /* VTK_ERR_LOGIN_REQUIRED */
        [7] = CKR_TOKEN_RESOURCE_EXCEEDED, /* VTK_ERR_BUSY */
        [8] = CKR_FUNCTION_FAILED,         /* VTK_ERR_FAILED */
        [9] = CKR_DEVICE_ERROR,            /* no such code */
    };
    unsigned char hash[SHA256_SIZE], signature[SIGNATURE_SIZE];
    const CK_SESSION_HANDLE session = open_session();
    make_hash(4, hash);
    for (int error = 1; error < 10; error++) {
        app("on sign error %d", error);
        sign_init(session);
        CHECK_RV(sign_hash(session, hash, signature), expected[error]);
        CHECK_RV(sign_hash(session, hash, signature), CKR_OPERATION_NOT_INITIALIZED);
    }
}

static void nonsense_for_a_signature_is_refused(void)
{
    static const char *const cases[] = {
        "signature-too-short", "signature-too-long", "signature-empty", "blob-huge", "other-magic",
        "other-version", "not-a-response", "other-response", "error-with-payload", "over-the-size-limit",
        "empty-payload", "trailing-byte", "last-byte-missing",
    };
    unsigned char hash[SHA256_SIZE], signature[SIGNATURE_SIZE] = { 0 };
    const CK_SESSION_HANDLE session = open_session();
    make_hash(5, hash);
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        app("on sign broken %s", cases[i]);
        sign_init(session);
        CHECK_RV(sign_hash(session, hash, signature), CKR_DEVICE_ERROR);
        CHECK(signature[0] == 0);
    }
}

static void app_that_quits_while_signing_is_a_removed_token(void)
{
    static const char *const cases[] = { "nothing-sent", "half-a-header", "header-only", "half-a-payload" };
    unsigned char hash[SHA256_SIZE], signature[SIGNATURE_SIZE];
    const CK_SESSION_HANDLE session = open_session();
    make_hash(6, hash);
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        app("on sign broken %s", cases[i]);
        sign_init(session);
        CHECK_RV(sign_hash(session, hash, signature), CKR_DEVICE_REMOVED);
    }
    app("on sign normally");
    sign_init(session);
    app("stop");
    CHECK_RV(sign_hash(session, hash, signature), CKR_DEVICE_REMOVED);
    app("start");
}

static void expect_document(const char *expected)
{
    unsigned char hash[SHA256_SIZE], signature[SIGNATURE_SIZE];
    const CK_SESSION_HANDLE session = open_session();
    make_hash(7, hash);
    sign_init(session);
    CHECK_RV(sign_hash(session, hash, signature), CKR_OK);
    CHECK(strcmp(app("signed document"), expected) == 0);
}

static void document_name_is_passed_on(void)
{
    expect_document("");
    set_document("Declarație 112 – ștampilată.pdf");
    expect_document("Declarație 112 – ștampilată.pdf");
    set_document("b.pdf");
    expect_document("b.pdf");
    set_document(NULL);
    expect_document("");
}

static void long_document_name_is_cut_between_characters(void)
{
    /* Two-byte characters at odd positions, so that no even limit can fall
     * between two of them. */
    char name[4002] = "x";
    for (size_t i = 1; i < sizeof name - 1; i += 2)
        memcpy(name + i, "ș", 2);
    unsigned char hash[SHA256_SIZE], signature[SIGNATURE_SIZE];
    const CK_SESSION_HANDLE session = open_session();
    set_document(name);
    make_hash(8, hash);
    sign_init(session);
    CHECK_RV(sign_hash(session, hash, signature), CKR_OK); /* the fake app insists on valid UTF-8 */
    const char *document = app("signed document");
    const size_t length = strlen(document);
    CHECK(length > 200 && length < sizeof name - 1 && length % 2 == 1);
    CHECK(strncmp(document, name, length) == 0);
}

int main(int argc, char **argv)
{
    static const struct test tests[] = {
        TEST(pkcs1_signature_is_valid),
        TEST(user_may_take_longer_than_the_app),
        TEST(pss_signatures_are_valid),
        TEST(other_mask_hash_is_left_to_the_app),
        TEST(the_right_key_signs),
        TEST(asking_for_the_length_keeps_the_operation),
        TEST(data_that_cannot_be_signed_never_reaches_the_app),
        TEST(c_signinit_checks_key_and_mechanism),
        TEST(a_session_does_one_thing_at_a_time),
        TEST(errors_of_the_app_are_translated),
        TEST(nonsense_for_a_signature_is_refused),
        TEST(app_that_quits_while_signing_is_a_removed_token),
        TEST(document_name_is_passed_on),
        TEST(long_document_name_is_cut_between_characters),
    };
    return RUN_TESTS(argc, argv, tests);
}
