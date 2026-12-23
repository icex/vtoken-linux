/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Is there a token? What the module makes of an app that runs, quits, changes
 * its certificates, gets stuck or talks nonsense.
 */
#include "harness.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <unistd.h>

/* The module calls this one instead of the C library's. */
static uid_t pretended_uid;
uid_t getuid(void)
{
    return pretended_uid ? pretended_uid : (uid_t)syscall(SYS_getuid);
}

static void restart_module(void)
{
    CHECK_RV(p11->C_Finalize(NULL), CKR_OK);
    CHECK_RV(p11->C_Initialize(NULL), CKR_OK);
}

static CK_ULONG count_slots(CK_BBOOL with_token)
{
    CK_ULONG count = 99;
    CHECK_RV(p11->C_GetSlotList(with_token, NULL, &count), CKR_OK);
    return count;
}

static void expect_token(bool present)
{
    CK_TOKEN_INFO info;
    CK_SESSION_HANDLE session;
    const CK_RV expected = present ? CKR_OK : CKR_TOKEN_NOT_PRESENT;
    CHECK(count_slots(CK_TRUE) == (present ? 1 : 0));
    CHECK(count_slots(CK_FALSE) == 1);
    CHECK(token_present() == present);
    CHECK_RV(p11->C_GetTokenInfo(SLOT, &info), expected);
    CHECK_RV(p11->C_OpenSession(SLOT, CKF_SERIAL_SESSION, NULL, NULL, &session), expected);
}

static void token_comes_and_goes_with_app_and_certificates(void)
{
    expect_token(true);
    app("certificates");
    expect_token(false);
    app("certificates user");
    expect_token(true);
    app("stop");
    expect_token(false);
    app("start");
    expect_token(true);
}

static void other_functions_leave_the_app_alone(void)
{
    CK_ULONG count = 0;
    CK_BYTE label[100];
    const CK_SESSION_HANDLE session = open_session();
    const CK_OBJECT_HANDLE key = find_object(session, CKO_PRIVATE_KEY, "user");
    const long status = app_number("count status"), list = app_number("count list");

    CHECK(count_slots(CK_FALSE) == 1);
    CHECK_RV(p11->C_GetMechanismList(SLOT, NULL, &count), CKR_OK);
    CHECK(session_alive(session));
    CHECK(find_object(session, CKO_PRIVATE_KEY, "user") == key);
    get_attribute(session, key, CKA_LABEL, label, sizeof label);
    sign_init(session);
    CHECK_RV(p11->C_CloseSession(session), CKR_OK);

    CHECK(app_number("count status") == status);
    CHECK(app_number("count list") == list);
}

static void sessions_end_when_the_token_goes(void)
{
    CK_MECHANISM mechanism = { CKM_RSA_PKCS, NULL, 0 };
    const CK_SESSION_HANDLE old = open_session();
    const CK_OBJECT_HANDLE old_key = find_object(old, CKO_PRIVATE_KEY, "user");

    app("certificates");
    CHECK(session_alive(old)); /* nobody has looked yet */
    CHECK(!token_present());
    CHECK(!session_alive(old));

    app("certificates user ca");
    CHECK(token_present());
    CHECK(!session_alive(old));
    const CK_SESSION_HANDLE session = open_session();
    CHECK(session != old);
    CHECK(find_object(session, CKO_PRIVATE_KEY, "user") != old_key);
    CHECK_RV(p11->C_SignInit(session, &mechanism, old_key), CKR_KEY_HANDLE_INVALID);
}

static void sessions_end_when_the_certificates_change(void)
{
    CK_OBJECT_HANDLE found[MANY];
    CK_ATTRIBUTE label = { CKA_LABEL, NULL, 0 };
    const CK_SESSION_HANDLE old = open_session();
    const CK_OBJECT_HANDLE old_certificate = find_object(old, CKO_CERTIFICATE, "user");

    app("certificates renewed ca");
    CHECK(token_present());
    CHECK(!session_alive(old));

    const CK_SESSION_HANDLE session = open_session();
    CHECK_RV(p11->C_GetAttributeValue(session, old_certificate, &label, 1), CKR_OBJECT_HANDLE_INVALID);
    find_object(session, CKO_PRIVATE_KEY, "renewed");
    CHECK_RV(p11->C_GetAttributeValue(session, old_certificate, &label, 1), CKR_OBJECT_HANDLE_INVALID);
    CHECK(find(session, NULL, 0, found) == 4);
}

