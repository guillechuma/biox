/* Decode the cases written by gzip_cases.py with many buffer sizes, from memory and
   from descriptors. Only the public header: no zlib.h here. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "biox.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* 'E', 'T', 'C': the input ends with BX_EOF, BX_TRUNCATED or BX_CORRUPT.
   'A': any of them, but BX_EOF only with the right output.
   'L': a live pipe. All output must arrive while the producer keeps it open.
   'O': the same for a BGZF block whose next byte of output is over the limit.
   'H': one huge line for the bx_lines cap. */
typedef struct {
    char kind;
    char name[80];
    bx_slice input, plain;
} test_case;

static const size_t in_sizes[] = {1, 2, 7, 65536}, out_sizes[] = {1, 7, 100000};

static uint8_t *load(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    assert(f && !fseek(f, 0, SEEK_END));
    long size = ftell(f);
    assert(size > 0);
    *len = (size_t)size;
    rewind(f);
    uint8_t *data = malloc(*len);
    assert(data && fread(data, 1, *len, f) == *len && !fclose(f));
    return data;
}

static bx_slice take(bx_slice *file, size_t len)
{
    assert(len <= file->len);
    bx_slice part = {file->data, len};
    file->data += len;
    file->len -= len;
    return part;
}

static bx_slice take_field(bx_slice *file)
{
    bx_slice size = take(file, 4);
    return take(file, size.data[0] | (size_t)size.data[1] << 8 |
                      (size_t)size.data[2] << 16 | (size_t)size.data[3] << 24);
}

static void expect(const test_case *t, bx_status status, bx_slice output)
{
    int prefix = output.len <= t->plain.len &&
        bx_slice_equal(output, (bx_slice){t->plain.data, output.len});
    int whole = output.len == t->plain.len;
    int good = status == BX_EOF ? prefix && whole && (t->kind == 'E' || t->kind == 'A')
             : status == BX_TRUNCATED ? t->kind == 'T' || t->kind == 'A'
             : status == BX_CORRUPT && (t->kind == 'C' || t->kind == 'A');
    if (!good || (t->kind != 'A' && !prefix)) {
        fprintf(stderr, "%s: expected %c, got %s after %zu of %zu bytes\n",
                t->name, t->kind, bx_status_string(status), output.len, t->plain.len);
        abort();
    }
}

/* Each piece of input lives only for the calls that consume it, in its own
   allocation, so sanitizers see reads outside it or after it was consumed. */
static bx_status decode_memory(bx_slice input, size_t in, size_t out, int late_end, bx_buf *result)
{
    bx_gzip_decoder decoder = {0};
    uint8_t *scratch = malloc(out);
    assert(scratch);
    bx_slice chunk;
    bx_status status = BX_OK;
    int end = 0;
    bx_buf_clear(result);
    while (status == BX_OK) {
        assert(!end);
        size_t len = input.len < in ? input.len : in;
        end = late_end ? !len : len == input.len;
        bx_slice next = take(&input, len);
        uint8_t *copy = malloc(len + !len);
        assert(copy);
        if (len)
            memcpy(copy, next.data, len);
        bx_slice piece = {copy, len};
        while ((status = bx_gzip_decode(&decoder, &piece, end, scratch, out, &chunk)) == BX_OK &&
               chunk.len) {
            assert(chunk.data == scratch && chunk.len <= out);
            assert(bx_buf_append(result, chunk) == BX_OK);
        }
        assert(status != BX_OK || !piece.len);
        free(copy);
    }
    for (int i = 0; i < 2; ++i) {
        bx_slice more = {(const uint8_t *)"\x1f", 1};
        chunk = more;
        assert(bx_gzip_decode(&decoder, &more, i, scratch, out, &chunk) == status);
        assert(!chunk.data && !chunk.len && more.len == 1);
    }
    bx_gzip_decoder_free(&decoder);
    free(scratch);
    return status;
}

static uint8_t compressed[65536], decoded[100000];

typedef struct {
    bx_gzip_source source;
    bx_reader reader;
} opened;

