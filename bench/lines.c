#include "biox.h"

#include <inttypes.h>

int main(void)
{
    uint8_t scratch[65536];
    bx_reader reader = bx_reader_init(stdin, scratch, sizeof scratch);
    bx_lines lines = bx_lines_init(&reader, SIZE_MAX);
    bx_slice line;
    bx_status status;
    uint64_t count = 0, bytes = 0;
    while ((status = bx_lines_next(&lines, &line)) == BX_OK) {
        ++count;
        bytes += line.len;
    }
    bx_lines_free(&lines);
    if (status != BX_EOF)
        return 1;
    printf("%" PRIu64 " %" PRIu64 "\n", count, bytes);
    return 0;
}
