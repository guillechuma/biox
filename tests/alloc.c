/* Fail every allocation of each scan, standalone decimal conversion, CLI
   column list, FASTQ reader, sequence statistics, gzip source and bx --gzip
   command in turn (G08), every read of the last two and every write of a
   sequence. Also fail the close of stdout that ends every bx command.
   The Makefile compiles their sources for this test with the allocator, locale,
   read(2), fwrite, close(2) and inflateInit2_ calls renamed to the wrappers below. zlib
   allocates through the library, so its allocations fail too. Those inside libc
   are not counted. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "../src/cli_table.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <locale.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <zlib.h>
#ifdef __APPLE__
#include <xlocale.h>
#endif

static size_t calls, fail_at, live; /* fail_at zero never fails */
static size_t zeroed;               /* bytes requested from calloc */
static size_t largest;              /* request to malloc */

static int refuse(void)
{
    if (++calls != fail_at)
        return 0;
    errno = ENOMEM;
    return 1;
}

void *test_malloc(size_t size);
void *test_calloc(size_t count, size_t size);
void *test_realloc(void *old, size_t size);
void test_free(void *p);
locale_t test_newlocale(int mask, const char *name, locale_t base);
void test_freelocale(locale_t locale);
ssize_t test_read(int fd, void *data, size_t size);

void *test_malloc(size_t size)
{
    if (size > largest)
        largest = size;
    void *p = refuse() ? NULL : malloc(size);
    live += p != NULL;
    return p;
}

void *test_calloc(size_t count, size_t size)
{
    void *p = refuse() ? NULL : calloc(count, size);
    zeroed += count * size;
    live += p != NULL;
    return p;
}

void *test_realloc(void *old, size_t size)
{
    int fresh = !old;
    void *p = refuse() ? NULL : realloc(old, size);
    live += fresh && p;
    return p;
}

void test_free(void *p)
{
    live -= p != NULL;
    free(p);
}

locale_t test_newlocale(int mask, const char *name, locale_t base)
{
    assert(!base); /* otherwise ownership of base would need tracking */
    locale_t locale = refuse() ? (locale_t)0 : newlocale(mask, name, base);
    live += locale != (locale_t)0;
    return locale;
}

void test_freelocale(locale_t locale)
{
    --live;
    freelocale(locale);
}

/* Reads [bad_read, bad_read + bad_reads) fail with read_error. */
static size_t reads, bad_read, bad_reads;
static int read_error;

ssize_t test_read(int fd, void *data, size_t size)
{
    size_t n = ++reads;
    if (bad_read && n >= bad_read && n - bad_read < bad_reads) {
        errno = read_error;
        return -1;
    }
    return read(fd, data, size);
}

static size_t writes, bad_write; /* bad_write zero never fails */
size_t test_fwrite(const void *data, size_t size, size_t count, FILE *out);

size_t test_fwrite(const void *data, size_t size, size_t count, FILE *out)
{
    if (++writes == bad_write) {
        errno = ENOSPC;
        return 0;
    }
    return fwrite(data, size, count, out);
}

/* As a file system that reports a failed write only on the last close of the
   file. Closing a duplicate of stdout reports nothing. */
static int bad_close, stdout_closes;
int test_close(int fd);

int test_close(int fd)
{
    assert(!close(fd));
    if (fd != STDOUT_FILENO)
        return 0;
    ++stdout_closes;
    errno = bad_close;
    return bad_close ? -1 : 0;
}

/* Stands in for a zlib whose major version differs from the header's. */
static int other_zlib;
int test_inflateInit2_(z_streamp z, int bits, const char *version, int size);

int test_inflateInit2_(z_streamp z, int bits, const char *version, int size)
{
    return inflateInit2_(z, bits, other_zlib ? "0" : version, size);
}

/* A flat copy of everything a result promises, not of its pointers. */
typedef struct {
    uint8_t data[1 << 15];
    size_t len;
} snapshot;

static void add(snapshot *s, const void *data, size_t len)
{
    assert(len <= sizeof s->data - s->len);
    if (len)
        memcpy(s->data + s->len, data, len);
    s->len += len;
}

static void add_slice(snapshot *s, bx_slice slice)
{
    add(s, &slice.len, sizeof slice.len);
    add(s, slice.data, slice.len);
}

static int same(const snapshot *a, const snapshot *b)
{
    return a->len == b->len && !memcmp(a->data, b->data, a->len);
}

/* Each operation uses one member. Filter has no retained result, so keep the
   output of its last successful scan instead. */
