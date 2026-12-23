/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "token.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

/* Milliseconds for which an app that is stuck is not asked again. Otherwise
 * every single call of a browser would wait for it. */
enum { PAUSE = 5000 };

struct token token;

/* A thread's question to the app; it is on the stack of that thread. */
struct exchange {
    struct exchange *next;
    uint16_t type;             /* enum vtk_request */
    CK_SESSION_HANDLE session; /* CK_INVALID_HANDLE if none is involved */
    int socket;
    CK_RV ended; /* what to return because another thread has ended this; CKR_OK if none has */
};

/* The rest of what the lock protects. */
static struct state {
    struct sockaddr_un address; /* of the app; does not change once set */
    struct exchange *exchanges;
    uint32_t generation;
    /* Threads may ask at the same time and learn the answers in any order. The
     * question that was asked last counts. */
    uint64_t last_question, last_answered;
    int64_t pause_end;
} state;

/* Never held while waiting for the app. */
static pthread_mutex_t lock;
static pthread_cond_t no_exchanges;
static pid_t lock_made_by;

/* The process that has the library initialised: 0 for none, and negative while
 * a thread is in C_Initialize or C_Finalize. A forked child finds its parent
 * here. That keeps it away from the lock, which may be held by a thread that
 * the child does not have. */
static _Atomic pid_t owner;

/* For sessions and objects. Goes on counting after C_Finalize, so that an old
 * handle can never come to mean something else, such as another key. */
static CK_ULONG last_handle;

/* Life cycle */

CK_RV token_initialize(void)
{
    const pid_t self = getpid();
    pid_t current = atomic_load(&owner);
    for (;;) {
        if (current == self)
            return CKR_CRYPTOKI_ALREADY_INITIALIZED;
        if (current == -self) { /* another thread is at it */
            usleep(1000);
            current = atomic_load(&owner);
        } else if (atomic_compare_exchange_weak(&owner, &current, -self)) {
            break;
        }
    }
    if (lock_made_by != self) {
        lock = (pthread_mutex_t)PTHREAD_MUTEX_INITIALIZER;
        no_exchanges = (pthread_cond_t)PTHREAD_COND_INITIALIZER;
        lock_made_by = self;
    }
    /* What a forked child inherits is not freed: it may have been copied in the
     * middle of a change. */
    token = (struct token){ 0 };
    state = (struct state){ 0 };
    agent_find(&state.address);
    atomic_store(&owner, self);
    return CKR_OK;
}

static void free_sessions(void)
{
    while (token.sessions) {
        struct session *next = token.sessions->next;
        free(token.sessions);
        token.sessions = next;
    }
    token.logged_in = false;
}

static void forget_token(void)
{
    free_sessions();
    objects_free(token.objects);
    token.objects = NULL;
}

/* Wakes the thread that waits, and hangs up: close() would not do that while a
 * forked child has a copy of the socket. */
static void end_exchange(struct exchange *exchange, CK_RV rv)
{
    exchange->ended = rv;
    shutdown(exchange->socket, SHUT_RDWR);
}

CK_RV token_finalize(void)
{
    const pid_t self = getpid();
    pid_t expected = self;
    int cancellation;
    if (!atomic_compare_exchange_strong(&owner, &expected, -self))
        return CKR_CRYPTOKI_NOT_INITIALIZED;
    /* pthread_cancel() could stop this thread while it waits, and nobody would
     * release the lock. */
    pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cancellation);
    pthread_mutex_lock(&lock);
    for (struct exchange *exchange = state.exchanges; exchange; exchange = exchange->next)
        end_exchange(exchange, CKR_CRYPTOKI_NOT_INITIALIZED);
    while (state.exchanges)
        pthread_cond_wait(&no_exchanges, &lock);
    forget_token();
    pthread_mutex_unlock(&lock);
    pthread_setcancelstate(cancellation, NULL);
    atomic_store(&owner, 0);
    return CKR_OK;
}

