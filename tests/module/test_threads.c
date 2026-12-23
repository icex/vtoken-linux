/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * C_Sign waits for a person. What everybody else can do meanwhile: other
 * threads, signals and forked children. Also run under ThreadSanitizer.
 */
#include "harness.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/* A thread in C_Sign. */
struct signer {
    pthread_t thread;
    CK_SESSION_HANDLE session;
    int number; /* of the hash it signs */
    CK_RV rv;
    unsigned char signature[SIGNATURE_SIZE];
};

static void *call_c_sign(void *argument)
{
    struct signer *signer = argument;
    unsigned char hash[SHA256_SIZE];
    make_hash(signer->number, hash);
    signer->rv = sign_hash(signer->session, hash, signer->signature);
    return NULL;
}

/* Returns once the app has the request and waits for "release". */
static void start_signer(struct signer *signer, int number)
{
    const long waiting = app_number("waiting");
    app("on sign when-released");
    signer->number = number;
    signer->session = open_session();
    sign_init(signer->session);
    CHECK(pthread_create(&signer->thread, NULL, call_c_sign, signer) == 0);
    app_wait_for("waiting", waiting + 1);
}

static void join(pthread_t thread)
{
    CHECK(pthread_join(thread, NULL) == 0);
}

static void expect_signed(struct signer *signer)
{
    unsigned char hash[SHA256_SIZE];
    join(signer->thread);
    CHECK_RV(signer->rv, CKR_OK);
    make_hash(signer->number, hash);
    CHECK(signature_is_valid("user", "SHA256", -1, hash, sizeof hash, signer->signature, SIGNATURE_SIZE));
}

/* The signature must end at once, and the app must notice. */
static void expect_ended(struct signer *signer, CK_RV expected)
{
    const double start = now();
    join(signer->thread);
    CHECK(now() - start < 1);
    CHECK_RV(signer->rv, expected);
    app_wait_for("waiting", 0);
}

static void cancelling_ends_every_signature(void)
{
    struct signer one, two;
    unsigned char hash[SHA256_SIZE], signature[SIGNATURE_SIZE];
    cancel_pending(); /* nothing to cancel, nothing happens */
    start_signer(&one, 1);
    start_signer(&two, 2);
    cancel_pending();
    expect_ended(&one, CKR_FUNCTION_CANCELED);
    expect_ended(&two, CKR_FUNCTION_CANCELED);

    /* The session goes on, but the operation is over. */
    make_hash(1, hash);
    CHECK_RV(sign_hash(one.session, hash, signature), CKR_OPERATION_NOT_INITIALIZED);
    app("on sign normally");
    sign_init(one.session);
    CHECK_RV(sign_hash(one.session, hash, signature), CKR_OK);
}

/* C_Sign can also be stuck one step earlier. */
static void start_connecting_signer(struct signer *signer)
{
    signer->number = 1;
    signer->session = open_session();
    sign_init(signer->session);
    app_freeze();
    app_fill_queue();
    CHECK(pthread_create(&signer->thread, NULL, call_c_sign, signer) == 0);
    usleep(200000);
}

static void cancelling_works_while_connecting(void)
{
    struct signer signer;
    start_connecting_signer(&signer);
    cancel_pending();
    app_thaw();
    join(signer.thread);
    CHECK_RV(signer.rv, CKR_FUNCTION_CANCELED);
}

static void closing_the_session_ends_its_signature(void)
{
    struct signer one, two;
    start_signer(&one, 1);
    start_signer(&two, 2);
    CHECK_RV(p11->C_CloseSession(one.session), CKR_OK);
    const double start = now();
    join(one.thread);
    CHECK(now() - start < 1);
    CHECK_RV(one.rv, CKR_SESSION_CLOSED);
    app_wait_for("waiting", 1);
    app("release");
    expect_signed(&two);
}

static void closing_all_sessions_ends_every_signature(void)
{
    struct signer one, two;
    start_signer(&one, 1);
    start_signer(&two, 2);
    CHECK_RV(p11->C_CloseAllSessions(SLOT), CKR_OK);
    expect_ended(&one, CKR_SESSION_CLOSED);
    expect_ended(&two, CKR_SESSION_CLOSED);
    CHECK(!session_alive(one.session));
}

static int count_descriptors(void)
{
    int count = 0;
    for (int fd = 0; fd < 256; fd++)
        count += fcntl(fd, F_GETFD) != -1;
    return count;
}

