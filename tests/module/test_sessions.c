/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Starting and ending the library, sessions, and the login nobody needs.
 */
#include "harness.h"

#include <string.h>

static void expect_not_initialized(const char *function, CK_RV rv)
{
    if (rv != CKR_CRYPTOKI_NOT_INITIALIZED)
        check_failed(__FILE__, __LINE__, "%s returned 0x%lx", function, rv);
}

static void nothing_works_before_c_initialize(void)
{
    CHECK_RV(p11->C_Finalize(NULL), CKR_OK);
    call_everything(expect_not_initialized);
    CHECK_RV(p11->C_Finalize(NULL), CKR_CRYPTOKI_NOT_INITIALIZED);
    CHECK_RV(p11->C_Initialize(NULL), CKR_OK);
}

static void expect_refusal(const char *function, CK_RV rv)
{
    if (rv == CKR_OK || rv == CKR_CRYPTOKI_NOT_INITIALIZED)
        check_failed(__FILE__, __LINE__, "%s returned 0x%lx", function, rv);
}

static void zeros_for_arguments_are_refused(void)
{
    call_everything(expect_refusal);
}

static CK_RV unexpected_create(void **mutex)
{
    (void)mutex;
    check_failed(__FILE__, __LINE__, "a mutex callback was used");
}

static CK_RV unexpected_use(void *mutex)
{
    (void)mutex;
    check_failed(__FILE__, __LINE__, "a mutex callback was used");
}

static void c_initialize_checks_its_arguments(void)
{
    CK_C_INITIALIZE_ARGS nothing = { 0 };
    CK_C_INITIALIZE_ARGS threads = { .flags = CKF_OS_LOCKING_OK };
    /* As NSS calls it. */
    CK_C_INITIALIZE_ARGS either = { unexpected_create, unexpected_use, unexpected_use, unexpected_use,
                                    CKF_LIBRARY_CANT_CREATE_OS_THREADS | CKF_OS_LOCKING_OK, NULL };
    CK_C_INITIALIZE_ARGS callbacks_only = { unexpected_create, unexpected_use, unexpected_use, unexpected_use,
                                            0, NULL };
    CK_C_INITIALIZE_ARGS three_callbacks = { unexpected_create, unexpected_use, unexpected_use, NULL,
                                             CKF_OS_LOCKING_OK, NULL };
    CK_C_INITIALIZE_ARGS reserved = { .flags = CKF_OS_LOCKING_OK, .pReserved = &reserved };
    CK_C_INITIALIZE_ARGS *const good[] = { NULL, &nothing, &threads, &either };

    CHECK_RV(p11->C_Initialize(NULL), CKR_CRYPTOKI_ALREADY_INITIALIZED);
    for (size_t i = 0; i < sizeof good / sizeof *good; i++) {
        CHECK_RV(p11->C_Finalize(NULL), CKR_OK);
        CHECK_RV(p11->C_Initialize(good[i]), CKR_OK);
        CHECK(token_present());
    }
    CHECK_RV(p11->C_Finalize(&nothing), CKR_ARGUMENTS_BAD);
    CHECK_RV(p11->C_Finalize(NULL), CKR_OK);
    CHECK_RV(p11->C_Initialize(&callbacks_only), CKR_CANT_LOCK);
    CHECK_RV(p11->C_Initialize(&three_callbacks), CKR_ARGUMENTS_BAD);
    CHECK_RV(p11->C_Initialize(&reserved), CKR_ARGUMENTS_BAD);
    CHECK_RV(p11->C_Initialize(NULL), CKR_OK);
}

/* Nor may an old handle come to mean something new. */
static void c_finalize_forgets_everything(void)
{
    CK_SESSION_INFO info;
    const CK_SESSION_HANDLE old = open_session();
    const CK_OBJECT_HANDLE old_key = find_object(old, CKO_PRIVATE_KEY, "user");
    CHECK_RV(p11->C_Login(old, CKU_USER, NULL, 0), CKR_OK);
    CHECK_RV(p11->C_Finalize(NULL), CKR_OK);
    CHECK_RV(p11->C_Initialize(NULL), CKR_OK);
    const CK_SESSION_HANDLE session = open_session();
    CHECK(!session_alive(old));
    CHECK(find_object(session, CKO_PRIVATE_KEY, "user") != old_key);
    CHECK_RV(p11->C_GetSessionInfo(session, &info), CKR_OK);
    CHECK(info.state == CKS_RO_PUBLIC_SESSION);
}

