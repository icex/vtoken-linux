/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "wire.h"

#include <endian.h>
#include <string.h>

/* u32 magic, u16 version, u16 type, u32 status, u32 length. The middle two are
 * handled as one number. */
enum { LENGTH_OFFSET = 12 };

static uint32_t version_and_type(uint16_t type)
{
    return VTK_VERSION << 16 | type;
}

static void append(struct request *request, const void *data, size_t size)
{
    if (size > 0)
        memcpy(request->bytes + request->size, data, size);
    request->size += size;
}

static void append_u32(struct request *request, uint32_t value)
{
    const uint32_t big_endian = htobe32(value);
    append(request, &big_endian, sizeof big_endian);
}

static void update_length(struct request *request)
{
    const uint32_t big_endian = htobe32((uint32_t)(request->size - VTK_HEADER_SIZE));
    memcpy(request->bytes + LENGTH_OFFSET, &big_endian, sizeof big_endian);
}

void request_begin(struct request *request, enum vtk_request type)
{
    request->type = (uint16_t)type;
    request->size = 0;
    append_u32(request, VTK_MAGIC);
    append_u32(request, version_and_type(request->type));
    append_u32(request, VTK_OK);
    append_u32(request, 0);
}

void request_u32(struct request *request, uint32_t value)
{
    append_u32(request, value);
    update_length(request);
}

void request_blob(struct request *request, const void *data, size_t size)
{
    append_u32(request, (uint32_t)size);
    append(request, data, size);
    update_length(request);
}

bool answer_header(const unsigned char bytes[VTK_HEADER_SIZE], uint16_t type, uint32_t *status, uint32_t *size)
{
    struct reader reader = { .rest = { bytes, VTK_HEADER_SIZE } };
    const uint32_t magic = answer_u32(&reader);
    const uint32_t kind = answer_u32(&reader);
    *status = answer_u32(&reader);
    *size = answer_u32(&reader);
    return magic == VTK_MAGIC && kind == version_and_type(type | VTK_RESPONSE) && *size <= VTK_MAX_PAYLOAD
        && (*status == VTK_OK || *size == 0);
}

static struct blob take(struct reader *reader, size_t size)
{
    if (size > reader->rest.size) {
        reader->failed = true;
        reader->rest.size = 0;
        return (struct blob){ 0 };
    }
    const struct blob taken = { reader->rest.data, size };
    reader->rest.data += size;
    reader->rest.size -= size;
    return taken;
}

uint32_t answer_u32(struct reader *reader)
{
    uint32_t big_endian = 0;
    const struct blob bytes = take(reader, sizeof big_endian);
    if (bytes.size > 0)
        memcpy(&big_endian, bytes.data, sizeof big_endian);
    return be32toh(big_endian);
}

struct blob answer_blob(struct reader *reader)
{
    return take(reader, answer_u32(reader));
}

bool answer_end(const struct reader *reader)
{
    return !reader->failed && reader->rest.size == 0;
}