/* The caller must not move it: the reader points at the source. */
static bx_reader *start(opened *o, int fd, size_t in, size_t out)
{
    o->source = bx_gzip_source_init(fd, compressed, in);
    o->reader = bx_gzip_reader(&o->source, decoded, out);
    return &o->reader;
}

static bx_slice contents(FILE *f, bx_buf *buf)
{
    uint8_t block[4096];
    size_t n;
    bx_buf_clear(buf);
    rewind(f);
    while ((n = fread(block, 1, sizeof block, f)))
        assert(bx_buf_append(buf, (bx_slice){block, n}) == BX_OK);
    assert(!ferror(f));
    return bx_buf_view(buf);
}

static FILE *file_of(bx_slice bytes)
{
    FILE *f = tmpfile();
    assert(f && bx_write(f, bytes) == BX_OK && !fflush(f));
    return f;
}

static size_t count_lines(bx_slice bytes)
{
    size_t n = 0;
    for (size_t i = 0; i < bytes.len; ++i)
        n += bytes.data[i] == '\n';
    return n;
}

static void check_head(const test_case *t, int fd, size_t in, size_t out, uint64_t n)
{
    static bx_buf buf;
    opened o;
    FILE *plain = file_of(t->plain), *expected = tmpfile(), *actual = tmpfile();
    assert(expected && actual);
    rewind(plain);
    assert(bx_head(plain, expected, n) == BX_OK);
    bx_status status = bx_reader_head(start(&o, fd, in, out), actual, n);
    bx_gzip_source_free(&o.source);
    bx_slice wrote = contents(actual, &buf);
    assert(wrote.len <= t->plain.len && !memcmp(wrote.data ? wrote.data : decoded,
                                              t->plain.data, wrote.len));
    if (status == BX_OK) {
        rewind(expected);
        assert(!fseek(expected, 0, SEEK_END) && ftell(expected) == (long)wrote.len);
    } else {
        assert(status == (t->kind == 'T' ? BX_TRUNCATED : BX_CORRUPT));
        assert(t->kind == 'T' || t->kind == 'C');
    }
    assert(!fclose(plain) && !fclose(expected) && !fclose(actual));
}

/* A descriptor starts at its current offset and agrees with memory. */
static void check_source(const test_case *t, int fd, size_t in, size_t out,
                         bx_status expected, bx_slice output)
{
    static bx_buf buf;
    opened o;
    bx_slice chunk, line;
    bx_status status;
    bx_reader *reader = start(&o, fd, in, out);
    assert(lseek(fd, 0, SEEK_SET) == 0);
    bx_buf_clear(&buf);
    while ((status = bx_reader_next(reader, &chunk)) == BX_OK) {
        assert(chunk.len && chunk.len <= out);
        assert(bx_buf_append(&buf, chunk) == BX_OK);
    }
    assert(status == expected && bx_slice_equal(bx_buf_view(&buf), output));
    assert(bx_reader_next(reader, &chunk) == status && !chunk.len);
    bx_gzip_source_free(&o.source);

    assert(lseek(fd, 0, SEEK_SET) == 0);
    bx_lines lines = bx_lines_init(start(&o, fd, in, out), SIZE_MAX);
    bx_buf_clear(&buf);
    while ((status = bx_lines_next(&lines, &line)) == BX_OK) {
        size_t lf = bx_slice_find(line, '\n');
        assert(line.len && (lf + 1 == line.len || lf == line.len));
        assert(bx_buf_append(&buf, line) == BX_OK);
    }
    assert(status == expected);
    /* An unfinished line is not returned when the input is bad. */
    assert(buf.len <= output.len && (status != BX_EOF || buf.len == output.len));
    assert(!buf.len || !memcmp(buf.data, output.data, buf.len));
    bx_lines_free(&lines);
    bx_gzip_source_free(&o.source);

    assert(lseek(fd, 0, SEEK_SET) == 0);
    bx_stats stats = {.bytes = 42}, plain = {0};
    status = bx_inspect(start(&o, fd, in, out), &stats);
    if (expected == BX_EOF) {
        assert(status == BX_OK && bx_stats_update(&plain, t->plain) == BX_OK);
        assert(stats.bytes == plain.bytes && stats.newlines == plain.newlines);
        assert(stats.unterminated == plain.unterminated);
    } else {
        assert(status == expected && stats.bytes == 42 && !stats.newlines);
    }
    bx_gzip_source_free(&o.source);
}

