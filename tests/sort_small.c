/* bx_sort under limits of a few KiB. The Makefile compiles the library for this
   test with a smallest limit of 4 KiB, a list of only 4 runs and small buffers,
   so a few rows need many runs, a full list and several merge passes. It also
   renames every allocation and temporary file call to the wrappers below, which
   count them and can fail them or kill the process.

   sort_small model FILE DIR   compare with the cases from sort_model.py
   sort_small faults DIR       fail each call in turn, then kill at each
   DIR must be empty and stays so. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "biox.h"

#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <locale.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <xlocale.h>
#endif

/* ---- Wrappers */

enum { ALLOCATE, CREATE, UNLINK, WRITE, READ, CLOSE };
/* What happens to call number target. INTERRUPT also hits the next one. */
enum { NOTHING, FAIL, INTERRUPT, SHORT, ZERO, KILL };

static const int errors[] = {ENOMEM, EACCES, EPERM, ENOSPC, ENXIO, EDQUOT};
static uint8_t kinds[1 << 16];         /* by call, from 1 */
static size_t calls, target, created;
static int action;
static size_t live, descriptors;
static uint64_t file_size;             /* of the largest temporary file */

static int step(int kind)
{
    if (++calls < sizeof kinds)
        kinds[calls] = (uint8_t)kind;
    if (calls != target && !(action == INTERRUPT && calls == target + 1))
        return NOTHING;
    if (action == KILL)
        kill(getpid(), SIGKILL);
    errno = action == INTERRUPT ? EINTR : errors[kind];
    return action;
}

static int fails(int what)
{
    return what == FAIL || what == INTERRUPT;
}

void *test_malloc(size_t size);
void *test_calloc(size_t count, size_t size);
void *test_realloc(void *old, size_t size);
void test_free(void *p);
locale_t test_newlocale(int mask, const char *name, locale_t base);
void test_freelocale(locale_t locale);
int test_mkostemp(char *path, int flags);
int test_unlink(const char *path);
ssize_t test_pread(int fd, void *data, size_t size, off_t offset);
ssize_t test_pwrite(int fd, const void *data, size_t size, off_t offset);
int test_close(int fd);

void *test_malloc(size_t size)
{
    void *p = fails(step(ALLOCATE)) ? NULL : malloc(size);
    live += p != NULL;
    return p;
}

void *test_calloc(size_t count, size_t size)
{
    void *p = fails(step(ALLOCATE)) ? NULL : calloc(count, size);
    live += p != NULL;
    return p;
}

void *test_realloc(void *old, size_t size)
{
    int fresh = !old;
    void *p = fails(step(ALLOCATE)) ? NULL : realloc(old, size);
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
    assert(!base);
    locale_t locale = fails(step(ALLOCATE)) ? (locale_t)0 : newlocale(mask, name, base);
    live += locale != (locale_t)0;
    return locale;
}

void test_freelocale(locale_t locale)
{
    --live;
    freelocale(locale);
}

int test_mkostemp(char *path, int flags)
{
    if (fails(step(CREATE)))
        return -1;
    int fd = mkostemp(path, flags);
    assert(fd >= 0);
    struct stat info;
    assert(!fstat(fd, &info) && (info.st_mode & 0777) == 0600);
    assert(fcntl(fd, F_GETFD) & FD_CLOEXEC);
    ++descriptors;
    ++created;
    return fd;
}

int test_unlink(const char *path)
{
    return fails(step(UNLINK)) ? -1 : unlink(path);
}

ssize_t test_pread(int fd, void *data, size_t size, off_t offset)
{
    int what = step(READ);
    if (fails(what))
        return -1;
    if (what == ZERO)
        return 0;
    return pread(fd, data, what == SHORT && size > 1 ? size / 2 : size, offset);
}

ssize_t test_pwrite(int fd, const void *data, size_t size, off_t offset)
{
    int what = step(WRITE);
    if (fails(what))
        return -1;
    if (what == ZERO)
        return 0;
    if ((uint64_t)offset + size > file_size)
        file_size = (uint64_t)offset + size;
    return pwrite(fd, data, what == SHORT && size > 1 ? size / 2 : size, offset);
}

/* A failed close still releases the descriptor. */
int test_close(int fd)
{
    int what = step(CLOSE), saved = errno;
    --descriptors;
    assert(!close(fd));
    errno = saved;
    return fails(what) ? -1 : 0;
}

/* ---- Running one sort */

typedef struct {
    bx_slice input, missing;
    int header;
    uint8_t delimiter;
    bx_sort_key keys[8];
    size_t count;
} problem;

typedef struct {
    bx_status status, table;
    int error;
    uint64_t line;
    size_t column;
    char *data;
    size_t len;
    size_t files;
    int early; /* runs were merged before all input was read */
} outcome;

/* Pieces of varying size, as from a pipe. */
typedef struct {
    bx_slice left;
    uint32_t random;
    size_t second_file; /* files created when the last piece was asked for */
} pieces;

