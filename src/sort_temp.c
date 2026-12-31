#include "sort.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

_Static_assert(sizeof(off_t) >= sizeof(uint64_t), "64-bit file offsets are required");

static int remove_name(const char *path)
{
    int result;
    do
        result = unlink(path);
    while (result && errno == EINTR);
    return result;
}

bx_status bx_temp_open(const char *dir, char *path, size_t capacity, int *fd)
{
    static const char name[] = "/bx-sort-XXXXXX";
    size_t len = strlen(dir);
    if (capacity < sizeof name || len > capacity - sizeof name) {
        errno = ENAMETOOLONG;
        return BX_TEMP;
    }
    int file;
    do {
        memcpy(path, dir, len);
        memcpy(path + len, name, sizeof name);
        file = mkostemp(path, O_CLOEXEC);
    } while (file < 0 && errno == EINTR);
    if (file < 0)
        return BX_TEMP;
    if (remove_name(path)) {
        int saved = errno;
        remove_name(path); /* a second try may help, and cannot hurt */
        bx_temp_close(file);
        errno = saved;
        return BX_TEMP;
    }
    *fd = file;
    return BX_OK;
}

bx_status bx_temp_write(int fd, const uint8_t *data, size_t len, uint64_t offset)
{
    while (len) {
        ssize_t n = pwrite(fd, data, len, (off_t)offset);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0) {
            if (!n)
                errno = EIO;
            return BX_TEMP;
        }
        data += n;
        len -= (size_t)n;
        offset += (uint64_t)n;
    }
    return BX_OK;
}

bx_status bx_temp_read(int fd, uint8_t *data, size_t len, uint64_t offset)
{
    while (len) {
        ssize_t n = pread(fd, data, len, (off_t)offset);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0) {
            if (!n)
                errno = EIO; /* the file is shorter than what was written */
            return BX_TEMP;
        }
        data += n;
        len -= (size_t)n;
        offset += (uint64_t)n;
    }
    return BX_OK;
}

bx_status bx_temp_close(int fd)
{
    /* Do not retry EINTR here: the descriptor is already released. */
    return close(fd) && errno != EINTR ? BX_TEMP : BX_OK;
}
