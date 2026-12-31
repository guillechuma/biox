#include "sort.h"

#include <errno.h>
#include <string.h>

/* A stored row is its length, seven bits per byte with the lowest first, then
   its raw bytes. */
enum { LENGTH_MAX = 10 };

static size_t encode_length(uint8_t out[LENGTH_MAX], uint64_t len)
{
    size_t n = 0;
    for (; len > 127; len >>= 7)
        out[n++] = (uint8_t)(len | 128);
    out[n++] = (uint8_t)len;
    return n;
}

/* Returns the bytes used, or 0 if more are needed. */
static size_t decode_length(const uint8_t *data, size_t available, uint64_t *len)
{
    *len = 0;
    for (size_t n = 0; n < available && n < LENGTH_MAX; ++n) {
        *len |= (uint64_t)(data[n] & 127) << (7 * n);
        if (data[n] < 128)
            return n + 1;
    }
    return 0;
}

/* ---- Writing one run at the end of a file */

static bx_status flush(sort_runs *runs, unsigned file)
{
    bx_status status = bx_temp_write(runs->files[file], runs->buffer, runs->buffer_len,
                                     runs->sizes[file]);
    if (status == BX_OK)
        runs->sizes[file] += runs->buffer_len;
    runs->buffer_len = 0;
    return status;
}

static bx_status put(sort_runs *runs, unsigned file, const uint8_t *data, size_t len)
{
    while (len) {
        if (runs->buffer_len == runs->buffer_cap) {
            bx_status status = flush(runs, file);
            if (status != BX_OK)
                return status;
        }
        size_t n = runs->buffer_cap - runs->buffer_len;
        if (n > len)
            n = len;
        memcpy(runs->buffer + runs->buffer_len, data, n);
        runs->buffer_len += n;
        data += n;
        len -= n;
    }
    return BX_OK;
}

static bx_status begin_run(sort_runs *runs, unsigned level, sort_run *run)
{
    unsigned file = level % 2;
    if (runs->files[file] < 0) {
        /* The buffer is empty here, so it can hold the path. */
        bx_status status = bx_temp_open(runs->dir, (char *)runs->buffer, runs->buffer_cap,
                                        &runs->files[file]);
        if (status != BX_OK)
            return status;
    }
    *run = (sort_run){.start = runs->sizes[file], .level = level};
    return BX_OK;
}

static bx_status put_row(sort_runs *runs, sort_run *run, bx_slice row)
{
    uint8_t length[LENGTH_MAX];
    size_t n = encode_length(length, row.len);
    if (n + row.len > run->longest)
        run->longest = n + row.len;
    bx_status status = put(runs, run->level % 2, length, n);
    return status == BX_OK ? put(runs, run->level % 2, row.data, row.len) : status;
}

static bx_status end_run(sort_runs *runs, sort_run *run)
{
    bx_status status = flush(runs, run->level % 2);
    run->end = runs->sizes[run->level % 2];
    return status;
}

/* ---- Reading runs back */

struct sort_cursor {
    uint8_t *buffer; /* capacity bytes and a spare one after them */
    size_t capacity, len, position;
    uint64_t next, end; /* file offsets still to read */
    int fd;
    size_t rank; /* position in the list, which breaks ties */
    bx_slice row;
    uint64_t prefix;
    sort_value values[];
};

/* Keep what is left of the buffer and fill up the rest. */
static bx_status refill(sort_cursor *cursor)
{
    cursor->len -= cursor->position;
    memmove(cursor->buffer, cursor->buffer + cursor->position, cursor->len);
    cursor->position = 0;
    size_t n = cursor->capacity - cursor->len;
    if (n > cursor->end - cursor->next)
        n = (size_t)(cursor->end - cursor->next);
    if (!n) {
        errno = EIO; /* a row that ends after its run: the storage changed */
        return BX_TEMP;
    }
    bx_status status = bx_temp_read(cursor->fd, cursor->buffer + cursor->len, n, cursor->next);
    if (status == BX_OK) {
        cursor->len += n;
        cursor->next += n;
    }
    return status;
}