CK_RV token_enter(void)
{
    const pid_t self = getpid();
    if (atomic_load(&owner) != self)
        return CKR_CRYPTOKI_NOT_INITIALIZED;
    pthread_mutex_lock(&lock);
    /* C_Finalize may have been faster. */
    return atomic_load(&owner) == self ? CKR_OK : token_leave(CKR_CRYPTOKI_NOT_INITIALIZED);
}

CK_RV token_leave(CK_RV rv)
{
    pthread_mutex_unlock(&lock);
    return rv;
}

/* The app */

static CK_RV translate(const struct answer *answer)
{
    switch (answer->result) {
    case AGENT_OK:
        break;
    case AGENT_GONE:
    case AGENT_STUCK:
        return CKR_DEVICE_REMOVED;
    case AGENT_NONSENSE:
        return CKR_DEVICE_ERROR;
    case AGENT_NO_RESOURCES:
        return CKR_HOST_MEMORY;
    }
    switch (answer->status) {
    case VTK_OK:
        return CKR_OK;
    case VTK_ERR_NO_TOKEN:
        return CKR_DEVICE_REMOVED;
    case VTK_ERR_UNKNOWN_KEY:
        return CKR_KEY_HANDLE_INVALID;
    case VTK_ERR_BAD_DATA:
        return CKR_DATA_INVALID;
    case VTK_ERR_CANCELLED:
        return CKR_FUNCTION_CANCELED;
    case VTK_ERR_LOGIN_REQUIRED:
        return CKR_USER_NOT_LOGGED_IN;
    case VTK_ERR_BUSY:
        return CKR_TOKEN_RESOURCE_EXCEEDED;
    case VTK_ERR_FAILED:
        return CKR_FUNCTION_FAILED;
    default: /* VTK_ERR_PROTOCOL, or a number from another version */
        return CKR_DEVICE_ERROR;
    }
}

static void remove_exchange(const struct exchange *exchange)
{
    struct exchange **link = &state.exchanges;
    while (*link != exchange)
        link = &(*link)->next;
    *link = exchange->next;
    if (!state.exchanges)
        pthread_cond_broadcast(&no_exchanges);
}

static void set_operation(CK_SESSION_HANDLE handle, enum operation operation)
{
    struct session *session = token_find_session(handle);
    if (session)
        session->operation = operation;
}

CK_RV token_ask(const struct request *request, CK_SESSION_HANDLE session, struct answer *answer)
{
    struct exchange exchange = { .next = state.exchanges, .type = request->type, .session = session };
    int cancellation;
    exchange.socket = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (exchange.socket < 0) {
        *answer = (struct answer){ .result = AGENT_NO_RESOURCES };
        return translate(answer);
    }
    /* A thread that pthread_cancel() stops in here would leave the exchange
     * behind, and with it a pointer into its stack. */
    pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cancellation);
    state.exchanges = &exchange;
    set_operation(session, WAITING_FOR_APP);
    pthread_mutex_unlock(&lock);

    agent_ask(exchange.socket, &state.address, request, answer);

    pthread_mutex_lock(&lock);
    set_operation(session, IDLE);
    remove_exchange(&exchange);
    close(exchange.socket);
    pthread_setcancelstate(cancellation, NULL);
    if (exchange.ended == CKR_OK)
        return translate(answer);
    free(answer->payload);
    return exchange.ended;
}

void token_cancel_signatures(void)
{
    for (struct exchange *exchange = state.exchanges; exchange; exchange = exchange->next) {
        if (exchange->type == VTK_SIGN)
            end_exchange(exchange, CKR_FUNCTION_CANCELED);
    }
}

/* Presence and objects */

/* Takes note of an answer. The generation counts only if a token is present. */
static void learn(uint64_t question, bool present, uint32_t generation, bool stuck)
{
    if (question < state.last_answered)
        return;
    state.last_answered = question;
    state.pause_end = stuck ? agent_clock() + PAUSE : 0;
    if (present == token.present && (!present || generation == state.generation))
        return;
    forget_token();
    token.present = present;
    state.generation = generation;
}

