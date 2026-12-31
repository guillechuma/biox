#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L /* fileno */
#endif
#include "biox.h"
#include "cli_report.h"
#include "cli_table.h"
#include "selector.h"

#include <errno.h>
#include <fenv.h>
#include <inttypes.h>
#include <string.h>

static void usage(FILE *out)
{
    fputs("bx " BX_VERSION " - biox streaming utilities\n"
          "  bx inspect [--json] [--] [FILE]   Count bytes, lines and LF bytes\n"
          "  bx head [-n N] [--] [FILE]        Copy first N lines (default 10)\n"
          "  bx freq [OPTIONS] [--] [FILE]     Count lines or one field\n"
          "  bx stats [OPTIONS] [--] [FILE]    Summarize numeric lines or a field\n"
          "      --group-by N|NAME             Summarize -c separately per key\n"
          "      --sample                      Divide variance by n-1 (stats only)\n"
          "      --missing TOKEN               Stats/schema/filter marker (default NA)\n"
          "      -c, --column N|NAME           1-based position or name with --header\n"
          "  bx filter [OPTIONS] [--] [FILE]   Keep matching rows\n"
          "      --where EXPR                  Required, e.g. 'age >= 30'\n"
          "      Operators: == != < <= > >=    Quote text; use == null for missing\n"
          "  bx select [OPTIONS] [--] [FILE]   Project columns in the listed order\n"
          "      -c, --columns LIST            Required, comma-separated positions/names\n"
          "  bx schema [OPTIONS] [--] [FILE]   Infer types and count missing fields\n"
          "  bx validate [OPTIONS] [--] [FILE] Check row widths and optional header\n"
          "  Table options:\n"
          "      -d, --delimiter BYTE          Default tab; no CSV quoting\n"
          "      --header                      First line is a header (implied by named select)\n"
          "      --json                        Reports only, not select/filter\n"
          "  Any command above:\n"
          "      --gzip                        Decompress gzip or BGZF input; never detected\n"
          "  bx commands --json                List supported operations\n"
          "  bx --version\n"
          "Omit FILE or use - for stdin. Lines end at LF or EOF.\n"
          "Without --gzip, compressed files are read as they are: results describe\n"
          "the compressed bytes.\n", out);
}

static int fail(int code, const char *message, int json)
{
    if (json)
        fprintf(stderr, "{\"schema_version\":1,\"error\":{\"code\":%d,"
                        "\"message\":\"%s\"}}\n", code, message);
    else
        fprintf(stderr, "bx: %s\n", message);
    return code;
}

/* Only fixed operation names enter JSON: paths need not be UTF-8. */
static int io_error(const char *operation, const char *path, int err, int json)
{
    if (json)
        fprintf(stderr, "{\"schema_version\":1,\"error\":{\"code\":4,"
                        "\"message\":\"cannot %s\",\"errno\":%d}}\n", operation, err);
    else
        fprintf(stderr, "bx: cannot %s (%s): %s\n", operation, path,
                err ? strerror(err) : "I/O error");
    return 4;
}

/* Compressed input that ended early or is damaged. The decoder knows no line. */
static int gzip_error(bx_status status, const char *source, int json)
{
    if (json)
        return fail(3, bx_status_string(status), json);
    fprintf(stderr, "bx: %s: %s\n", source, bx_status_string(status));
    return 3;
}

static void report(const bx_stats *stats, int json)
{
    if (json)
        printf("{\"schema_version\":1,\"bytes\":%" PRIu64 ",\"lines\":%" PRIu64
               ",\"newlines\":%" PRIu64 "}\n",
               stats->bytes, bx_stats_lines(stats), stats->newlines);
    else
        printf("Bytes     %" PRIu64 "\nLines     %" PRIu64 "\nNewlines  %" PRIu64 "\n",
               stats->bytes, bx_stats_lines(stats), stats->newlines);
}

