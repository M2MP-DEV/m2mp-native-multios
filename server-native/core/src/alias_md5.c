/* SPDX-License-Identifier: MIT */
/*
 * Exports the libmd-style MD5 function names used by game servers of this kind on top of m2_md5,
 * so an engine's own md5 source file can be dropped from its build (integration point ES1).
 * The engine's MD5_CTX has the same size as m2_md5_ctx (16 + 8 + 64 bytes) and is passed through opaquely.
 */
#include "m2native/md5.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

M2_EXTERN_C_BEGIN

void MD5Init(void *ctx) { m2_md5_init((m2_md5_ctx *) ctx); }
void MD5Update(void *ctx, const unsigned char *buf, unsigned len) { m2_md5_update((m2_md5_ctx *) ctx, buf, len); }
void MD5Final(unsigned char digest[16], void *ctx) { m2_md5_final(digest, (m2_md5_ctx *) ctx); }

static char *to_hex(const unsigned char d[16], char *buf)
{
    static const char digits[] = "0123456789abcdef";
    int i;

    if (!buf)
        buf = (char *) malloc(33);
    if (!buf)
        return NULL;
    for (i = 0; i < 16; ++i) {
        buf[i * 2] = digits[d[i] >> 4];
        buf[i * 2 + 1] = digits[d[i] & 15];
    }
    buf[32] = '\0';
    return buf;
}

char *MD5End(void *ctx, char *buf)
{
    unsigned char d[16];

    m2_md5_final(d, (m2_md5_ctx *) ctx);
    return to_hex(d, buf);
}

char *lutil_md5_data(const unsigned char *data, unsigned int len, char *buf)
{
    m2_md5_ctx c;
    unsigned char d[16];

    m2_md5_init(&c);
    m2_md5_update(&c, data, len);
    m2_md5_final(d, &c);
    return to_hex(d, buf);
}

char *lutil_md5_file(const char *filename, char *buf)
{
    m2_md5_ctx c;
    unsigned char d[16];
    unsigned char chunk[4096];
    size_t n;
    FILE *f = fopen(filename, "rb");

    if (!f)
        return NULL;
    m2_md5_init(&c);
    while ((n = fread(chunk, 1, sizeof(chunk), f)) > 0)
        m2_md5_update(&c, chunk, n);
    fclose(f);
    m2_md5_final(d, &c);
    return to_hex(d, buf);
}

M2_EXTERN_C_END