typedef struct {
    bx_groups groups;
    bx_freq freq;
    bx_schema schema;
    bx_moments moments;
    snapshot filtered;
} results;

static void describe(const results *r, snapshot *s)
{
    uint64_t found;
    s->len = 0;
    add(s, &r->groups.rows, sizeof r->groups.rows);
    for (size_t i = 0; i < r->groups.index.len; ++i) {
        const bx_group *group = &r->groups.entries[i];
        assert(bx_map_get(&r->groups.index, group->key, &found) == BX_OK && found == i);
        add_slice(s, group->key);
        add(s, &group->moments, sizeof group->moments);
    }
    add(s, &r->freq.total, sizeof r->freq.total);
    for (size_t i = 0; i < r->freq.counts.len; ++i) {
        const bx_freq_entry *entry = &r->freq.entries[i];
        assert(bx_map_get(&r->freq.counts, entry->value, &found) == BX_OK);
        assert(found == entry->count);
        add_slice(s, entry->value);
        add(s, &entry->count, sizeof entry->count);
    }
    add(s, &r->schema.rows, sizeof r->schema.rows);
    for (size_t i = 0; i < r->schema.width; ++i) {
        const bx_column *column = &r->schema.columns[i];
        add_slice(s, column->name);
        add(s, &column->type, sizeof column->type);
        add(s, &column->missing, sizeof column->missing);
    }
    add(s, &r->moments, sizeof r->moments);
    add(s, r->filtered.data, r->filtered.len);
}

static const bx_selection value_column = {.column = 1, .delimiter = '\t', .header = 1};

static bx_status groups(bx_table *table, results *r)
{
    bx_column_ref key = {.index = 0}, value = {.index = 1};
    return bx_groups_read(table, key, value, (bx_slice){0}, &r->groups);
}

static bx_status frequency(bx_table *table, results *r)
{
    uint64_t line = 99;
    bx_status status = bx_freq_read(table->lines, value_column, &r->freq, &line);
    assert(!line); /* an allocation failure is not the fault of a line */
    return status;
}

static bx_status schema(bx_table *table, results *r)
{
    return bx_schema_read(table, (bx_slice){0}, &r->schema);
}

static bx_status numeric(bx_table *table, results *r)
{
    uint64_t line = 99;
    bx_status status = bx_numeric_read(table->lines, value_column, (bx_slice){0}, &r->moments, &line);
    assert(!line); /* an allocation failure is not the fault of a line */
    return status;
}

static bx_status filter(bx_table *table, results *r)
{
    bx_predicate p = {.column = 1, .op = BX_GE, .rhs = {.type = BX_TYPE_I64, .as.i64 = 1}};
    FILE *out = tmpfile();
    assert(out);
    bx_status status = bx_filter(table, &p, (bx_slice){0}, out);
    if (status == BX_OK) { /* partial output is allowed on failure */
        rewind(out);
        r->filtered.len = fread(r->filtered.data, 1, sizeof r->filtered.data, out);
        assert(feof(out) && !ferror(out));
    }
    assert(!fclose(out));
    return status;
}

typedef bx_status operation(bx_table *table, results *r);

/* Free the iterators too: only r may keep allocations. */
static bx_status scan(operation *run, FILE *in, results *r)
{
    uint8_t scratch[5];
    rewind(in);
    bx_reader reader = bx_reader_init(in, scratch, sizeof scratch);
    bx_lines lines = bx_lines_init(&reader, 512);
    bx_table table = bx_table_init(&lines, '\t', 1);
    calls = 0;
    bx_status status = run(&table, r);
    bx_table_free(&table);
    bx_lines_free(&lines);
    return status;
}

static void release(results *r)
{
    bx_groups_free(&r->groups);
    bx_freq_free(&r->freq);
    bx_schema_free(&r->schema);
    assert(!live);
}

static void inject(const char *name, operation *run, FILE *old, FILE *new)
{
    static snapshot before, expected, actual;
    results r = {0};
    assert(scan(run, new, &r) == BX_OK);
    describe(&r, &expected);
    size_t points = calls;
    assert(points);
    release(&r);

    for (size_t n = 1; n <= points; ++n) {
        r = (results){0};
        assert(scan(run, old, &r) == BX_OK);
        describe(&r, &before);
        assert(!same(&before, &expected));
        size_t retained = live;

        fail_at = n;
        bx_status status = scan(run, new, &r);
        fail_at = 0;
        assert(status == BX_NOMEM && calls == n);
        assert(live == retained);
        describe(&r, &actual);
        assert(same(&actual, &before));

        assert(scan(run, new, &r) == BX_OK && calls == points);
        describe(&r, &actual);
        assert(same(&actual, &expected));
        release(&r);
    }
    printf("%s: %zu allocation failures\n", name, points);
}

