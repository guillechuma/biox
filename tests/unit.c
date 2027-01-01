#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L /* threads, pipes and stream locks */
#endif
#include "biox.h"

#include <assert.h>
#include <errno.h>
#include <float.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <string.h>
#include <sys/resource.h>
#include <unistd.h>

static void buffers(void)
{
    bx_buf buf = {0};
    const uint8_t input[] = {'a', 0, 'b'};
    bx_slice src = {input, sizeof input};
    assert(bx_buf_append(&buf, (bx_slice){0}) == BX_OK);
    for (int i = 0; i < 100; ++i)
        assert(bx_buf_append(&buf, src) == BX_OK);
    bx_slice view = bx_buf_view(&buf);
    assert(view.len == 300);
    for (size_t i = 0; i < view.len; i += src.len)
        assert(!memcmp(view.data + i, src.data, src.len));
    assert(bx_buf_append(&buf, (bx_slice){input, SIZE_MAX}) == BX_OVERFLOW);
    assert(buf.len == view.len && buf.data == view.data);
    bx_buf_clear(&buf);
    assert(!buf.len && buf.cap >= 300);
    bx_buf_free(&buf);
    assert(!buf.data && !buf.cap);
    bx_buf_free(&buf);
}

static void arenas(void)
{
    uint8_t memory[64];
    bx_arena arena = bx_arena_init(memory + 1, 63);
    void *p = bx_arena_alloc(&arena, 16, 16);
    assert(p && (uintptr_t)p % 16 == 0);
    size_t used = arena.used;
    assert(!bx_arena_alloc(&arena, SIZE_MAX, 8));
    assert(!bx_arena_alloc(&arena, 1, 3));
    assert(arena.used == used);
    assert(bx_arena_alloc(&arena, arena.cap - used, 1));
    assert(!bx_arena_alloc(&arena, 1, 1));
    bx_arena_reset(&arena);
    assert(bx_arena_alloc(&arena, 16, 16) == p);
}

static void streams(void)
{
    FILE *f = tmpfile();
    assert(f);
    const uint8_t input[] = {'a', '\r', '\n', 0, '\n', 'b'};
    assert(bx_write(f, (bx_slice){input, sizeof input}) == BX_OK);
    uint8_t scratch[8];
    for (size_t n = 1; n <= sizeof scratch; ++n) {
        rewind(f);
        bx_reader reader = bx_reader_init(f, scratch, n);
        bx_stats stats;
        assert(bx_inspect(&reader, &stats) == BX_OK);
        assert(stats.bytes == sizeof input && stats.newlines == 2);
        assert(bx_stats_lines(&stats) == 3);
        bx_slice chunk;
        assert(bx_reader_next(&reader, &chunk) == BX_EOF && !chunk.len);
    }
    bx_stats full = {.bytes = UINT64_MAX};
    assert(bx_stats_update(&full, (bx_slice){input, 1}) == BX_OVERFLOW);
    assert(full.bytes == UINT64_MAX);
    rewind(f);
    FILE *out = tmpfile();
    assert(out && bx_head(f, out, 1) == BX_OK);
    assert(getc(f) == 0 && ftell(out) == 3);
    assert(!fclose(out));
    assert(!fclose(f));
}

/* A source of n-byte chunks that ends with a chosen status. */
typedef struct {
    bx_slice left;
    size_t n;
    bx_status end;
} test_source;

static bx_status test_source_next(void *context, void *scratch, size_t capacity, bx_slice *chunk)
{
    test_source *s = context;
    size_t n = s->left.len < s->n ? s->left.len : s->n;
    assert(n <= capacity && !chunk->len);
    if (!n)
        return s->end;
    memcpy(scratch, s->left.data, n);
    *chunk = (bx_slice){scratch, n};
    s->left.data += n;
    s->left.len -= n;
    return BX_OK;
}

static void reader_sources(void)
{
    static const uint8_t input[] = {'a', '\r', '\n', 0, '\n', '\n', 'b'};
    static const size_t ends[] = {0, 3, 5, 6, 7, 7}; /* after n lines */
    const bx_slice all = {input, sizeof input};
    uint8_t scratch[8], copied[8];
    bx_slice chunk;
    FILE *f = tmpfile();
    assert(f && bx_write(f, all) == BX_OK);
    for (size_t n = 1; n <= sizeof scratch; ++n) {
        for (uint64_t lines = 0; lines < sizeof ends / sizeof *ends; ++lines) {
            for (int hooked = 0; hooked < 2; ++hooked) {
                test_source source = {all, n, BX_CORRUPT};
                bx_reader reader = bx_reader_init(f, scratch, n);
                if (hooked)
                    reader = (bx_reader){.scratch = scratch, .capacity = n,
                                         .source = test_source_next, .context = &source};
                rewind(f);
                FILE *out = tmpfile();
                /* Only a head that needs the end of the input sees its error. */
                bx_status end = hooked && lines > 3 ? BX_CORRUPT : BX_OK;
                assert(out && bx_reader_head(&reader, out, lines) == end);
                if (!lines) /* nothing was read */
                    assert(source.left.len == all.len && ftell(f) == 0);
                rewind(out);
                assert(fread(copied, 1, sizeof copied, out) == ends[lines]);
                assert(!memcmp(copied, input, ends[lines]));
                assert(!fclose(out));
            }
        }
    }
    /* Operations keep their previous result when a source fails. */
    test_source source = {all, 2, BX_TRUNCATED};
    bx_reader reader = {.scratch = scratch, .capacity = 2,
                        .source = test_source_next, .context = &source};
    bx_stats stats = {.bytes = 42};
    assert(bx_inspect(&reader, &stats) == BX_TRUNCATED && stats.bytes == 42);
    reader.scratch = NULL;
    assert(bx_reader_next(&reader, &chunk) == BX_INVALID && !chunk.len);
    reader = bx_reader_init(NULL, scratch, sizeof scratch);
    assert(!reader.source && !reader.context);
    assert(bx_reader_next(&reader, &chunk) == BX_INVALID);
    for (int status = BX_OK; status <= BX_MALFORMED; ++status)
        for (int other = BX_OK; other <= status; ++other)
            assert((status == other) == !strcmp(bx_status_string((bx_status)status),
                                                bx_status_string((bx_status)other)));
    assert(!fclose(f));
}

