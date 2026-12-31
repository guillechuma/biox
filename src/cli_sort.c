#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L /* fileno */
#endif
#include "cli_sort.h"
#include "selector.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MEMORY_DEFAULT ((size_t)256 << 20)
#define MEMORY_MIN ((size_t)1 << 20) /* of bx_sort */

int cli_sort_key(const char *option, bx_sort_key *key)
{
    static const struct { const char *option; int numeric, descending; } types[] = {
        {"--text", 0, 0}, {"--number", 1, 0}, {"--text-desc", 0, 1}, {"--number-desc", 1, 1}
    };
    for (size_t i = 0; i < sizeof types / sizeof *types; ++i)
        if (!strcmp(option, types[i].option)) {
            key->numeric = types[i].numeric;
            key->descending = types[i].descending;
            return 1;
        }
    return 0;
}

bx_status cli_sort_add(cli_sort *sort, bx_sort_key key, int argc)
{
    if (!sort->keys && !(sort->keys = malloc((size_t)argc * sizeof *sort->keys)))
        return BX_NOMEM;
    sort->keys[sort->count++] = key;
    sort->named |= key.column.name.len != 0;
    return BX_OK;
}

const char *cli_sort_memory(cli_sort *sort, const char *size)
{
    size_t len = strlen(size);
    const char *unit = len ? strchr("KMG", size[len - 1]) : NULL;
    unsigned shift = unit ? 10u * (unsigned)(unit - "KMG" + 1) : 0;
    bx_slice digits = {(const uint8_t *)size, len - (unit != NULL)};
    uint64_t bytes;
    if (!selector_is_position(digits))
        return "expected digits and an optional K, M or G after --memory, such as 64M";
    if (bx_parse_u64(digits, &bytes) != BX_OK || bytes > SIZE_MAX >> shift)
        return "--memory exceeds the supported range";
    if (bytes << shift < MEMORY_MIN)
        return "--memory must be at least 1M";
    sort->memory = (size_t)bytes << shift;
    return NULL;
}

void cli_sort_defaults(cli_sort *sort)
{
    if (!sort->memory)
        sort->memory = MEMORY_DEFAULT;
    if (!sort->temp_dir)
        sort->temp_dir = getenv("TMPDIR");
    if (!sort->temp_dir || !*sort->temp_dir)
        sort->temp_dir = "/tmp";
}

void cli_sort_free(cli_sort *sort)
{
    free(sort->keys);
    *sort = (cli_sort){0};
}

int cli_sort_limit_error(const char *source, uint64_t line, int long_row)
{
    if (long_row)
        fprintf(stderr, "bx: %s: line %" PRIu64 ": row too long for the memory limit; "
                "use a larger --memory\n", source, line + 1);
    else
        fprintf(stderr, "bx: %s: line %" PRIu64 ": rows no longer fit in the memory limit; "
                "use a larger --memory\n", source, line);
    return 1;
}

int cli_sort_temp_error(const char *dir, int err)
{
    fprintf(stderr, "bx: cannot use temporary storage (%s): %s; try another --temp-dir\n",
            dir, strerror(err));
    return 4;
}

int cli_sort_check_open(FILE *out)
{
    return fcntl(fileno(out), F_GETFD) == -1 ? -1 : 0;
}

/* Some file systems report a failed write only when a descriptor is closed.
   Any copy will do. If there is none to be had, the flush has to be enough. */
int cli_sort_check_close(FILE *out)
{
    int copy = dup(fileno(out));
    return copy >= 0 && close(copy) && errno != EINTR ? -1 : 0;
}