static void inject_decimal(void)
{
    char text[140];
    int len = snprintf(text, sizeof text, "%0130d.5", 7);
    assert(len == 132); /* long enough for a heap copy */
    bx_slice token = {(const uint8_t *)text, (size_t)len};
    double value = 0;
    calls = 0;
    assert(bx_parse_f64(token, &value) == BX_OK && value == 7.5 && !live);
    size_t points = calls;
    assert(points == 2); /* the locale and the copy */
    for (size_t n = 1; n <= points; ++n) {
        value = 42;
        calls = 0;
        fail_at = n;
        bx_status status = bx_parse_f64(token, &value);
        fail_at = 0;
        assert(status == BX_NOMEM && calls == n);
        assert(value == 42 && !live);
        assert(bx_parse_f64(token, &value) == BX_OK && value == 7.5 && !live);
    }
    printf("decimal: %zu allocation failures\n", points);
}

static void check_columns(const cli_columns *columns)
{
    assert(columns->parts.len == 40 && columns->named);
    for (size_t i = 0; i < 40; ++i)
        assert(columns->indices[i] == (i % 2 ? SIZE_MAX : 0));
}

static void inject_columns(void)
{
    char list[81] = "", rejected[84];
    for (size_t i = 0; i < 20; ++i)
        strcat(list, i ? ",1,a" : "1,a");
    snprintf(rejected, sizeof rejected, "%s,-b", list);
    cli_columns columns;
    calls = 0;
    assert(cli_columns_parse(list, &columns) == BX_OK);
    size_t points = calls;
    assert(points > 2); /* the split grows, then the indices */
    check_columns(&columns);
    cli_columns_free(&columns);
    assert(!live);
    for (size_t n = 1; n <= points; ++n) {
        calls = 0;
        fail_at = n;
        bx_status status = cli_columns_parse(list, &columns);
        fail_at = 0;
        assert(status == BX_NOMEM && calls == n);
        /* A failure owns nothing, so there is nothing for the caller to free. */
        assert(!columns.parts.data && !columns.indices && !live);
        assert(cli_columns_parse(list, &columns) == BX_OK);
        check_columns(&columns);
        cli_columns_free(&columns);
        assert(!live);
    }
    assert(cli_columns_parse(rejected, &columns) == BX_INVALID && !live);
    printf("columns: %zu allocation failures\n", points);
}

/* All counts, in an order that does not depend on capacities. */
static void describe_stats(const bx_seq_stats *stats, snapshot *s)
{
    uint64_t letters = 0, records = 0, count;
    s->len = 0;
    add(s, &stats->records, sizeof stats->records);
    add(s, &stats->letters, sizeof stats->letters);
    add(s, &stats->gc, sizeof stats->gc);
    add(s, &stats->other, sizeof stats->other);
    add(s, stats->scores, sizeof stats->scores);
    add(s, &stats->open, sizeof stats->open);
    for (uint64_t length = 0; length < 100; ++length) {
        bx_slice key = {(const uint8_t *)&length, sizeof length};
        if (bx_map_get(&stats->lengths, key, &count) != BX_OK)
            count = 0;
        add(s, &count, sizeof count);
        records += count;
        letters += count * length;
    }
    assert(records == stats->records && letters == stats->letters);
}

enum { ADD, PIECE, END, MERGE };

/* A failed call changes no count, and the same call then works. */
static void count_step(int step, bx_seq_stats *stats, const bx_seq *record, const bx_seq_stats *from)
{
    static snapshot before, after;
    describe_stats(stats, &before);
    for (int tries = 0;; ++tries) {
        size_t start = calls;
        bx_status status = step == ADD ? bx_seq_stats_add(stats, record) :
                           step == PIECE ? bx_seq_stats_piece(stats, record->sequence) :
                           step == END ? bx_seq_stats_end(stats) : bx_seq_stats_merge(stats, from);
        int failed = fail_at > start && fail_at <= calls;
        assert(status == (failed ? BX_NOMEM : BX_OK) && tries <= failed + 1);
        if (!failed)
            return;
        describe_stats(stats, &after);
        assert(same(&before, &after));
    }
}

/* Read all, count records whole or in pieces, merge and summarize. Returns
   BX_NOMEM only if the reader failed: its failures are terminal. */