/* When C_Finalize returns, the other threads have to be done with the library.
 * That their connections are closed shows it. */
static void finalizing_ends_every_signature(void)
{
    const int descriptors = count_descriptors();
    for (int round = 0; round < 20; round++) {
        struct signer one, two;
        start_signer(&one, 1);
        start_signer(&two, 2);
        const double start = now();
        CHECK_RV(p11->C_Finalize(NULL), CKR_OK);
        CHECK(count_descriptors() == descriptors);
        CHECK(now() - start < 1);
        CHECK_RV(p11->C_Initialize(NULL), CKR_OK);
        expect_ended(&one, CKR_CRYPTOKI_NOT_INITIALIZED);
        expect_ended(&two, CKR_CRYPTOKI_NOT_INITIALIZED);
    }
}

/* NSS unloads the module right after C_Finalize. A thread that this has just
 * released may still be on its way out of C_Sign, so the code has to stay. */
static void module_stays_in_memory_when_unloaded(void)
{
    struct signer signer;
    Dl_info module;
    CHECK(dladdr((void *)p11->C_Sign, &module) != 0);
    char *path = strdup(module.dli_fname);
    CHECK(path);
    start_signer(&signer, 1);
    CHECK_RV(p11->C_Finalize(NULL), CKR_OK);
    void *library = dlopen(path, RTLD_NOW | RTLD_NOLOAD);
    CHECK(library && dlclose(library) == 0 && dlclose(library) == 0);
    CHECK(dlopen(path, RTLD_NOW | RTLD_NOLOAD));
    expect_ended(&signer, CKR_CRYPTOKI_NOT_INITIALIZED);
    free(path);
    CHECK_RV(p11->C_Initialize(NULL), CKR_OK);
}

static void two_sessions_sign_at_the_same_time(void)
{
    struct signer one, two;
    start_signer(&one, 1);
    start_signer(&two, 2);
    CHECK(app_number("waiting") == 2);
    app("release");
    expect_signed(&one);
    expect_signed(&two);
}

static void everything_else_works_while_a_signature_waits(void)
{
    CK_ULONG count;
    CK_MECHANISM mechanism = { CKM_RSA_PKCS, NULL, 0 };
    unsigned char label[100], hash[SHA256_SIZE], signature[SIGNATURE_SIZE];
    struct signer signer;
    start_signer(&signer, 1);
    const double start = now();
    CHECK(token_present());
    CHECK(session_alive(signer.session));
    CHECK_RV(p11->C_GetSlotList(CK_TRUE, NULL, &count), CKR_OK);
    const CK_SESSION_HANDLE session = open_session();
    const CK_OBJECT_HANDLE key = find_object(session, CKO_PRIVATE_KEY, "user");
    get_attribute(session, key, CKA_LABEL, label, sizeof label);
    sign_init(session);
    app("on sign normally");
    make_hash(2, hash);
    CHECK_RV(sign_hash(session, hash, signature), CKR_OK);
    CHECK_RV(p11->C_CloseSession(session), CKR_OK);
    /* Its own session is busy. */
    CHECK_RV(p11->C_SignInit(signer.session, &mechanism, key), CKR_OPERATION_ACTIVE);
    CHECK_RV(sign_hash(signer.session, hash, signature), CKR_OPERATION_ACTIVE);
    CHECK(now() - start < 1);
    app("release");
    expect_signed(&signer);
}

/* A sign-in in the middle of a signature can change the certificates. The user
 * has typed the code by then, so the signature has to arrive. */
static void signature_arrives_although_the_certificates_have_changed(void)
{
    struct signer one, two;
    start_signer(&one, 1);
    start_signer(&two, 2);
    app("certificates user renewed ca");
    CHECK(token_present());
    CHECK(!session_alive(one.session));
    /* Closing the session still works as a way to give up. */
    CHECK_RV(p11->C_CloseSession(two.session), CKR_SESSION_HANDLE_INVALID);
    join(two.thread);
    CHECK_RV(two.rv, CKR_SESSION_CLOSED);
    app("release");
    expect_signed(&one);
}

static void *ask_for_the_token(void *result)
{
    CK_SLOT_INFO info;
    *(CK_RV *)result = p11->C_GetSlotInfo(SLOT, &info);
    return NULL;
}

static void start_asking_a_stuck_app(pthread_t *thread, CK_RV *rv)
{
    const long asked = app_number("count status");
    app("on status never");
    CHECK(pthread_create(thread, NULL, ask_for_the_token, rv) == 0);
    app_wait_for("count status", asked + 1);
}