static void change_is_also_noticed_when_loading_objects(void)
{
    const CK_SESSION_HANDLE session = open_session();
    app("certificates renewed ca");
    CHECK_RV(p11->C_FindObjectsInit(session, NULL, 0), CKR_DEVICE_REMOVED);
    CHECK(!session_alive(session));
    find_object(open_session(), CKO_PRIVATE_KEY, "renewed");
}

static void restarted_app_with_the_same_certificates_changes_nothing(void)
{
    const CK_SESSION_HANDLE session = open_session();
    const CK_OBJECT_HANDLE key = find_object(session, CKO_PRIVATE_KEY, "user");
    const long list = app_number("count list");
    app("stop");
    app("start");
    CHECK(token_present());
    CHECK(session_alive(session));
    CHECK(find_object(session, CKO_PRIVATE_KEY, "user") == key);
    CHECK(app_number("count list") == list);
}

/* A stuck app may hold up a caller for 2 seconds. Then it is left alone for 5. */
static void expect_two_seconds(double start)
{
    const double taken = now() - start;
    if (taken < 1.9 || taken > 2.5)
        check_failed(__FILE__, __LINE__, "it took %.2f seconds instead of 2", taken);
}

static void stuck_app_is_given_up_and_left_alone(void)
{
    const CK_SESSION_HANDLE session = open_session();
    const long left = app_number("hang-ups");
    app_freeze();
    const double start = now();
    CHECK(!token_present());
    expect_two_seconds(start);
    const double given_up = now();
    CHECK(!session_alive(session));
    app_thaw();
    app_wait_for("hang-ups", left + 1);

    const long asked = app_number("count status");
    sleep_until(given_up + 4.5);
    CHECK(!token_present());
    CHECK(app_number("count status") == asked);
    sleep_until(given_up + 5.1);
    CHECK(token_present());
}

static void app_that_stopped_accepting_is_given_up(void)
{
    app_freeze();
    app_fill_queue();
    const double start = now();
    CHECK(!token_present());
    expect_two_seconds(start);
    app_thaw();
}

static void trickling_answer_is_given_up(void)
{
    app("on status byte-by-byte");
    const double start = now();
    CHECK(!token_present());
    expect_two_seconds(start);
}

static void stuck_list_makes_the_token_disappear(void)
{
    const CK_SESSION_HANDLE session = open_session();
    app("on list never");
    double start = now();
    CHECK_RV(p11->C_FindObjectsInit(session, NULL, 0), CKR_DEVICE_REMOVED);
    expect_two_seconds(start);
    CHECK(!session_alive(session));
    start = now();
    CHECK(!token_present());
    CHECK(now() - start < 0.5);
}

static void slow_answers_are_waited_for(void)
{
    app("on status after 1.2");
    app("on list after 1.2");
    find_object(open_session(), CKO_PRIVATE_KEY, "user");
}

/* The names come from the fake app, separated by spaces. */
static void for_each_case(const char *request, void (*test)(const char *name))
{
    char *next, *names = strdup(app("cases %s", request));
    CHECK(names);
    for (char *name = strtok_r(names, " ", &next); name; name = strtok_r(NULL, " ", &next)) {
        app("on %s broken %s", request, name);
        printf("    %s\n", name);
        test(name);
        app("on %s normally", request);
    }
    free(names);
}

static void expect_absent_while_broken(const char *name)
{
    (void)name;
    const double start = now();
    CHECK(!token_present());
    CHECK(now() - start < 0.5);
    app("on status normally");
    CHECK(token_present());
}

static void nonsense_about_the_status_means_no_token(void)
{
    for_each_case("status", expect_absent_while_broken);
}

static void expect_device_error(const char *name)
{
    (void)name;
    const CK_SESSION_HANDLE session = open_session();
    CHECK_RV(p11->C_FindObjectsInit(session, NULL, 0), CKR_DEVICE_ERROR);
    app("on list normally");
    find_object(session, CKO_PRIVATE_KEY, "user");
    restart_module(); /* forgets the objects */
}

static void nonsense_about_the_certificates_is_refused(void)
{
    for_each_case("list", expect_device_error);
}