static bx_status count_sequences(FILE *in, bx_seq_summary *out)
{
    uint8_t scratch[16];
    rewind(in);
    bx_reader reader = bx_reader_init(in, scratch, sizeof scratch);
    bx_lines lines = bx_lines_init(&reader, SIZE_MAX);
    bx_fastq fastq = bx_fastq_init(&lines, BX_ALPHABET_DNA);
    bx_seq_stats scored = {0}, pieces = {0}, total = {0};
    calls = 0;
    bx_status status;
    while ((status = bx_fastq_next(&fastq)) == BX_OK) {
        count_step(ADD, &scored, &fastq.record, NULL);
        /* Twice the length of every other read, so that merging adds entries. */
        for (uint64_t i = 0; i <= fastq.number % 2; ++i)
            count_step(PIECE, &pieces, &fastq.record, NULL);
        count_step(END, &pieces, NULL, NULL);
    }
    if (status == BX_NOMEM) {
        size_t before = calls;
        assert(bx_fastq_next(&fastq) == BX_NOMEM && calls == before);
        assert(!fastq.record.name.len && !fastq.record.sequence.len && !fastq.record.has_quality);
        assert(fastq.error == BX_SEQ_NONE && scored.records == pieces.records);
        assert(scored.records + 1 >= fastq.number);
    } else {
        assert(status == BX_EOF);
        status = BX_OK;
        count_step(MERGE, &scored, NULL, &pieces);
        /* An empty total needs room for entries and for keys: two allocations. */
        size_t before = calls;
        count_step(MERGE, &total, NULL, &scored);
        assert(fail_at || calls == before + 2);
        bx_seq_summary s = {.records = 42};
        size_t start = calls;
        bx_status first = bx_seq_stats_summary(&total, &s);
        int failed = fail_at > start && fail_at <= calls;
        assert(first == (failed ? BX_NOMEM : BX_OK) && (s.records == 42) == failed);
        if (failed)
            assert(bx_seq_stats_summary(&total, &s) == BX_OK);
        *out = s;
    }
    bx_seq_stats_free(&scored);
    bx_seq_stats_free(&pieces);
    bx_seq_stats_free(&total);
    bx_fastq_free(&fastq);
    bx_lines_free(&lines);
    assert(!live);
    return status;
}

static void inject_sequences(void)
{
    /* Enough distinct lengths to grow every table several times. */
    enum { READS = 40 };
    FILE *in = tmpfile();
    assert(in);
    for (int i = 0; i < READS; ++i) {
        assert(fprintf(in, "@read%d some text\n", i) > 0);
        for (int part = 0; part < 2; ++part) {
            for (int k = 0; k < i; ++k)
                assert(putc(part ? '!' + k : "ACGTN"[k % 5], in) != EOF);
            assert(fputs(part ? "\n" : "\n+\n", in) != EOF);
        }
    }
    bx_seq_summary expected = {0}, actual;
    assert(count_sequences(in, &expected) == BX_OK);
    assert(expected.records == 2 * READS && expected.longest == 2 * (READS - 2));
    size_t points = calls, terminal = 0;
    assert(points > 10);
    for (size_t n = 1; n <= points; ++n) {
        fail_at = n;
        bx_status status = count_sequences(in, &actual);
        fail_at = 0;
        assert(status == BX_NOMEM || (status == BX_OK && actual.records == expected.records &&
                                      actual.letters == expected.letters && actual.n50 == expected.n50 &&
                                      actual.scored == expected.scored &&
                                      actual.mean_error == expected.mean_error));
        terminal += status == BX_NOMEM;
    }
    assert(terminal && terminal < points); /* both the reader and the counts allocate */
    assert(!fclose(in));
    printf("sequences: %zu allocation failures\n", points);
}

/* Fail every write in turn. Nothing follows the first failure. */
static void inject_writes(void)
{
    static const uint8_t letters[] = "ACGTN", scores[] = "!~I@+";
    bx_seq record = {.name = {letters, 2}, .description = {letters, 3}, .sequence = {letters, 5},
                     .quality = {scores, 5}, .has_quality = 1};
    size_t failures = 0;
    for (size_t width = 0; width < 3; ++width) {
        FILE *out = tmpfile();
        char whole[64], part[64];
        writes = 0;
        assert(out && bx_seq_write(&record, width, out) == BX_OK);
        size_t points = writes, len = (size_t)ftell(out);
        assert(points > 5 && len < sizeof whole);
        rewind(out);
        assert(fread(whole, 1, len, out) == len && !fclose(out));
        for (size_t n = 1; n <= points; ++n) {
            out = tmpfile();
            assert(out);
            writes = 0;
            bad_write = n;
            assert(bx_seq_write(&record, width, out) == BX_IO && errno == ENOSPC && writes == n);
            bad_write = 0;
            size_t written = (size_t)ftell(out);
            assert(written < len);
            rewind(out);
            assert(fread(part, 1, written, out) == written && !memcmp(part, whole, written));
            assert(!fclose(out));
        }
        failures += points;
        record.quality = (bx_slice){0}; /* then FASTA, with and without short lines */
        record.has_quality = 0;
    }
    assert(!live);
    printf("sequences: %zu write failures\n", failures);
}