static bx_status next_piece(void *context, void *scratch, size_t capacity, bx_slice *chunk)
{
    pieces *p = context;
    if (!p->left.len) {
        p->second_file = created;
        return BX_EOF;
    }
    p->random = p->random * 1664525 + 1013904223;
    size_t n = 1 + (p->random >> 8) % capacity;
    if (n > p->left.len)
        n = p->left.len;
    memcpy(scratch, p->left.data, n);
    *chunk = (bx_slice){scratch, n};
    p->left.data += n;
    p->left.len -= n;
    return BX_OK;
}

static size_t entries_in(const char *dir)
{
    DIR *d = opendir(dir);
    assert(d);
    size_t n = 0;
    while (readdir(d))
        ++n;
    assert(!closedir(d));
    return n - 2; /* . and .. */
}

/* Checks what holds for every result. The caller frees data. */
static outcome sort(const problem *p, size_t memory, const char *dir)
{
    const size_t cap = SIZE_MAX - 7;
    uint8_t scratch[300];
    pieces source = {.left = p->input, .random = (uint32_t)(memory + p->input.len)};
    bx_reader reader = {.scratch = scratch, .capacity = sizeof scratch,
                        .source = next_piece, .context = &source};
    bx_lines lines = bx_lines_init(&reader, cap);
    bx_table table = bx_table_init(&lines, p->delimiter, p->header);
    bx_sort_options options = {.memory = memory, .temp_dir = dir, .missing_token = p->missing};
    outcome r = {0};
    FILE *out = open_memstream(&r.data, &r.len);
    assert(out);
    calls = created = 0;
    file_size = 0;
    errno = 0;
    r.status = bx_sort(&table, p->keys, p->count, &options, out);
    r.error = errno;
    r.table = table.status;
    r.line = table.line;
    r.column = table.error_column;
    r.files = created;
    r.early = source.second_file == 2;
    assert(lines.max_bytes == cap && !descriptors);
    assert(!fclose(out));
    bx_table_free(&table);
    bx_lines_free(&lines);
    assert(!live);
    /* Each file holds at most the input and two bytes per row. */
    assert(file_size <= p->input.len + 2 * r.line);
    assert(r.table == BX_EOF || (r.status != BX_OK && !r.len));
    return r;
}

/* ---- The model */

static uint64_t number(FILE *f)
{
    uint64_t n;
    assert(fread(&n, sizeof n, 1, f) == 1);
    return n;
}

static bx_slice bytes(FILE *f)
{
    size_t len = (size_t)number(f);
    uint8_t *data = malloc(len + 1);
    assert(data && fread(data, 1, len, f) == len);
    data[len] = '\0';
    return (bx_slice){data, len};
}

static void release(bx_slice s)
{
    free((void *)(uintptr_t)s.data);
}

static void model(const char *path, const char *dir)
{
    FILE *f = fopen(path, "rb");
    assert(f);
    size_t cases = (size_t)number(f), sorts = 0, spilled = 0, passes = 0, early = 0;
    for (size_t i = 0; i < cases; ++i) {
        problem p = {.input = bytes(f)};
        bx_slice expected = bytes(f);
        p.missing = bytes(f);
        p.header = (int)number(f);
        p.delimiter = (uint8_t)number(f);
        p.count = (size_t)number(f);
        assert(p.count <= 8);
        for (size_t k = 0; k < p.count; ++k) {
            p.keys[k].column.index = (size_t)number(f);
            p.keys[k].column.name = bytes(f);
            p.keys[k].numeric = (int)number(f);
            p.keys[k].descending = (int)number(f);
        }
        for (size_t runs = (size_t)number(f); runs; --runs) {
            size_t memory = (size_t)number(f);
            bx_slice status = bytes(f);
            uint64_t line = number(f);
            size_t column = (size_t)number(f);
            outcome r = sort(&p, memory, dir);
            if (strcmp(bx_status_string(r.status), (const char *)status.data) || r.line != line ||
                r.column != column ||
                (r.status == BX_OK &&
                 !bx_slice_equal(expected, (bx_slice){(uint8_t *)r.data, r.len}))) {
                fprintf(stderr, "case %zu, memory %zu: %s at line %ju, column %zu\n", i, memory,
                        bx_status_string(r.status), (uintmax_t)r.line, r.column);
                abort();
            }
            /* Whatever needed a file must be refused without one. */
            if (r.status == BX_OK && r.files) {
                outcome refused = sort(&p, memory, NULL);
                assert(refused.status == BX_LIMIT && refused.table == BX_OK && !refused.files);
                free(refused.data);
            }
            ++sorts;
            spilled += r.files > 0;
            passes += r.files > 1;
            early += (size_t)r.early;
            free(r.data);
            release(status);
        }
        for (size_t k = 0; k < p.count; ++k)
            release(p.keys[k].column.name);
        release(p.input);
        release(p.missing);
        release(expected);
    }
    assert(getc(f) == EOF && !fclose(f) && !entries_in(dir));
    printf("sort: %zu tables, %zu sorts, %zu with files, %zu with several passes, "
           "%zu merging before the end of input\n", cases, sorts, spilled, passes, early);
    /* The test is worth little if these are rare. */
    assert(spilled > sorts / 4 && passes > sorts / 8 && early > sorts / 10);
}

