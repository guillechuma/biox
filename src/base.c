#include "biox.h"

#include <stdlib.h>
#include <string.h>

const char *bx_status_string(bx_status status)
{
    switch (status) {
    case BX_OK: return "success";
    case BX_EOF: return "end of file";
    case BX_INVALID: return "invalid argument";
    case BX_OVERFLOW: return "arithmetic overflow";
    case BX_RANGE: return "value outside floating-point range";
    case BX_NOMEM: return "out of memory";
    case BX_IO: return "I/O error";
    case BX_LIMIT: return "configured limit exceeded";
    case BX_NOT_FOUND: return "key not found";
    case BX_NO_HEADER: return "expected a header row";
    case BX_EMPTY_NAME: return "empty column name";
    case BX_DUPLICATE_NAME: return "duplicate column name";
    case BX_FENV: return "round-to-nearest floating-point mode required";
    case BX_WIDTH: return "inconsistent row width";
    case BX_TRUNCATED: return "truncated compressed input";
    case BX_CORRUPT: return "corrupt compressed input";
    case BX_TEMP: return "temporary storage error";
    case BX_MALFORMED: return "malformed sequence file";
    }
    return "unknown status";
}

bx_slice bx_buf_view(const bx_buf *buf)
{
    return (bx_slice){buf->data, buf->len};
}

/* Callers validate the requested element count against the allocation limit. */
static size_t growth(size_t cap, size_t needed, size_t limit)
{
    while (cap < needed) {
        if (cap > limit / 2)
            return needed;
        cap *= 2;
    }
    return cap;
}

bx_status bx_slices_reserve(bx_slices *v, size_t capacity)
{
    if (capacity <= v->cap)
        return BX_OK;
    size_t limit = SIZE_MAX / sizeof *v->data;
    if (capacity > limit)
        return BX_OVERFLOW;
    size_t cap = growth(v->cap ? v->cap : 8, capacity, limit);
    void *data = realloc(v->data, cap * sizeof *v->data);
    if (!data)
        return BX_NOMEM;
    v->data = data;
    v->cap = cap;
    return BX_OK;
}

bx_status bx_slices_push(bx_slices *v, bx_slice item)
{
    if (!item.data && item.len)
        return BX_INVALID;
    if (v->len == v->cap) {
        /* cap <= SIZE_MAX / sizeof(bx_slice), so len + 1 fits. */
        bx_status status = bx_slices_reserve(v, v->len + 1);
        if (status != BX_OK)
            return status;
    }
    v->data[v->len++] = item;
    return BX_OK;
}

void bx_slices_clear(bx_slices *v)
{
    v->len = 0;
}

void bx_slices_free(bx_slices *v)
{
    free(v->data);
    *v = (bx_slices){0};
}

bx_status bx_buf_reserve(bx_buf *buf, size_t capacity)
{
    if (capacity <= buf->cap)
        return BX_OK;

    size_t cap = growth(buf->cap ? buf->cap : 64, capacity, SIZE_MAX);
    void *data = realloc(buf->data, cap);
    if (!data)
        return BX_NOMEM;
    buf->data = data;
    buf->cap = cap;
    return BX_OK;
}

bx_status bx_buf_append(bx_buf *buf, bx_slice src)
{
    if (!src.len)
        return BX_OK;
    if (!src.data)
        return BX_INVALID;
    if (src.len > SIZE_MAX - buf->len)
        return BX_OVERFLOW;

    bx_status status = bx_buf_reserve(buf, buf->len + src.len);
    if (status != BX_OK)
        return status;
    memcpy(buf->data + buf->len, src.data, src.len);
    buf->len += src.len;
    return BX_OK;
}

void bx_buf_clear(bx_buf *buf)
{
    buf->len = 0;
}

void bx_buf_free(bx_buf *buf)
{
    free(buf->data);
    *buf = (bx_buf){0};
}

bx_arena bx_arena_init(void *storage, size_t capacity)
{
    return (bx_arena){storage, capacity, 0};
}

void *bx_arena_alloc(bx_arena *arena, size_t size, size_t alignment)
{
    if (!arena->data || !size || !alignment || (alignment & (alignment - 1)))
        return NULL;

    uint8_t *next = arena->data + arena->used;
    size_t pad = (-(uintptr_t)next) & (alignment - 1);
    size_t left = arena->cap - arena->used;
    if (pad > left || size > left - pad)
        return NULL;
    arena->used += pad + size;
    return next + pad;
}

void bx_arena_reset(bx_arena *arena)
{
    arena->used = 0;
}
