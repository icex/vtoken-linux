/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * What the library remembers between calls: whether there is a token, what is
 * on it and who has it open. Also how threads get along with each other, and
 * with a forked child.
 */
#ifndef TOKEN_H
#define TOKEN_H

#include "agent.h"
#include "objects.h"

/* What C_SignInit has settled for C_Sign. */
struct signing {
    unsigned char key_id[VTK_KEY_ID_SIZE];
    enum vtk_mechanism mechanism;
    enum vtk_hash hash, mgf_hash;
    CK_ULONG salt_size;
    CK_ULONG min_data_size, max_data_size;
    CK_ULONG signature_size;
};

enum operation { IDLE, WAITING_FOR_APP, SEARCHING, SIGNING };

struct session {
    struct session *next;
    CK_SESSION_HANDLE handle;
    bool writable;
    enum operation operation; /* only one at a time */
    /* SEARCHING */
    CK_OBJECT_HANDLE found[OBJECTS_MAX];
    CK_ULONG found_count, returned_count;
    /* SIGNING */
    struct signing signing;
};

/* For whoever holds the lock, that is, between token_enter() and token_leave(). */
extern struct token {
    bool present;
    bool logged_in;
    struct session *sessions;
    struct objects *objects;         /* NULL until they are needed */
    CK_OBJECT_HANDLE first_object;   /* the handle of objects->list[0]; the others follow */
    char document[DOCUMENT_MAX + 1]; /* what is being signed, for the app to show */
} token;

/* C_Initialize and C_Finalize. The latter ends every wait for the app and
 * returns when no thread is waiting any more. */
CK_RV token_initialize(void);
CK_RV token_finalize(void);

/* Takes the lock. CKR_CRYPTOKI_NOT_INITIALIZED if that is so, also in a forked
 * child; then there is nothing to leave. */
CK_RV token_enter(void);
/* Releases the lock and returns rv. */
CK_RV token_leave(CK_RV rv);

/* The next three ask the app. They release the lock while they wait for it, so
 * that nobody else has to: sessions and objects may be gone afterwards. If
 * another thread ends the wait, they return what the PKCS#11 function has to
 * return. */

/* Finds out whether there is a token, and ends all sessions if there is none
 * or another one. Fails only if another thread ends the wait. */
CK_RV token_refresh(void);
/* Makes sure that token.objects is there. If so, the session is still there too. */
CK_RV token_load_objects(CK_SESSION_HANDLE session);
/* Sends a request for a session, or for CK_INVALID_HANDLE. CKR_OK if the app
 * has answered VTK_OK: then the payload is the caller's to free. */
CK_RV token_ask(const struct request *request, CK_SESSION_HANDLE session, struct answer *answer);

/* Makes every thread that waits for a signature return CKR_FUNCTION_CANCELED. */
void token_cancel_signatures(void);

/* NULL if there is no memory. */
struct session *token_open_session(bool writable);
/* NULL if there is no such session. */
struct session *token_find_session(CK_SESSION_HANDLE handle);
/* These also end the wait of a thread that uses the session. */
CK_RV token_close_session(CK_SESSION_HANDLE handle);
void token_close_all_sessions(void);

/* NULL if there is no such object. */
const struct object *token_find_object(CK_OBJECT_HANDLE handle);

#endif