/* Fixed-size fields are filled up with blanks and have no NUL. */
static bool padded(const unsigned char *field, size_t size, const char *text)
{
    const size_t length = strlen(text);
    for (size_t i = length; i < size; i++) {
        if (field[i] != ' ')
            return false;
    }
    return memcmp(field, text, length) == 0;
}

static void function_list_leads_to_itself(void)
{
    CK_FUNCTION_LIST *list = NULL;
    CHECK_RV(p11->C_GetFunctionList(&list), CKR_OK);
    CHECK(list == p11 && list->version.major == 2 && list->version.minor == 40);
    CHECK_RV(p11->C_GetFunctionList(NULL), CKR_ARGUMENTS_BAD);
}

static void slot_and_token_describe_themselves(void)
{
    CK_INFO library;
    CK_SLOT_INFO slot;
    CK_TOKEN_INFO token;
    CHECK_RV(p11->C_GetInfo(&library), CKR_OK);
    CHECK(library.cryptokiVersion.major == 2 && library.cryptokiVersion.minor == 40);
    CHECK_RV(p11->C_GetSlotInfo(SLOT, &slot), CKR_OK);
    CHECK(slot.flags == (CKF_TOKEN_PRESENT | CKF_REMOVABLE_DEVICE));
    CHECK_RV(p11->C_GetTokenInfo(SLOT, &token), CKR_OK);
    CHECK(padded(token.label, sizeof token.label, "Paperless vToken"));
    CHECK(token.flags & CKF_TOKEN_INITIALIZED);
    CHECK(token.flags & CKF_WRITE_PROTECTED);
    CHECK(!(token.flags & CKF_LOGIN_REQUIRED));

    CHECK_RV(p11->C_GetSlotInfo(SLOT + 1, &slot), CKR_SLOT_ID_INVALID);
    CHECK_RV(p11->C_GetTokenInfo(SLOT + 1, &token), CKR_SLOT_ID_INVALID);
}

static void lists_follow_the_calling_convention(void)
{
    CK_SLOT_ID slot = 99;
    CK_MECHANISM_TYPE mechanisms[2] = { 0, 0 };
    CK_MECHANISM_INFO info;
    CK_ULONG count = 0;
    CHECK_RV(p11->C_GetSlotList(CK_TRUE, &slot, &count), CKR_BUFFER_TOO_SMALL);
    CHECK(count == 1);
    CHECK_RV(p11->C_GetSlotList(CK_TRUE, &slot, &count), CKR_OK);
    CHECK(count == 1 && slot == SLOT);

    CHECK_RV(p11->C_GetMechanismList(SLOT, NULL, &count), CKR_OK);
    CHECK(count == 2);
    count = 1;
    CHECK_RV(p11->C_GetMechanismList(SLOT, mechanisms, &count), CKR_BUFFER_TOO_SMALL);
    CHECK(count == 2 && mechanisms[0] == 0);
    CHECK_RV(p11->C_GetMechanismList(SLOT, mechanisms, &count), CKR_OK);
    CHECK(mechanisms[0] == CKM_RSA_PKCS && mechanisms[1] == CKM_RSA_PKCS_PSS);
    for (int i = 0; i < 2; i++) {
        CHECK_RV(p11->C_GetMechanismInfo(SLOT, mechanisms[i], &info), CKR_OK);
        CHECK(info.flags == CKF_SIGN);
        CHECK(info.ulMinKeySize <= 2048 && info.ulMaxKeySize >= 4096);
    }
    CHECK_RV(p11->C_GetMechanismInfo(SLOT, CKM_SHA256_RSA_PKCS, &info), CKR_MECHANISM_INVALID);
}

