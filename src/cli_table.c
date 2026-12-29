#include "cli_table.h"
#include "selector.h"

#include <errno.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

/* SIZE_MAX denotes a name until we have the first row. */
static bx_status parse_columns(const char *list, bx_slices *parts, size_t **indices, int *header)
{
    bx_slice arg = {(const uint8_t *)list, strlen(list)};
    bx_status status = bx_split(arg, ',', SIZE_MAX, parts);
    if (status != BX_OK)
        return status;
    if (parts->len > SIZE_MAX / sizeof **indices)
        return BX_OVERFLOW;
    *indices = malloc(parts->len * sizeof **indices);
    if (!*indices)
        return BX_NOMEM;
    for (size_t i = 0; i < parts->len; ++i) {
        bx_slice part = parts->data[i];
        if (!part.len || part.data[0] == '-')
            return BX_INVALID;
        uint64_t n;
        if (!selector_is_position(part)) {
            (*indices)[i] = SIZE_MAX;
            *header = 1;
        } else if (bx_parse_u64(part, &n) != BX_OK || !n || n > SIZE_MAX) {
            return BX_INVALID;
        } else {
            (*indices)[i] = (size_t)n - 1;
        }
    }
    return BX_OK;
}

bx_status cli_table_scan(bx_lines *lines, bx_selection *selection, const char *name,
                         const char *columns, cli_table_info *info)
{
    bx_slices parts = {0};
    size_t *indices = NULL;
    bx_table table = bx_table_init(lines, selection->delimiter, selection->header);
    bx_status status = BX_OK;
    if (columns)
        status = parse_columns(columns, &parts, &indices, &table.header);
    while (status == BX_OK && (status = bx_table_next(&table)) == BX_OK) {
        if (name) {
            info->unknown = (bx_slice){(const uint8_t *)name, strlen(name)};
            status = bx_table_column(&table, info->unknown, &selection->column);
            selection->header = 0;
            break;
        }
        if (table.line == 1) {
            for (size_t i = 0; i < parts.len; ++i) {
                if (indices[i] == SIZE_MAX) {
                    status = bx_table_column(&table, parts.data[i], &indices[i]);
                    if (status != BX_OK) {
                        info->unknown = parts.data[i];
                        break;
                    }
                } else if (indices[i] >= table.width) {
                    info->column = indices[i] + 1;
                    status = BX_NOT_FOUND;
                    break;
                }
            }
        }
        if (columns && status == BX_OK)
            status = bx_table_write(&table, indices, parts.len, stdout);
    }
    int saved = errno;
    info->line = table.line;
    info->header = table.header;
    info->width = table.width;
    info->actual = table.row.len;
    if (table.error_column)
        info->column = table.error_column;
    bx_table_free(&table);
    bx_slices_free(&parts);
    free(indices);
    errno = saved;
    return status == BX_EOF ? BX_OK : status;
}

void cli_table_report(const cli_table_info *info, int json)
{
    uint64_t rows = info->line - (info->header ? 1u : 0u);
    if (json)
        printf("{\"schema_version\":1,\"valid\":true,\"rows\":%" PRIu64
               ",\"columns\":%zu,\"header\":%s}\n", rows, info->width,
               info->header ? "true" : "false");
    else
        printf("Valid table: %" PRIu64 " rows, %zu columns\n", rows, info->width);
}

int cli_table_error(const cli_table_info *info, bx_status status, const char *source, int json)
{
    const char *message = bx_status_string(status);
    if (status == BX_NOT_FOUND)
        message = info->unknown.len ? "unknown column name" : "missing column";
    uint64_t line = info->line ? info->line : 1;
    if (json) {
        fprintf(stderr, "{\"schema_version\":1,\"error\":{\"code\":3,\"message\":\"%s\","
                "\"line\":%" PRIu64, message, line);
        if (info->column)
            fprintf(stderr, ",\"column\":%zu", info->column);
        if (status == BX_WIDTH)
            fprintf(stderr, ",\"expected\":%zu,\"actual\":%zu", info->width, info->actual);
        fputs("}}\n", stderr);
    } else {
        fprintf(stderr, "bx: %s: line %" PRIu64 ": %s", source, line, message);
        if (info->column)
            fprintf(stderr, " at column %zu", info->column);
        if (info->unknown.len)
            fprintf(stderr, ": %.*s", (int)info->unknown.len, (const char *)info->unknown.data);
        if (status == BX_WIDTH)
            fprintf(stderr, " (expected %zu fields, found %zu)", info->width, info->actual);
        fputc('\n', stderr);
    }
    return 3;
}
