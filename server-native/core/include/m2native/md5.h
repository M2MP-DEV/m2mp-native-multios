/* SPDX-License-Identifier: MIT */
/* MD5 message digest (RFC 1321). For checksums of known files, not for security. */
#ifndef M2NATIVE_MD5_H
#define M2NATIVE_MD5_H

#include <stddef.h>
#include <stdint.h>
#include "platform_switch.h"

#define M2_MD5_DIGEST_SIZE 16

M2_EXTERN_C_BEGIN

typedef struct m2_md5_ctx {
    uint32_t state[4];
    uint32_t bits[2];
    unsigned char block[64];
} m2_md5_ctx;

void m2_md5_init(m2_md5_ctx *c);
void m2_md5_update(m2_md5_ctx *c, const void *data, size_t len);
void m2_md5_final(unsigned char digest[M2_MD5_DIGEST_SIZE], m2_md5_ctx *c);
/* Writes 32 lowercase hex characters and a terminator to out (33 bytes). */
void m2_md5_hex(const void *data, size_t len, char out[33]);

M2_EXTERN_C_END

#endif