/* The same line, long enough for matches, repeated in one member or many. */
static FILE *compressed_lines(size_t lines, size_t members)
{
    FILE *f = tmpfile();
    assert(f);
    static const char line[] = "sample\tgroup\t0123456789\n";
    uint8_t out[4096];
    for (size_t m = 0; m < members; ++m) {
        z_stream z = {0};
        assert(deflateInit2(&z, 6, Z_DEFLATED, MAX_WBITS + 16, 8, Z_DEFAULT_STRATEGY) == Z_OK);
        for (size_t i = 0; i <= lines; ++i) {
            z.next_in = (Bytef *)(uintptr_t)line;
            z.avail_in = i < lines ? sizeof line - 1 : 0;
            do {
                z.next_out = out;
                z.avail_out = sizeof out;
                assert(deflate(&z, i < lines ? Z_NO_FLUSH : Z_FINISH) != Z_STREAM_ERROR);
                assert(bx_write(f, (bx_slice){out, sizeof out - z.avail_out}) == BX_OK);
            } while (!z.avail_out);
        }
        assert(deflateEnd(&z) == Z_OK);
    }
    assert(!fflush(f));
    return f;
}

static size_t zlib_calls, zlib_bytes; /* set by inflate_directly */

static voidpf count_alloc(voidpf opaque, uInt items, uInt size)
{
    (void)opaque;
    ++zlib_calls;
    zlib_bytes += (size_t)items * size;
    return calloc(items, size);
}

static void count_free(voidpf opaque, voidpf address)
{
    (void)opaque;
    free(address);
}

/* Count what zlib itself allocates for the first member, whose header must have
   no optional fields. Classic zlib allocates twice and zlib-ng once. The
   library's own count would hide an allocation that bypasses its hook. Use raw
   data as the library does: in gzip mode zlib may not need its window. */
static void inflate_directly(FILE *in)
{
    uint8_t buffer[100], out[4096];
    z_stream z = {.zalloc = count_alloc, .zfree = count_free};
    int status = Z_OK;
    assert(!fseeko(in, 10, SEEK_SET));
    zlib_calls = zlib_bytes = 0;
    assert(inflateInit2(&z, -MAX_WBITS) == Z_OK);
    while (status != Z_STREAM_END) {
        if (!z.avail_in) {
            z.next_in = buffer;
            z.avail_in = (uInt)fread(buffer, 1, sizeof buffer, in);
        }
        z.next_out = out;
        z.avail_out = sizeof out;
        status = inflate(&z, Z_NO_FLUSH);
        assert(status == Z_OK || status == Z_STREAM_END);
    }
    assert(inflateEnd(&z) == Z_OK && zlib_calls);
}

/* A failure must repeat without another read or allocation. */
static bx_status scan_gzip(FILE *in, bx_stats *stats)
{
    uint8_t buffer[100], scratch[4096];
    int fd = fileno(in);
    assert(lseek(fd, 0, SEEK_SET) == 0);
    calls = zeroed = reads = 0;
    bx_gzip_source source = bx_gzip_source_init(fd, buffer, sizeof buffer);
    bx_reader reader = bx_gzip_reader(&source, scratch, sizeof scratch);
    bx_status status = bx_inspect(&reader, stats);
    if (status != BX_OK) {
        size_t before = calls + reads;
        int saved = errno;
        bx_slice chunk;
        errno = 0;
        assert(bx_reader_next(&reader, &chunk) == status && !chunk.len);
        assert(calls + reads == before && (status != BX_IO || errno == saved));
        errno = saved;
    }
    bx_gzip_source_free(&source);
    assert(!live);
    return status;
}

