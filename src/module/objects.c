/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "objects.h"

#include <stdlib.h>
#include <string.h>

#define COUNT(array) (sizeof(array) / sizeof *(array))

/* Reading the list */

static bool has_leading_zero(struct blob number)
{
    return number.size > 0 && number.data[0] == 0;
}

static bool is_date(struct blob text)
{
    if (text.size != sizeof(CK_DATE))
        return false;
    for (size_t i = 0; i < text.size; i++) {
        if (text.data[i] < '0' || text.data[i] > '9')
            return false;
    }
    return true;
}

/* An id of zeros would make some of NSS's lookups take a self-signed certificate
 * for a trusted root, PK11_FindCertFromDERCertItem() for example. */
static bool is_id(struct blob id)
{
    static const unsigned char zeros[VTK_KEY_ID_SIZE];
    return id.size == sizeof zeros && memcmp(id.data, zeros, sizeof zeros) != 0;
}

static bool is_rsa_key(const struct certificate *certificate)
{
    const struct blob n = certificate->modulus, e = certificate->exponent;
    return n.size >= RSA_MIN_SIZE && n.size <= RSA_MAX_SIZE && !has_leading_zero(n)
        && e.size > 0 && e.size <= n.size && !has_leading_zero(e);
}

/* The number must not have a leading zero. */
static CK_ULONG count_bits(struct blob number)
{
    CK_ULONG bits = number.size * 8;
    for (unsigned char first = number.data[0]; first < 0x80; first = (unsigned char)(first << 1))
        bits--;
    return bits;
}

static bool read_certificate(struct reader *reader, struct certificate *certificate)
{
    certificate->id = answer_blob(reader);
    const uint32_t kind = answer_u32(reader);
    certificate->label = answer_blob(reader);
    certificate->value = answer_blob(reader);
    certificate->issuer = answer_blob(reader);
    certificate->serial = answer_blob(reader);
    certificate->subject = answer_blob(reader);
    certificate->start_date = answer_blob(reader);
    certificate->end_date = answer_blob(reader);
    certificate->modulus = answer_blob(reader);
    certificate->exponent = answer_blob(reader);

    if (!is_id(certificate->id) || certificate->value.size == 0 || certificate->issuer.size == 0
        || certificate->serial.size == 0 || certificate->subject.size == 0
        || !is_date(certificate->start_date) || !is_date(certificate->end_date))
        return false;
    switch (kind) {
    case VTK_CERT_USER:
        if (!is_rsa_key(certificate))
            return false;
        certificate->category = CK_CERTIFICATE_CATEGORY_TOKEN_USER;
        certificate->modulus_bits = count_bits(certificate->modulus);
        return true;
    case VTK_CERT_CA:
        certificate->category = CK_CERTIFICATE_CATEGORY_AUTHORITY;
        return certificate->modulus.size == 0 && certificate->exponent.size == 0;
    default:
        return false;
    }
}

static bool is_unique(const struct objects *objects, const struct certificate *certificate)
{
    for (const struct certificate *other = objects->certificates; other < certificate; other++) {
        if (memcmp(other->id.data, certificate->id.data, VTK_KEY_ID_SIZE) == 0)
            return false;
    }
    return true;
}

static void add(struct objects *objects, CK_OBJECT_CLASS class, const struct certificate *certificate)
{
    objects->list[objects->count++] = (struct object){ class, certificate };
}

static bool read_list(struct reader *reader, uint32_t *generation, struct objects *objects)
{
    *generation = answer_u32(reader);
    const uint32_t count = answer_u32(reader);
    if (count > VTK_MAX_CERTS)
        return false;
    for (uint32_t i = 0; i < count; i++) {
        struct certificate *certificate = &objects->certificates[i];
        if (!read_certificate(reader, certificate) || !is_unique(objects, certificate))
            return false;
        add(objects, CKO_CERTIFICATE, certificate);
        if (certificate->modulus.size > 0) {
            add(objects, CKO_PRIVATE_KEY, certificate);
            add(objects, CKO_PUBLIC_KEY, certificate);
        }
    }
    return answer_end(reader);
}

