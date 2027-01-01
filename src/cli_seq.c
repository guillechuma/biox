#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L /* fileno */
#endif
#include "cli_seq.h"
#include "cli_common.h"

#include <errno.h>
#include <fenv.h>
#include <inttypes.h>
#include <math.h>
#include <string.h>

typedef struct {
    const char *path;
    bx_alphabet alphabet;
    int gzip, json;
} seq_options;

/* Parse what follows "stats". Returns an exit code, or -1 to go on. */
static int parse_options(int argc, char **argv, seq_options *o)
{
    int options = 1;
    for (int i = 3; i < argc && strcmp(argv[i], "--"); ++i)
        if (!strcmp(argv[i], "--json"))
            o->json = 1;
    for (int i = 3; i < argc; ++i) {
        const char *arg = argv[i];
        if (options && !strcmp(arg, "--")) {
            options = 0;
        } else if (options && !strcmp(arg, "--help")) {
            cli_usage(stdout);
            return cli_finish(0);
        } else if (options && !strcmp(arg, "--json")) {
            continue;
        } else if (options && !strcmp(arg, "--gzip")) {
            o->gzip = 1;
        } else if (options && !strcmp(arg, "--alphabet")) {
            const char *name = ++i < argc ? argv[i] : "";
            if (strcmp(name, "dna") && strcmp(name, "rna"))
                return cli_fail(2, "expected dna or rna after --alphabet", o->json);
            o->alphabet = *name == 'd' ? BX_ALPHABET_DNA : BX_ALPHABET_RNA;
        } else if (options && arg[0] == '-' && arg[1]) {
            return cli_fail(2, "unknown option; see bx --help", o->json);
        } else if (o->path) {
            return cli_fail(2, "expected at most one file", o->json);
        } else {
            o->path = arg;
        }
    }
    return -1;
}

static const char *hint(const bx_fastq *reads)
{
    if (reads->error == BX_SEQ_PLUS || reads->error == BX_SEQ_LENGTH)
        return "; FASTQ with wrapped lines is not supported";
    if (reads->error == BX_SEQ_LETTER && reads->alphabet == BX_ALPHABET_DNA &&
        (reads->byte == 'U' || reads->byte == 'u'))
        return "; use --alphabet rna for RNA";
    return "";
}

static int malformed_error(const bx_fastq *reads, const char *source, int json)
{
    const char *message = bx_seq_error_string(reads->error);
    if (json)
        fprintf(stderr, "{\"schema_version\":1,\"error\":{\"code\":3,\"message\":\"%s%s\","
                "\"record\":%" PRIu64 ",\"line\":%" PRIu64 "}}\n",
                message, hint(reads), reads->number, reads->line);
    else
        fprintf(stderr, "bx: %s: record %" PRIu64 ", line %" PRIu64 ": %s%s\n",
                source, reads->number, reads->line, message, hint(reads));
    return 3;
}

static void print_name(const char *name, int json)
{
    printf(json ? ",\"%s\":" : "%-15s", name);
}

static void print_undefined(int json)
{
    fputs(json ? "null" : "NA\n", stdout);
}

static void print_count(const char *name, uint64_t value, int defined, int json)
{
    print_name(name, json);
    if (defined)
        printf(json ? "%" PRIu64 : "%" PRIu64 "\n", value);
    else
        print_undefined(json);
}

static void print_number(const char *name, double value, int defined, int json)
{
    print_name(name, json);
    if (defined)
        printf(json ? "%.17g" : "%.15g\n", value);
    else
        print_undefined(json);
}

