#include "biox.h"

bx_table bx_table_init(bx_lines *lines, uint8_t delimiter, int header)
{
    return (bx_table){.lines = lines, .delimiter = delimiter, .header = header};
}

static bx_status index_header(bx_table *table)
{
    bx_status status = bx_map_reserve(&table->names, table->width);
    if (status != BX_OK)
        return status;
    for (size_t i = 0; i < table->width; ++i) {
        bx_slice name = table->row.data[i];
        uint64_t previous;
        if (!name.len || bx_map_get(&table->names, name, &previous) == BX_OK) {
            table->error_column = i + 1;
            return name.len ? BX_DUPLICATE_NAME : BX_EMPTY_NAME;
        }
        status = bx_map_put(&table->names, name, i);
        if (status != BX_OK)
            return status;
    }
    return BX_OK;
}

bx_status bx_table_next(bx_table *table)
{
    if (table->status != BX_OK)
        return table->status;
    table->error_column = 0;
    table->error_name = (bx_slice){0};
    bx_slices_clear(&table->row);
    table->raw = (bx_slice){0};
    table->ending = (bx_slice){0};
    bx_slice raw;
    table->status = bx_lines_next(table->lines, &raw);
    if (table->status == BX_EOF && table->header && !table->line)
        table->status = BX_NO_HEADER;
    if (table->status != BX_OK)
        return table->status;
    if (table->line == UINT64_MAX) {
        table->status = BX_OVERFLOW;
        return table->status;
    }
    ++table->line;
    table->raw = raw;
    bx_slice content = bx_line_content(raw);
    table->ending = (bx_slice){raw.data + content.len, raw.len - content.len};
    table->status = bx_split(content, table->delimiter, SIZE_MAX, &table->row);
    if (table->status != BX_OK)
        return table->status;
    if (table->line == 1) {
        table->width = table->row.len;
        if (table->header)
            table->status = index_header(table);
    } else if (table->row.len != table->width) {
        table->status = BX_WIDTH;
    }
    return table->status;
}

bx_status bx_table_column(const bx_table *table, bx_slice name, size_t *index)
{
    if (!table->header || !table->width || table->names.len != table->width)
        return BX_NO_HEADER;
    uint64_t position;
    bx_status status = bx_map_get(&table->names, name, &position);
    if (status == BX_OK)
        *index = (size_t)position;
    return status;
}

bx_status bx_table_resolve(bx_table *table, bx_column_ref ref, size_t *index)
{
    if (!table->line || table->status != BX_OK || (!ref.name.len && ref.index == SIZE_MAX))
        return BX_INVALID;
    table->error_column = 0;
    table->error_name = (bx_slice){0};
    if (ref.name.len) {
        bx_status status = bx_table_column(table, ref.name, index);
        if (status == BX_NOT_FOUND)
            table->error_name = ref.name;
        return status;
    }
    if (ref.index >= table->width) {
        table->error_column = ref.index + 1;
        return BX_NOT_FOUND;
    }
    *index = ref.index;
    return BX_OK;
}

bx_status bx_table_write(const bx_table *table, const size_t *indices, size_t count, FILE *out)
{
    if (!count || !indices || !out || table->status != BX_OK || !table->line)
        return BX_INVALID;
    for (size_t i = 0; i < count; ++i)
        if (indices[i] >= table->width)
            return BX_NOT_FOUND;
    for (size_t i = 0; i < count; ++i) {
        if (i && putc(table->delimiter, out) == EOF)
            return BX_IO;
        bx_status status = bx_write(out, table->row.data[indices[i]]);
        if (status != BX_OK)
            return status;
    }
    bx_slice last = table->row.data[indices[count - 1]];
    /* A sole empty field at EOF would otherwise disappear entirely. */
    if (!table->ending.len && count == 1 && !last.len)
        return putc('\n', out) == EOF ? BX_IO : BX_OK;
    /* Keep LF from absorbing a data byte or separator into CRLF. */
    if (table->ending.len == 1) {
        int ends_in_cr = last.len ? last.data[last.len - 1] == '\r'
                                  : count > 1 && table->delimiter == '\r';
        if (ends_in_cr && putc('\r', out) == EOF)
            return BX_IO;
    }
    return bx_write(out, table->ending);
}

void bx_table_free(bx_table *table)
{
    bx_map_free(&table->names);
    bx_slices_free(&table->row);
    *table = (bx_table){.status = BX_EOF};
}