static void check_case(const test_case *t)
{
    bx_buf first = {0}, output = {0};
    bx_status expected = decode_memory(t->input, 65536, 100000, 0, &first);
    expect(t, expected, bx_buf_view(&first));
    FILE *f = file_of(t->input);
    for (size_t i = 0; i < sizeof in_sizes / sizeof *in_sizes; ++i) {
        for (size_t j = 0; j < sizeof out_sizes / sizeof *out_sizes; ++j) {
            for (int late = 0; late < 2; ++late) {
                assert(decode_memory(t->input, in_sizes[i], out_sizes[j], late, &output) == expected);
                assert(bx_slice_equal(bx_buf_view(&output), bx_buf_view(&first)));
            }
            if (t->kind != 'A') /* thousands of cases */
                check_source(t, fileno(f), in_sizes[i], out_sizes[j], expected, bx_buf_view(&first));
        }
    }
    if (t->kind != 'A') {
        uint64_t counts[] = {0, 1, count_lines(t->plain), UINT64_MAX};
        for (size_t i = 0; i < 4; ++i) {
            for (size_t j = 0; j < sizeof out_sizes / sizeof *out_sizes; ++j) {
                assert(lseek(fileno(f), 0, SEEK_SET) == 0);
                check_head(t, fileno(f), 65536, out_sizes[j], counts[i]);
            }
        }
    }
    assert(!fclose(f));
    bx_buf_free(&first);
    bx_buf_free(&output);
}

static void fill_pipe(int fds[2], bx_slice bytes)
{
    assert(bytes.len <= 4096); /* must fit, since nothing reads yet */
    assert(!pipe(fds) && write(fds[1], bytes.data, bytes.len) == (ssize_t)bytes.len);
}

/* The pipe stays open and empty, so one read too many blocks until SIGALRM. */
static void check_live(const test_case *t)
{
    size_t lines = count_lines(t->plain);
    assert(lines && t->plain.data[t->plain.len - 1] == '\n');
    for (size_t i = 0; i < sizeof in_sizes / sizeof *in_sizes; ++i) {
        for (size_t j = 0; j < sizeof out_sizes / sizeof *out_sizes; ++j) {
            int fds[2];
            opened o;
            bx_slice chunk;
            size_t total = 0;
            alarm(10);
            fill_pipe(fds, t->input);
            bx_reader *reader = start(&o, fds[0], in_sizes[i], out_sizes[j]);
            while (total < t->plain.len) {
                assert(bx_reader_next(reader, &chunk) == BX_OK);
                assert(chunk.len <= t->plain.len - total);
                assert(!memcmp(chunk.data, t->plain.data + total, chunk.len));
                total += chunk.len;
            }
            if (t->kind == 'O')
                assert(bx_reader_next(reader, &chunk) == BX_CORRUPT && !chunk.len);
            bx_gzip_source_free(&o.source);
            assert(!close(fds[0]) && !close(fds[1]));

            fill_pipe(fds, t->input);
            check_head(t, fds[0], in_sizes[i], out_sizes[j], lines);
            assert(!close(fds[0]) && !close(fds[1]));
            alarm(0);
        }
    }
}

static void check_cap(const test_case *t)
{
    FILE *f = file_of(t->input);
    opened o;
    assert(lseek(fileno(f), 0, SEEK_SET) == 0);
    const size_t cap = 1 << 20;
    bx_lines lines = bx_lines_init(start(&o, fileno(f), 65536, 65536), cap);
    bx_slice line;
    assert(bx_lines_next(&lines, &line) == BX_LIMIT && !line.len);
    assert(bx_lines_next(&lines, &line) == BX_LIMIT);
    assert(lines.spill.cap <= 2 * cap);
    bx_lines_free(&lines);
    bx_gzip_source_free(&o.source);
    assert(!fclose(f));
}