static void inject_gzip(void)
{
    const size_t lines = 2000;
    FILE *in = compressed_lines(lines, 2);
    bx_stats stats = {0};
    inflate_directly(in);
    assert(scan_gzip(in, &stats) == BX_OK && stats.newlines == 2 * lines);
    const size_t points = calls, total = reads, memory = zeroed;
    assert(points == 1 + zlib_calls && memory > zlib_bytes); /* our state, then zlib's */
    assert(total > 3);
    for (size_t n = 1; n <= points; ++n) {
        stats = (bx_stats){.bytes = 42};
        fail_at = n;
        assert(scan_gzip(in, &stats) == BX_NOMEM && calls == n && stats.bytes == 42);
        fail_at = 0;
        assert(scan_gzip(in, &stats) == BX_OK && stats.newlines == 2 * lines);
    }
    printf("gzip: %zu allocation failures\n", points);

    /* The last read is the one that finds the end of the input. */
    for (size_t n = 1; n <= total; ++n) {
        stats = (bx_stats){.bytes = 42};
        bad_read = n;
        bad_reads = 1;
        read_error = EIO;
        assert(scan_gzip(in, &stats) == BX_IO && errno == EIO);
        assert(reads == n && stats.bytes == 42);
        bad_reads = 2;
        read_error = EINTR;
        assert(scan_gzip(in, &stats) == BX_OK && reads == total + 2);
        assert(stats.newlines == 2 * lines);
    }
    bad_read = 0;
    printf("gzip: %zu read failures\n", total);
    assert(!fclose(in));

    /* Neither a longer input nor more members changes what is allocated. */
    const struct { size_t lines, members; } sizes[] = {{500000, 1}, {200, 3000}};
    for (size_t i = 0; i < 2; ++i) {
        in = compressed_lines(sizes[i].lines, sizes[i].members);
        assert(scan_gzip(in, &stats) == BX_OK);
        assert(stats.newlines == sizes[i].lines * sizes[i].members);
        assert(calls == points && zeroed == memory);
        assert(!fclose(in));
    }
    printf("gzip: %zu bytes at every size\n", memory);
}

/* Terminal, unlike BX_INVALID for bad arguments, and it uses no input. */
static void check_version(void)
{
    static const uint8_t bytes[] = {0x1f, 0x8b};
    uint8_t out[16];
    bx_gzip_decoder decoder = {0};
    bx_slice input = {bytes, sizeof bytes}, chunk;
    calls = 0;
    other_zlib = 1;
    assert(bx_gzip_decode(&decoder, &input, 0, out, sizeof out, &chunk) == BX_INVALID);
    other_zlib = 0;
    size_t points = calls;
    for (int end = 0; end < 2; ++end) {
        chunk = input;
        assert(bx_gzip_decode(&decoder, &input, end, out, sizeof out, &chunk) == BX_INVALID);
        assert(!chunk.data && !chunk.len && calls == points && !live);
        assert(input.data == bytes && input.len == sizeof bytes);
    }
    bx_gzip_decoder_free(&decoder);
    assert(bx_gzip_decode(&decoder, &input, 1, out, sizeof out, &chunk) == BX_TRUNCATED);
    bx_gzip_decoder_free(&decoder);
    assert(!live);
    puts("gzip: zlib version mismatch reported");
}

int bx_cli_main(int argc, char **argv); /* main in src/cli.c */

static const char *const commands[][8] = {
    {"inspect"}, {"head"}, {"freq"}, {"freq", "--header", "-c", "k"},
    {"stats", "--header", "-c", "2"}, {"stats", "--header", "-c", "n"},
    {"stats", "--header", "-c", "n", "--group-by", "k"},
    {"filter", "--header", "--where", "n >= 1"}, {"select", "-c", "n,1"},
    {"sort", "--header", "--number-desc", "n", "--text", "1"},
    {"schema", "--header"}, {"validate", "--header"}
};
/* This one reads another file. */
static const char *const read_commands[][8] = {{"fastq", "stats"}};

enum { TEXT = 4096 }; /* room for --help */

static void capture(FILE *f, char text[TEXT])
{
    rewind(f);
    text[fread(text, 1, TEXT - 1, f)] = '\0';
    assert(feof(f) && !ferror(f) && !fclose(f));
}

/* Run one command in this process, on a gzip file unless path is NULL. Whatever
   its result, it must release all memory and descriptors except standard input
   and, only if nothing failed before, close stdout once. */