/* ---- Failures */

static void check_failure(const problem *p, size_t memory, const char *dir, size_t n, int what,
                          int kind, size_t last_write, const outcome *good)
{
    target = n;
    action = what;
    outcome r = sort(p, memory, dir);
    target = 0;
    int harmless = what == SHORT || (what == INTERRUPT && kind != ALLOCATE);
    if (harmless) {
        assert(r.status == BX_OK && r.len == good->len && !memcmp(r.data, good->data, r.len));
    } else {
        assert(r.status == (kind == ALLOCATE ? BX_NOMEM : BX_TEMP));
        assert(kind == ALLOCATE || r.error == (what == ZERO ? EIO : errors[kind]));
        /* Only the final merge has output, and only a failed close has all. */
        assert(r.len <= good->len && !memcmp(r.data, good->data, r.len));
        assert(n > last_write || !r.len);
        assert((r.len == good->len) == (kind == CLOSE));
    }
    assert(!entries_in(dir));
    free(r.data);
}

static void remove_only_file(const char *dir)
{
    DIR *d = opendir(dir);
    assert(d);
    for (struct dirent *e; (e = readdir(d));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        struct stat info;
        assert(!fstatat(dirfd(d), e->d_name, &info, 0) && !info.st_size);
        assert(!unlinkat(dirfd(d), e->d_name, 0));
    }
    assert(!closedir(d));
}

/* A killed process leaves nothing, or one empty file if it was killed between
   creating and unlinking it. */
static void check_kill(const problem *p, size_t memory, const char *dir, size_t n, int kind)
{
    fflush(stdout);
    pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        target = n;
        action = KILL;
        sort(p, memory, dir);
        _exit(1);
    }
    int status;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
    assert(entries_in(dir) == (kind == UNLINK));
    remove_only_file(dir);
}

static void faults(const char *dir)
{
    /* Equal keys, missing ones, a long decimal and no final line ending. */
    char *text;
    size_t len;
    FILE *f = open_memstream(&text, &len);
    assert(f && fputs("name\tn\n", f) >= 0);
    for (int i = 0; i < 260; ++i)
        fprintf(f, i % 9 ? "row%d\t%d.%d\n" : "row%d\t\n", i, i * 37 % 20, i % 2);
    fprintf(f, "long\t%0200d.5\n", 7);
    fprintf(f, "last\t-1");
    assert(!fclose(f));
    problem p = {
        .input = {(uint8_t *)text, len}, .header = 1, .delimiter = '\t', .count = 2,
        .keys = {{.column = {.name = {(const uint8_t *)"n", 1}}, .numeric = 1},
                 {.column = {.index = 0}, .descending = 1}}
    };
    static uint8_t order[sizeof kinds];
    const size_t limits[] = {1 << 20, 4096};
    for (size_t i = 0; i < 2; ++i) {
        size_t count[CLOSE + 1] = {0}, last_write = 0, last_allocation = 0, kills = 0;
        outcome good = sort(&p, limits[i], dir);
        assert(good.status == BX_OK && good.len == len + 1);
        assert(good.files == 2 * i && good.early == (int)i);
        size_t points = calls;
        assert(points < sizeof kinds);
        memcpy(order, kinds, sizeof order);
        for (size_t n = 1; n <= points; ++n) {
            ++count[order[n]];
            if (order[n] == WRITE)
                last_write = n;
            if (order[n] == ALLOCATE)
                last_allocation = n;
        }
        /* So that a lack of memory cannot follow output either. */
        assert(!i || last_allocation < last_write);
        for (size_t n = 1; n <= points; ++n) {
            int kind = order[n];
            check_failure(&p, limits[i], dir, n, FAIL, kind, last_write, &good);
            if (kind == ALLOCATE)
                continue;
            check_failure(&p, limits[i], dir, n, INTERRUPT, kind, last_write, &good);
            if (kind == READ || kind == WRITE) {
                check_failure(&p, limits[i], dir, n, SHORT, kind, last_write, &good);
                check_failure(&p, limits[i], dir, n, ZERO, kind, last_write, &good);
                if (n % 8)
                    continue; /* too many to kill at each */
            }
            check_kill(&p, limits[i], dir, n, kind);
            ++kills;
        }
        printf("sort: failed each of %zu allocations, %zu creates, %zu unlinks, %zu writes, "
               "%zu reads and %zu closes; %zu kills\n", count[ALLOCATE], count[CREATE],
               count[UNLINK], count[WRITE], count[READ], count[CLOSE], kills);
        free(good.data);
    }
    free(text);
}

int main(int argc, char **argv)
{
    if (argc == 4 && !strcmp(argv[1], "model"))
        model(argv[2], argv[3]);
    else if (argc == 3 && !strcmp(argv[1], "faults"))
        faults(argv[2]);
    else
        return 2;
    return 0;
}