static void check_failures(const test_case *good)
{
    opened o;
    bx_slice chunk, input = good->input;
    int directory = open(".", O_RDONLY);
    assert(directory >= 0);
    int empty[2]; /* a nonblocking pipe with nothing in it */
    assert(!pipe(empty) && fcntl(empty[0], F_SETFL, O_NONBLOCK) != -1);
    const struct { int fd, error; } bad[] = {{-1, EBADF}, {directory, EISDIR}, {empty[0], EAGAIN}};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i) {
        bx_reader *reader = start(&o, bad[i].fd, 16, 16);
        for (int repeat = 0; repeat < 2; ++repeat) {
            errno = 0;
            assert(bx_reader_next(reader, &chunk) == BX_IO && !chunk.len);
            assert(errno == bad[i].error);
        }
        bx_gzip_source_free(&o.source);
    }
    assert(!close(directory) && !close(empty[0]) && !close(empty[1]));
    assert(bx_reader_next(start(&o, 0, 0, 16), &chunk) == BX_INVALID);
    assert(bx_reader_next(start(&o, 0, 16, 0), &chunk) == BX_INVALID);
    o.source = bx_gzip_source_init(0, NULL, 16);
    o.reader = bx_gzip_reader(&o.source, decoded, 16);
    assert(bx_reader_next(&o.reader, &chunk) == BX_INVALID);
    bx_gzip_source_free(&o.source);
    bx_gzip_source_free(&o.source);

    /* Bad arguments change nothing. Free resets the decoder for more input. */
    bx_gzip_decoder decoder = {0};
    for (int round = 0; round < 2; ++round) {
        bx_buf output = {0};
        bx_status status;
        input = good->input;
        bx_slice null = {NULL, 1};
        assert(bx_gzip_decode(&decoder, &input, 1, NULL, 1, &chunk) == BX_INVALID);
        assert(bx_gzip_decode(&decoder, &input, 1, decoded, 0, &chunk) == BX_INVALID);
        assert(bx_gzip_decode(&decoder, &null, 1, decoded, 1, &chunk) == BX_INVALID);
        assert(input.len == good->input.len && null.len == 1);
        while ((status = bx_gzip_decode(&decoder, &input, 1, decoded, 16, &chunk)) == BX_OK)
            assert(chunk.len && bx_buf_append(&output, chunk) == BX_OK);
        assert(status == BX_EOF && bx_slice_equal(bx_buf_view(&output), good->plain));
        bx_buf_free(&output);
        bx_gzip_decoder_free(&decoder);
    }
    bx_gzip_decoder_free(&decoder);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    size_t len, count = 0;
    uint8_t *data = load(argv[1], &len);
    bx_slice file = {data, len};
    unsigned seen[128] = {0};
    while (file.len) {
        test_case t = {.kind = (char)*take(&file, 1).data};
        bx_slice name = take_field(&file);
        assert(name.len < sizeof t.name);
        memcpy(t.name, name.data, name.len);
        t.input = take_field(&file);
        t.plain = take_field(&file);
        ++seen[(unsigned char)t.kind & 127];
        if (!count++) {
            assert(t.kind == 'E');
            check_failures(&t);
        }
        if (t.kind == 'L' || t.kind == 'O')
            check_live(&t);
        else if (t.kind == 'H')
            check_cap(&t);
        else
            check_case(&t);
    }
    assert(seen['E'] && seen['T'] && seen['C'] && seen['A'] && seen['L'] && seen['O'] && seen['H']);
    free(data);
    printf("gzip: %zu cases passed (%u complete, %u truncated, %u corrupt, %u live)\n",
           count, seen['E'], seen['T'], seen['C'], seen['L']);
    return 0;
}
