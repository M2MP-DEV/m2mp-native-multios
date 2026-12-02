/* SPDX-License-Identifier: MIT */
#include "m2native/compat.h"

size_t m2_strlcpy(char *dst, const char *src, size_t size)
{
    size_t len = 0;

    while (src[len])
        len++;
    if (size) {
        size_t n = len < size - 1 ? len : size - 1;

        memcpy(dst, src, n);
        dst[n] = '\0';
    }
    return len;
}

size_t m2_strlcat(char *dst, const char *src, size_t size)
{
    size_t have = 0;

    while (have < size && dst[have])
        have++;
    if (have == size)
        return size + strlen(src);
    return have + m2_strlcpy(dst + have, src, size - have);
}