static void slices(void)
{
    bx_slice empty = {0};
    assert(bx_slice_equal(empty, empty));
    assert(bx_slice_find(empty, 0) == 0);
    const uint8_t input[] = {'1', 0, '9'};
    bx_slice s = {input, sizeof input};
    assert(bx_slice_find(s, 0) == 1 && bx_slice_find(s, 'x') == 3);
    assert(!bx_slice_equal(empty, s));

    uint64_t value = 42;
    assert(bx_parse_u64(empty, &value) == BX_INVALID);
    assert(bx_parse_u64(s, &value) == BX_INVALID);
    const uint8_t big[] = "18446744073709551616";
    assert(bx_parse_u64((bx_slice){big, 20}, &value) == BX_OVERFLOW);
    assert(value == 42);
    const uint8_t max[] = "018446744073709551615";
    assert(bx_parse_u64((bx_slice){max, 21}, &value) == BX_OK);
    assert(value == UINT64_MAX);
    /* Integer status precedence: range is reported before a later bad byte. */
    const uint8_t mixed[] = "18446744073709551616x";
    assert(bx_parse_u64((bx_slice){mixed, 21}, &value) == BX_OVERFLOW);
    assert(bx_parse_u64((bx_slice){mixed + 18, 3}, &value) == BX_INVALID);
    assert(value == UINT64_MAX);
}

static void lines(void)
{
    const uint8_t data[] = "\nA\r\n\0B\nlast\r";
    const size_t raw[] = {1, 3, 3, 5};
    const size_t content[] = {0, 1, 2, 5};
    FILE *f = tmpfile();
    assert(f);
    uint8_t scratch[32];
    assert(bx_write(f, (bx_slice){data, sizeof data - 1}) == BX_OK);
    for (size_t n = 1; n <= sizeof scratch; ++n) {
        for (size_t limit = 0; limit <= 5; ++limit) {
            rewind(f);
            bx_reader reader = bx_reader_init(f, scratch, n);
            bx_lines it = bx_lines_init(&reader, limit);
            size_t pos = 0;
            bx_slice line;
            bx_status end = BX_EOF;
            for (size_t i = 0; i < sizeof raw / sizeof raw[0]; ++i) {
                if (raw[i] > limit) {
                    end = BX_LIMIT;
                    break;
                }
                assert(bx_lines_next(&it, &line) == BX_OK);
                assert(bx_slice_equal(line, (bx_slice){data + pos, raw[i]}));
                assert(bx_slice_equal(bx_line_content(line),
                                      (bx_slice){data + pos, content[i]}));
                if (!i)
                    assert(line.data == scratch);
                pos += raw[i];
            }
            for (int i = 0; i < 2; ++i) {
                assert(bx_lines_next(&it, &line) == end);
                assert(!line.len && !line.data);
            }
            bx_lines_free(&it);
        }
    }
    assert(!fclose(f));
}

static void vectors(void)
{
    bx_slices v = {0};
    uint8_t bytes[100];
    for (size_t i = 0; i < sizeof bytes; ++i) {
        bytes[i] = (uint8_t)i;
        assert(bx_slices_push(&v, (bx_slice){bytes + i, 1}) == BX_OK);
    }
    bx_slice *saved = v.data;
    assert(bx_slices_reserve(&v, SIZE_MAX / sizeof *v.data + 1) == BX_OVERFLOW);
    assert(bx_slices_push(&v, (bx_slice){NULL, 1}) == BX_INVALID);
    assert(v.len == sizeof bytes && v.data == saved);
    for (size_t i = 0; i < v.len; ++i)
        assert(v.data[i].data == bytes + i && v.data[i].len == 1);
    bx_slices_clear(&v);
    assert(!v.len && v.data == saved && v.cap >= sizeof bytes);
    bx_slices_free(&v);
    assert(!v.data && !v.len && !v.cap);
    bx_slices_free(&v);
}

static void fields(void)
{
    bx_slices v = {0};
    const uint8_t row[] = "\tA\0B\t\tC\t\r\n";
    bx_slice s = bx_line_content((bx_slice){row, sizeof row - 1});
    assert(bx_split(s, '\t', 5, &v) == BX_OK);
    assert(v.len == 5 && !v.data[0].len && !v.data[2].len && !v.data[4].len);
    assert(v.data[1].data == row + 1 && v.data[1].len == 3);
    assert(v.data[3].data == row + 6 && v.data[3].len == 1);
    bx_slice *saved = v.data;
    assert(bx_split(s, '\t', 4, &v) == BX_LIMIT);
    assert(!v.len && v.data == saved);
    assert(bx_split(s, 0, SIZE_MAX, &v) == BX_OK);
    assert(v.data == saved && v.len == 2 && v.data[0].len == 2 && v.data[1].len == 5);
    assert(bx_split((bx_slice){0}, ',', 1, &v) == BX_OK);
    assert(v.len == 1 && !v.data[0].len);
    assert(bx_split((bx_slice){0}, ',', 0, &v) == BX_LIMIT && !v.len);
    assert(bx_split((bx_slice){NULL, 1}, ',', 1, &v) == BX_INVALID && !v.len);
    bx_slices_free(&v);
}

static void maps(void)
{
    bx_map map = {0};
    uint64_t value = 42;
    bx_slice empty = {0}, bad = {NULL, 1};
    assert(bx_map_get(&map, empty, &value) == BX_NOT_FOUND && value == 42);
    assert(bx_map_put(&map, bad, 1) == BX_INVALID);
    assert(bx_map_get(&map, bad, &value) == BX_INVALID && value == 42);
    assert(bx_map_add(&map, empty, 0) == BX_OK);
    assert(bx_map_get(&map, empty, &value) == BX_OK && !value);

    uint8_t input[] = {'a', 0, 'b'};
    bx_slice key = {input, sizeof input};
    assert(bx_map_add(&map, key, 1) == BX_OK);
    input[2] = 'c';
    assert(bx_map_get(&map, key, &value) == BX_NOT_FOUND);
    assert(bx_map_put(&map, key, 3) == BX_OK);
    input[2] = 'b';
    assert(bx_map_get(&map, key, &value) == BX_OK && value == 1);
    assert(bx_map_put(&map, key, UINT64_MAX - 1) == BX_OK);
    assert(bx_map_add(&map, key, 1) == BX_OK);
    assert(bx_map_add(&map, key, 1) == BX_OVERFLOW);
    assert(bx_map_reserve(&map, SIZE_MAX) == BX_OVERFLOW);
    assert(bx_map_get(&map, key, &value) == BX_OK && value == UINT64_MAX);
    assert(map.len == 3 && map.keys.len == 6);

    bx_map_clear(&map);
    assert(!map.len && !map.keys.len && map.cap && map.keys.cap);
    assert(bx_map_get(&map, key, &value) == BX_NOT_FOUND);
    assert(bx_map_reserve(&map, 100) == BX_OK);
    size_t reserved = map.cap;
    enum { N = 4096 };
    for (size_t i = 0; i < N; ++i) {
        uint8_t data[] = {(uint8_t)(i >> 8), (uint8_t)i};
        assert(bx_map_add(&map, (bx_slice){data, 2}, i) == BX_OK);
        if (i < 100)
            assert(map.cap == reserved);
    }
    assert(map.len == N);
    uint8_t seen[N] = {0};
    size_t cursor = 0, count = 0;
    bx_status status;
    while ((status = bx_map_next(&map, &cursor, &key, &value)) == BX_OK) {
        assert(key.len == 2 && value < N && !seen[value]);
        assert(key.data[0] == value >> 8 && key.data[1] == (uint8_t)value);
        seen[value] = 1;
        uint64_t stored;
        assert(bx_map_get(&map, key, &stored) == BX_OK && stored == value);
        ++count;
    }
    assert(status == BX_EOF && count == N);
    assert(bx_map_next(&map, &cursor, &key, &value) == BX_EOF);
    bx_map_free(&map);
    assert(!map.slots && !map.len && !map.keys.data);
    bx_map_free(&map);
}