static void stuck_app_does_not_hold_up_other_threads(void)
{
    pthread_t thread;
    CK_RV rv;
    const CK_SESSION_HANDLE session = open_session();
    find_object(session, CKO_PRIVATE_KEY, "user");
    const double start = now();
    start_asking_a_stuck_app(&thread, &rv);
    find_object(session, CKO_PRIVATE_KEY, "user");
    CHECK(session_alive(session));
    CHECK_RV(p11->C_CloseSession(session), CKR_OK);
    CHECK(now() - start < 1);

    CHECK_RV(p11->C_Finalize(NULL), CKR_OK);
    CHECK(now() - start < 1.5);
    join(thread);
    CHECK_RV(rv, CKR_CRYPTOKI_NOT_INITIALIZED);
    CHECK_RV(p11->C_Initialize(NULL), CKR_OK);
}

static void closing_and_cancelling_leave_other_calls_alone(void)
{
    pthread_t thread;
    CK_RV rv;
    start_asking_a_stuck_app(&thread, &rv);
    const long left = app_number("hang-ups");
    CHECK_RV(p11->C_CloseSession(CK_INVALID_HANDLE), CKR_SESSION_HANDLE_INVALID);
    CHECK_RV(p11->C_CloseAllSessions(SLOT), CKR_OK);
    cancel_pending();
    usleep(200000);
    CHECK(app_number("hang-ups") == left);
    join(thread);
    CHECK_RV(rv, CKR_OK);
}

/* Answers can overtake each other. */
static void question_asked_last_counts(void)
{
    pthread_t thread;
    CK_RV rv;
    const long asked = app_number("count status");
    app("on status after 1");
    CHECK(pthread_create(&thread, NULL, ask_for_the_token, &rv) == 0);
    app_wait_for("count status", asked + 1);
    app("on status normally");
    app("certificates renewed ca");
    CK_SESSION_HANDLE session = open_session();
    join(thread); /* with an answer about the old certificates */
    CHECK_RV(rv, CKR_OK);
    CHECK(session_alive(session));

    start_asking_a_stuck_app(&thread, &rv);
    app("on status normally");
    session = open_session();
    join(thread); /* having given up */
    CHECK_RV(rv, CKR_OK);
    CHECK(session_alive(session) && token_present());
}

static pthread_barrier_t barrier;

static void *race_to_initialize(void *result)
{
    CK_INFO info;
    pthread_barrier_wait(&barrier);
    *(CK_RV *)result = p11->C_Initialize(NULL);
    CHECK_RV(p11->C_GetInfo(&info), CKR_OK);
    return NULL;
}

static void only_one_thread_initializes(void)
{
    enum { THREADS = 8, ROUNDS = 200 };
    pthread_t threads[THREADS];
    CK_RV results[THREADS];
    CHECK(pthread_barrier_init(&barrier, NULL, THREADS) == 0);
    for (int round = 0; round < ROUNDS; round++) {
        int winners = 0;
        CHECK_RV(p11->C_Finalize(NULL), CKR_OK);
        for (int i = 0; i < THREADS; i++)
            CHECK(pthread_create(&threads[i], NULL, race_to_initialize, &results[i]) == 0);
        for (int i = 0; i < THREADS; i++) {
            join(threads[i]);
            CHECK(results[i] == CKR_OK || results[i] == CKR_CRYPTOKI_ALREADY_INITIALIZED);
            winners += results[i] == CKR_OK;
        }
        CHECK(winners == 1);
    }
    pthread_barrier_destroy(&barrier);
}

static void ignore_signal(int number)
{
    (void)number;
}

static void send_signals_to(pthread_t thread)
{
    for (int i = 0; i < 100; i++) {
        CHECK(pthread_kill(thread, SIGUSR1) == 0);
        usleep(1000);
    }
}

static void signals_do_not_disturb_a_signature(void)
{
    struct sigaction action = { .sa_handler = ignore_signal }, before;
    struct signer signer;
    CHECK(sigaction(SIGUSR1, &action, &before) == 0);
    start_signer(&signer, 1);
    send_signals_to(signer.thread);
    app("release");
    expect_signed(&signer);

    app("on sign normally");
    start_connecting_signer(&signer);
    send_signals_to(signer.thread);
    app_thaw();
    expect_signed(&signer);
    CHECK(sigaction(SIGUSR1, &before, NULL) == 0);
}

