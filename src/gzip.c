/* Push decoder for gzip (RFC 1952) and BGZF. It parses the framing itself and
   gives zlib only the raw deflate data: that exposes the BGZF block size and
   avoids inflateGetHeader (ADR 014). No I/O. */
#include "biox.h"

#include <limits.h>
#include <stdlib.h>
#define ZLIB_CONST
#include <zlib.h>

#if ZLIB_VERNUM < 0x12b0
#error "biox needs zlib 1.2.11 or later"
#endif

/* HEADER_CRC follows every stage that it covers. */
enum stage { FIXED, EXTRA_LENGTH, SUBFIELD, SUBFIELD_DATA, NAME, COMMENT, HEADER_CRC, BODY, TRAILER };

enum { MAX_BLOCK = 65536 }; /* output of one BGZF block */

enum { FHCRC = 2, FEXTRA = 4, FNAME = 8, FCOMMENT = 16, RESERVED = 0xe0 };

struct bx_gzip_state {
    z_stream z;
    enum stage stage;
    uint64_t value;         /* first eight bytes of the field, little-endian */
    uint32_t count, width;  /* bytes of the field seen, and its size */
    uint32_t extra;         /* bytes of the extra field after this subfield */
    unsigned flags;         /* optional sections still to come */
    uint32_t crc;           /* of the header, then of the output */
    uint32_t length;        /* output of this member, modulo 2^32 */
    uint64_t size;          /* compressed bytes of this member so far */
    uint32_t block_size;    /* from the BC subfield, zero if there is none */
    int is_bc;              /* the current subfield is BC */
    int bgzf;               /* some member had a BC subfield */
    int complete;           /* the input may end after the last whole member */
};

static voidpf allocate(voidpf opaque, uInt items, uInt size)
{
    (void)opaque;
    return calloc(items, size);
}

static void release(voidpf opaque, voidpf address)
{
    (void)opaque;
    free(address);
}

static void enter(struct bx_gzip_state *s, enum stage stage, uint32_t width)
{
    s->stage = stage;
    s->width = width;
    s->count = 0;
    s->value = 0;
}

static void begin_member(struct bx_gzip_state *s)
{
    enter(s, FIXED, 10);
    s->crc = s->length = s->block_size = 0;
    s->size = 0;
}

static bx_status start(bx_gzip_decoder *decoder)
{
    struct bx_gzip_state *s = calloc(1, sizeof *s);
    if (!s)
        return BX_NOMEM;
    s->z.zalloc = allocate;
    s->z.zfree = release;
    int result = inflateInit2(&s->z, -MAX_WBITS);
    if (result != Z_OK) {
        free(s);
        /* Otherwise the library does not match the zlib.h we compiled with. */
        return result == Z_MEM_ERROR ? BX_NOMEM : BX_INVALID;
    }
    begin_member(s);
    decoder->state = s;
    return BX_OK;
}

static void next_section(struct bx_gzip_state *s)
{
    if (s->flags & FEXTRA) {
        s->flags &= ~(unsigned)FEXTRA;
        enter(s, EXTRA_LENGTH, 2);
    } else if (s->flags & FNAME) {
        s->flags &= ~(unsigned)FNAME;
        enter(s, NAME, 0);
    } else if (s->flags & FCOMMENT) {
        s->flags &= ~(unsigned)FCOMMENT;
        enter(s, COMMENT, 0);
    } else if (s->flags & FHCRC) {
        s->flags &= ~(unsigned)FHCRC;
        enter(s, HEADER_CRC, 2);
    } else {
        s->crc = 0;
        inflateReset(&s->z);
        enter(s, BODY, 0);
    }
}

static bx_status next_subfield(struct bx_gzip_state *s)
{
    if (!s->extra)
        next_section(s);
    else if (s->extra < 4)
        return BX_CORRUPT;
    else
        enter(s, SUBFIELD, 4);
    return BX_OK;
}

static bx_status end_field(struct bx_gzip_state *s)
{
    uint32_t low = (uint32_t)s->value, high = (uint32_t)(s->value >> 32);
    switch (s->stage) {
    case EXTRA_LENGTH:
        s->extra = low;
        return next_subfield(s);
    case SUBFIELD: {
        uint32_t len = low >> 16;
        if (len > s->extra - 4)
            return BX_CORRUPT;
        s->extra -= 4 + len;
        s->is_bc = low == ('B' | 'C' << 8 | 2 << 16);
        if (!len)
            return next_subfield(s);
        enter(s, SUBFIELD_DATA, len);
        return BX_OK;
    }
    case SUBFIELD_DATA:
        if (s->is_bc) {
            if (s->block_size && s->block_size != low + 1)
                return BX_CORRUPT;
            s->block_size = low + 1;
            s->bgzf = 1;
        }
        return next_subfield(s);
    case HEADER_CRC:
        if (low != (s->crc & 0xffff))
            return BX_CORRUPT;
        next_section(s);
        return BX_OK;
    case TRAILER:
        if (low != s->crc || high != s->length || (s->block_size && s->block_size != s->size))
            return BX_CORRUPT;
        /* BGZF ends with an empty block, whatever came before it. */
        s->complete = !s->bgzf || (s->block_size && !s->length);
        begin_member(s);
        return BX_OK;
    default: /* FIXED, whose bytes were checked as they arrived */
        next_section(s);
        return BX_OK;
    }
}