static void frequencies(void)
{
    FILE *f = tmpfile();
    assert(f && fputs("head\nx,b\nx,a\nx,b\nx,\n", f) >= 0);
    uint8_t scratch[2];
    bx_freq result = {0};
    bx_freq_options options = {.column = 1, .delimiter = ',', .header = 1};
    uint64_t line;
    rewind(f);
    bx_reader reader = bx_reader_init(f, scratch, sizeof scratch);
    bx_lines rows = bx_lines_init(&reader, 64);
    assert(bx_freq_read(&rows, options, &result, &line) == BX_OK && !line);
    bx_lines_free(&rows);
    assert(result.total == 4 && result.counts.len == 3);
    assert(result.entries[0].count == 2 && result.entries[0].value.data[0] == 'b');
    assert(result.entries[1].value.len == 0 && result.entries[2].value.data[0] == 'a');

    rewind(f);
    rows = bx_lines_init(&reader, 64);
    options.column = 2;
    assert(bx_freq_read(&rows, options, &result, &line) == BX_NOT_FOUND && line == 2);
    assert(result.total == 4);
    bx_lines_free(&rows);
    rewind(f);
    rows = bx_lines_init(&reader, 4);
    assert(bx_freq_read(&rows, options, &result, &line) == BX_LIMIT && line == 1);
    bx_lines_free(&rows);
    bx_freq_free(&result);
    assert(!fclose(f));
}

static bx_slice literal(const char *s)
{
    return (bx_slice){(const uint8_t *)s, strlen(s)};
}

/* Run both functions over text in n-byte chunks. A failure must keep the
   previous result, and a second call after a failed read must report the same. */
static void check_error_line(const char *text, size_t len, size_t n, bx_status end,
                             bx_selection selection, size_t limit,
                             const bx_status expected[2], uint64_t line)
{
    for (int numeric = 0; numeric < 2; ++numeric) {
        uint8_t scratch[8];
        test_source source = {{(const uint8_t *)text, len}, n, end};
        bx_reader reader = {.scratch = scratch, .capacity = n,
                            .source = test_source_next, .context = &source};
        bx_lines rows = bx_lines_init(&reader, limit);
        for (int again = 0; again < 2; ++again) {
            bx_freq freq = {.total = 42};
            bx_moments moments = {.count = 42};
            uint64_t found = 99;
            bx_status status = numeric ?
                bx_numeric_read(&rows, selection, (bx_slice){0}, &moments, &found) :
                bx_freq_read(&rows, selection, &freq, &found);
            assert(status == expected[numeric]);
            assert(found == (status == BX_OK ? 0 : line));
            if (status != BX_OK)
                assert(freq.total == 42 && !freq.entries && moments.count == 42);
            bx_freq_free(&freq);
            if (line) /* the next call starts at another line */
                break;
        }
        bx_lines_free(&rows);
    }
}

static void error_lines(void)
{
    bx_selection selection = {.column = 1, .delimiter = ','};
    /* No line is at fault when the reader fails, wherever that happens. */
    static const char rows[] = "x,0\nx,1\nx,2\n";
    for (int end = BX_INVALID; end <= BX_MALFORMED; ++end) {
        const bx_status expected[] = {(bx_status)end, (bx_status)end};
        for (size_t len = 0; len < sizeof rows; ++len)
            for (size_t n = 1; n <= 8; ++n)
                for (selection.header = 0; selection.header < 2; ++selection.header)
                    check_error_line(rows, len, n, (bx_status)end, selection, 4, expected, 0);
    }

    /* The other errors keep their line, terminated or not. */
    static const struct {
        const char *text;
        size_t limit;
        bx_status expected[2]; /* frequencies, numeric */
        uint64_t line;
    } cases[] = {
        {"x\nx,1\n", 64, {BX_NOT_FOUND, BX_NOT_FOUND}, 1},
        {"x,0\nx,1\nx\n", 64, {BX_NOT_FOUND, BX_NOT_FOUND}, 3},
        {"x,0\nx,1\nx", 64, {BX_NOT_FOUND, BX_NOT_FOUND}, 3},
        {"x,0\nx,1\nx,?\nx,2\n", 64, {BX_OK, BX_INVALID}, 3},
        {"x,0\nx,1\nx,?", 64, {BX_OK, BX_INVALID}, 3},
        {"x,0\nx,1e400\n", 64, {BX_OK, BX_RANGE}, 2},
        {"x,0\nx,1e400", 64, {BX_OK, BX_RANGE}, 2},
        {"x,0\nx,1e308\nx,1e308\n", 64, {BX_OK, BX_OVERFLOW}, 3},
        {"x,0\nx,1e308\nx,1e308", 64, {BX_OK, BX_OVERFLOW}, 3},
        {"x,0,\nx,1\n", 4, {BX_LIMIT, BX_LIMIT}, 1},
        {"x,0\nx,1\nx,22\nx,3\n", 4, {BX_LIMIT, BX_LIMIT}, 3},
        {"x,0\nx,1\nx,222", 4, {BX_LIMIT, BX_LIMIT}, 3},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; ++i)
        for (size_t n = 1; n <= 8; ++n)
            for (selection.header = 0; selection.header < 2; ++selection.header)
                /* A skipped header has no column that could be missing. */
                if (!selection.header || cases[i].line > 1 || cases[i].expected[0] == BX_LIMIT)
                    check_error_line(cases[i].text, strlen(cases[i].text), n, BX_EOF, selection,
                                     cases[i].limit, cases[i].expected, cases[i].line);
}

