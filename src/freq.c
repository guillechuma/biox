#include "selection.h"

#include <stdlib.h>
#include <string.h>

static int compare_entries(const void *left, const void *right)
{
    const bx_freq_entry *a = left, *b = right;
    if (a->count != b->count)
        return a->count > b->count ? -1 : 1;
    size_t n = a->value.len < b->value.len ? a->value.len : b->value.len;
    int cmp = n ? memcmp(a->value.data, b->value.data, n) : 0;
    if (cmp)
        return cmp;
    return (a->value.len > b->value.len) - (a->value.len < b->value.len);
}

static bx_status rank_entries(bx_freq *freq)
{
    size_t n = freq->counts.len;
    if (!n)
        return BX_OK;
    if (n > SIZE_MAX / sizeof *freq->entries)
        return BX_OVERFLOW;
    freq->entries = malloc(n * sizeof *freq->entries);
    if (!freq->entries)
        return BX_NOMEM;
    size_t cursor = 0;
    for (size_t i = 0; i < n; ++i) {
        bx_freq_entry *entry = &freq->entries[i];
        bx_status status = bx_map_next(&freq->counts, &cursor, &entry->value, &entry->count);
        if (status != BX_OK)
            return status;
    }
    qsort(freq->entries, n, sizeof *freq->entries, compare_entries);
    return BX_OK;
}

bx_status bx_freq_read(bx_lines *lines, bx_freq_options options,
                       bx_freq *result, uint64_t *error_line)
{
    bx_freq freq = {0};
    bx_slice key;
    uint64_t number = 0;
    bx_status status;
    *error_line = 0;
    while ((status = bx_selected_next(lines, options, &number, &key)) == BX_OK) {
        status = bx_map_add(&freq.counts, key, 1);
        if (status != BX_OK)
            break;
        ++freq.total;
    }
    if (status == BX_EOF)
        status = rank_entries(&freq);
    else
        *error_line = bx_selected_error_line(lines, status, number);
    if (status != BX_OK) {
        bx_freq_free(&freq);
        return status;
    }
    bx_freq_free(result);
    *result = freq;
    return BX_OK;
}

void bx_freq_free(bx_freq *result)
{
    free(result->entries);
    bx_map_free(&result->counts);
    *result = (bx_freq){0};
}
