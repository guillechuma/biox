/* Decode arbitrary bytes, then a valid encoding of the same bytes. The result
   must not depend on how input and output are divided, and must agree with
   zlib's own gzip parser where the two have the same rules. */
#include "biox.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

enum { BLOCK = 1 << 16, LIMIT = BLOCK + 4096 };

/* BX_OK means that decoding stopped at LIMIT bytes of output. */
typedef struct {
    uint8_t data[LIMIT];
    size_t len;
    bx_status status;
} result;

/* Sizes up to in and out, varied by seed. Zero uses exactly in and out. */
static void decode(bx_slice input, size_t in, size_t out, uint32_t seed, result *r)
{
    bx_gzip_decoder decoder = {0};
    int end = 0;
    r->len = 0;
    r->status = BX_OK;
    while (r->status == BX_OK && r->len < LIMIT) {
        assert(!end);
        size_t n = seed ? (seed = seed * 1664525 + 1013904223) % (in + 1) : in;
        if (n > input.len)
            n = input.len;
        /* An empty piece that is not the end must change nothing. */
        end = n == input.len && !(seed & 1u << 30);
        bx_slice piece = {input.data, n}, chunk = {0};
        input.data += n;
        input.len -= n;
        do {
            size_t room = seed ? 1 + (seed >> 8) % out : out;
            if (room > LIMIT - r->len)
                room = LIMIT - r->len;
            r->status = bx_gzip_decode(&decoder, &piece, end, r->data + r->len, room, &chunk);
            assert(chunk.len <= room && (r->status == BX_OK || !chunk.len));
            r->len += chunk.len;
        } while (chunk.len && r->len < LIMIT);
        assert(piece.len <= n && (r->status != BX_OK || r->len == LIMIT || !piece.len));
    }
    bx_gzip_decoder_free(&decoder);
}

/* zlib's gzip mode, member by member. Returns whether all input was accepted.
   Sets extra if a member has an extra field, where the rules differ, and over
   if one with just a BC subfield decodes to more than a BGZF block may hold. */
static int reference(bx_slice input, result *r, int *extra, int *over)
{
    static const uint8_t bc[] = {6, 0, 'B', 'C', 2, 0};
    z_stream z = {0};
    assert(inflateInit2(&z, MAX_WBITS + 16) == Z_OK);
    int status = Z_STREAM_END;
    r->len = 0;
    z.next_in = (Bytef *)(uintptr_t)input.data;
    z.avail_in = (uInt)input.len;
    if (!input.len)
        status = Z_DATA_ERROR;
    while (status == Z_STREAM_END && z.avail_in && r->len < LIMIT) {
        size_t before = r->len;
        int has_extra = z.avail_in > 3 && z.next_in[3] & 4;
        int bgzf = has_extra && z.avail_in > 18 && !memcmp(z.next_in + 10, bc, sizeof bc);
        *extra |= has_extra;
        assert(inflateReset(&z) == Z_OK);
        z.next_out = r->data + r->len;
        z.avail_out = (uInt)(LIMIT - r->len);
        status = inflate(&z, Z_NO_FLUSH);
        r->len = LIMIT - z.avail_out;
        *over |= bgzf && r->len - before > BLOCK;
    }
    inflateEnd(&z);
    return status == Z_STREAM_END && !z.avail_in;
}

static int same(const result *a, const result *b)
{
    return a->status == b->status && a->len == b->len && !memcmp(a->data, b->data, a->len);
}

static uint32_t hash(bx_slice s)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < s.len; ++i)
        h = (h ^ s.data[i]) * 16777619u;
    return h | 1;
}

static void put(bx_buf *out, uint32_t value, size_t bytes)
{
    for (size_t i = 0; i < bytes; ++i) {
        uint8_t byte = (uint8_t)(value >> 8 * i);
        assert(bx_buf_append(out, (bx_slice){&byte, 1}) == BX_OK);
    }
}