/* Another thread can take a stream's lock only if bx_head released it. */
static void *try_locks(void *streams)
{
    FILE **s = streams;
    for (int i = 0; i < 2; ++i) {
        assert(!ftrylockfile(s[i]));
        funlockfile(s[i]);
    }
    return NULL;
}

static bx_status head_checked(FILE *in, FILE *out, uint64_t lines)
{
    bx_status status = bx_head(in, out, lines);
    int saved = errno;
    FILE *streams[] = {in, out};
    pthread_t thread;
    assert(!pthread_create(&thread, NULL, try_locks, streams) && !pthread_join(thread, NULL));
    errno = saved;
    return status;
}

static void check_bytes(FILE *f, const uint8_t *expected, size_t len)
{
    for (size_t i = 0; i < len; ++i)
        assert(getc(f) == expected[i]);
}

/* Exactly the first lines are copied, and the caller reads on after them. */
static void head_bytes(void)
{
    static uint8_t input[200000];
    memset(input, 'x', sizeof input);
    const uint8_t start[] = {'a', 0, '\r', '\n', '\n', 0xff, '\n'};
    memcpy(input, start, sizeof start);
    input[150000] = '\n';
    const size_t ends[] = {0, 4, 5, 7, 150001, sizeof input, sizeof input};
    for (size_t n = 0; n < sizeof ends / sizeof *ends; ++n) {
        FILE *in = tmpfile(), *out = tmpfile();
        assert(in && out && bx_write(in, (bx_slice){input, sizeof input}) == BX_OK);
        rewind(in);
        assert(head_checked(in, out, n) == BX_OK);
        assert(ftell(in) == (long)ends[n] && ftell(out) == (long)ends[n]);
        check_bytes(in, input + ends[n], sizeof input - ends[n]);
        assert(getc(in) == EOF && !ferror(in));
        rewind(out);
        check_bytes(out, input, ends[n]);
        assert(getc(out) == EOF && !fclose(in) && !fclose(out));
    }
}

typedef struct {
    FILE *in, *out;
    uint64_t lines;
} head_call;

static void *head_thread(void *context)
{
    head_call *call = context;
    assert(bx_head(call->in, call->out, call->lines) == BX_OK);
    return NULL;
}

/* The pipe stays open throughout. SIGALRM ends the test if a call hangs. */
static void head_live(void)
{
    int fd[2];
    assert(!pipe(fd));
    FILE *in = fdopen(fd[0], "rb"), *out = tmpfile();
    assert(in && out);
    alarm(60);
    assert(head_checked(in, out, 0) == BX_OK && !ftell(out));
    assert(write(fd[1], "one\ntwo\nth", 10) == 10);
    assert(head_checked(in, out, 2) == BX_OK && ftell(out) == 8);
    assert(write(fd[1], "ree\n", 4) == 4);
    check_bytes(in, (const uint8_t *)"three\n", 6);

    /* While it waits for the next line, other threads can write to out. */
    head_call call = {in, out, 2};
    pthread_t thread;
    assert(!pthread_create(&thread, NULL, head_thread, &call));
    assert(write(fd[1], "four\n", 5) == 5);
    struct pollfd unread = {.fd = fd[0], .events = POLLIN};
    while (poll(&unread, 1, 0) > 0)
        poll(NULL, 0, 1);
    assert(putc('+', out) == '+');
    assert(write(fd[1], "five\n", 5) == 5);
    assert(!pthread_join(thread, NULL) && ftell(out) == 19);
    alarm(0);
    assert(!fclose(in) && !close(fd[1]) && !fclose(out));
}

static void head_errors(void)
{
    FILE *in = tmpfile(), *out = tmpfile();
    assert(in && out && bx_write(in, literal("ab\ncdefg\nh\n")) == BX_OK);
    rewind(in);
    /* The output accepts five bytes, one at a time. */
    struct rlimit old, limit;
    assert(!setvbuf(out, NULL, _IONBF, 0) && !getrlimit(RLIMIT_FSIZE, &old));
    void (*handler)(int) = signal(SIGXFSZ, SIG_IGN);
    assert(handler != SIG_ERR);
    limit = old;
    limit.rlim_cur = 5;
    assert(!setrlimit(RLIMIT_FSIZE, &limit));
    errno = 0;
    bx_status status = head_checked(in, out, 3);
    int error = errno;
    char written[8]; /* read without stdio, which could retry the failed byte */
    assert(pread(fileno(out), written, sizeof written, 0) == 5 && !memcmp(written, "ab\ncd", 5));
    assert(!setrlimit(RLIMIT_FSIZE, &old) && signal(SIGXFSZ, handler) != SIG_ERR);
    assert(status == BX_IO && error == EFBIG && ferror(out) && !ferror(in));
    /* The input was read up to the byte that failed. */
    check_bytes(in, (const uint8_t *)"fg\nh\n", 5);
    assert(!fclose(in));

    in = fopen("/dev/null", "wb"); /* rejects every read */
    clearerr(out);
    assert(in && head_checked(in, out, 1) == BX_IO && ferror(in) && !ferror(out));
    assert(!fclose(in) && !fclose(out));
}

