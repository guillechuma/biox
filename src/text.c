#include "biox.h"

bx_status bx_stats_update(bx_stats *stats, bx_slice bytes)
{
    if (!bytes.len)
        return BX_OK;
    if (!bytes.data)
        return BX_INVALID;
    if (bytes.len > UINT64_MAX - stats->bytes)
        return BX_OVERFLOW;

    uint64_t count = 0;
    for (size_t i = 0; i < bytes.len; ++i)
        count += bytes.data[i] == '\n';
    stats->newlines += count;
    stats->bytes += bytes.len;
    stats->unterminated = bytes.data[bytes.len - 1] != '\n';
    return BX_OK;
}

uint64_t bx_stats_lines(const bx_stats *stats)
{
    return stats->newlines + (uint64_t)stats->unterminated;
}

bx_status bx_inspect(bx_reader *reader, bx_stats *result)
{
    bx_stats stats = {0};
    bx_slice chunk;
    bx_status status;
    while ((status = bx_reader_next(reader, &chunk)) == BX_OK) {
        status = bx_stats_update(&stats, chunk);
        if (status != BX_OK)
            return status;
    }
    if (status != BX_EOF)
        return status;
    *result = stats;
    return BX_OK;
}

/* fread can wait for a full block on a live pipe even after the requested
   newline arrived. Use stdio's own buffering and stop exactly at the LF. */
bx_status bx_head(FILE *in, FILE *out, uint64_t lines)
{
    while (lines) {
        int c = getc(in);
        if (c == EOF)
            return ferror(in) ? BX_IO : BX_OK;
        if (putc(c, out) == EOF)
            return BX_IO;
        if (c == '\n')
            --lines;
    }
    return BX_OK;
}

bx_status bx_reader_head(bx_reader *reader, FILE *out, uint64_t lines)
{
    while (lines) {
        bx_slice chunk;
        bx_status status = bx_reader_next(reader, &chunk);
        if (status != BX_OK)
            return status == BX_EOF ? BX_OK : status;
        size_t len = 0;
        while (lines && len < chunk.len) {
            bx_slice rest = {chunk.data + len, chunk.len - len};
            size_t lf = bx_slice_find(rest, '\n');
            if (lf == rest.len) {
                len = chunk.len;
            } else {
                len += lf + 1;
                --lines;
            }
        }
        status = bx_write(out, (bx_slice){chunk.data, len});
        if (status != BX_OK)
            return status;
    }
    return BX_OK;
}