static void append_member(bx_buf *out, bx_slice content, int bgzf, unsigned choice)
{
    static uint8_t body[1 << 17];
    z_stream z = {0};
    assert(content.len < 1 << 16);
    assert(deflateInit2(&z, (int)(choice % 10), Z_DEFLATED, -MAX_WBITS, 8,
                        Z_DEFAULT_STRATEGY) == Z_OK);
    z.next_in = (Bytef *)(uintptr_t)content.data;
    z.avail_in = (uInt)content.len;
    z.next_out = body;
    z.avail_out = sizeof body;
    assert(deflate(&z, Z_FINISH) == Z_STREAM_END);
    size_t size = sizeof body - z.avail_out, start = out->len;
    deflateEnd(&z);
    unsigned flags = (choice >> 4 & 0x1b) | (bgzf ? 4u : 0u);
    size_t before = 10 + (bgzf ? 8u : 0u) + (flags & 8 ? 3u : 0u) + (flags & 16 ? 1u : 0u) +
                    (flags & 2 ? 2u : 0u);
    put(out, 0x00088b1f | flags << 24, 4);
    put(out, choice, 4);
    put(out, 0xff00, 2);
    if (bgzf) {
        put(out, 6, 2);
        put(out, 0x00024342, 4);
        put(out, (uint32_t)(before + size + 8 - 1), 2);
    }
    if (flags & 8)
        put(out, 0x00fe41, 3);
    if (flags & 16)
        put(out, 0, 1);
    if (flags & 2)
        put(out, (uint32_t)crc32(0, out->data + start, (uInt)(out->len - start)), 2);
    assert(out->len - start == before);
    assert(bx_buf_append(out, (bx_slice){body, size}) == BX_OK);
    put(out, (uint32_t)crc32(0, content.len ? content.data : body, (uInt)content.len), 4);
    put(out, (uint32_t)content.len, 4);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static result whole, other;
    static const uint8_t none[1];
    if (size > 40000)
        return 0;
    bx_slice input = {size ? data : none, size};
    uint32_t seed = hash(input);

    decode(input, size, LIMIT, 0, &whole);
    decode(input, 1, 1, 0, &other);
    assert(same(&whole, &other));
    decode(input, 1 + seed % 64, 1 + (seed >> 6) % 512, seed, &other);
    assert(same(&whole, &other));
    int extra = 0, over = 0, accepted = reference(input, &other, &extra, &over);
    if (over)
        assert(whole.status == BX_CORRUPT);
    if (whole.len < LIMIT && other.len < LIMIT) {
        assert(whole.status == BX_EOF || whole.status == BX_TRUNCATED || whole.status == BX_CORRUPT);
        if (whole.status == BX_EOF)
            assert(accepted && whole.len == other.len && !memcmp(whole.data, other.data, whole.len));
        else
            assert(!accepted || extra);
    }

    /* Up to four members, with choices taken from the hash. */
    bx_buf encoded = {0};
    int bgzf = seed >> 7 & 1;
    size_t pos = 0, last = 0;
    for (unsigned i = 0; i < 4; ++i) {
        size_t len = i == 3 ? size - pos : (seed >> 4 * i) % (size - pos + 1);
        last = encoded.len;
        append_member(&encoded, (bx_slice){input.data + pos, len}, bgzf, seed >> 3 * i);
        pos += len;
    }
    if (bgzf) {
        decode(bx_buf_view(&encoded), encoded.len, LIMIT, 0, &whole);
        /* The last block is a marker only if it happens to be empty. */
        assert(whole.status == BX_TRUNCATED || whole.status == BX_EOF);
        last = encoded.len;
        append_member(&encoded, (bx_slice){none, 0}, 1, seed);
    }
    decode(bx_buf_view(&encoded), 1 + seed % 999, 1 + (seed >> 9) % 999, seed, &whole);
    assert(whole.status == BX_EOF && whole.len == size && (!size || !memcmp(whole.data, data, size)));
    /* A cut inside the last member is always noticed. */
    size_t cut = last + 1 + seed % (encoded.len - last - 1);
    decode((bx_slice){encoded.data, cut}, 1 + seed % 99, LIMIT, seed, &whole);
    assert(whole.status == BX_TRUNCATED);
    bx_buf_free(&encoded);
    return 0;
}
