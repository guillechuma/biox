#include "sort.h"

#include <string.h>

size_t bx_sort_record_size(const sort_order *order, size_t len)
{
    size_t size = sizeof(sort_record) + order->count * sizeof(sort_value) + len + 1;
    return (size + 7) & ~(size_t)7;
}

uint8_t *bx_sort_record_text(const sort_order *order, const sort_record *record)
{
    return (uint8_t *)(uintptr_t)(record->values + order->count);
}

int bx_sort_rows_fit(const sort_rows *rows, size_t len)
{
    size_t count = rows->count + 1;
    size_t index = (count + count / 2) * sizeof(sort_entry); /* and scratch */
    size_t left = (size_t)(rows->end - rows->next);
    size_t size = bx_sort_record_size(rows->order, len);
    return size <= left && index <= left - size;
}

bx_status bx_sort_rows_add(sort_rows *rows, bx_table *table)
{
    const sort_order *order = rows->order;
    sort_record *record = (sort_record *)(void *)rows->next;
    uint8_t *text = bx_sort_record_text(order, record);
    record->len = table->raw.len;
    memcpy(text, table->raw.data, table->raw.len);
    for (size_t i = 0; i < order->count; ++i) {
        bx_slice field = table->row.data[order->columns[i]];
        size_t offset = (size_t)(field.data - table->raw.data);
        bx_status status = bx_sort_value(order, i, text, offset, field.len, &record->values[i]);
        if (status != BX_OK) {
            table->error_column = order->columns[i] + 1;
            return status;
        }
    }
    rows->next += bx_sort_record_size(order, record->len);
    ++rows->count;
    return BX_OK;
}

static int after(const sort_order *order, sort_entry a, sort_entry b)
{
    if (a.prefix != b.prefix)
        return a.prefix > b.prefix;
    return bx_sort_compare(order, a.record->values, bx_sort_record_text(order, a.record),
                           b.record->values, bx_sort_record_text(order, b.record)) > 0;
}

/* Merge sort. An entry moves only past entries it must follow, which keeps
   equal rows in order. scratch holds n / 2 entries. */
static void merge_sort(const sort_order *order, sort_entry *v, size_t n, sort_entry *scratch)
{
    if (n <= 12) {
        for (size_t i = 1; i < n; ++i) {
            sort_entry x = v[i];
            size_t j = i;
            for (; j && after(order, v[j - 1], x); --j)
                v[j] = v[j - 1];
            v[j] = x;
        }
        return;
    }
    size_t half = n / 2;
    merge_sort(order, v, half, scratch);
    merge_sort(order, v + half, n - half, scratch);
    if (!after(order, v[half - 1], v[half]))
        return;
    memcpy(scratch, v, half * sizeof *v);
    size_t left = 0, right = half, out = 0;
    while (left < half && right < n)
        v[out++] = after(order, scratch[left], v[right]) ? v[right++] : scratch[left++];
    memcpy(v + out, scratch + left, (half - left) * sizeof *v);
}

sort_entry *bx_sort_rows_sort(const sort_rows *rows)
{
    const sort_order *order = rows->order;
    sort_entry *entries = (sort_entry *)(void *)rows->next;
    uint8_t *next = rows->start;
    for (size_t i = 0; i < rows->count; ++i) {
        sort_record *record = (sort_record *)(void *)next;
        const uint8_t *text = bx_sort_record_text(order, record);
        entries[i] = (sort_entry){bx_sort_prefix(order, record->values, text), record};
        next += bx_sort_record_size(order, record->len);
    }
    merge_sort(order, entries, rows->count, entries + rows->count);
    return entries;
}