static int run_cli(const char *const command[8], const char *path, int from_stdin,
                   char out[TEXT], char err[TEXT])
{
    char *argv[11] = {(char *)(uintptr_t)"bx"};
    int argc = 1;
    while (argc <= 8 && command[argc - 1]) {
        argv[argc] = (char *)(uintptr_t)command[argc - 1];
        ++argc;
    }
    if (path) {
        argv[argc++] = (char *)(uintptr_t)"--gzip";
        argv[argc++] = (char *)(uintptr_t)(from_stdin ? "-" : path);
    }

    FILE *files[] = {path ? fopen(path, "rb") : tmpfile(), tmpfile(), tmpfile()};
    int saved[3];
    fflush(stdout);
    for (int fd = 0; fd < 3; ++fd) {
        assert(files[fd]);
        saved[fd] = dup(fd);
        assert(saved[fd] >= 0 && dup2(fileno(files[fd]), fd) == fd);
    }
    int unused = dup(0);
    assert(!close(unused));
    calls = reads = largest = 0;
    stdout_closes = 0;
    int code = bx_cli_main(argc, argv);
    fflush(stdout);
    int closed = fcntl(1, F_GETFD) == -1;
    if (closed)
        assert(dup2(saved[1], 1) == 1);
    int input = fcntl(0, F_GETFD), next = dup(1);
    for (int fd = 0; fd < 3; ++fd)
        assert(dup2(saved[fd], fd) == fd && !close(saved[fd]));
    assert(!close(next));
    assert(input != -1 && next == unused && !live);
    assert(stdout_closes == closed && (closed ? !code || bad_close : code));
    assert(!fclose(files[0]));
    capture(files[1], out);
    capture(files[2], err);
    return code;
}

/* The output is complete, and only the failed close is reported. EBADF does not
   excuse it: the descriptor was open. */
static void fail_close(const char *const command[8], const char *path, int from_stdin)
{
    static const int errors[] = {EIO, EBADF};
    char out[TEXT], err[TEXT], expected[TEXT], message[512];
    int json = 0;
    for (size_t i = 0; i < 8 && command[i]; ++i)
        json |= !strcmp(command[i], "--json");
    assert(run_cli(command, path, from_stdin, expected, err) == 0 && *expected && !*err);
    for (size_t i = 0; i < sizeof errors / sizeof *errors; ++i) {
        if (json)
            snprintf(message, sizeof message, "{\"schema_version\":1,\"error\":{\"code\":4,"
                     "\"message\":\"cannot write stdout\",\"errno\":%d}}\n", errors[i]);
        else
            snprintf(message, sizeof message, "bx: cannot write stdout (stdout): %s\n",
                     strerror(errors[i]));
        bad_close = errors[i];
        assert(run_cli(command, path, from_stdin, out, err) == 4);
        assert(!strcmp(out, expected) && !strcmp(err, message));
    }
    bad_close = EINTR; /* closed all the same */
    assert(run_cli(command, path, from_stdin, out, err) == 0);
    assert(!strcmp(out, expected) && !*err);
    bad_close = 0;
}

static void inject_close(const char *path)
{
    static const char *const reports[][8] = {
        {"inspect", "--json"}, {"freq", "--json"}, {"stats", "--json", "--header", "-c", "2"},
        {"stats", "--json", "--header", "-c", "n", "--group-by", "k"},
        {"schema", "--json"}, {"validate", "--json"}
    };
    static const char *const fixed[][8] = {
        {NULL}, {"--help"}, {"head", "--help"}, {"sort", "--help"}, {"--version"},
        {"commands", "--json"}
    };
    size_t n = sizeof commands / sizeof *commands, r = sizeof reports / sizeof *reports,
           f = sizeof fixed / sizeof *fixed;
    for (size_t i = 0; i < 2 * n; ++i)
        fail_close(commands[i / 2], path, i % 2);
    for (size_t i = 0; i < 2 * r; ++i)
        fail_close(reports[i / 2], path, i % 2);
    for (size_t i = 0; i < f; ++i)
        fail_close(fixed[i], NULL, 0);
    printf("bx: %zu close failures\n", 2 * (2 * n + 2 * r + f));
}

