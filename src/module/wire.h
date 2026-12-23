/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Writing requests and reading answers in the format of vtoken_ipc.h. No
 * socket here, and no trust: every answer is checked before it is used.
 */
#ifndef WIRE_H
#define WIRE_H

#include "vtoken_ipc.h"

#include <stdbool.h>
#include <stddef.h>

struct blob {
    const unsigned char *data;
    size_t size;
};

/* Limits of our own. They cover every RSA key a certificate authority issues
 * and keep requests small. */
enum { RSA_MIN_SIZE = 128, RSA_MAX_SIZE = 2048 }; /* bytes of the modulus */
enum { DOCUMENT_MAX = 1024 };

/* The largest one is VTK_SIGN: key id, four numbers, data and document name. */
enum { REQUEST_MAX = VTK_HEADER_SIZE + 4 + VTK_KEY_ID_SIZE + 4 * 4 + 4 + RSA_MAX_SIZE + 4 + DOCUMENT_MAX };

struct request {
    uint16_t type;
    size_t size;
    unsigned char bytes[REQUEST_MAX];
};

/* The request is complete and can be sent after each of these. */
void request_begin(struct request *request, enum vtk_request type);
void request_u32(struct request *request, uint32_t value);
void request_blob(struct request *request, const void *data, size_t size);

/* Reads the header of an answer to a request of that type. False if it is not
 * one, or promises a payload that vtoken_ipc.h does not allow. */
bool answer_header(const unsigned char bytes[VTK_HEADER_SIZE], uint16_t type, uint32_t *status, uint32_t *size);

/* Takes fields off the front of a payload. Whoever reads past the end gets
 * zeros and empty blobs, and answer_end() says so afterwards. */
struct reader {
    struct blob rest;
    bool failed;
};
uint32_t answer_u32(struct reader *reader);
struct blob answer_blob(struct reader *reader);
/* Whether all fields were there and nothing follows them. */
bool answer_end(const struct reader *reader);

#endif