static void fastq_report(const bx_seq_summary *s, int json)
{
    int any = s->records != 0, scored = s->scored != 0;
    if (json)
        fputs("{\"schema_version\":1", stdout);
    print_count("records", s->records, 1, json);
    print_count("letters", s->letters, 1, json);
    print_count("shortest", s->shortest, any, json);
    print_count("longest", s->longest, any, json);
    print_number("mean_length", s->mean_length, any, json);
    print_count("n50", s->n50, any, json);
    print_number("gc", s->gc, s->letters > s->other_letters, json);
    print_count("other_letters", s->other_letters, 1, json);
    print_count("lowest_score", (uint64_t)s->lowest_score, scored, json);
    print_count("highest_score", (uint64_t)s->highest_score, scored, json);
    print_number("q20", s->q20, scored, json);
    print_number("q30", s->q30, scored, json);
    print_number("mean_error", s->mean_error, scored, json);
    print_name("mean_quality", json);
    if (scored) {
        /* The last digits of log10 differ between systems, so print only two
           decimals. An error of 1 gives -0. */
        double quality = -10 * log10(s->mean_error);
        printf(json ? "%.2f" : "%.2f\n", quality > 0 ? quality : 0);
    } else {
        print_undefined(json);
    }
    if (json)
        puts("}");
}

static bx_status count_reads(bx_fastq *reads, bx_seq_stats *stats)
{
    bx_status status;
    while ((status = bx_fastq_next(reads)) == BX_OK)
        if ((status = bx_seq_stats_add(stats, &reads->record)) != BX_OK)
            return status;
    return status == BX_EOF ? BX_OK : status;
}

static int fastq_stats(const seq_options *o)
{
    /* The summary needs this. Say so before reading what may be a long input. */
    if (fegetround() != FE_TONEAREST)
        return cli_fail(1, bx_status_string(BX_FENV), o->json);
    FILE *in = cli_open_input(o->path);
    if (!in)
        return cli_io_error("open input", o->path, errno, o->json);
    const char *source = in == stdin ? "stdin" : o->path;
    if (cli_is_stdout(in)) {
        if (in != stdin)
            fclose(in);
        return cli_same_file_error(source, o->json);
    }

    uint8_t scratch[65536], compressed[65536];
    /* Nothing has read from the stream, so its descriptor is at the start. */
    bx_gzip_source decoder = bx_gzip_source_init(fileno(in), compressed, sizeof compressed);
    bx_reader reader = o->gzip ? bx_gzip_reader(&decoder, scratch, sizeof scratch)
                               : bx_reader_init(in, scratch, sizeof scratch);
    bx_lines lines = bx_lines_init(&reader, SIZE_MAX);
    bx_fastq reads = bx_fastq_init(&lines, o->alphabet);
    bx_seq_stats stats = {0};
    bx_seq_summary summary;
    errno = 0;
    bx_status status = count_reads(&reads, &stats);
    int saved = errno;
    if (status == BX_OK)
        status = bx_seq_stats_summary(&stats, &summary);
    /* Before the reader and its diagnostics are freed. */
    int malformed = status == BX_MALFORMED ? malformed_error(&reads, source, o->json) : 0;
    bx_seq_stats_free(&stats);
    bx_fastq_free(&reads);
    bx_lines_free(&lines);
    bx_gzip_source_free(&decoder);
    if (in != stdin && fclose(in) && status == BX_OK)
        return cli_io_error("close input", source, errno, o->json);

    if (malformed)
        return malformed;
    if (status == BX_TRUNCATED || status == BX_CORRUPT)
        return cli_gzip_error(status, source, o->json);
    if (status == BX_IO)
        return cli_io_error("read input", source, saved, o->json);
    if (o->gzip && status == BX_INVALID)
        return cli_fail(1, "zlib does not match the version bx was built with", o->json);
    if (status != BX_OK)
        return cli_fail(1, bx_status_string(status), o->json);
    fastq_report(&summary, o->json);
    return cli_finish(o->json);
}

int cli_fastq(int argc, char **argv)
{
    if (argc > 2 && !strcmp(argv[2], "--help")) {
        cli_usage(stdout);
        return cli_finish(0);
    }
    if (argc < 3 || strcmp(argv[2], "stats"))
        return cli_fail(2, "expected bx fastq stats; see bx --help", 0);
    seq_options options = {.alphabet = BX_ALPHABET_DNA};
    int code = parse_options(argc, argv, &options);
    return code < 0 ? fastq_stats(&options) : code;
}
