/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * What is on the token: the certificates from an answer to VTK_LIST, and the
 * PKCS#11 objects they stand for.
 */
#ifndef OBJECTS_H
#define OBJECTS_H

#include "wire.h"

#include <p11-kit/pkcs11.h>

/* p11-kit 0.25.3, which is in Ubuntu 24.04, does not have these names yet. */
#ifndef CK_CERTIFICATE_CATEGORY_TOKEN_USER
#define CK_CERTIFICATE_CATEGORY_TOKEN_USER 1UL
#define CK_CERTIFICATE_CATEGORY_AUTHORITY 2UL
#endif
#ifndef CKR_TOKEN_RESOURCE_EXCEEDED
#define CKR_TOKEN_RESOURCE_EXCEEDED 0x201UL
#endif

struct certificate {
    struct blob id, label, value, issuer, serial, subject, start_date, end_date;
    CK_ULONG category; /* one of CK_CERTIFICATE_CATEGORY_… */
    /* Only with a private key. */
    struct blob modulus, exponent;
    CK_ULONG modulus_bits;
};

struct object {
    CK_OBJECT_CLASS class;
    const struct certificate *certificate;
};

/* A user's certificate comes with a private and a public key. */
enum { OBJECTS_MAX = 3 * VTK_MAX_CERTS };

struct objects {
    unsigned char *payload; /* the certificates point into it */
    struct certificate certificates[VTK_MAX_CERTS];
    struct object list[OBJECTS_MAX];
    CK_ULONG count;
};

/* Reads the payload of an answer to VTK_LIST and takes it over, whatever the
 * outcome. CKR_DEVICE_ERROR if vtoken_ipc.h does not allow what it says. */
CK_RV objects_new(unsigned char *payload, size_t size, uint32_t *generation, struct objects **objects);
void objects_free(struct objects *objects);

/* What C_GetAttributeValue does for one attribute. */
CK_RV object_read(const struct object *object, CK_ATTRIBUTE *attribute);
bool object_matches(const struct object *object, const CK_ATTRIBUTE *pattern, CK_ULONG count);

#endif
