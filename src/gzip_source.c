/* Feeds the gzip decoder from a POSIX descriptor. read(2) returns what a live
   pipe holds, where fread would wait for a full buffer (ADR 014). */
#include "biox.h"

#include <errno.h>
#include <unistd.h>

/* Some systems reject one read larger than INT_MAX. */
enum { MAX_READ = 1 << 30 };

bx_gzip_source bx_gzip_source_init(int fd, void *buffer, size_t capacity)
{
    return (bx_gzip_source){.fd = fd, .buffer = buffer, .capacity = capacity};
}

static bx_status source_next(void *context, void *out, size_t capacity, bx_slice *chunk)
{
    bx_gzip_source *source = context;
    *chunk = (bx_slice){0};
    if (!source->buffer || !source->capacity)
        return BX_INVALID;
    while (!source->error) {
        bx_status status = bx_gzip_decode(&source->decoder, &source->pending, source->end,
                                          out, capacity, chunk);
        if (status != BX_OK || chunk->len)
            return status;
        /* The decoder has used all input and holds no output. */
        size_t want = source->capacity < MAX_READ ? source->capacity : MAX_READ;
        ssize_t n;
        do {
            n = read(source->fd, source->buffer, want);
        } while (n < 0 && errno == EINTR);
        if (n < 0)
            source->error = errno;
        else if (n)
            source->pending = (bx_slice){source->buffer, (size_t)n};
        else
            source->end = 1;
    }
    errno = source->error;
    return BX_IO;
}

bx_reader bx_gzip_reader(bx_gzip_source *source, void *scratch, size_t capacity)
{
    return (bx_reader){.scratch = scratch, .capacity = capacity,
                       .source = source_next, .context = source};
}

void bx_gzip_source_free(bx_gzip_source *source)
{
    bx_gzip_decoder_free(&source->decoder);
    *source = bx_gzip_source_init(-1, NULL, 0);
}