/* Load the next row and its keys, or return BX_EOF after the last one. */
static bx_status advance(sort_cursor *cursor, const sort_order *order)
{
    uint64_t len;
    size_t n;
    if (cursor->position == cursor->len && cursor->next == cursor->end)
        return BX_EOF;
    while (!(n = decode_length(cursor->buffer + cursor->position,
                               cursor->len - cursor->position, &len)) ||
           len > cursor->len - cursor->position - n) {
        bx_status status = refill(cursor);
        if (status != BX_OK)
            return status;
    }
    uint8_t *text = cursor->buffer + cursor->position + n;
    cursor->row = (bx_slice){text, (size_t)len};
    cursor->position += n + (size_t)len;
    if (bx_sort_values(order, text, (size_t)len, cursor->values) != BX_OK) {
        errno = EIO; /* the keys were valid before: the storage changed */
        return BX_TEMP;
    }
    cursor->prefix = bx_sort_prefix(order, cursor->values, text);
    return BX_OK;
}

/* ---- Merging */

static int before(const sort_order *order, const sort_cursor *a, const sort_cursor *b)
{
    if (a->prefix != b->prefix)
        return a->prefix < b->prefix;
    int cmp = bx_sort_compare(order, a->values, a->row.data, b->values, b->row.data);
    return cmp ? cmp < 0 : a->rank < b->rank;
}

static void sift_down(sort_merge *merge, size_t i)
{
    sort_cursor **heap = merge->heap, *moving = heap[i];
    for (;;) {
        size_t child = 2 * i + 1;
        if (child >= merge->count)
            break;
        if (child + 1 < merge->count && before(merge->order, heap[child + 1], heap[child]))
            ++child;
        if (!before(merge->order, heap[child], moving))
            break;
        heap[i] = heap[child];
        i = child;
    }
    heap[i] = moving;
}

static size_t read_capacity(size_t read_cap, size_t longest)
{
    return longest > read_cap ? longest : read_cap;
}

size_t bx_sort_run_memory(const sort_order *order, size_t read_cap, size_t longest)
{
    size_t buffer = (read_capacity(read_cap, longest) + 1 + 7) & ~(size_t)7;
    return sizeof(sort_cursor *) + sizeof(sort_cursor) + order->count * sizeof(sort_value) + buffer;
}

/* How many of the count runs from first on can be merged at once. */
static size_t mergeable(const sort_runs *runs, const sort_run *first, size_t count)
{
    size_t left = runs->scratch.cap, n = 0;
    for (; n < count; ++n) {
        size_t need = bx_sort_run_memory(runs->order, runs->read_cap, first[n].longest);
        if (need > left)
            break;
        left -= need;
    }
    return n;
}

bx_status bx_sort_merge_open(sort_merge *merge, sort_runs *runs, const sort_run *first,
                             size_t count)
{
    const sort_order *order = runs->order;
    bx_arena *scratch = &runs->scratch;
    bx_arena_reset(scratch);
    *merge = (sort_merge){.order = order};
    merge->heap = bx_arena_alloc(scratch, count * sizeof *merge->heap, 8);
    for (size_t i = 0; i < count; ++i) {
        const sort_run *run = &first[i];
        size_t capacity = read_capacity(runs->read_cap, run->longest);
        size_t size = sizeof(sort_cursor) + order->count * sizeof(sort_value);
        sort_cursor *cursor = bx_arena_alloc(scratch, size, 8);
        *cursor = (sort_cursor){
            .buffer = bx_arena_alloc(scratch, capacity + 1, 1), .capacity = capacity,
            .next = run->start, .end = run->end, .fd = runs->files[run->level % 2], .rank = i
        };
        bx_status status = advance(cursor, order); /* runs are never empty */
        if (status != BX_OK)
            return status;
        merge->heap[merge->count++] = cursor;
    }
    for (size_t i = count / 2; i-- > 0;)
        sift_down(merge, i);
    return BX_OK;
}