/* pthread_cancel() must not tear a thread out of the middle of C_Sign, or the
 * module would be left with a pointer into its stack. */
static void cancelled_thread_leaves_c_sign_properly(void)
{
    struct signer signer;
    start_signer(&signer, 1);
    CHECK(pthread_cancel(signer.thread) == 0);
    usleep(100000);
    CHECK(app_number("waiting") == 1);
    cancel_pending();
    join(signer.thread);
    CHECK_RV(p11->C_CloseSession(signer.session), CKR_OK);
    app_wait_for("waiting", 0);
}

/* Programs started meanwhile must not inherit the connection. */
static void descriptors_are_closed_on_exec(void)
{
    enum { LIMIT = 256 };
    bool known[LIMIT];
    int opened = 0;
    struct signer signer;
    for (int fd = 0; fd < LIMIT; fd++)
        known[fd] = fcntl(fd, F_GETFD) != -1;
    start_signer(&signer, 1);
    for (int fd = 0; fd < LIMIT; fd++) {
        const int flags = fcntl(fd, F_GETFD);
        if (known[fd] || flags == -1)
            continue;
        CHECK(flags & FD_CLOEXEC);
        opened++;
    }
    CHECK(opened == 1);
    app("release");
    expect_signed(&signer);
}

/* Forked children */

static void expect_success(pid_t child)
{
    int status;
    CHECK(child > 0 && waitpid(child, &status, 0) == child);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        check_failed(__FILE__, __LINE__, "the child failed with status 0x%x", status);
}

static void expect_not_initialized(const char *function, CK_RV rv)
{
    if (rv != CKR_CRYPTOKI_NOT_INITIALIZED)
        check_failed(__FILE__, __LINE__, "in the child, %s returned 0x%lx", function, rv);
}

/* The child cannot give commands to the fake app: the pipe is its parent's. */
static void use_the_module_as_a_child(CK_SESSION_HANDLE session_of_the_parent)
{
    alarm(20);
    call_everything(expect_not_initialized);
    CHECK_RV(p11->C_Finalize(NULL), CKR_CRYPTOKI_NOT_INITIALIZED);
    cancel_pending();
    set_document("ignored");
    CHECK_RV(p11->C_Initialize(NULL), CKR_OK);
    CHECK(!session_alive(session_of_the_parent));
    CHECK(token_present());
    find_object(open_session(), CKO_PRIVATE_KEY, "user");
    CHECK_RV(p11->C_Finalize(NULL), CKR_OK);
    _exit(0);
}

static void child_starts_from_scratch(void)
{
    struct signer signer;
    start_signer(&signer, 1);
    const pid_t child = fork();
    if (child == 0)
        use_the_module_as_a_child(signer.session);
    expect_success(child);
    CHECK(session_alive(signer.session));
    app("release");
    expect_signed(&signer);
}

static void cancelling_reaches_the_app_in_spite_of_children(void)
{
    struct signer signer;
    start_signer(&signer, 1);
    const pid_t child = fork();
    if (child == 0) {
        for (;;) /* has a copy of the connection */
            pause();
    }
    cancel_pending();
    expect_ended(&signer, CKR_FUNCTION_CANCELED);
    CHECK(kill(child, SIGKILL) == 0 && waitpid(child, NULL, 0) == child);
}

static atomic_bool stop;

static void *keep_the_module_busy(void *unused)
{
    (void)unused;
    while (!atomic_load(&stop)) {
        CK_SLOT_INFO info;
        CK_SESSION_HANDLE session;
        CHECK_RV(p11->C_GetSlotInfo(SLOT, &info), CKR_OK);
        CHECK_RV(p11->C_OpenSession(SLOT, CKF_SERIAL_SESSION, NULL, NULL, &session), CKR_OK);
        for (int i = 0; i < 100; i++)
            CHECK(session_alive(session));
        CHECK_RV(p11->C_CloseSession(session), CKR_OK);
    }
    return NULL;
}

/* Some of these children inherit the module's lock from a thread they do not
 * have. */
