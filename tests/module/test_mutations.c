/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Damages the app's answers in every way chance comes up with. The module has
 * to refuse them or to come up with objects that hold together. Built together
 * with the module, under AddressSanitizer and UndefinedBehaviorSanitizer.
 *
 *     module-mutations [FIRST [COUNT]]
 *
 * The number of a round decides what happens in it, so that one that has failed
 * can be repeated.
 */
#include "testing.h"

#include "vtoken_ipc.h"

#include <endian.h>
#include <p11-kit/pkcs11.h>
#include <pthread.h>
#include <sanitizer/common_interface_defs.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static atomic_long current_round;

#define EXPECT(condition) \
    ((condition) ? (void)0 \
                 : check_failed(__FILE__, __LINE__, "round %ld: %s", atomic_load(&current_round), #condition))

static void name_round(void)
{
    fprintf(stderr, "This was round %ld.\n", atomic_load(&current_round));
}

/* The app */

enum { CERTIFICATES = 4, MODULUS_SIZE = 256, LARGEST = 16384 };

struct frame {
    unsigned char bytes[LARGEST];
    size_t size;
    size_t numbers[128]; /* where the lengths and other numbers of the payload are */
    size_t count;
};

/* splitmix64 */
static uint64_t random_state;
static size_t below(size_t limit)
{
    uint64_t z = random_state += 0x9e3779b97f4a7c15u;
    z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9u;
    z = (z ^ z >> 27) * 0x94d049bb133111ebu;
    return (size_t)((z ^ z >> 31) % limit);
}

static void set_number(struct frame *frame, size_t position, uint32_t number)
{
    const uint32_t big_endian = htobe32(number);
    memcpy(frame->bytes + position, &big_endian, sizeof big_endian);
}

static void add_number(struct frame *frame, uint32_t number)
{
    set_number(frame, frame->size, number);
    frame->numbers[frame->count++] = frame->size;
    frame->size += sizeof number;
}

static void add_blob(struct frame *frame, size_t size, unsigned char fill)
{
    add_number(frame, (uint32_t)size);
    memset(frame->bytes + frame->size, fill, size);
    frame->size += size;
}

static void add_text(struct frame *frame, const char *text)
{
    const size_t size = strlen(text);
    add_blob(frame, size, 0);
    memcpy(frame->bytes + frame->size - size, text, size);
}

static void add_certificate(struct frame *frame, unsigned char number)
{
    const bool with_key = number % 2 == 1;
    add_blob(frame, VTK_KEY_ID_SIZE, number);
    add_number(frame, with_key ? VTK_CERT_USER : VTK_CERT_CA);
    add_text(frame, "Somebody");
    add_blob(frame, 700, 0x30);
    add_blob(frame, 90, 0x31);
    add_blob(frame, 18, 0x02);
    add_blob(frame, 110, 0x32);
    add_text(frame, "20260102");
    add_text(frame, "20290304");
    /* The bits of a modulus need not fill its first byte. */
    add_blob(frame, with_key ? MODULUS_SIZE : 0, (unsigned char)(0xc5 >> (number - 1)));
    add_blob(frame, with_key ? 3 : 0, 0x03);
}

/* A correct answer. */
static void make_answer(struct frame *frame, uint16_t type)
{
    frame->size = VTK_HEADER_SIZE;
    frame->count = 0;
    if (type == VTK_STATUS)
        add_number(frame, 1);
    if (type == VTK_STATUS || type == VTK_LIST)
        add_number(frame, 7);
    if (type == VTK_LIST) {
        add_number(frame, CERTIFICATES);
        for (unsigned char number = 1; number <= CERTIFICATES; number++)
            add_certificate(frame, number);
    }
    if (type == VTK_SIGN)
        add_blob(frame, MODULUS_SIZE, 0x5a);
    set_number(frame, 0, VTK_MAGIC);
    set_number(frame, 4, VTK_VERSION << 16 | VTK_RESPONSE | type);
    set_number(frame, 8, VTK_OK);
    set_number(frame, 12, (uint32_t)(frame->size - VTK_HEADER_SIZE));
}

static void damage(struct frame *frame)
{
    static const uint32_t numbers[] = { 0, 1, 2, 3, 31, 33, 64, 65, 127, 2048, 2049, 0x7fffffff, 0x80000000,
                                        0xfffffff0, 0xfffffffc, 0xffffffff };
    const size_t position = below(frame->size), length = below(frame->size - position) + 1;
    switch (below(8)) {
    case 0:
        frame->bytes[position] ^= (unsigned char)(1u << below(8));
        break;
    case 1:
        frame->bytes[position] = (unsigned char)below(256);
        break;
    case 2:
    case 3:
        set_number(frame, frame->numbers[below(frame->count)], numbers[below(sizeof numbers / sizeof *numbers)]);
        break;
    case 4: /* a number that is nearly right */
        frame->bytes[frame->numbers[below(frame->count)] + 3] += (unsigned char)(below(9) - 4);
        break;
    case 5: /* the end is missing */
        frame->size = position;
        break;
    case 6: /* a piece is missing */
        memmove(frame->bytes + position, frame->bytes + position + length, frame->size - position - length);
        frame->size -= length;
        break;
    case 7: /* a piece is there twice */
        if (frame->size + length <= LARGEST) {
            memmove(frame->bytes + position + length, frame->bytes + position, frame->size - position);
            frame->size += length;
        }
        break;
    }
}

static void receive(int connection, unsigned char *data, size_t size)
{
    /* Asking for nothing would wait for something to arrive. */
    EXPECT(size == 0 || recv(connection, data, size, MSG_WAITALL) == (ssize_t)size);
}

static void *be_the_app(void *argument)
{
    const int listener = *(int *)argument;
    static struct frame request, answer;
    for (;;) {
        const int connection = accept(listener, NULL, NULL);
        EXPECT(connection >= 0);
        receive(connection, request.bytes, VTK_HEADER_SIZE);
        const uint16_t type = request.bytes[7];
        const size_t size = (size_t)request.bytes[14] << 8 | request.bytes[15];
        receive(connection, request.bytes, size);

        /* In each round one kind of answer is damaged, mostly the complicated one. */
        random_state = (uint64_t)atomic_load(&current_round);
        const size_t choice = below(8);
        make_answer(&answer, type);
        if (type == (choice == 0 ? VTK_STATUS : choice < 6 ? VTK_LIST : VTK_SIGN)) {
            for (size_t times = below(3) + 1; times > 0 && answer.size > VTK_HEADER_SIZE + 4; times--)
                damage(&answer);
            /* Mostly with the right length, or the payload would never be looked at. */
            if (answer.size >= VTK_HEADER_SIZE && below(8) != 0)
                set_number(&answer, 12, (uint32_t)(answer.size - VTK_HEADER_SIZE));
        }
        send(connection, answer.bytes, answer.size, MSG_NOSIGNAL);
        close(connection);
    }
    return NULL;
}

static struct sockaddr_un address = { .sun_family = AF_UNIX };

static void start_the_app(char *directory)
{
    static int listener;
    pthread_t thread;
    CHECK(mkdtemp(directory));
    CHECK(snprintf(address.sun_path, sizeof address.sun_path, "%s/agent.sock", directory)
          < (int)sizeof address.sun_path);
    listener = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    CHECK(listener >= 0 && bind(listener, (struct sockaddr *)&address, sizeof address) == 0);
    CHECK(listen(listener, 8) == 0);
    setenv(VTK_SOCKET_ENV, address.sun_path, 1);
    CHECK(pthread_create(&thread, NULL, be_the_app, &listener) == 0);
}

/* The program that uses the module */

static long lists_accepted, lists_refused, signatures_accepted, signatures_refused;

/* Reads into exactly as much memory as the value needs, so that
 * AddressSanitizer notices every byte too many on either side. */
static CK_ULONG read_attribute(CK_SESSION_HANDLE session, CK_OBJECT_HANDLE object, CK_ATTRIBUTE_TYPE type,
                               unsigned char **value)
{
    CK_ATTRIBUTE attribute = { type, NULL, 0 };
    EXPECT(C_GetAttributeValue(session, object, &attribute, 1) == CKR_OK);
    *value = attribute.pValue = malloc(attribute.ulValueLen);
    EXPECT(C_GetAttributeValue(session, object, &attribute, 1) == CKR_OK);
    return attribute.ulValueLen;
}

static void expect_size(CK_SESSION_HANDLE session, CK_OBJECT_HANDLE object, CK_ATTRIBUTE_TYPE type, CK_ULONG min,
                        CK_ULONG max)
{
    unsigned char *value;
    const CK_ULONG size = read_attribute(session, object, type, &value);
    EXPECT(size >= min && size <= max);
    free(value);
}

static void check_modulus_bits(CK_SESSION_HANDLE session, CK_OBJECT_HANDLE public_key)
{
    unsigned char *modulus;
    CK_ULONG bits;
    CK_ATTRIBUTE attribute = { CKA_MODULUS_BITS, &bits, sizeof bits };
    const CK_ULONG size = read_attribute(session, public_key, CKA_MODULUS, &modulus);
    EXPECT(C_GetAttributeValue(session, public_key, &attribute, 1) == CKR_OK);
    EXPECT((bits + 7) / 8 == size && modulus[0] >> (bits - 1) % 8 == 1);
    free(modulus);
}

static CK_OBJECT_CLASS check_object(CK_SESSION_HANDLE session, CK_OBJECT_HANDLE object)
{
    CK_OBJECT_CLASS class;
    CK_OBJECT_HANDLE found[2];
    CK_ULONG count;
    unsigned char *id;
    CK_ATTRIBUTE pattern[] = { { CKA_CLASS, &class, sizeof class }, { CKA_ID, NULL, 0 } };
    EXPECT(C_GetAttributeValue(session, object, pattern, 1) == CKR_OK);
    pattern[1].ulValueLen = read_attribute(session, object, CKA_ID, &id);
    pattern[1].pValue = id;
    EXPECT(pattern[1].ulValueLen == VTK_KEY_ID_SIZE);
    EXPECT(C_FindObjectsInit(session, pattern, 2) == CKR_OK);
    EXPECT(C_FindObjects(session, found, 2, &count) == CKR_OK && C_FindObjectsFinal(session) == CKR_OK);
    EXPECT(count == 1 && found[0] == object);
    free(id);

    expect_size(session, object, CKA_LABEL, 0, LARGEST);
    expect_size(session, object, CKA_SUBJECT, 1, LARGEST);
    expect_size(session, object, CKA_START_DATE, 8, 8);
    expect_size(session, object, CKA_END_DATE, 8, 8);
    if (class == CKO_CERTIFICATE) {
        expect_size(session, object, CKA_VALUE, 1, LARGEST);
        expect_size(session, object, CKA_ISSUER, 1, LARGEST);
        expect_size(session, object, CKA_SERIAL_NUMBER, 1, LARGEST);
    } else {
        expect_size(session, object, CKA_MODULUS, 128, 2048);
        expect_size(session, object, CKA_PUBLIC_EXPONENT, 1, 2048);
    }
    if (class == CKO_PUBLIC_KEY)
        check_modulus_bits(session, object);
    return class;
}

static void sign(CK_SESSION_HANDLE session, CK_OBJECT_HANDLE key)
{
    CK_MECHANISM mechanism = { CKM_RSA_PKCS, NULL, 0 };
    CK_BYTE data[51] = { 0x30 };
    CK_ULONG size;
    EXPECT(C_SignInit(session, &mechanism, key) == CKR_OK);
    EXPECT(C_Sign(session, data, sizeof data, NULL, &size) == CKR_OK);
    CK_BYTE *signature = malloc(size);
    if (C_Sign(session, data, sizeof data, signature, &size) == CKR_OK)
        signatures_accepted++;
    else
        signatures_refused++;
    free(signature);
}

static void run_round(void)
{
    enum { MANY = 200 };
    CK_SESSION_HANDLE session;
    CK_OBJECT_HANDLE objects[MANY], key = CK_INVALID_HANDLE;
    CK_ULONG count;
    EXPECT(C_Initialize(NULL) == CKR_OK);
    if (C_OpenSession(0, CKF_SERIAL_SESSION, NULL, NULL, &session) == CKR_OK) {
        if (C_FindObjectsInit(session, NULL, 0) == CKR_OK) {
            lists_accepted++;
            EXPECT(C_FindObjects(session, objects, MANY, &count) == CKR_OK && count < MANY);
            EXPECT(C_FindObjectsFinal(session) == CKR_OK);
            for (CK_ULONG i = 0; i < count; i++) {
                if (check_object(session, objects[i]) == CKO_PRIVATE_KEY)
                    key = objects[i];
            }
            if (key != CK_INVALID_HANDLE)
                sign(session, key);
        } else {
            lists_refused++;
        }
    }
    EXPECT(C_Finalize(NULL) == CKR_OK);
}

int main(int argc, char **argv)
{
    const long first = argc > 1 ? atol(argv[1]) : 0, count = argc > 2 ? atol(argv[2]) : argc > 1 ? 1 : 20000;
    const char *parent = getenv("TMPDIR");
    char directory[256];
    snprintf(directory, sizeof directory, "%s/vtoken-XXXXXX", parent ? parent : "/tmp");
    __sanitizer_set_death_callback(name_round);
    start_the_app(directory);
    for (long round = first; round < first + count; round++) {
        atomic_store(&current_round, round);
        run_round();
    }
    printf("lists: %ld accepted, %ld refused; signatures: %ld accepted, %ld refused\n", lists_accepted, lists_refused,
           signatures_accepted, signatures_refused);
    /* Otherwise the damage would be too small or too large to test anything. */
    CHECK(count < 1000 || (lists_accepted > count / 10 && lists_refused > count / 10
                           && signatures_accepted > count / 10 && signatures_refused > count / 100));
    CHECK(unlink(address.sun_path) == 0 && rmdir(directory) == 0);
    return 0;
}