/* The CLI's final flush check would hide library writes that ignore errors. */
static void write_errors(void)
{
    FILE *out = fopen("/dev/null", "rb"); /* rejects every write */
    assert(out && bx_write(out, literal("x")) == BX_IO);

    /* Project count fields so that each kind of write comes first: a field,
       a separator, an ending, the newline added at EOF. Zero means filter,
       failing on a matching row and then on the header. */
    const struct { const char *text; size_t count; int header; } cases[] = {
        {"a\tb\n", 2, 0}, {"\tb\n", 2, 0}, {"\tb\n", 1, 0}, {"\tb", 1, 0},
        {"a\n", 0, 0}, {"a\n", 0, 1}
    };
    const size_t indices[] = {0, 1};
    bx_predicate p;
    assert(bx_predicate_parse(literal("1 == 'a'"), &p) == BX_OK);
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        FILE *in = tmpfile();
        assert(in && bx_write(in, literal(cases[i].text)) == BX_OK);
        rewind(in);
        uint8_t scratch[8];
        bx_reader reader = bx_reader_init(in, scratch, sizeof scratch);
        bx_lines lines = bx_lines_init(&reader, 32);
        bx_table table = bx_table_init(&lines, '\t', cases[i].header);
        clearerr(out);
        if (cases[i].count) {
            assert(bx_table_next(&table) == BX_OK);
            assert(bx_table_write(&table, indices, cases[i].count, out) == BX_IO);
        } else {
            assert(bx_filter(&table, &p, (bx_slice){0}, out) == BX_IO);
        }
        bx_table_free(&table);
        bx_lines_free(&lines);
        rewind(in);
        clearerr(out);
        assert(bx_head(in, out, 1) == BX_IO);
        rewind(in);
        clearerr(out);
        assert(bx_reader_head(&reader, out, 1) == BX_IO);
        assert(!fclose(in));
    }
    fclose(out);

    /* Reading a write-only stream sets its error indicator, yet later writes
       succeed. Only the indicator can report the earlier failure. */
    out = fopen("/dev/null", "wb");
    assert(out && getc(out) == EOF && ferror(out));
    assert(fwrite("x", 1, 1, out) == 1);
    assert(bx_write(out, literal("x")) == BX_IO);
    assert(bx_write(out, (bx_slice){0}) == BX_IO);
    clearerr(out);
    assert(bx_write(out, literal("x")) == BX_OK);
    assert(!fclose(out));
}

static void decimals(void)
{
    int64_t i = 1;
    assert(bx_parse_i64(literal("-9223372036854775808"), &i) == BX_OK && i == INT64_MIN);
    assert(bx_parse_i64(literal("+9223372036854775807"), &i) == BX_OK && i == INT64_MAX);
    assert(bx_parse_i64(literal("-9223372036854775809"), &i) == BX_OVERFLOW);
    assert(bx_parse_i64(literal("9223372036854775808"), &i) == BX_OVERFLOW);
    assert(bx_parse_i64(literal("-"), &i) == BX_INVALID && i == INT64_MAX);
    double x = 1;
    assert(bx_parse_f64(literal("1e400"), &x) == BX_RANGE);
    assert(bx_parse_f64(literal("1e-400"), &x) == BX_RANGE);
    assert(bx_parse_f64(literal("1,2"), &x) == BX_INVALID && x == 1);
    assert(bx_parse_f64(literal("-0e-500"), &x) == BX_OK && signbit(x));
    assert(bx_parse_f64(literal("5e-324"), &x) == BX_OK && x == DBL_TRUE_MIN);
    assert(bx_parse_f64(literal("+.125e2"), &x) == BX_OK && x == 12.5);

    /* Conversion moves from the stack to the heap at 128 bytes. The value
       depends on the last byte and must exclude the 9 after it. */
    char text[130];
    for (size_t len = 127; len <= 128; ++len) {
        memset(text, '0', sizeof text);
        memcpy(text + len - 3, "2.59", 4);
        assert(bx_parse_f64((bx_slice){(uint8_t *)text, len}, &x) == BX_OK && x == 2.5);
    }
}

static void moments(void)
{
    bx_moments a = {0}, b = {0};
    bx_summary s;
    assert(bx_moments_add(&a, NAN) == BX_INVALID);
    assert(bx_moments_add(&a, INFINITY) == BX_INVALID && a.count == 0);
    assert(bx_moments_add(&a, 1e16) == BX_OK);
    assert(bx_moments_add(&a, 1) == BX_OK);
    assert(bx_moments_add(&b, -1e16) == BX_OK);
    assert(bx_moments_merge(&b, &a) == BX_OK);
    assert(bx_moments_summary(&b, 0, &s) == BX_OK && s.sum == 1 && s.count == 3);

    for (int split = 0; split <= 5; ++split) {
        a = (bx_moments){.missing = 1};
        b = (bx_moments){.missing = 2};
        for (int j = 0; j < 5; ++j)
            assert(bx_moments_add(j < split ? &a : &b, 1e16 + 2 * j) == BX_OK);
        assert(bx_moments_merge(&a, &b) == BX_OK);
        assert(bx_moments_summary(&a, 0, &s) == BX_OK);
        assert(s.count == 5 && s.missing == 3 && s.mean == 1e16 + 4);
        assert(s.min == 1e16 && s.max == 1e16 + 8 && fabs(s.variance - 8) < 1e-12);
        assert(bx_moments_summary(&a, 1, &s) == BX_OK && fabs(s.variance - 10) < 1e-12);
    }

    a = (bx_moments){.count = UINT64_MAX};
    assert(bx_moments_add(&a, 1) == BX_OVERFLOW && a.count == UINT64_MAX);
    a = (bx_moments){0};
    assert(bx_moments_add(&a, DBL_MAX) == BX_OK);
    assert(bx_moments_add(&a, DBL_MAX) == BX_OVERFLOW && a.count == 1);
    assert(bx_moments_summary(&a, 0, &s) == BX_OK && s.sum == DBL_MAX);
    a = (bx_moments){0};
    assert(bx_moments_add(&a, 1e154) == BX_OK && bx_moments_add(&a, -1e154) == BX_OK);
    assert(bx_moments_summary(&a, 0, &s) == BX_OK && s.variance == 1e308);
    assert(bx_moments_summary(&a, 1, &s) == BX_RANGE && s.variance == 1e308);
}

