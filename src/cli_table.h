#ifndef CLI_TABLE_H
#define CLI_TABLE_H

#include "biox.h"

typedef struct {
    uint64_t line;
    size_t width, actual, column;
    int header;
    bx_slice unknown;
} cli_table_info;

/* A parsed --columns list. Names borrow the argument. A name's index is
   SIZE_MAX until cli_table_scan resolves it against the header. */
typedef struct {
    bx_slices parts;
    size_t *indices;
    int named;
} cli_columns;

/* Check the complete list without any input. BX_INVALID means a usage error.
   Release a successful result with cli_columns_free; a failure owns nothing. */
bx_status cli_columns_parse(const char *list, cli_columns *columns);
void cli_columns_free(cli_columns *columns);

/* With a name, consume just the header and resolve selection->column.
   With columns, project the table. With neither, validate it. */
bx_status cli_table_scan(bx_lines *lines, bx_selection *selection, const char *name,
                         cli_columns *columns, cli_table_info *info);
void cli_table_report(const cli_table_info *info, int json);
int cli_table_error(const cli_table_info *info, bx_status status, const char *source, int json);

#endif