static void interrupted_answers_mean_the_app_has_gone(void)
{
    static const char *const cases[] = { "nothing-sent", "half-a-header", "header-only", "half-a-payload" };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        app("on status broken %s", cases[i]);
        CHECK(!token_present());
        app("on status normally");

        const CK_SESSION_HANDLE session = open_session();
        app("on list broken %s", cases[i]);
        CHECK_RV(p11->C_FindObjectsInit(session, NULL, 0), CKR_DEVICE_REMOVED);
        CHECK(!session_alive(session));
        app("on list normally");
    }
}

static void signing_out_before_the_list_means_no_token(void)
{
    const CK_SESSION_HANDLE session = open_session();
    app("certificates");
    CHECK_RV(p11->C_FindObjectsInit(session, NULL, 0), CKR_DEVICE_REMOVED);
    CHECK(!session_alive(session));
}

static void app_of_another_user_is_ignored(void)
{
    pretended_uid = 4242;
    CHECK(!token_present());
    pretended_uid = 0;
    CHECK(token_present());
}

static void socket_is_found_through_the_environment(void)
{
    char *socket = strdup(getenv("VTOKEN_SOCKET"));
    char *directory = strdup(socket);
    CHECK(socket && directory);
    *strrchr(directory, '/') = '\0';

    /* Without VTOKEN_SOCKET it is $XDG_RUNTIME_DIR/vtoken/agent.sock. */
    char path[512], other[512];
    snprintf(path, sizeof path, "%s/vtoken", directory);
    CHECK(mkdir(path, 0700) == 0);
    snprintf(path, sizeof path, "%s/vtoken/agent.sock", directory);
    CHECK(symlink(socket, path) == 0);
    unsetenv("VTOKEN_SOCKET");
    setenv("XDG_RUNTIME_DIR", directory, 1);
    restart_module();
    CHECK(token_present());

    /* A path that does not fit must not be cut to one that does. */
    snprintf(other, sizeof other, "%s/%0200d", directory, 0);
    setenv("VTOKEN_SOCKET", other, 1);
    other[sizeof((struct sockaddr_un *)0)->sun_path - 1] = '\0';
    CHECK(symlink(socket, other) == 0);
    restart_module();
    CHECK(!token_present());

    CHECK(unlink(other) == 0 && unlink(path) == 0);
    setenv("VTOKEN_SOCKET", socket, 1);
    free(directory);
    free(socket);
}

/* A browser can run out of descriptors for a while. */
static void lack_of_descriptors_is_survived(void)
{
    struct rlimit normal, none;
    unsigned char hash[SHA256_SIZE], signature[SIGNATURE_SIZE];
    const CK_SESSION_HANDLE session = open_session();
    make_hash(1, hash);
    sign_init(session);

    CHECK(getrlimit(RLIMIT_NOFILE, &normal) == 0);
    none = normal;
    none.rlim_cur = 0;
    CHECK(setrlimit(RLIMIT_NOFILE, &none) == 0);
    const CK_RV rv = sign_hash(session, hash, signature);
    const bool present = token_present();
    CHECK(setrlimit(RLIMIT_NOFILE, &normal) == 0);

    CHECK_RV(rv, CKR_HOST_MEMORY);
    CHECK(!present);
    expect_token(true);
}

int main(int argc, char **argv)
{
    static const struct test tests[] = {
        TEST(token_comes_and_goes_with_app_and_certificates),
        TEST(other_functions_leave_the_app_alone),
        TEST(sessions_end_when_the_token_goes),
        TEST(sessions_end_when_the_certificates_change),
        TEST(change_is_also_noticed_when_loading_objects),
        TEST(restarted_app_with_the_same_certificates_changes_nothing),
        TEST(stuck_app_is_given_up_and_left_alone),
        TEST(app_that_stopped_accepting_is_given_up),
        TEST(trickling_answer_is_given_up),
        TEST(stuck_list_makes_the_token_disappear),
        TEST(slow_answers_are_waited_for),
        TEST(nonsense_about_the_status_means_no_token),
        TEST(nonsense_about_the_certificates_is_refused),
        TEST(interrupted_answers_mean_the_app_has_gone),
        TEST(signing_out_before_the_list_means_no_token),
        TEST(app_of_another_user_is_ignored),
        TEST(socket_is_found_through_the_environment),
        TEST(lack_of_descriptors_is_survived),
    };
    return RUN_TESTS(argc, argv, tests);
}
