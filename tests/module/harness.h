/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Runs tests against the module through its function list, the way a program
 * uses it.
 */
#ifndef HARNESS_H
#define HARNESS_H

#include "testing.h"

#include <p11-kit/pkcs11.h>

/* The module named on the command line. */
extern CK_FUNCTION_LIST *p11;
extern void (*set_document)(const char *utf8);
extern void (*cancel_pending)(void);

struct test {
    const char *name;
    void (*run)(void);
};

/* usage: PROGRAM MODULE PKI_DIR [TEST...]
 * Every test starts with an initialised module and an app that behaves and has
 * the certificates "user" and "ca". */
int run_tests(int argc, char **argv, const struct test *tests, size_t count);
#define RUN_TESTS(argc, argv, tests) run_tests(argc, argv, tests, sizeof(tests) / sizeof *(tests))
#define TEST(function) { #function, function }

#define CHECK_RV(call, expected) check_rv(__FILE__, __LINE__, #call, call, #expected, expected)
void check_rv(const char *file, int line, const char *call, CK_RV rv, const char *expected_name, CK_RV expected);

/* Calls every function that needs an initialised library, with zeros for
 * arguments, and hands the results to judge. */
void call_everything(void (*judge)(const char *function, CK_RV rv));

enum { SLOT = 0, SIGNATURE_SIZE = 256, MANY = 200 };

bool token_present(void);
CK_SESSION_HANDLE open_session(void);
bool session_alive(CK_SESSION_HANDLE session);

/* All objects that match, at most MANY. */
CK_ULONG find(CK_SESSION_HANDLE session, CK_ATTRIBUTE *pattern, CK_ULONG count, CK_OBJECT_HANDLE *found);
/* The one object of that class that belongs to PKI_DIR/<certificate>.der. */
CK_OBJECT_HANDLE find_object(CK_SESSION_HANDLE session, CK_OBJECT_CLASS class, const char *certificate);
/* The size of an attribute whose value has been copied to buffer. */
CK_ULONG get_attribute(CK_SESSION_HANDLE session, CK_OBJECT_HANDLE object, CK_ATTRIBUTE_TYPE type,
                       void *buffer, CK_ULONG size);

/* A hash to sign; different numbers make different hashes. */
void make_hash(int number, unsigned char hash[SHA256_SIZE]);
/* C_SignInit for CKM_RSA_PKCS with the key of "user", and C_Sign for that hash. */
void sign_init(CK_SESSION_HANDLE session);
CK_RV sign_hash(CK_SESSION_HANDLE session, const unsigned char hash[SHA256_SIZE],
                unsigned char signature[SIGNATURE_SIZE]);

#endif
