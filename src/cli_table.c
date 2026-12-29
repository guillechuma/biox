#include "cli_table.h"
#include "selector.h"

#include <errno.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

static bx_status parse_columns(const char *list, cli_columns *columns)
{
    bx_slices *parts = &columns->parts;
    bx_slice arg = {(const uint8_t *)list, strlen(list)};
    bx_status status = bx_split(arg, ',', SIZE_MAX, parts);
    if (status != BX_OK)
        return status;
    if (parts->len > SIZE_MAX / sizeof *columns->indices)
        return BX_OVERFLOW;
    columns->indices = malloc(parts->len * sizeof *columns->indices);
    if (!columns->indices)
        return BX_NOMEM;
    for (size_t i = 0; i < parts->len; ++i) {
        bx_slice part = parts->data[i];
        if (!part.len || part.data[0] == '-')
            return BX_INVALID;
        uint64_t n;
        if (!selector_is_position(part)) {
            columns->indices[i] = SIZE_MAX;
            columns->named = 1;
        } else if (bx_parse_u64(part, &n) != BX_OK || !n || n > SIZE_MAX) {
            return BX_INVALID;
        } else {
            columns->indices[i] = (size_t)n - 1;
        }
    }
    return BX_OK;
}

bx_status cli_columns_parse(const char *list, cli_columns *columns)
{
    *columns = (cli_columns){0};
    bx_status status = parse_columns(list, columns);
    if (status != BX_OK)
        cli_columns_free(columns);
    return status;
}

void cli_columns_free(cli_columns *columns)
{
    bx_slices_free(&columns->parts);
    free(columns->indices);
    *columns = (cli_columns){0};
}

bx_status cli_table_scan(bx_lines *lines, bx_selection *selection, const char *name,
                         cli_columns *columns, cli_table_info *info)
{
    int header = selection->header || (columns && columns->named);
    bx_table table = bx_table_init(lines, selection->delimiter, header);
    bx_status status = BX_OK;
    while (status == BX_OK && (status = bx_table_next(&table)) == BX_OK) {
        if (name) {
            info->unknown = (bx_slice){(const uint8_t *)name, strlen(name)};
            status = bx_table_column(&table, info->unknown, &selection->column);
            selection->header = 0;
            break;
        }
        if (columns && table.line == 1) {
            for (size_t i = 0; i < columns->parts.len; ++i) {
                size_t *index = &columns->indices[i];
                if (*index == SIZE_MAX) {
                    status = bx_table_column(&table, columns->parts.data[i], index);
                    if (status != BX_OK) {
                        info->unknown = columns->parts.data[i];
                        break;
                    }
                } else if (*index >= table.width) {
                    info->column = *index + 1;
                    status = BX_NOT_FOUND;
                    break;
                }
            }
        }
        if (columns && status == BX_OK)
            status = bx_table_write(&table, columns->indices, columns->parts.len, stdout);
    }
    int saved = errno;
    info->line = table.line;
    info->header = table.header;
    info->width = table.width;
    info->actual = table.row.len;
    if (table.error_column)
        info->column = table.error_column;
    bx_table_free(&table);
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
