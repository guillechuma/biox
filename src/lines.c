#include "selection.h"

bx_lines bx_lines_init(bx_reader *reader, size_t max_bytes)
{
    return (bx_lines){.reader = reader, .max_bytes = max_bytes};
}

void bx_lines_free(bx_lines *it)
{
    bx_buf_free(&it->spill);
    *it = (bx_lines){.status = BX_EOF};
}

bx_status bx_lines_next(bx_lines *it, bx_slice *line)
{
    *line = (bx_slice){0};
    if (it->status != BX_OK)
        return it->status;

    bx_buf_clear(&it->spill);
    for (;;) {
        if (!it->pending.len) {
            it->status = bx_reader_next(it->reader, &it->pending);
            if (it->status == BX_EOF && it->spill.len) {
                *line = bx_buf_view(&it->spill);
                return BX_OK;
            }
            if (it->status != BX_OK)
                return it->status;
        }

        bx_slice part = it->pending;
        size_t lf = bx_slice_find(part, '\n');
        int complete = lf < part.len;
        if (complete)
            part.len = lf + 1;
        if (part.len > it->max_bytes - it->spill.len) {
            it->status = BX_LIMIT;
            return it->status;
        }
        it->pending.data += part.len;
        it->pending.len -= part.len;

        if (complete && !it->spill.len) {
            *line = part;
            return BX_OK;
        }
        it->status = bx_buf_append(&it->spill, part);
        if (it->status != BX_OK)
            return it->status;
        if (complete) {
            *line = bx_buf_view(&it->spill);
            return BX_OK;
        }
    }
}

bx_status bx_selected_next(bx_lines *lines, bx_selection selection,
                           uint64_t *number, bx_slice *value)
{
    bx_slice raw;
    do {
        bx_status status = bx_lines_next(lines, &raw);
        if (status == BX_EOF)
            return status;
        if (*number == UINT64_MAX)
            return BX_OVERFLOW;
        ++*number;
        if (status != BX_OK)
            return status;
    } while (selection.header && *number == 1);

    bx_slice content = bx_line_content(raw);
    if (selection.column != SIZE_MAX)
        return bx_field(content, selection.delimiter, selection.column, value);
    *value = content;
    return BX_OK;
}

uint64_t bx_selected_error_line(const bx_lines *lines, bx_status status, uint64_t number)
{
    /* The iterator is already at BX_EOF while an unterminated last line is
       used. Only its own cap leaves input pending, not a reader's BX_LIMIT. */
    int read = lines->status == BX_OK || lines->status == BX_EOF;
    int too_long = lines->status == BX_LIMIT && lines->pending.len;
    return status != BX_NOMEM && (read || too_long) ? number : 0;
}

bx_slice bx_line_content(bx_slice line)
{
    if (line.len && line.data[line.len - 1] == '\n') {
        --line.len;
        if (line.len && line.data[line.len - 1] == '\r')
            --line.len;
    }
    return line;
}
