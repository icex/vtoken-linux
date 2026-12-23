/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "harness.h"

#include <dlfcn.h>
#include <openssl/evp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

CK_FUNCTION_LIST *p11;
void (*set_document)(const char *utf8);
void (*cancel_pending)(void);

static void load_module(const char *path)
{
    void *library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!library)
        check_failed(__FILE__, __LINE__, "%s", dlerror());
    CK_RV (*get_function_list)(CK_FUNCTION_LIST_PTR_PTR);
    *(void **)&get_function_list = dlsym(library, "C_GetFunctionList");
    *(void **)&set_document = dlsym(library, "vtoken_set_document");
    *(void **)&cancel_pending = dlsym(library, "vtoken_cancel_pending");
    CHECK(get_function_list && set_document && cancel_pending);
    CHECK_RV(get_function_list(&p11), CKR_OK);
}

static void run_test(const struct test *test)
{
    printf("%s\n", test->name);
    fflush(stdout);
    app("certificates user ca");
    app("on status normally");
    app("on list normally");
    app("on sign normally");
    CHECK_RV(p11->C_Initialize(NULL), CKR_OK);
    test->run();
    CHECK_RV(p11->C_Finalize(NULL), CKR_OK);
    const char *violations = app("violations");
    if (*violations)
        check_failed(__FILE__, __LINE__, "the module broke the protocol: %s", violations);
}

int run_tests(int argc, char **argv, const struct test *tests, size_t count)
{
    if (argc < 3) {
        fprintf(stderr, "usage: %s MODULE PKI_DIR [TEST...]\n", argv[0]);
        return 2;
    }
    pki = argv[2];
    app_start();
    load_module(argv[1]);
    if (argc == 3) {
        for (size_t i = 0; i < count; i++)
            run_test(&tests[i]);
        return 0;
    }
    for (int named = 3; named < argc; named++) {
        size_t i = 0;
        while (i < count && strcmp(tests[i].name, argv[named]) != 0)
            i++;
        if (i == count)
            check_failed(__FILE__, __LINE__, "there is no test %s", argv[named]);
        run_test(&tests[i]);
    }
    return 0;
}

void check_rv(const char *file, int line, const char *call, CK_RV rv, const char *expected_name, CK_RV expected)
{
    if (rv != expected)
        check_failed(file, line, "%s returned 0x%lx instead of %s", call, rv, expected_name);
}

void call_everything(void (*judge)(const char *function, CK_RV rv))
{
#define CALL(function, ...) judge(#function, p11->function(__VA_ARGS__))
    CALL(C_GetInfo, NULL);
    CALL(C_GetSlotList, CK_FALSE, NULL, NULL);
    CALL(C_GetSlotInfo, 0, NULL);
    CALL(C_GetTokenInfo, 0, NULL);
    CALL(C_WaitForSlotEvent, 0, NULL, NULL);
    CALL(C_GetMechanismList, 0, NULL, NULL);
    CALL(C_GetMechanismInfo, 0, 0, NULL);
    CALL(C_InitToken, 0, NULL, 0, NULL);
    CALL(C_InitPIN, 0, NULL, 0);
    CALL(C_SetPIN, 0, NULL, 0, NULL, 0);
    CALL(C_OpenSession, 0, 0, NULL, NULL, NULL);
    CALL(C_CloseSession, 0);
    CALL(C_CloseAllSessions, 99);
    CALL(C_GetSessionInfo, 0, NULL);
    CALL(C_GetOperationState, 0, NULL, NULL);
    CALL(C_SetOperationState, 0, NULL, 0, 0, 0);
    CALL(C_Login, 0, 0, NULL, 0);
    CALL(C_Logout, 0);
    CALL(C_CreateObject, 0, NULL, 0, NULL);
    CALL(C_CopyObject, 0, 0, NULL, 0, NULL);
    CALL(C_DestroyObject, 0, 0);
    CALL(C_GetObjectSize, 0, 0, NULL);
    CALL(C_GetAttributeValue, 0, 0, NULL, 0);
    CALL(C_SetAttributeValue, 0, 0, NULL, 0);
    CALL(C_FindObjectsInit, 0, NULL, 0);
    CALL(C_FindObjects, 0, NULL, 0, NULL);
    CALL(C_FindObjectsFinal, 0);
    CALL(C_EncryptInit, 0, NULL, 0);
    CALL(C_Encrypt, 0, NULL, 0, NULL, NULL);
    CALL(C_EncryptUpdate, 0, NULL, 0, NULL, NULL);
    CALL(C_EncryptFinal, 0, NULL, NULL);
    CALL(C_DecryptInit, 0, NULL, 0);
    CALL(C_Decrypt, 0, NULL, 0, NULL, NULL);
    CALL(C_DecryptUpdate, 0, NULL, 0, NULL, NULL);
    CALL(C_DecryptFinal, 0, NULL, NULL);
    CALL(C_DigestInit, 0, NULL);
    CALL(C_Digest, 0, NULL, 0, NULL, NULL);
    CALL(C_DigestUpdate, 0, NULL, 0);
    CALL(C_DigestKey, 0, 0);
    CALL(C_DigestFinal, 0, NULL, NULL);
    CALL(C_SignInit, 0, NULL, 0);
    CALL(C_Sign, 0, NULL, 0, NULL, NULL);
    CALL(C_SignUpdate, 0, NULL, 0);
    CALL(C_SignFinal, 0, NULL, NULL);
    CALL(C_SignRecoverInit, 0, NULL, 0);
    CALL(C_SignRecover, 0, NULL, 0, NULL, NULL);
    CALL(C_VerifyInit, 0, NULL, 0);
    CALL(C_Verify, 0, NULL, 0, NULL, 0);
    CALL(C_VerifyUpdate, 0, NULL, 0);
    CALL(C_VerifyFinal, 0, NULL, 0);
    CALL(C_VerifyRecoverInit, 0, NULL, 0);
    CALL(C_VerifyRecover, 0, NULL, 0, NULL, NULL);
    CALL(C_DigestEncryptUpdate, 0, NULL, 0, NULL, NULL);
    CALL(C_DecryptDigestUpdate, 0, NULL, 0, NULL, NULL);
    CALL(C_SignEncryptUpdate, 0, NULL, 0, NULL, NULL);
    CALL(C_DecryptVerifyUpdate, 0, NULL, 0, NULL, NULL);
    CALL(C_GenerateKey, 0, NULL, NULL, 0, NULL);
    CALL(C_GenerateKeyPair, 0, NULL, NULL, 0, NULL, 0, NULL, NULL);
    CALL(C_WrapKey, 0, NULL, 0, 0, NULL, NULL);
    CALL(C_UnwrapKey, 0, NULL, 0, NULL, 0, NULL, 0, NULL);
    CALL(C_DeriveKey, 0, NULL, 0, NULL, 0, NULL);
    CALL(C_SeedRandom, 0, NULL, 0);
    CALL(C_GenerateRandom, 0, NULL, 0);
    CALL(C_GetFunctionStatus, 0);
    CALL(C_CancelFunction, 0);
#undef CALL
}

