#ifndef CLI_COMMON_H
#define CLI_COMMON_H

#include "biox.h"

/* Help, diagnostics, input and the end of output, as every command needs them. */

void cli_usage(FILE *out);

/* Print one diagnostic to stderr and return the exit code. */
int cli_fail(int code, const char *message, int json);
int cli_io_error(const char *operation, const char *path, int err, int json);
int cli_same_file_error(const char *source, int json);
int cli_gzip_error(bx_status status, const char *source, int json);

int cli_stdout_is_open(void);
/* Flush and close stdout, and return the exit code. */
int cli_finish(int json);

/* NULL with errno on failure. The caller closes the result unless it is stdin. */
FILE *cli_open_input(const char *path);
int cli_is_stdout(FILE *in);

#endif
