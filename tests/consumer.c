/* The README's Embed example: only the public header and the library archive.
   cli.py compares its counts with bx inspect. */
#include "biox.h"
#include <inttypes.h>

int main(void)
{
    uint8_t scratch[8192];
    bx_reader reader = bx_reader_init(stdin, scratch, sizeof scratch);
    bx_stats stats;
    bx_status status = bx_inspect(&reader, &stats);
    if (status != BX_OK) {
        fprintf(stderr, "%s\n", bx_status_string(status));
        return 1;
    }
    printf("%" PRIu64 " lines\n", bx_stats_lines(&stats));
    return 0;
}
