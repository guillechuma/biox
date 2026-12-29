#ifndef CLI_TABLE_H
#define CLI_TABLE_H

#include "biox.h"

typedef struct {
    uint64_t line;
    size_t width, actual, column;
    int header;
    bx_slice unknown;
} cli_table_info;

/* With a name, consume just the header and resolve selection->column.
   With columns, project the table. With neither, validate it. */
bx_status cli_table_scan(bx_lines *lines, bx_selection *selection, const char *name,
                         const char *columns, cli_table_info *info);
void cli_table_report(const cli_table_info *info, int json);
int cli_table_error(const cli_table_info *info, bx_status status, const char *source, int json);

#endif