static void check_projection(bx_slice input, uint8_t delimiter, int header,
                             const size_t *indices, size_t count, bx_slice expected)
{
    FILE *f = tmpfile(), *out = tmpfile();
    assert(f && out && bx_write(f, input) == BX_OK);
    rewind(f);
    uint8_t scratch[8], projected[8];
    bx_reader reader = bx_reader_init(f, scratch, 1);
    bx_lines lines = bx_lines_init(&reader, SIZE_MAX);
    bx_table table = bx_table_init(&lines, delimiter, header);
    bx_status status;
    while ((status = bx_table_next(&table)) == BX_OK)
        assert(bx_table_write(&table, indices, count, out) == BX_OK);
    assert(status == BX_EOF);
    bx_table_free(&table);
    bx_lines_free(&lines);

    for (size_t n = 1; n <= sizeof scratch; ++n) {
        rewind(f);
        rewind(out);
        reader = bx_reader_init(f, scratch, n);
        lines = bx_lines_init(&reader, SIZE_MAX);
        table = bx_table_init(&lines, delimiter, header);
        bx_reader other = bx_reader_init(out, projected, n);
        bx_lines rows = bx_lines_init(&other, SIZE_MAX);
        bx_table result = bx_table_init(&rows, delimiter, header);
        size_t pos = 0;
        while ((status = bx_table_next(&table)) == BX_OK) {
            assert(bx_table_next(&result) == BX_OK && result.width == count);
            assert(result.raw.len <= expected.len - pos);
            assert(!memcmp(result.raw.data, expected.data + pos, result.raw.len));
            pos += result.raw.len;
            for (size_t i = 0; i < count; ++i)
                assert(bx_slice_equal(result.row.data[i], table.row.data[indices[i]]));
        }
        assert(status == BX_EOF && pos == expected.len && bx_table_next(&result) == BX_EOF);
        bx_table_free(&result);
        bx_lines_free(&rows);
        bx_table_free(&table);
        bx_lines_free(&lines);
    }
    assert(!fclose(f) && !fclose(out));
}

static void projections(void)
{
    const size_t first[] = {0, 1};
    check_projection(literal("a\r\tx\na\tx\n"), '\t', 0, first, 1, literal("a\r\r\na\n"));
    check_projection(literal("a\r\rb\n"), '\r', 0, first, 2, literal("a\r\r\n"));
    check_projection(literal("a\rb\n"), '\r', 0, first, 2, literal("a\rb\n"));
    check_projection(literal("a\r\tb\n"), '\t', 0, first, 2, literal("a\r\tb\n"));
    check_projection(literal("a\r\rb\r\na\r\rb"), '\r', 0, first, 2, literal("a\r\r\na\r"));
    check_projection(literal("\rx\n\r"), '\r', 0, first, 1, literal("\n\n"));
    const size_t reverse[] = {1, 0};
    check_projection(literal("id\r|name\n1\r|a\r\n2\r|b"), '|', 1, reverse, 2,
                     literal("name|id\r\r\na|1\r\r\nb|2\r"));
    const size_t repeat[] = {1, 0, 0};
    const uint8_t input[] = "\0\xff\r\r|x\n|y\n";
    const uint8_t expected[] = "x|\0\xff\r\r|\0\xff\r\r\r\ny||\n";
    check_projection((bx_slice){input, sizeof input - 1}, '|', 0, repeat, 3,
                     (bx_slice){expected, sizeof expected - 1});
}

static void tables(void)
{
    FILE *f = tmpfile(), *out = tmpfile();
    assert(f && out);
    assert(bx_write(f, literal("id|kind|x\r\nA||1\nB|b|2\nC|c")) == BX_OK);
    rewind(f);
    uint8_t scratch[2];
    bx_reader reader = bx_reader_init(f, scratch, sizeof scratch);
    bx_lines lines = bx_lines_init(&reader, 64);
    bx_table table = bx_table_init(&lines, '|', 1);
    size_t index = 77;
    assert(bx_table_column(&table, literal("id"), &index) == BX_NO_HEADER);
    assert(bx_table_next(&table) == BX_OK && table.width == 3 && table.line == 1);
    assert(bx_table_column(&table, literal("ID"), &index) == BX_NOT_FOUND && index == 77);
    const size_t order[] = {2, 0};
    const size_t invalid[] = {0, 3};
    assert(bx_table_write(&table, invalid, 2, out) == BX_NOT_FOUND && !ftell(out));
    assert(bx_table_write(&table, order, 2, out) == BX_OK);
    assert(bx_table_next(&table) == BX_OK && !table.row.data[1].len);
    assert(bx_table_write(&table, order, 2, out) == BX_OK);
    assert(bx_table_next(&table) == BX_OK);
    assert(bx_table_column(&table, literal("kind"), &index) == BX_OK && index == 1);
    assert(bx_table_next(&table) == BX_WIDTH && table.line == 4 && table.row.len == 2);
    assert(bx_table_next(&table) == BX_WIDTH);
    bx_table_free(&table);
    bx_lines_free(&lines);
    rewind(out);
    uint8_t data[64];
    size_t n = fread(data, 1, sizeof data, out);
    assert(bx_slice_equal((bx_slice){data, n}, literal("x|id\r\n1|A\n")));
    assert(!fclose(f) && !fclose(out));
}

/* Fail a lookup after the first row, then check what the next read reports. */
static void check_diagnostics(const char *text, size_t limit, bx_column_ref ref, bx_status expected)
{
    FILE *f = tmpfile();
    assert(f && bx_write(f, literal(text)) == BX_OK);
    rewind(f);
    uint8_t scratch[3];
    bx_reader reader = bx_reader_init(f, scratch, sizeof scratch);
    bx_lines lines = bx_lines_init(&reader, limit);
    bx_table table = bx_table_init(&lines, '\t', 1);
    assert(bx_table_next(&table) == BX_OK);
    size_t index = 77;
    assert(bx_table_resolve(&table, ref, &index) == BX_NOT_FOUND && index == 77);
    assert(table.status == BX_OK);
    assert(table.error_column == (ref.name.len ? 0 : ref.index + 1));
    assert(table.error_name.data == ref.name.data && table.error_name.len == ref.name.len);

    assert(bx_table_next(&table) == expected);
    assert(!table.error_column && !table.error_name.data && !table.error_name.len);
    if (expected == BX_OK) {
        assert(bx_table_resolve(&table, (bx_column_ref){.name = literal("y")}, &index) == BX_OK);
        assert(index == 1);
    } else {
        /* Terminal state is frozen: neither reads nor lookups alter it. */
        uint64_t line = table.line;
        size_t actual = table.row.len;
        const uint8_t *raw = table.raw.data;
        for (int i = 0; i < 3; ++i) {
            assert(bx_table_next(&table) == expected && table.status == expected);
            assert(bx_table_resolve(&table, ref, &index) == BX_INVALID && index == 77);
            assert(!table.error_column && !table.error_name.data && !table.error_name.len);
            assert(table.line == line && table.row.len == actual && table.raw.data == raw);
        }
    }
    bx_table_free(&table);
    bx_lines_free(&lines);
    assert(!fclose(f));
}

