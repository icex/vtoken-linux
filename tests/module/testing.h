/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * What all C tests of the module share: checks, the fake app, and signature
 * verification that does not depend on the module.
 */
#ifndef TESTING_H
#define TESTING_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

/* A failed check ends the program, from any thread. */
#define CHECK(condition) ((condition) ? (void)0 : check_failed(__FILE__, __LINE__, "%s", #condition))
_Noreturn void check_failed(const char *file, int line, const char *format, ...)
    __attribute__((format(printf, 3, 4)));

/* Seconds on a clock that never jumps. */
double now(void);
void sleep_until(double time);

/* The directory made by tests/mock/pki.py. */
extern const char *pki;

/* Starts fake_app.py and points VTOKEN_SOCKET at it. */
void app_start(void);
/* Sends a command and returns the answer, valid until the next command. */
const char *app(const char *format, ...) __attribute__((format(printf, 1, 2)));
/* The same for commands that are answered with a number. */
long app_number(const char *command);
/* Waits until a command is answered with this number; fails after 5 seconds. */
void app_wait_for(const char *command, long number);
/* Freezes the whole process and lets it go on. It can still be connected to,
 * unless its queue has been filled up as well: then connect() waits. */
void app_freeze(void);
void app_fill_queue(void);
void app_thaw(void);

/* PKI_DIR/<name>, malloc'ed. */
unsigned char *read_pki_file(const char *name, size_t *size);

/* A SHA-256 DigestInfo for the hash, 51 bytes. */
enum { SHA256_SIZE = 32, SHA256_INFO_SIZE = 51 };
void sha256_info(const unsigned char hash[SHA256_SIZE], unsigned char info[SHA256_INFO_SIZE]);

/* Whether a signature was made with the key of PKI_DIR/<certificate>.pem. digest
 * is an OpenSSL name such as "SHA256"; salt is negative for PKCS#1 v1.5. */
bool signature_is_valid(const char *certificate, const char *digest, int salt, const unsigned char *hash,
                        size_t hash_size, const unsigned char *signature, size_t signature_size);

#endif