static int finish(int json)
{
    if (fflush(stdout) || ferror(stdout))
        return io_error("write stdout", "stdout", errno, json);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 1 || (argc == 2 && !strcmp(argv[1], "--help"))) {
        usage(stdout);
        return finish(0);
    }
    if (argc == 2 && !strcmp(argv[1], "--version")) {
        puts("bx " BX_VERSION);
        return finish(0);
    }
    if (argc == 3 && !strcmp(argv[1], "commands") && !strcmp(argv[2], "--json")) {
        puts("{\"schema_version\":1,\"commands\":["
             "{\"name\":\"inspect\",\"options\":[\"--json\",\"--gzip\"],\"output\":[\"text\",\"json\"]},"
             "{\"name\":\"freq\",\"options\":[\"-c\",\"--column\",\"-d\",\"--delimiter\","
             "\"--header\",\"--json\",\"--gzip\"],\"output\":[\"text\",\"json\"]},"
             "{\"name\":\"stats\",\"options\":[\"-c\",\"--column\",\"-d\",\"--delimiter\","
             "\"--header\",\"--group-by\",\"--missing\",\"--sample\",\"--json\",\"--gzip\"],"
             "\"output\":[\"text\",\"json\"]},"
             "{\"name\":\"filter\",\"options\":[\"--where\",\"-d\",\"--delimiter\","
             "\"--header\",\"--missing\",\"--gzip\"],\"output\":[\"bytes\"]},"
             "{\"name\":\"select\",\"options\":[\"-c\",\"--columns\",\"-d\",\"--delimiter\","
             "\"--header\",\"--gzip\"],\"output\":[\"bytes\"]},"
             "{\"name\":\"schema\",\"options\":[\"-d\",\"--delimiter\",\"--header\","
             "\"--missing\",\"--json\",\"--gzip\"],\"output\":[\"text\",\"json\"]},"
             "{\"name\":\"validate\",\"options\":[\"-d\",\"--delimiter\",\"--header\","
             "\"--json\",\"--gzip\"],\"output\":[\"text\",\"json\"]},"
             "{\"name\":\"head\",\"options\":[\"-n\",\"--gzip\"],\"output\":[\"bytes\"]}]}");
        return finish(1);
    }

    int inspect = !strcmp(argv[1], "inspect");
    int freq = !strcmp(argv[1], "freq");
    int head = !strcmp(argv[1], "head");
    int numeric = !strcmp(argv[1], "stats");
    int project = !strcmp(argv[1], "select");
    int validate = !strcmp(argv[1], "validate");
    int infer = !strcmp(argv[1], "schema");
    int filter = !strcmp(argv[1], "filter");
    int table = freq || numeric || project || validate || infer || filter;
    int reports = inspect || freq || numeric || validate || infer;
    bx_predicate predicate = {0};
    int have_where = 0;
    const char *name = NULL, *columns = NULL;
    cli_columns projection = {0};
    if (!inspect && !table && !head)
        return fail(2, "unknown command; see bx --help", 0);

    const char *path = NULL;
    int options = 1, json = 0, gzip = 0;
    int sample = 0, grouped = 0;
    bx_column_ref group = {0};
    bx_slice missing = {(const uint8_t *)"NA", 2};
    bx_selection selection = {.column = SIZE_MAX, .delimiter = '\t'};
    uint64_t lines = 10;
    if (reports) {
        for (int i = 2; i < argc && strcmp(argv[i], "--"); ++i)
            if (!strcmp(argv[i], "--json"))
                json = 1;
    }
    for (int i = 2; i < argc; ++i) {
        const char *arg = argv[i];
        if (options && !strcmp(arg, "--")) {
            options = 0;
        } else if (options && !strcmp(arg, "--help")) {
            usage(stdout);
            return finish(0);
        } else if (options && reports && !strcmp(arg, "--json")) {
            continue;
        } else if (options && !strcmp(arg, "--gzip")) {
            gzip = 1;
        } else if (options && numeric && !strcmp(arg, "--sample")) {
            sample = 1;
        } else if (options && filter && !strcmp(arg, "--where")) {
            if (++i == argc || have_where)
                return fail(2, "expected exactly one --where expression", 0);
            bx_slice expression = {(const uint8_t *)argv[i], strlen(argv[i])};
            bx_status parsed = bx_predicate_parse(expression, &predicate);
            if (parsed == BX_NOMEM || parsed == BX_FENV)
                return fail(1, bx_status_string(parsed), 0);
            if (parsed == BX_RANGE || parsed == BX_OVERFLOW)
                return fail(2, "numeric literal outside supported range", 0);
            if (parsed != BX_OK)
                return fail(2, "expected COLUMN OP LITERAL after --where; quote text literals", 0);
            have_where = 1;
        } else if (options && (numeric || infer || filter) && !strcmp(arg, "--missing")) {
            if (++i == argc || !strncmp(argv[i], "--", 2))
                return fail(2, "expected a missing-value marker after --missing", json);
            missing = (bx_slice){(const uint8_t *)argv[i], strlen(argv[i])};
        } else if (options && table && !strcmp(arg, "--header")) {
            selection.header = 1;
        } else if (options && project && (!strcmp(arg, "-c") || !strcmp(arg, "--columns"))) {
            if (++i == argc || !argv[i][0] || argv[i][0] == '-' || columns)
                return fail(2, "expected one nonempty --columns list", json);
            columns = argv[i];
        } else if (options && ((numeric && !strcmp(arg, "--group-by")) ||
                              ((freq || numeric) && (!strcmp(arg, "-c") || !strcmp(arg, "--column"))))) {
            int key = !strcmp(arg, "--group-by");
            if (key && grouped)
                return fail(2, "expected only one --group-by column", json);
            if (++i == argc || !argv[i][0] || argv[i][0] == '-')
                return fail(2, "expected a column number or name", json);
            bx_slice token = {(const uint8_t *)argv[i], strlen(argv[i])};
            int position = selector_is_position(token);
            uint64_t column = 0;
            if (position && (bx_parse_u64(token, &column) != BX_OK || !column || column > SIZE_MAX))
                return fail(2, "column must be a positive integer in range", json);
            if (key) {
                grouped = 1;
                if (position)
                    group.index = (size_t)column - 1;
                else
                    group.name = token;
            } else {
                name = position ? NULL : argv[i];
                selection.column = name ? SIZE_MAX : (size_t)column - 1;
            }
        } else if (options && table && (!strcmp(arg, "-d") || !strcmp(arg, "--delimiter"))) {
            if (++i == argc)
                return fail(2, "missing delimiter", json);
            if (!strcmp(argv[i], "\\t"))
                selection.delimiter = '\t';
            else if (strlen(argv[i]) == 1 && argv[i][0] != '\n')
                selection.delimiter = (uint8_t)argv[i][0];
            else
                return fail(2, "delimiter must be one byte other than LF", json);
        } else if (options && head && !strcmp(arg, "-n")) {
            if (++i == argc)
                return fail(2, "missing line count after -n", 0);
            bx_slice count = {(const uint8_t *)argv[i], strlen(argv[i])};
            bx_status parsed = bx_parse_u64(count, &lines);
            if (parsed == BX_OVERFLOW)
                return fail(2, "line count exceeds 18446744073709551615", 0);
            if (parsed != BX_OK)
                return fail(2, "expected decimal digits after -n", 0);
        } else if (options && arg[0] == '-' && arg[1]) {
            return fail(2, "unknown option; see bx --help", json);
        } else if (path) {
            return fail(2, "expected at most one file", json);
        } else {
            path = arg;
        }
    }

    if (filter && !have_where)
        return fail(2, "filter requires --where EXPR", 0);
    if (grouped && !name && selection.column == SIZE_MAX)
        return fail(2, "--group-by requires a measurement column (-c)", json);
    if ((name || predicate.name.len || group.name.len) && !selection.header)
        return fail(2, "named columns require --header", json);
    if (project && !columns)
        return fail(2, "select requires --columns LIST", 0);
    if (project) {
        bx_status parsed = cli_columns_parse(columns, &projection);
        if (parsed == BX_INVALID)
            return fail(2, "expected nonempty names or positive positions in --columns", 0);
        if (parsed != BX_OK)
            return fail(1, bx_status_string(parsed), 0);
    }

    /* Named stats resolve the header before entering bx_numeric_read. */
    if (numeric && !grouped && name && fegetround() != FE_TONEAREST)
        return fail(1, bx_status_string(BX_FENV), json);

    FILE *in = !path || !strcmp(path, "-") ? stdin : fopen(path, "rb");
    if (!in) {
        int open_errno = errno;
        cli_columns_free(&projection);
        return io_error("open input", path, open_errno, json);
    }
    const char *source = in == stdin ? "stdin" : path;
    uint8_t scratch[65536], compressed[65536];
    /* Nothing has read from the stream, so its descriptor is at the start. */
    bx_gzip_source decoder = bx_gzip_source_init(fileno(in), compressed, sizeof compressed);
    bx_reader reader = gzip ? bx_gzip_reader(&decoder, scratch, sizeof scratch)
                            : bx_reader_init(in, scratch, sizeof scratch);
    errno = 0;
    bx_stats stats;
    bx_freq counts = {0};
    bx_schema schema = {0};
    uint64_t error_line = 0;
    bx_status status, input_status; /* the second excludes errors in rows */
    int saved;
    bx_moments moments = {0};
    bx_groups groups = {0};
    cli_table_info info = {0};
    int scan_failed = 0;
    if (table) {
        bx_lines rows = bx_lines_init(&reader, SIZE_MAX);
        status = BX_OK;
        if (infer || filter || grouped) {
            bx_table input = bx_table_init(&rows, selection.delimiter, selection.header);
            if (grouped) {
                bx_column_ref value = {.index = selection.column};
                if (name)
                    value.name = (bx_slice){(const uint8_t *)name, strlen(name)};
                status = bx_groups_read(&input, group, value, missing, &groups);
                error_line = input.line;
            } else if (filter)
                status = bx_filter(&input, &predicate, missing, stdout);
            else
                status = bx_schema_read(&input, missing, &schema);
            int read_errno = errno;
            info.line = input.line;
            info.width = input.width;
            info.actual = input.row.len;
            info.column = input.error_column;
            info.unknown = input.error_name;
            bx_table_free(&input);
            errno = read_errno;
            scan_failed = status != BX_OK;
        } else if (name || project || validate) {
            status = cli_table_scan(&rows, &selection, name,
                                    project ? &projection : NULL, &info);
            scan_failed = status != BX_OK;
        }
        if (!scan_failed && numeric && !grouped)
            status = bx_numeric_read(&rows, selection, missing, &moments, &error_line);
        if (!scan_failed && freq)
            status = bx_freq_read(&rows, selection, &counts, &error_line);
        if (!grouped && name && error_line && error_line < UINT64_MAX)
            ++error_line;
        saved = errno;
        input_status = rows.status;
        bx_lines_free(&rows);
        cli_columns_free(&projection);
    } else {
        status = inspect ? bx_inspect(&reader, &stats) :
                 gzip ? bx_reader_head(&reader, stdout, lines) : bx_head(in, stdout, lines);
        saved = errno;
        input_status = status;
    }
    bx_gzip_source_free(&decoder);
    if (in != stdin && fclose(in) && status == BX_OK) {
        saved = errno;
        bx_freq_free(&counts);
        bx_schema_free(&schema);
        bx_groups_free(&groups);
        return io_error("close input", source, saved, json);
    }
    if (input_status == BX_TRUNCATED || input_status == BX_CORRUPT)
        return gzip_error(input_status, source, json);
    /* Before the row diagnostics: filter reports any BX_INVALID as a bad number. */
    if (gzip && input_status == BX_INVALID)
        return fail(1, "zlib does not match the version bx was built with", json);
    if (filter && (status == BX_INVALID || status == BX_OVERFLOW || status == BX_RANGE)) {
        const char *reason = status == BX_INVALID ?
            (predicate.rhs.type == BX_TYPE_BOOL ? "expected true or false" : "invalid number") :
            bx_status_string(status);
        fprintf(stderr, "bx: %s: line %" PRIu64 ", column %zu: %s\n",
                source, info.line, info.column, reason);
        return 3;
    }
    if (scan_failed && (status == BX_NO_HEADER || status == BX_EMPTY_NAME ||
                        status == BX_DUPLICATE_NAME || status == BX_WIDTH || status == BX_NOT_FOUND))
        return cli_table_error(&info, status, source, json);
    if (numeric && error_line && (status == BX_INVALID || status == BX_RANGE ||
                                  status == BX_OVERFLOW)) {
        const char *message = status == BX_INVALID ? "invalid decimal number" :
                              bx_status_string(status);
        size_t column = grouped ? info.column :
                        selection.column == SIZE_MAX ? 1 : selection.column + 1;
        if (json)
            fprintf(stderr, "{\"schema_version\":1,\"error\":{\"code\":3,"
                    "\"message\":\"%s\",\"line\":%" PRIu64 ",\"column\":%zu}}\n",
                    message, error_line, column);
        else
            fprintf(stderr, "bx: %s: line %" PRIu64 ", column %zu: %s\n",
                    source, error_line, column, message);
        return 3;
    }
    if (status == BX_NOT_FOUND && table) {
        size_t column = selection.column + 1;
        if (json)
            fprintf(stderr, "{\"schema_version\":1,\"error\":{\"code\":3,"
                    "\"message\":\"missing column\",\"line\":%" PRIu64
                    ",\"column\":%zu}}\n", error_line, column);
        else
            fprintf(stderr, "bx: %s: line %" PRIu64 ": missing column %zu\n",
                    source, error_line, column);
        return 3;
    }
    if (status == BX_IO) {
        if (ferror(stdout))
            return io_error("write stdout", "stdout", saved, json);
        return io_error("read input", source, saved, json);
    }
    if (status != BX_OK)
        return fail(1, bx_status_string(status), json);
    if (infer) {
        cli_schema_report(&schema, json);
        bx_schema_free(&schema);
    }
    if (validate)
        cli_table_report(&info, json);
    if (inspect)
        report(&stats, json);
    if (grouped) {
        status = cli_groups_report(&groups, group.name, sample, json);
        bx_groups_free(&groups);
        if (status == BX_FENV)
            return fail(1, bx_status_string(status), json);
        if (status != BX_OK)
            return fail(3, "group variance outside floating-point range", json);
    } else if (numeric) {
        bx_summary summary;
        status = bx_moments_summary(&moments, sample, &summary);
        if (status == BX_FENV)
            return fail(1, bx_status_string(status), json);
        if (status != BX_OK)
            return fail(3, "variance outside floating-point range", json);
        cli_numeric_report(&summary, sample, json);
    }
    if (freq) {
        cli_freq_report(&counts, json);
        bx_freq_free(&counts);
    }
    return finish(json);
}