static void inject_cli(const char *const (*list)[8], size_t count, const char *path, off_t size)
{
    char out[TEXT], err[TEXT], expected[TEXT], message[512];
    size_t failures = 0;
    for (size_t i = 0; i < 2 * count; ++i) {
        const char *const *command = list[i / 2];
        int from_stdin = i % 2;
        const char *source = from_stdin ? "stdin" : path;
        int partial = !strcmp(command[0], "head") || !strcmp(command[0], "filter") ||
                      !strcmp(command[0], "select");
        assert(run_cli(command, path, from_stdin, expected, err) == 0 && *expected && !*err);
        const size_t points = calls, total = reads, decoder = 1 + zlib_calls;
        int sort = !strcmp(command[0], "sort");
        assert(!sort || largest == (size_t)256 << 20); /* the default --memory */
        /* Only these two allocate nothing but the decoder. */
        int bare = !strcmp(command[0], "inspect") || !strcmp(command[0], "head");
        assert((bare ? points == decoder : points > decoder) && total == 2);
        for (size_t n = 1; n <= points; ++n) {
            fail_at = n;
            assert(run_cli(command, path, from_stdin, out, err) == 1 && calls >= n);
            fail_at = 0;
            assert(!strcmp(err, "bx: out of memory\n") && (partial || !*out));
        }
        failures += points;
        snprintf(message, sizeof message, "bx: cannot read input (%s): %s\n", source, strerror(EIO));
        for (size_t n = 1; n <= total; ++n) {
            bad_read = n;
            bad_reads = 1;
            read_error = EIO;
            assert(run_cli(command, path, from_stdin, out, err) == 4);
            assert(!strcmp(err, message) && (partial || !*out));
            read_error = EINTR;
            assert(run_cli(command, path, from_stdin, out, err) == 0);
            assert(!strcmp(out, expected) && !*err);
        }
        bad_read = 0;
        /* Not a bad row, although it is BX_INVALID. */
        other_zlib = 1;
        assert(run_cli(command, path, from_stdin, out, err) == 1 && !*out);
        assert(!strcmp(err, "bx: zlib does not match the version bx was built with\n"));
        other_zlib = 0;

        /* An earlier error is reported alone, without a close. */
        assert(!truncate(path, size - 1));
        bad_close = EIO;
        assert(run_cli(command, path, from_stdin, out, err) == 3 && (partial || !*out));
        assert(!stdout_closes);
        bad_close = 0;
        snprintf(message, sizeof message, "bx: %s: truncated compressed input\n", source);
        assert(!strcmp(err, message));
        assert(!truncate(path, size)); /* restores the last byte, which is zero */
    }
    printf("bx %s%s --gzip: %zu allocation failures\n", list[0][0], count > 1 ? ", ..." : "", failures);
}

static char path[] = "/tmp/biox-alloc-XXXXXX";

/* A failed assertion aborts, which skips the normal cleanup. */
static void remove_file(int signal_number)
{
    (void)signal_number;
    unlink(path);
}

/* Replace the contents of path and return its size. */
static off_t compress_text(const char *text)
{
    gzFile gz = gzopen(path, "wb");
    assert(gz && gzputs(gz, text) > 0 && gzclose(gz) == Z_OK);
    FILE *f = fopen(path, "rb");
    assert(f && !fseeko(f, 0, SEEK_END));
    off_t size = ftello(f);
    assert(size > 0);
    inflate_directly(f);
    assert(!fclose(f));
    return size;
}

static void check_cli(void)
{
    int fd = mkstemp(path);
    assert(fd >= 0 && !close(fd));
    assert(signal(SIGABRT, remove_file) != SIG_ERR);
    off_t size = compress_text("k\tn\na\t1\nb\t2.5\n");
    inject_close(path);
    inject_cli(commands, sizeof commands / sizeof *commands, path, size);
    size = compress_text("@r1 x\nACGTN\n+\nIIII!\n@r2\n\n+\n\n");
    fail_close(read_commands[0], path, 0);
    fail_close((const char *const[8]){"fastq", "stats", "--json"}, path, 1);
    inject_cli(read_commands, 1, path, size);
    assert(!unlink(path));
    assert(signal(SIGABRT, SIG_DFL) != SIG_ERR);
}

int main(void)
{
    FILE *old = tmpfile(), *integers = tmpfile(), *decimals = tmpfile();
    assert(old && integers && decimals);
    assert(fputs("id\tq\nold\t7.5\nkept\t\n", old) >= 0);
    /* The audit's G08 input. Values of 128 bytes or more need a heap copy. */
    assert(fputs("key\tv\n", integers) >= 0 && fputs("key\tv\n", decimals) >= 0);
    for (int i = 0; i < 32; ++i) {
        assert(fprintf(integers, "k%03d\t%0130d\n", i, i) > 0);
        /* Schema and filter convert only decimal syntax. */
        assert(fprintf(decimals, "k%03d\t%0130d.5\n", i, i) > 0);
    }
    inject("groups", groups, old, integers);
    inject("frequency", frequency, old, integers);
    inject("schema", schema, old, decimals);
    inject("numeric", numeric, old, integers);
    inject("filter", filter, old, decimals);
    inject_decimal();
    inject_columns();
    inject_sequences();
    inject_writes();
    inject_gzip();
    check_version();
    check_cli();
    assert(!fclose(old) && !fclose(integers) && !fclose(decimals));
    puts("allocation failure tests passed");
    return 0;
}