bool token_present(void)
{
    CK_SLOT_INFO info;
    CHECK_RV(p11->C_GetSlotInfo(SLOT, &info), CKR_OK);
    return info.flags & CKF_TOKEN_PRESENT;
}

CK_SESSION_HANDLE open_session(void)
{
    CK_SESSION_HANDLE session = CK_INVALID_HANDLE;
    CHECK_RV(p11->C_OpenSession(SLOT, CKF_SERIAL_SESSION, NULL, NULL, &session), CKR_OK);
    CHECK(session != CK_INVALID_HANDLE);
    return session;
}

bool session_alive(CK_SESSION_HANDLE session)
{
    CK_SESSION_INFO info;
    const CK_RV rv = p11->C_GetSessionInfo(session, &info);
    CHECK(rv == CKR_OK || rv == CKR_SESSION_HANDLE_INVALID);
    return rv == CKR_OK;
}

CK_ULONG find(CK_SESSION_HANDLE session, CK_ATTRIBUTE *pattern, CK_ULONG count, CK_OBJECT_HANDLE *found)
{
    CK_ULONG number = 0;
    CHECK_RV(p11->C_FindObjectsInit(session, pattern, count), CKR_OK);
    CHECK_RV(p11->C_FindObjects(session, found, MANY, &number), CKR_OK);
    CHECK_RV(p11->C_FindObjectsFinal(session), CKR_OK);
    return number;
}

CK_OBJECT_HANDLE find_object(CK_SESSION_HANDLE session, CK_OBJECT_CLASS class, const char *certificate)
{
    char name[64];
    unsigned char id[EVP_MAX_MD_SIZE];
    size_t size;
    snprintf(name, sizeof name, "%s.der", certificate);
    unsigned char *der = read_pki_file(name, &size);
    CHECK(EVP_Digest(der, size, id, NULL, EVP_sha256(), NULL) == 1);
    free(der);

    CK_ATTRIBUTE pattern[] = { { CKA_CLASS, &class, sizeof class }, { CKA_ID, id, SHA256_SIZE } };
    CK_OBJECT_HANDLE found[MANY];
    CHECK(find(session, pattern, 2, found) == 1);
    return found[0];
}

CK_ULONG get_attribute(CK_SESSION_HANDLE session, CK_OBJECT_HANDLE object, CK_ATTRIBUTE_TYPE type,
                       void *buffer, CK_ULONG size)
{
    CK_ATTRIBUTE attribute = { type, buffer, size };
    const CK_RV rv = p11->C_GetAttributeValue(session, object, &attribute, 1);
    if (rv != CKR_OK)
        check_failed(__FILE__, __LINE__, "reading attribute 0x%lx returned 0x%lx", type, rv);
    return attribute.ulValueLen;
}

void make_hash(int number, unsigned char hash[SHA256_SIZE])
{
    memset(hash, number, SHA256_SIZE);
}

void sign_init(CK_SESSION_HANDLE session)
{
    CK_MECHANISM mechanism = { CKM_RSA_PKCS, NULL, 0 };
    CHECK_RV(p11->C_SignInit(session, &mechanism, find_object(session, CKO_PRIVATE_KEY, "user")), CKR_OK);
}

CK_RV sign_hash(CK_SESSION_HANDLE session, const unsigned char hash[SHA256_SIZE],
                unsigned char signature[SIGNATURE_SIZE])
{
    unsigned char info[SHA256_INFO_SIZE];
    CK_ULONG size = SIGNATURE_SIZE;
    sha256_info(hash, info);
    return p11->C_Sign(session, info, sizeof info, signature, &size);
}
