// SPDX-License-Identifier: MIT
#pragma once
// Non-Windows build: Winsock names on top of BSD sockets (Linux, macOS).
// The client uses the plain Berkeley subset (non-blocking TCP, select); on
// POSIX that is the native API, so the mapping is one line each.
#include "WinCompat.h"
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

typedef int SOCKET;
#define INVALID_SOCKET (-1)
#define SOCKET_ERROR (-1)
typedef struct sockaddr SOCKADDR, *PSOCKADDR, *LPSOCKADDR;
typedef struct sockaddr_in SOCKADDR_IN, *PSOCKADDR_IN, *LPSOCKADDR_IN;
typedef struct in_addr IN_ADDR, *PIN_ADDR, *LPIN_ADDR;
typedef struct hostent HOSTENT, *PHOSTENT, *LPHOSTENT;
typedef struct timeval TIMEVAL;

#define WSAEWOULDBLOCK EWOULDBLOCK
#define WSAEINPROGRESS EINPROGRESS
#define WSAEALREADY EALREADY
#define WSAECONNABORTED ECONNABORTED
#define WSAECONNRESET ECONNRESET
#define WSAECONNREFUSED ECONNREFUSED
#define WSAENOTCONN ENOTCONN
#define WSAETIMEDOUT ETIMEDOUT
#define WSAEISCONN EISCONN
#define WSAEINTR EINTR
#define SD_RECEIVE SHUT_RD
#define SD_SEND SHUT_WR
#define SD_BOTH SHUT_RDWR

typedef struct WSAData { WORD wVersion, wHighVersion; char szDescription[257], szSystemStatus[129]; } WSADATA, *LPWSADATA;
inline int WSAStartup(WORD version, LPWSADATA data)
{
	if (data) { memset(data, 0, sizeof(*data)); data->wVersion = data->wHighVersion = version; }
	return 0;
}
inline int WSACleanup() { return 0; }
inline int WSAGetLastError() { return errno; }
inline void WSASetLastError(int e) { errno = e; }
inline int closesocket(SOCKET s) { return close(s); }
// FIONBIO is the only request the client sends; FIONREAD maps 1:1 as well
inline int ioctlsocket(SOCKET s, long cmd, ULONG* arg)	// ULONG: 32 bit like Windows u_long
{
	if (cmd == (long)FIONBIO)
	{
		int fl = fcntl(s, F_GETFL, 0);
		if (fl < 0) return SOCKET_ERROR;
		return fcntl(s, F_SETFL, *arg ? (fl | O_NONBLOCK) : (fl & ~O_NONBLOCK)) < 0 ? SOCKET_ERROR : 0;
	}
	int v = 0;
	int r = ioctl(s, (unsigned long)cmd, &v);
	*arg = (ULONG)v;
	return r;
}
