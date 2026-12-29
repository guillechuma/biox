#include "decimal.h"

#include <errno.h>

/* The map owns each key once. Store indices rather than pointers so growth
   of either the key buffer or the accumulator array cannot break a lookup. */
static bx_status find_group(bx_groups *groups, size_t *capacity, bx_slice key,
                            bx_moments **out)
{
    uint64_t index;
    bx_status status = bx_map_get(&groups->index, key, &index);
    if (status == BX_OK) {
        *out = &groups->entries[index].moments;
        return BX_OK;
    }
    if (status != BX_NOT_FOUND)
        return status;

    size_t n = groups->index.len;
    if (n == *capacity) {
        if (n > SIZE_MAX / sizeof *groups->entries / 2)
            return BX_OVERFLOW;
        size_t next = n ? n * 2 : 8;
        void *data = realloc(groups->entries, next * sizeof *groups->entries);
        if (!data)
            return BX_NOMEM;
        groups->entries = data;
        *capacity = next;
    }
    status = bx_map_put(&groups->index, key, n);
    if (status != BX_OK)
        return status;
    groups->entries[n] = (bx_group){0};
    *out = &groups->entries[n].moments;
    return BX_OK;
}

bx_status bx_groups_read(bx_table *table, bx_column_ref group, bx_column_ref value,
                         bx_slice missing_token, bx_groups *result)
{
    if (table->line || table->status != BX_OK || (!missing_token.data && missing_token.len))
        return BX_INVALID;
    if (!table->header && (group.name.len || value.name.len))
        return BX_NO_HEADER;
    if (fegetround() != FE_TONEAREST)
        return BX_FENV;
    locale_t locale = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
    if (!locale)
        return BX_NOMEM;

    bx_groups groups = {0};
    size_t capacity = 0, key_index = 0, value_index = 0;
    bx_status status;
    while ((status = bx_table_next(table)) == BX_OK) {
        if (table->line == 1) {
            status = bx_table_resolve(table, group, &key_index);
            if (status == BX_OK)
                status = bx_table_resolve(table, value, &value_index);
            if (status != BX_OK)
                break;
            if (table->header)
                continue;
        }
        bx_moments *acc;
        status = find_group(&groups, &capacity, table->row.data[key_index], &acc);
        if (status != BX_OK)
            break;
        status = bx_add_numeric_field(acc, table->row.data[value_index], missing_token, locale);
        if (status != BX_OK) {
            table->error_column = value_index + 1;
            break;
        }
        ++groups.rows;
    }
    int saved = errno;
    freelocale(locale);
    if (status != BX_EOF) {
        bx_groups_free(&groups);
        errno = saved;
        return status;
    }

    /* No further map mutations: borrowed key views are now stable. */
    size_t cursor = 0;
    bx_slice key;
    uint64_t index;
    while (bx_map_next(&groups.index, &cursor, &key, &index) == BX_OK)
        groups.entries[index].key = key;
    bx_groups_free(result);
    *result = groups;
    return BX_OK;
}

void bx_groups_free(bx_groups *groups)
{
    bx_map_free(&groups->index);
    free(groups->entries);
    *groups = (bx_groups){0};
}