/* One byte of a header or trailer. */
static bx_status frame(struct bx_gzip_state *s, uint8_t byte)
{
    static const uint8_t magic[] = {0x1f, 0x8b, Z_DEFLATED};
    ++s->size;
    if (s->stage < HEADER_CRC)
        s->crc = (uint32_t)crc32(s->crc, &byte, 1);
    if (s->stage == NAME || s->stage == COMMENT) {
        if (!byte)
            next_section(s);
        return BX_OK;
    }
    if (s->stage == FIXED) {
        if (s->count < sizeof magic && byte != magic[s->count])
            return BX_CORRUPT;
        if (s->count == sizeof magic) {
            if (byte & RESERVED)
                return BX_CORRUPT;
            s->flags = byte;
        }
    }
    if (s->count < 8)
        s->value |= (uint64_t)byte << (8 * s->count);
    return ++s->count < s->width ? BX_OK : end_field(s);
}

/* zlib may hold output that did not fit last time, so call it even without
   input. It consumes all input or fills out, up to its unsigned int counters.
   A BGZF block gets only the room it has left. Once full, it gets one spare
   byte: that finds the end of its data, or output over the limit. */
static bx_status body(struct bx_gzip_state *s, bx_slice *input,
                      uint8_t *out, size_t capacity, bx_slice *chunk)
{
    uInt in = input->len < UINT_MAX ? (uInt)input->len : UINT_MAX;
    uInt room = capacity < UINT_MAX ? (uInt)capacity : UINT_MAX;
    uint8_t spare;
    int full = s->block_size && s->length == MAX_BLOCK;
    if (full) {
        out = &spare;
        room = 1;
    } else if (s->block_size && room > MAX_BLOCK - s->length) {
        room = MAX_BLOCK - s->length;
    }
    s->z.next_in = input->data;
    s->z.avail_in = in;
    s->z.next_out = out;
    s->z.avail_out = room;
    int result = inflate(&s->z, Z_NO_FLUSH);
    in -= s->z.avail_in;
    room -= s->z.avail_out;
    if (in) {
        input->data += in;
        input->len -= in;
        s->size += in;
    }
    if (full && room)
        return BX_CORRUPT;
    if (result == Z_STREAM_END)
        enter(s, TRAILER, 8);
    if (room) {
        s->crc = (uint32_t)crc32(s->crc, out, room);
        s->length += room;
        *chunk = (bx_slice){out, room};
        return BX_OK; /* zlib repeats an error that followed this output */
    }
    if (result == Z_OK || result == Z_STREAM_END || result == Z_BUF_ERROR)
        return BX_OK;
    return result == Z_MEM_ERROR ? BX_NOMEM : BX_CORRUPT;
}

static bx_status decode(struct bx_gzip_state *s, bx_slice *input, int end,
                        uint8_t *out, size_t capacity, bx_slice *chunk)
{
    for (;;) {
        bx_status status = BX_OK;
        if (s->stage == BODY) {
            status = body(s, input, out, capacity, chunk);
        } else if (input->len) {
            --input->len;
            status = frame(s, *input->data++);
        }
        if (status != BX_OK || chunk->len)
            return status;
        if (input->len)
            continue;
        /* A header can end with the input. Its body has none to work on. */
        if (!end)
            return BX_OK;
        return s->stage == FIXED && !s->count && s->complete ? BX_EOF : BX_TRUNCATED;
    }
}

bx_status bx_gzip_decode(bx_gzip_decoder *decoder, bx_slice *input, int end,
                         void *out, size_t capacity, bx_slice *chunk)
{
    *chunk = (bx_slice){0};
    if (decoder->status != BX_OK)
        return decoder->status;
    if (!out || !capacity || (!input->data && input->len))
        return BX_INVALID;
    if (!decoder->state)
        decoder->status = start(decoder);
    if (decoder->status == BX_OK)
        decoder->status = decode(decoder->state, input, end, out, capacity, chunk);
    return decoder->status;
}

void bx_gzip_decoder_free(bx_gzip_decoder *decoder)
{
    if (decoder->state)
        inflateEnd(&decoder->state->z);
    free(decoder->state);
    *decoder = (bx_gzip_decoder){0};
}