CK_RV token_refresh(void)
{
    struct request request;
    struct answer answer;
    if (agent_clock() < state.pause_end)
        return CKR_OK;
    request_begin(&request, VTK_STATUS);
    const uint64_t question = ++state.last_question;
    const CK_RV rv = token_ask(&request, CK_INVALID_HANDLE, &answer);
    if (rv == CKR_CRYPTOKI_NOT_INITIALIZED)
        return rv;
    /* Whatever else goes wrong, there is no token that can be used. */
    bool present = false;
    uint32_t generation = 0;
    if (rv == CKR_OK) {
        struct reader reader = { .rest = { answer.payload, answer.size } };
        const uint32_t number = answer_u32(&reader);
        generation = answer_u32(&reader);
        present = answer_end(&reader) && number == 1;
        free(answer.payload);
    }
    learn(question, present, generation, answer.result == AGENT_STUCK);
    return CKR_OK;
}

CK_RV token_load_objects(CK_SESSION_HANDLE session)
{
    struct request request;
    struct answer answer;
    struct objects *objects;
    uint32_t generation;
    if (token.objects)
        return CKR_OK;
    request_begin(&request, VTK_LIST);
    const uint64_t question = ++state.last_question;
    CK_RV rv = token_ask(&request, session, &answer);
    if (rv == CKR_DEVICE_REMOVED)
        learn(question, false, 0, answer.result == AGENT_STUCK);
    if (rv != CKR_OK)
        return rv;
    rv = objects_new(answer.payload, answer.size, &generation, &objects);
    if (rv != CKR_OK)
        return rv;

    learn(question, true, generation, false);
    if (token.present && generation == state.generation && !token.objects) {
        token.objects = objects;
        token.first_object = last_handle + 1;
        last_handle += objects->count;
    } else {
        objects_free(objects);
    }
    /* If these are not the certificates from before, the session has ended. */
    return token.objects && token_find_session(session) ? CKR_OK : CKR_DEVICE_REMOVED;
}

const struct object *token_find_object(CK_OBJECT_HANDLE handle)
{
    const CK_ULONG index = handle - token.first_object;
    return token.objects && index < token.objects->count ? &token.objects->list[index] : NULL;
}

/* Sessions */

struct session *token_open_session(bool writable)
{
    struct session *session = calloc(1, sizeof *session);
    if (!session)
        return NULL;
    session->handle = ++last_handle;
    session->writable = writable;
    session->next = token.sessions;
    token.sessions = session;
    return session;
}

struct session *token_find_session(CK_SESSION_HANDLE handle)
{
    struct session *session = token.sessions;
    while (session && session->handle != handle)
        session = session->next;
    return session;
}

CK_RV token_close_session(CK_SESSION_HANDLE handle)
{
    if (handle == CK_INVALID_HANDLE) /* it marks the exchanges without a session */
        return CKR_SESSION_HANDLE_INVALID;
    for (struct exchange *exchange = state.exchanges; exchange; exchange = exchange->next) {
        if (exchange->session == handle)
            end_exchange(exchange, CKR_SESSION_CLOSED);
    }
    struct session **link = &token.sessions;
    while (*link && (*link)->handle != handle)
        link = &(*link)->next;
    struct session *session = *link;
    if (!session)
        return CKR_SESSION_HANDLE_INVALID;
    *link = session->next;
    free(session);
    /* The last session takes the login with it. */
    token.logged_in = token.logged_in && token.sessions;
    return CKR_OK;
}

void token_close_all_sessions(void)
{
    for (struct exchange *exchange = state.exchanges; exchange; exchange = exchange->next) {
        if (exchange->session != CK_INVALID_HANDLE)
            end_exchange(exchange, CKR_SESSION_CLOSED);
    }
    free_sessions();
}
