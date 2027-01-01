#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L /* fileno */
#endif
#include "cli_common.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

void cli_usage(FILE *out)
{
    fputs("bx " BX_VERSION " - biox streaming utilities\n"
          "  bx inspect [--json] [--] [FILE]   Count bytes, lines and LF bytes\n"
          "  bx head [-n N] [--] [FILE]        Copy first N lines (default 10)\n"
          "  bx freq [OPTIONS] [--] [FILE]     Count lines or one field\n"
          "  bx stats [OPTIONS] [--] [FILE]    Summarize numeric lines or a field\n"
          "      --group-by N|NAME             Summarize -c separately per key\n"
          "      --sample                      Divide variance by n-1 (stats only)\n"
          "      --missing TOKEN               Stats/schema/filter/sort marker (default NA)\n"
          "      -c, --column N|NAME           1-based position or name with --header\n"
          "  bx filter [OPTIONS] [--] [FILE]   Keep matching rows\n"
          "      --where EXPR                  Required, e.g. 'age >= 30'\n"
          "      Operators: == != < <= > >=    Quote text; use == null for missing\n"
          "  bx select [OPTIONS] [--] [FILE]   Project columns in the listed order\n"
          "      -c, --columns LIST            Required, comma-separated positions/names\n"
          "  bx sort [OPTIONS] [--] [FILE]     Sort rows; later keys break ties\n"
          "      --text N|NAME                 Compare as bytes, ascending\n"
          "      --number N|NAME               Compare as numbers, ascending\n"
          "      --text-desc N|NAME            As --text, descending\n"
          "      --number-desc N|NAME          As --number, descending\n"
          "      At least one key is required. Missing values come last.\n"
          "      --memory SIZE                 Default 256M, at least 1M; bytes, or with K, M, G\n"
          "      --temp-dir DIR                For rows that do not fit; default $TMPDIR or /tmp\n"
          "  bx schema [OPTIONS] [--] [FILE]   Infer types and count missing fields\n"
          "  bx validate [OPTIONS] [--] [FILE] Check row widths and optional header\n"
          "  Table options:\n"
          "      -d, --delimiter BYTE          Default tab; no CSV quoting\n"
          "      --header                      First line is a header (implied by named select)\n"
          "      --json                        Reports only, not select/filter/sort\n"
          "  bx fastq stats [--json] [--] [FILE]\n"
          "                                    Check four-line FASTQ; lengths, GC and quality\n"
          "      --alphabet dna|rna            Letters to accept (default dna)\n"
          "  Any command above:\n"
          "      --gzip                        Decompress gzip or BGZF input; never detected\n"
          "  bx commands --json                List supported operations\n"
          "  bx --version\n"
          "Omit FILE or use - for stdin. Lines end at LF or EOF.\n"
          "Without --gzip, compressed files are read as they are: results describe\n"
          "the compressed bytes.\n", out);
}

int cli_fail(int code, const char *message, int json)
{
    if (json)
        fprintf(stderr, "{\"schema_version\":1,\"error\":{\"code\":%d,"
                        "\"message\":\"%s\"}}\n", code, message);
    else
        fprintf(stderr, "bx: %s\n", message);
    return code;
}

/* Only fixed operation names enter JSON: paths need not be UTF-8. */
int cli_io_error(const char *operation, const char *path, int err, int json)
{
    if (json)
        fprintf(stderr, "{\"schema_version\":1,\"error\":{\"code\":4,"
                        "\"message\":\"cannot %s\",\"errno\":%d}}\n", operation, err);
    else
        fprintf(stderr, "bx: cannot %s (%s): %s\n", operation, path,
                err ? strerror(err) : "I/O error");
    return 4;
}

int cli_same_file_error(const char *source, int json)
{
    if (json)
        return cli_fail(4, "input and output are the same file; write to another file", json);
    fprintf(stderr, "bx: input and output are the same file (%s); write to another file\n", source);
    return 4;
}

/* Compressed input that ended early or is damaged. The decoder knows no line. */
int cli_gzip_error(bx_status status, const char *source, int json)
{
    if (json)
        return cli_fail(3, bx_status_string(status), json);
    fprintf(stderr, "bx: %s: %s\n", source, bx_status_string(status));
    return 3;
}

/* Sets errno if not. */
int cli_stdout_is_open(void)
{
    return fcntl(fileno(stdout), F_GETFD) != -1;
}

/* Some file systems report a failed write only when the file is closed. That
   can take the last reference to it, so closing a duplicate is not enough. If
   another process or stderr (2>&1) still has the file open, bx may miss such an
   error. EINTR releases the descriptor all the same. If stdout is not open
   after a successful flush, nothing was written, so nothing can be lost. */
static int close_stdout(void)
{
    return cli_stdout_is_open() && close(fileno(stdout)) && errno != EINTR ? -1 : 0;
}

/* Every success ends here. Nothing may use stdout afterwards. */
int cli_finish(int json)
{
    if (fflush(stdout) || ferror(stdout) || close_stdout())
        return cli_io_error("write stdout", "stdout", errno, json);
    return 0;
}

/* Open path, or use stdin if it is NULL or "-". Neither this file nor a temporary
   file keeps the place of a closed standard stream, where output or diagnostics
   would overwrite it. Placeholders come after the input: with one on a closed
   stdin, /dev/stdin would be an empty input on Linux instead of an error. */
FILE *cli_open_input(const char *path)
{
    FILE *in = stdin;
    if (path && strcmp(path, "-")) {
        int fd = open(path, O_RDONLY), low = fd;
        if (fd >= 0 && fd <= STDERR_FILENO) {
            fd = fcntl(low, F_DUPFD, STDERR_FILENO + 1);
            int saved = errno;
            close(low);
            errno = saved;
        }
        if (fd < 0)
            return NULL;
        if (!(in = fdopen(fd, "rb"))) {
            int saved = errno;
            close(fd);
            errno = saved;
            return NULL;
        }
    }
    /* Relies on this: only a sort opens files after the input, and it has checked
       that stdout is open. Using a placeholder fails with EBADF, as if still closed.
       open returns fd, the lowest free descriptor. Without /dev/null the input is
       safe all the same. */
    if (cli_stdout_is_open())
        for (int fd = STDIN_FILENO; fd <= STDERR_FILENO; ++fd)
            if (fcntl(fd, F_GETFD) == -1 && open("/dev/null", fd ? O_RDONLY : O_WRONLY) < 0)
                break;
    return in;
}

/* Whether output would go into the input file. Only regular files count: using one
   terminal, pipe or device for both is normal. False if stdout is closed. */
int cli_is_stdout(FILE *in)
{
    struct stat input, output;
    return !fstat(fileno(in), &input) && !fstat(fileno(stdout), &output) &&
           S_ISREG(input.st_mode) && S_ISREG(output.st_mode) &&
           input.st_dev == output.st_dev && input.st_ino == output.st_ino;
}