static void sessions_open_and_close(void)
{
    CK_SESSION_HANDLE reading, writing;
    CK_SESSION_INFO info;
    CK_TOKEN_INFO token;
    CHECK_RV(p11->C_OpenSession(SLOT, CKF_RW_SESSION, NULL, NULL, &reading), CKR_SESSION_PARALLEL_NOT_SUPPORTED);
    CHECK_RV(p11->C_OpenSession(SLOT + 1, CKF_SERIAL_SESSION, NULL, NULL, &reading), CKR_SLOT_ID_INVALID);

    reading = open_session();
    CHECK_RV(p11->C_OpenSession(SLOT, CKF_SERIAL_SESSION | CKF_RW_SESSION, NULL, NULL, &writing), CKR_OK);
    CHECK(reading != writing);
    CHECK_RV(p11->C_GetSessionInfo(reading, &info), CKR_OK);
    CHECK(info.slotID == SLOT && info.state == CKS_RO_PUBLIC_SESSION && info.flags == CKF_SERIAL_SESSION);
    CHECK_RV(p11->C_GetSessionInfo(writing, &info), CKR_OK);
    CHECK(info.state == CKS_RW_PUBLIC_SESSION && info.flags == (CKF_SERIAL_SESSION | CKF_RW_SESSION));
    CHECK_RV(p11->C_GetTokenInfo(SLOT, &token), CKR_OK);
    CHECK(token.ulSessionCount == 2 && token.ulRwSessionCount == 1);

    CHECK_RV(p11->C_CloseSession(reading), CKR_OK);
    CHECK_RV(p11->C_CloseSession(reading), CKR_SESSION_HANDLE_INVALID);
    CHECK(!session_alive(reading) && session_alive(writing));
    reading = open_session();
    CHECK_RV(p11->C_CloseAllSessions(SLOT + 1), CKR_SLOT_ID_INVALID);
    CHECK_RV(p11->C_CloseAllSessions(SLOT), CKR_OK);
    CHECK(!session_alive(reading) && !session_alive(writing));
}

static CK_STATE state_of(CK_SESSION_HANDLE session)
{
    CK_SESSION_INFO info;
    CHECK_RV(p11->C_GetSessionInfo(session, &info), CKR_OK);
    return info.state;
}

static void any_login_is_accepted_once(void)
{
    CK_UTF8CHAR pin[] = "whatever";
    CK_SESSION_HANDLE writing;
    const CK_SESSION_HANDLE reading = open_session();
    CHECK_RV(p11->C_OpenSession(SLOT, CKF_SERIAL_SESSION | CKF_RW_SESSION, NULL, NULL, &writing), CKR_OK);

    CHECK_RV(p11->C_Logout(reading), CKR_USER_NOT_LOGGED_IN);
    CHECK_RV(p11->C_Login(reading, CKU_USER, pin, sizeof pin - 1), CKR_OK);
    CHECK_RV(p11->C_Login(writing, CKU_USER, pin, sizeof pin - 1), CKR_USER_ALREADY_LOGGED_IN);
    CHECK(state_of(reading) == CKS_RO_USER_FUNCTIONS && state_of(writing) == CKS_RW_USER_FUNCTIONS);
    CHECK_RV(p11->C_Logout(writing), CKR_OK);
    CHECK(state_of(reading) == CKS_RO_PUBLIC_SESSION && state_of(writing) == CKS_RW_PUBLIC_SESSION);
    CHECK_RV(p11->C_Login(reading, CKU_USER, NULL, 0), CKR_OK);
    CHECK_RV(p11->C_Login(reading, CKU_SO, pin, sizeof pin - 1), CKR_USER_TYPE_INVALID);

    /* The login ends with the last session. */
    CHECK_RV(p11->C_CloseSession(reading), CKR_OK);
    CHECK(state_of(writing) == CKS_RW_USER_FUNCTIONS);
    CHECK_RV(p11->C_CloseSession(writing), CKR_OK);
    CHECK(state_of(open_session()) == CKS_RO_PUBLIC_SESSION);
}

static void login_ends_with_the_token(void)
{
    CHECK_RV(p11->C_Login(open_session(), CKU_USER, NULL, 0), CKR_OK);
    app("certificates renewed ca");
    CHECK(token_present());
    CHECK(state_of(open_session()) == CKS_RO_PUBLIC_SESSION);
}

int main(int argc, char **argv)
{
    static const struct test tests[] = {
        TEST(nothing_works_before_c_initialize),
        TEST(zeros_for_arguments_are_refused),
        TEST(c_initialize_checks_its_arguments),
        TEST(c_finalize_forgets_everything),
        TEST(function_list_leads_to_itself),
        TEST(slot_and_token_describe_themselves),
        TEST(lists_follow_the_calling_convention),
        TEST(sessions_open_and_close),
        TEST(any_login_is_accepted_once),
        TEST(login_ends_with_the_token),
    };
    return RUN_TESTS(argc, argv, tests);
}
