#include "biox.h"

bx_reader bx_reader_init(FILE *stream, void *scratch, size_t capacity)
{
    return (bx_reader){.stream = stream, .scratch = scratch, .capacity = capacity};
}

bx_status bx_reader_next(bx_reader *reader, bx_slice *chunk)
{
    *chunk = (bx_slice){0};
    if (!reader->scratch || !reader->capacity)
        return BX_INVALID;
    if (reader->source)
        return reader->source(reader->context, reader->scratch, reader->capacity, chunk);
    if (!reader->stream)
        return BX_INVALID;
    if (ferror(reader->stream))
        return BX_IO;

    size_t n = fread(reader->scratch, 1, reader->capacity, reader->stream);
    if (ferror(reader->stream))
        return BX_IO;
    if (!n)
        return BX_EOF;
    *chunk = (bx_slice){reader->scratch, n};
    return BX_OK;
}

bx_status bx_write(FILE *out, bx_slice bytes)
{
    if (!out || (!bytes.data && bytes.len))
        return BX_INVALID;
    if (bytes.len && fwrite(bytes.data, 1, bytes.len, out) != bytes.len)
        return BX_IO;
    return ferror(out) ? BX_IO : BX_OK;
}