static void children_of_a_busy_parent_do_not_hang(void)
{
    enum { THREADS = 4, CHILDREN = 100 };
    pthread_t threads[THREADS];
    const CK_SESSION_HANDLE session = open_session();
    atomic_store(&stop, false);
    for (int i = 0; i < THREADS; i++)
        CHECK(pthread_create(&threads[i], NULL, keep_the_module_busy, NULL) == 0);
    for (int i = 0; i < CHILDREN; i++) {
        const pid_t child = fork();
        if (child == 0)
            use_the_module_as_a_child(session);
        expect_success(child);
    }
    atomic_store(&stop, true);
    for (int i = 0; i < THREADS; i++)
        join(threads[i]);
}

/* Everything at once */

struct worker {
    pthread_t thread;
    int number;
    long signatures;
    unsigned char last[SIGNATURE_SIZE];
};

/* Signs again and again while the ground shifts under its feet. */
static void *sign_all_the_time(void *argument)
{
    struct worker *worker = argument;
    CK_OBJECT_CLASS class = CKO_PRIVATE_KEY;
    CK_ATTRIBUTE pattern = { CKA_CLASS, &class, sizeof class };
    CK_MECHANISM mechanism = { CKM_RSA_PKCS, NULL, 0 };
    unsigned char hash[SHA256_SIZE], signature[SIGNATURE_SIZE];
    make_hash(worker->number, hash);
    while (!atomic_load(&stop)) {
        CK_SESSION_HANDLE session;
        CK_OBJECT_HANDLE key;
        CK_ULONG count = 0;
        if (p11->C_OpenSession(SLOT, CKF_SERIAL_SESSION, NULL, NULL, &session) != CKR_OK)
            continue;
        if (p11->C_FindObjectsInit(session, &pattern, 1) == CKR_OK
            && p11->C_FindObjects(session, &key, 1, &count) == CKR_OK && count == 1
            && p11->C_FindObjectsFinal(session) == CKR_OK
            && p11->C_SignInit(session, &mechanism, key) == CKR_OK
            && sign_hash(session, hash, signature) == CKR_OK) {
            memcpy(worker->last, signature, sizeof signature);
            worker->signatures++;
        }
        p11->C_CloseSession(session);
    }
    return NULL;
}

static void threads_survive_constant_change(void)
{
    enum { WORKERS = 4 };
    static const char *const changes[] = { "certificates user", "certificates", "certificates user ca",
                                           "stop", "start" };
    struct worker workers[WORKERS] = { 0 };
    atomic_store(&stop, false);
    for (int i = 0; i < WORKERS; i++) {
        workers[i].number = i;
        CHECK(pthread_create(&workers[i].thread, NULL, sign_all_the_time, &workers[i]) == 0);
    }
    const double end = now() + 3;
    for (size_t round = 0; now() < end || round % 5 != 0; round++) {
        app("%s", changes[round % 5]);
        token_present();
        usleep(20000);
        if (round % 3 == 0)
            cancel_pending();
        if (round % 7 == 0)
            CHECK_RV(p11->C_CloseAllSessions(SLOT), CKR_OK);
    }
    atomic_store(&stop, true);
    for (int i = 0; i < WORKERS; i++) {
        unsigned char hash[SHA256_SIZE];
        join(workers[i].thread);
        CHECK(workers[i].signatures > 0);
        make_hash(i, hash);
        CHECK(signature_is_valid("user", "SHA256", -1, hash, sizeof hash, workers[i].last, SIGNATURE_SIZE));
    }
}

int main(int argc, char **argv)
{
    static const struct test tests[] = {
        TEST(cancelling_ends_every_signature),
        TEST(cancelling_works_while_connecting),
        TEST(closing_the_session_ends_its_signature),
        TEST(closing_all_sessions_ends_every_signature),
        TEST(finalizing_ends_every_signature),
        TEST(module_stays_in_memory_when_unloaded),
        TEST(two_sessions_sign_at_the_same_time),
        TEST(everything_else_works_while_a_signature_waits),
        TEST(signature_arrives_although_the_certificates_have_changed),
        TEST(stuck_app_does_not_hold_up_other_threads),
        TEST(closing_and_cancelling_leave_other_calls_alone),
        TEST(question_asked_last_counts),
        TEST(only_one_thread_initializes),
        TEST(signals_do_not_disturb_a_signature),
        TEST(cancelled_thread_leaves_c_sign_properly),
        TEST(descriptors_are_closed_on_exec),
        TEST(child_starts_from_scratch),
        TEST(cancelling_reaches_the_app_in_spite_of_children),
        TEST(children_of_a_busy_parent_do_not_hang),
        TEST(threads_survive_constant_change),
    };
    return RUN_TESTS(argc, argv, tests);
}
