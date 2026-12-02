/* SPDX-License-Identifier: MIT */
/* Central platform switches for the m2native server core. */
#ifndef M2NATIVE_PLATFORM_SWITCH_H
#define M2NATIVE_PLATFORM_SWITCH_H

/* Version of the public C interface of this core. Raised on incompatible changes. */
#define M2NATIVE_API_VERSION 1

#if defined(_WIN32)
#define M2_OS_WINDOWS 1
#elif defined(__APPLE__)
#define M2_OS_MACOS 1
#elif defined(__linux__)
#define M2_OS_LINUX 1
#elif defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__) || defined(__DragonFly__)
#define M2_OS_BSD 1
#endif

#if defined(M2_OS_WINDOWS)
#define M2_POLL_WSAPOLL 1
#elif defined(M2_OS_LINUX)
#define M2_POLL_EPOLL 1
#elif defined(M2_OS_MACOS) || defined(M2_OS_BSD)
#define M2_POLL_KQUEUE 1
#endif

#if defined(__cplusplus)
#define M2_EXTERN_C_BEGIN extern "C" {
#define M2_EXTERN_C_END }
#else
#define M2_EXTERN_C_BEGIN
#define M2_EXTERN_C_END
#endif

#endif