bx_status bx_sort_merge_next(sort_merge *merge, bx_slice *row)
{
    if (merge->started && merge->count) {
        bx_status status = advance(merge->heap[0], merge->order);
        if (status == BX_EOF)
            merge->heap[0] = merge->heap[--merge->count];
        else if (status != BX_OK)
            return status;
        if (merge->count)
            sift_down(merge, 0);
    }
    merge->started = 1;
    if (!merge->count)
        return BX_EOF;
    *row = merge->heap[0]->row;
    return BX_OK;
}

/* ---- The list of runs */

bx_status bx_sort_runs_header(sort_runs *runs, bx_slice header)
{
    sort_run unused;
    bx_status status = begin_run(runs, 0, &unused);
    if (status == BX_OK)
        status = put(runs, 0, header.data, header.len);
    if (status == BX_OK)
        status = flush(runs, 0);
    runs->header = header.len;
    return status;
}

bx_status bx_sort_runs_copy_header(sort_runs *runs, FILE *out)
{
    size_t done = 0;
    while (done < runs->header) {
        size_t n = runs->header - done;
        if (n > runs->buffer_cap)
            n = runs->buffer_cap;
        bx_status status = bx_temp_read(runs->files[0], runs->buffer, n, done);
        if (status == BX_OK)
            status = bx_write(out, (bx_slice){runs->buffer, n});
        if (status != BX_OK)
            return status;
        done += n;
    }
    return BX_OK;
}

bx_status bx_sort_runs_add(sort_runs *runs, const sort_rows *rows)
{
    sort_run run;
    bx_status status = begin_run(runs, 0, &run);
    if (status != BX_OK)
        return status;
    const sort_entry *entries = bx_sort_rows_sort(rows);
    for (size_t i = 0; i < rows->count; ++i) {
        const sort_record *record = entries[i].record;
        bx_slice row = {bx_sort_record_text(rows->order, record), record->len};
        status = put_row(runs, &run, row);
        if (status != BX_OK)
            return status;
    }
    status = end_run(runs, &run);
    if (status == BX_OK)
        runs->runs[runs->count++] = run;
    return status;
}

static bx_status merge_run(sort_runs *runs, const sort_run *first, size_t count, sort_run *run)
{
    sort_merge merge;
    bx_status status = begin_run(runs, first->level + 1, run);
    if (status == BX_OK)
        status = bx_sort_merge_open(&merge, runs, first, count);
    bx_slice row;
    while (status == BX_OK && (status = bx_sort_merge_next(&merge, &row)) == BX_OK)
        status = put_row(runs, run, row);
    return status == BX_EOF ? end_run(runs, run) : status;
}

bx_status bx_sort_runs_reduce(sort_runs *runs)
{
    sort_run *list = runs->runs;
    unsigned level = list[runs->count - 1].level;
    size_t first = runs->count - 1;
    while (first && list[first - 1].level == level)
        --first;
    uint64_t start = list[first].start;
    /* Results replace the list from first on, never ahead of what they read. */
    size_t kept = first;
    for (size_t next = first; next < runs->count;) {
        size_t n = mergeable(runs, list + next, runs->count - next);
        sort_run run;
        bx_status status = merge_run(runs, list + next, n, &run);
        if (status != BX_OK)
            return status;
        list[kept++] = run;
        next += n;
    }
    runs->count = kept;
    runs->sizes[level % 2] = start;
    return BX_OK;
}

int bx_sort_runs_fit(const sort_runs *runs)
{
    return mergeable(runs, runs->runs, runs->count) == runs->count;
}

bx_status bx_sort_runs_close(sort_runs *runs)
{
    bx_status status = BX_OK;
    int saved = errno;
    for (size_t i = 0; i < 2; ++i) {
        if (runs->files[i] < 0)
            continue;
        if (bx_temp_close(runs->files[i]) != BX_OK && status == BX_OK) {
            status = BX_TEMP;
            saved = errno;
        }
        runs->files[i] = -1;
    }
    errno = saved;
    return status;
}