CK_RV objects_new(unsigned char *payload, size_t size, uint32_t *generation, struct objects **objects)
{
    struct reader reader = { .rest = { payload, size } };
    struct objects *new = calloc(1, sizeof *new);
    if (!new) {
        free(payload);
        return CKR_HOST_MEMORY;
    }
    new->payload = payload;
    if (!read_list(&reader, generation, new)) {
        objects_free(new);
        return CKR_DEVICE_ERROR;
    }
    *objects = new;
    return CKR_OK;
}

void objects_free(struct objects *objects)
{
    if (!objects)
        return;
    free(objects->payload);
    free(objects);
}

/* Attributes */

struct attribute {
    CK_ATTRIBUTE_TYPE type;
    enum { CONSTANT, BLOB_MEMBER, NUMBER_MEMBER, SECRET } source;
    struct blob constant;
    size_t offset; /* of the member in struct certificate */
};
#define IS(object) .source = CONSTANT, .constant = { (const unsigned char *)&(object), sizeof(object) }
#define BLOB(member) .source = BLOB_MEMBER, .offset = offsetof(struct certificate, member)
#define NUMBER(member) .source = NUMBER_MEMBER, .offset = offsetof(struct certificate, member)

static const CK_BBOOL yes = CK_TRUE, no = CK_FALSE;
static const CK_ULONG unknown = CK_UNAVAILABLE_INFORMATION;
static const CK_OBJECT_CLASS certificate_class = CKO_CERTIFICATE, private_key_class = CKO_PRIVATE_KEY,
                             public_key_class = CKO_PUBLIC_KEY;
static const CK_CERTIFICATE_TYPE x509 = CKC_X_509;
static const CK_KEY_TYPE rsa = CKK_RSA;
static const CK_MECHANISM_TYPE signing_mechanisms[] = { CKM_RSA_PKCS, CKM_RSA_PKCS_PSS };

static const struct attribute common_attributes[] = {
    { CKA_TOKEN, IS(yes) },
    { CKA_PRIVATE, IS(no) }, /* visible without a login */
    { CKA_MODIFIABLE, IS(no) },
    { CKA_COPYABLE, IS(no) },
    { CKA_DESTROYABLE, IS(no) },
    { CKA_LABEL, BLOB(label) },
    { CKA_ID, BLOB(id) },
    { CKA_SUBJECT, BLOB(subject) },
    { CKA_START_DATE, BLOB(start_date) },
    { CKA_END_DATE, BLOB(end_date) },
};

static const struct attribute certificate_attributes[] = {
    { CKA_CLASS, IS(certificate_class) },
    { CKA_CERTIFICATE_TYPE, IS(x509) },
    { CKA_CERTIFICATE_CATEGORY, NUMBER(category) },
    { CKA_TRUSTED, IS(no) },
    { CKA_VALUE, BLOB(value) },
    { CKA_ISSUER, BLOB(issuer) },
    { CKA_SERIAL_NUMBER, BLOB(serial) },
};

/* NSS works out the length of a signature from CKA_MODULUS. */
static const struct attribute private_key_attributes[] = {
    { CKA_CLASS, IS(private_key_class) },
    { CKA_KEY_TYPE, IS(rsa) },
    { CKA_LOCAL, IS(no) },
    { CKA_KEY_GEN_MECHANISM, IS(unknown) },
    { CKA_ALLOWED_MECHANISMS, IS(signing_mechanisms) },
    { CKA_SENSITIVE, IS(yes) },
    { CKA_ALWAYS_SENSITIVE, IS(yes) },
    { CKA_EXTRACTABLE, IS(no) },
    { CKA_NEVER_EXTRACTABLE, IS(yes) },
    { CKA_ALWAYS_AUTHENTICATE, IS(no) }, /* the app asks for the code itself */
    { CKA_SIGN, IS(yes) },
    { CKA_SIGN_RECOVER, IS(no) },
    { CKA_DECRYPT, IS(no) },
    { CKA_UNWRAP, IS(no) },
    { CKA_WRAP_WITH_TRUSTED, IS(no) },
    { CKA_DERIVE, IS(no) },
    { CKA_MODULUS, BLOB(modulus) },
    { CKA_PUBLIC_EXPONENT, BLOB(exponent) },
    { CKA_PRIVATE_EXPONENT, .source = SECRET },
    { CKA_PRIME_1, .source = SECRET },
    { CKA_PRIME_2, .source = SECRET },
    { CKA_EXPONENT_1, .source = SECRET },
    { CKA_EXPONENT_2, .source = SECRET },
    { CKA_COEFFICIENT, .source = SECRET },
};