static void diagnostics(void)
{
    const bx_column_ref refs[] = {{.index = 9}, {.name = literal("absent")}};
    for (size_t i = 0; i < 2; ++i) {
        check_diagnostics("x\ty\na\t1\n", 32, refs[i], BX_OK);
        check_diagnostics("x\ty\nb\n", 32, refs[i], BX_WIDTH);
        check_diagnostics("x\ty\n", 32, refs[i], BX_EOF);
        check_diagnostics("x\ty\nlong\tline\n", 4, refs[i], BX_LIMIT);
    }

    /* Each lookup on the same row replaces the previous diagnostic. */
    FILE *f = tmpfile();
    assert(f && bx_write(f, literal("x\ty\na\t1\n")) == BX_OK);
    rewind(f);
    uint8_t scratch[3];
    bx_reader reader = bx_reader_init(f, scratch, sizeof scratch);
    bx_lines lines = bx_lines_init(&reader, 32);
    bx_table table = bx_table_init(&lines, '\t', 1);
    size_t index = 77;
    assert(bx_table_next(&table) == BX_OK);
    assert(bx_table_resolve(&table, refs[0], &index) == BX_NOT_FOUND);
    assert(table.error_column == 10 && !table.error_name.len);
    assert(bx_table_resolve(&table, refs[1], &index) == BX_NOT_FOUND && index == 77);
    assert(!table.error_column && table.error_name.data == refs[1].name.data);
    /* Malformed references and const lookups leave it alone. */
    assert(bx_table_resolve(&table, (bx_column_ref){.index = SIZE_MAX}, &index) == BX_INVALID);
    assert(bx_table_column(&table, literal("other"), &index) == BX_NOT_FOUND);
    assert(bx_table_column(&table, literal("x"), &index) == BX_OK && index == 0);
    assert(!table.error_column && table.error_name.data == refs[1].name.data);
    assert(bx_table_resolve(&table, (bx_column_ref){.index = 1}, &index) == BX_OK && index == 1);
    assert(!table.error_column && !table.error_name.data && !table.error_name.len);
    bx_table_free(&table);
    bx_lines_free(&lines);

    /* A terminal diagnostic recorded by the read itself survives repeats. */
    rewind(f);
    assert(bx_write(f, literal("x\tx\n")) == BX_OK);
    rewind(f);
    lines = bx_lines_init(&reader, 32);
    table = bx_table_init(&lines, '\t', 1);
    for (int i = 0; i < 3; ++i) {
        assert(bx_table_next(&table) == BX_DUPLICATE_NAME && table.error_column == 2);
        assert(bx_table_resolve(&table, refs[1], &index) == BX_INVALID);
        assert(table.error_column == 2 && !table.error_name.len && table.line == 1);
    }
    bx_table_free(&table);
    bx_lines_free(&lines);
    assert(!fclose(f));
}

static bx_status infer_table(const char *text, bx_schema *schema)
{
    FILE *f = tmpfile();
    assert(f && bx_write(f, literal(text)) == BX_OK);
    rewind(f);
    uint8_t scratch[2];
    bx_reader reader = bx_reader_init(f, scratch, sizeof scratch);
    bx_lines lines = bx_lines_init(&reader, 1024);
    bx_table table = bx_table_init(&lines, '|', 1);
    bx_status status = bx_schema_read(&table, literal("NA"), schema);
    bx_table_free(&table);
    bx_lines_free(&lines);
    assert(!fclose(f));
    return status;
}

static void schemas(void)
{
    const struct { const char *input; bx_type expected; } cases[] = {
        {"", BX_TYPE_UNKNOWN}, {"False", BX_TYPE_BOOL}, {"True ", BX_TYPE_TEXT},
        {"0", BX_TYPE_I64}, {"01", BX_TYPE_TEXT}, {"+3", BX_TYPE_I64},
        {"9223372036854775807", BX_TYPE_I64}, {"9223372036854775808", BX_TYPE_U64},
        {"-9223372036854775808", BX_TYPE_I64}, {"-9223372036854775809", BX_TYPE_TEXT},
        {"18446744073709551615", BX_TYPE_U64}, {"18446744073709551616", BX_TYPE_TEXT},
        {"1e400", BX_TYPE_TEXT}, {"1e-400", BX_TYPE_TEXT}, {"5e-324", BX_TYPE_F64},
        {"NaN", BX_TYPE_TEXT}, {"NA", BX_TYPE_TEXT}, {"+.5E-1", BX_TYPE_F64}
    };
    bx_type type = BX_TYPE_UNKNOWN;
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        assert(bx_type_infer(literal(cases[i].input), &type) == BX_OK);
        assert(type == cases[i].expected);
    }
    assert(bx_type_infer((bx_slice){NULL, 1}, &type) == BX_INVALID && type == BX_TYPE_F64);
    bx_schema schema = {0};
    assert(infer_table("id|qty\n01|2\n02|NA\n03|3.5", &schema) == BX_OK);
    assert(schema.width == 2 && schema.rows == 3);
    assert(schema.columns[0].type == BX_TYPE_TEXT && schema.columns[1].type == BX_TYPE_F64);
    assert(schema.columns[1].missing == 1);
    assert(infer_table("a|b\n1|2\n3\n", &schema) == BX_WIDTH);
    assert(schema.rows == 3 && bx_slice_equal(schema.columns[1].name, literal("qty")));
    assert(infer_table("only\n", &schema) == BX_OK);
    assert(schema.width == 1 && !schema.rows && schema.columns[0].type == BX_TYPE_UNKNOWN);
    bx_schema_free(&schema);
    bx_schema_free(&schema);
}

