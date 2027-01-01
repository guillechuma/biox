/* The gzip example in docs/library.md. gzip_cases.py compares it with the plain input. */
#include "biox.h"
#include <inttypes.h>

int main(void)
{
    static uint8_t compressed[65536], scratch[65536];
    bx_gzip_source source = bx_gzip_source_init(0, compressed, sizeof compressed);
    bx_reader reader = bx_gzip_reader(&source, scratch, sizeof scratch);
    bx_stats stats;
    bx_status status = bx_inspect(&reader, &stats);
    bx_gzip_source_free(&source);
    if (status != BX_OK) {
        fprintf(stderr, "%s\n", bx_status_string(status));
        return 1;
    }
    printf("%" PRIu64 " lines\n", bx_stats_lines(&stats));
    return 0;
}
