/* SPDX-License-Identifier: MIT */
/* Functions some systems lack. Include after <string.h>; strlcpy and strlcat are mapped only where missing. */
#ifndef M2NATIVE_COMPAT_H
#define M2NATIVE_COMPAT_H

#include <stddef.h>
#include <string.h>
#include "platform_switch.h"

M2_EXTERN_C_BEGIN
size_t m2_strlcpy(char *dst, const char *src, size_t size);
size_t m2_strlcat(char *dst, const char *src, size_t size);
M2_EXTERN_C_END

#if defined(M2_OS_WINDOWS)
#define M2_NEED_STRLCPY 1
#elif defined(__GLIBC__)
#if !__GLIBC_PREREQ(2, 38)
#define M2_NEED_STRLCPY 1
#endif
#endif

#if defined(M2_NEED_STRLCPY)
#define strlcpy m2_strlcpy
#define strlcat m2_strlcat
#endif

#endif