static void comparisons(void)
{
    bx_value values[] = {
        {.type = BX_TYPE_F64, .as.f64 = -0x1p64},
        {.type = BX_TYPE_I64, .as.i64 = INT64_MIN},
        {.type = BX_TYPE_F64, .as.f64 = -1.5},
        {.type = BX_TYPE_I64, .as.i64 = -1},
        {.type = BX_TYPE_F64, .as.f64 = -0.5},
        {.type = BX_TYPE_U64, .as.u64 = 0},
        {.type = BX_TYPE_F64, .as.f64 = DBL_TRUE_MIN},
        {.type = BX_TYPE_F64, .as.f64 = 0x1p53},
        {.type = BX_TYPE_I64, .as.i64 = INT64_C(9007199254740993)},
        {.type = BX_TYPE_I64, .as.i64 = INT64_MAX},
        {.type = BX_TYPE_F64, .as.f64 = 0x1p63},
        {.type = BX_TYPE_U64, .as.u64 = UINT64_MAX},
        {.type = BX_TYPE_F64, .as.f64 = 0x1p64}
    };
    int cmp;
    for (size_t i = 0; i < sizeof values / sizeof values[0]; ++i) {
        for (size_t j = 0; j < sizeof values / sizeof values[0]; ++j) {
            assert(bx_compare(values[i], values[j], &cmp) == BX_OK);
            assert(cmp == (i > j) - (i < j));
        }
    }
    bx_value v;
    assert(bx_value_parse(literal("-0.0"), BX_TYPE_F64, &v) == BX_OK);
    assert(bx_compare(v, values[5], &cmp) == BX_OK && cmp == 0);
    assert(bx_value_parse(literal("no"), BX_TYPE_BOOL, &v) == BX_INVALID && v.type == BX_TYPE_F64);
    assert(bx_value_parse(literal("TRUE"), BX_TYPE_BOOL, &v) == BX_OK && v.as.boolean);
    assert(bx_compare(v, values[5], &cmp) == BX_INVALID);
    assert(bx_compare((bx_value){0}, v, &cmp) == BX_INVALID);
    v = (bx_value){.type = BX_TYPE_F64, .as.f64 = NAN};
    assert(bx_compare(v, values[1], &cmp) == BX_INVALID);

    bx_predicate p;
    assert(bx_predicate_parse(literal(" 2 >= 9007199254740993 "), &p) == BX_OK);
    assert(p.column == 1 && p.op == BX_GE && p.rhs.type == BX_TYPE_I64);
    int match;
    assert(bx_predicate_test(&p, values[7], &match) == BX_OK && !match);
    assert(bx_predicate_test(&p, values[8], &match) == BX_OK && match);
    assert(bx_predicate_parse(literal("name == 'A B'"), &p) == BX_OK);
    assert(bx_slice_equal(p.name, literal("name")) && bx_slice_equal(p.rhs.as.text, literal("A B")));
    assert(bx_predicate_test(&p, values[1], &match) == BX_INVALID);
    assert(bx_predicate_parse(literal("1 == null"), &p) == BX_OK);
    assert(bx_predicate_test(&p, (bx_value){0}, &match) == BX_OK && match);
}

static void predicate_selectors(void)
{
    static const char *const names[] = {
        "18446744073709551616x", "99999999999999999999999999999999999999 x",
        "18446744073709551616-1", "18446744073709551615x", "0x", "00x", "1x", "+1", "1.0"
    };
    bx_predicate p;
    char text[96];
    for (size_t i = 0; i < sizeof names / sizeof names[0]; ++i) {
        snprintf(text, sizeof text, " %s == 1", names[i]);
        assert(bx_predicate_parse(literal(text), &p) == BX_OK);
        assert(bx_slice_equal(p.name, literal(names[i])));
    }
    static const char *const positions[] = {"2", "02", "000000000000000000000000000002"};
    for (size_t i = 0; i < sizeof positions / sizeof positions[0]; ++i) {
        snprintf(text, sizeof text, "%s == 1", positions[i]);
        assert(bx_predicate_parse(literal(text), &p) == BX_OK && !p.name.len && p.column == 1);
    }
    static const char *const invalid[] = {
        "0", "00", "18446744073709551616", "99999999999999999999999999999999999999",
        "-1", "-1x", "-18446744073709551616x"
    };
    p = (bx_predicate){.column = 42};
    for (size_t i = 0; i < sizeof invalid / sizeof invalid[0]; ++i) {
        snprintf(text, sizeof text, "%s == 1", invalid[i]);
        assert(bx_predicate_parse(literal(text), &p) == BX_INVALID && p.column == 42);
    }
    /* Literals keep the integer parser's precedence, not the selector rule. */
    assert(bx_predicate_parse(literal("1 == 18446744073709551616x"), &p) == BX_OVERFLOW);
}

static bx_status grouped_input(const char *text, bx_groups *result)
{
    FILE *f = tmpfile();
    assert(f && bx_write(f, literal(text)) == BX_OK);
    rewind(f);
    uint8_t scratch[2];
    bx_reader reader = bx_reader_init(f, scratch, sizeof scratch);
    bx_lines lines = bx_lines_init(&reader, 128);
    bx_table table = bx_table_init(&lines, '|', 1);
    bx_column_ref group = {.name = literal("kind")};
    bx_column_ref value = {.index = 1};
    bx_status status = bx_groups_read(&table, group, value, literal("NA"), result);
    bx_table_free(&table);
    bx_lines_free(&lines);
    assert(!fclose(f));
    return status;
}

static void grouped_stats(void)
{
    bx_groups groups = {0};
    assert(grouped_input("kind|v\nz|NA\na|4\nz|2\n|3\na|8", &groups) == BX_OK);
    assert(groups.rows == 5 && groups.index.len == 3);
    assert(bx_slice_equal(groups.entries[0].key, literal("z")));
    assert(groups.entries[0].moments.missing == 1 && groups.entries[0].moments.count == 1);
    assert(!groups.entries[2].key.len);
    uint64_t index;
    assert(bx_map_get(&groups.index, literal("a"), &index) == BX_OK && index == 1);
    bx_summary s;
    assert(bx_moments_summary(&groups.entries[index].moments, 1, &s) == BX_OK);
    assert(s.mean == 6 && s.variance == 8);
    bx_moments all = {0};
    for (size_t i = 0; i < groups.index.len; ++i)
        assert(bx_moments_merge(&all, &groups.entries[i].moments) == BX_OK);
    assert(bx_moments_summary(&all, 0, &s) == BX_OK && s.sum == 17 && s.missing == 1);
    assert(grouped_input("kind|v\nb|2\nb|bad", &groups) == BX_INVALID);
    assert(grouped_input("kind|v\nb", &groups) == BX_WIDTH);
    assert(grouped_input("unknown|v\nb|1", &groups) == BX_NOT_FOUND);
    assert(groups.rows == 5 && bx_slice_equal(groups.entries[1].key, literal("a")));
    assert(grouped_input("kind|v\n", &groups) == BX_OK && !groups.index.len && !groups.rows);
    bx_groups_free(&groups);
    bx_groups_free(&groups);
}

int main(void)
{
    grouped_stats();
    comparisons();
    predicate_selectors();
    schemas();
    tables();
    diagnostics();
    projections();
    decimals();
    moments();
    frequencies();
    error_lines();
    maps();
    vectors();
    fields();
    slices();
    lines();
    buffers();
    arenas();
    streams();
    reader_sources();
    head_bytes();
    head_live();
    head_errors();
    write_errors();
    puts("unit tests passed");
}