/* To be read only. Programs verify with the key itself, not on the token. */
static const struct attribute public_key_attributes[] = {
    { CKA_CLASS, IS(public_key_class) },
    { CKA_KEY_TYPE, IS(rsa) },
    { CKA_LOCAL, IS(no) },
    { CKA_KEY_GEN_MECHANISM, IS(unknown) },
    { CKA_TRUSTED, IS(no) },
    { CKA_VERIFY, IS(no) },
    { CKA_VERIFY_RECOVER, IS(no) },
    { CKA_ENCRYPT, IS(no) },
    { CKA_WRAP, IS(no) },
    { CKA_DERIVE, IS(no) },
    { CKA_MODULUS, BLOB(modulus) },
    { CKA_MODULUS_BITS, NUMBER(modulus_bits) },
    { CKA_PUBLIC_EXPONENT, BLOB(exponent) },
};

static const struct attribute *find_in(const struct attribute *table, size_t count, CK_ATTRIBUTE_TYPE type)
{
    for (size_t i = 0; i < count; i++) {
        if (table[i].type == type)
            return &table[i];
    }
    return NULL;
}

static const struct attribute *find_attribute(CK_OBJECT_CLASS class, CK_ATTRIBUTE_TYPE type)
{
    const struct attribute *own =
        class == CKO_CERTIFICATE ? find_in(certificate_attributes, COUNT(certificate_attributes), type)
        : class == CKO_PRIVATE_KEY ? find_in(private_key_attributes, COUNT(private_key_attributes), type)
                                   : find_in(public_key_attributes, COUNT(public_key_attributes), type);
    return own ? own : find_in(common_attributes, COUNT(common_attributes), type);
}

static CK_RV get_value(const struct object *object, CK_ATTRIBUTE_TYPE type, struct blob *value)
{
    const struct attribute *attribute = find_attribute(object->class, type);
    if (!attribute)
        return CKR_ATTRIBUTE_TYPE_INVALID;
    const unsigned char *member = (const unsigned char *)object->certificate + attribute->offset;
    switch (attribute->source) {
    case CONSTANT:
        *value = attribute->constant;
        return CKR_OK;
    case BLOB_MEMBER:
        *value = *(const struct blob *)member;
        return CKR_OK;
    case NUMBER_MEMBER:
        *value = (struct blob){ member, sizeof(CK_ULONG) };
        return CKR_OK;
    case SECRET:
        break;
    }
    return CKR_ATTRIBUTE_SENSITIVE;
}

CK_RV object_read(const struct object *object, CK_ATTRIBUTE *attribute)
{
    struct blob value;
    CK_RV rv = get_value(object, attribute->type, &value);
    if (rv == CKR_OK && attribute->pValue && attribute->ulValueLen < value.size)
        rv = CKR_BUFFER_TOO_SMALL;
    if (rv != CKR_OK) {
        attribute->ulValueLen = CK_UNAVAILABLE_INFORMATION;
        return rv;
    }
    if (attribute->pValue && value.size > 0)
        memcpy(attribute->pValue, value.data, value.size);
    attribute->ulValueLen = value.size;
    return CKR_OK;
}

bool object_matches(const struct object *object, const CK_ATTRIBUTE *pattern, CK_ULONG count)
{
    for (CK_ULONG i = 0; i < count; i++) {
        struct blob value;
        if (get_value(object, pattern[i].type, &value) != CKR_OK || value.size != pattern[i].ulValueLen
            || (value.size > 0 && memcmp(value.data, pattern[i].pValue, value.size) != 0))
            return false;
    }
    return true;
}
