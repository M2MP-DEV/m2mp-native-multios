// SPDX-License-Identifier: MIT
// Platform::Net (see Net.h): Winsock and BSD backends.
#include "../include/Net.h"

#include <cstring>

#if defined(_WIN32)
#include <winsock2.h>
#else
#include <cerrno>
#include <climits>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#endif

namespace Platform
{
	namespace Net
	{
		int Ipv4Address(const char* dotted, unsigned short port, void* out, int outSize)
		{
			if (!dotted || !out || outSize < static_cast<int>(sizeof(sockaddr_in)))
				return 0;
			unsigned char ip[4];
			const char* p = dotted;
			for (int i = 0; i < 4; ++i)
			{
				if (*p < '0' || *p > '9')
					return 0;
				unsigned value = 0;
				for (int digits = 0; *p >= '0' && *p <= '9'; ++p)
				{
					value = value * 10 + static_cast<unsigned>(*p - '0');
					if (++digits > 3 || value > 255)
						return 0;
				}
				ip[i] = static_cast<unsigned char>(value);
				if (i < 3 && *p++ != '.')
					return 0;
			}
			if (*p)
				return 0;
			// sin_port and sin_addr are in network byte order: the bytes as written
			const unsigned char portBytes[2] = { static_cast<unsigned char>(port >> 8), static_cast<unsigned char>(port & 0xff) };
			sockaddr_in addr;
			std::memset(&addr, 0, sizeof(addr));
			addr.sin_family = AF_INET;
			std::memcpy(&addr.sin_port, portBytes, sizeof(portBytes));
			std::memcpy(&addr.sin_addr, ip, sizeof(ip));
			std::memcpy(out, &addr, sizeof(addr));
			return static_cast<int>(sizeof(addr));
		}

#if defined(_WIN32)
		bool Startup()
		{
			WSADATA data;
			return WSAStartup(MAKEWORD(1, 1), &data) == 0;
		}

		void Cleanup() { WSACleanup(); }

		Socket OpenTcp()
		{
			const SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
			if (s == INVALID_SOCKET)
				return c_InvalidSocket;
			u_long arg = 1;
			ioctlsocket(s, FIONBIO, &arg);
			return static_cast<Socket>(s);
		}

		void Close(Socket s) { closesocket(static_cast<SOCKET>(s)); }

		bool ConnectStart(Socket s, const sockaddr* addr, int addrLen)
		{
			return connect(static_cast<SOCKET>(s), addr, addrLen) != SOCKET_ERROR || WSAGetLastError() == WSAEWOULDBLOCK;
		}

		int Send(Socket s, const void* data, int size) { return send(static_cast<SOCKET>(s), static_cast<const char*>(data), size, 0); }
		int Recv(Socket s, void* data, int size) { return recv(static_cast<SOCKET>(s), static_cast<char*>(data), size, 0); }
		bool LastErrorWouldBlock() { return WSAGetLastError() == WSAEWOULDBLOCK; }
		void SetLastErrorAborted() { WSASetLastError(WSAECONNABORTED); }

		bool Wait(Socket s, bool* readable, bool* writable, long timeoutUs)
		{
			fd_set r, w;
			FD_ZERO(&r);
			FD_ZERO(&w);
			FD_SET(static_cast<SOCKET>(s), &r);
			FD_SET(static_cast<SOCKET>(s), &w);
			timeval tv = { timeoutUs / 1000000, timeoutUs % 1000000 };
			if (select(0, readable ? &r : nullptr, writable ? &w : nullptr, nullptr, &tv) == SOCKET_ERROR)
				return false;
			if (readable) *readable = FD_ISSET(static_cast<SOCKET>(s), &r) != 0;
			if (writable) *writable = FD_ISSET(static_cast<SOCKET>(s), &w) != 0;
			return true;
		}
#else
		bool Startup() { return true; }
		void Cleanup() {}

		Socket OpenTcp()
		{
			const int s = socket(AF_INET, SOCK_STREAM, 0);
			if (s < 0)
				return c_InvalidSocket;
			const int fl = fcntl(s, F_GETFL, 0);
			fcntl(s, F_SETFL, fl | O_NONBLOCK);
#if defined(SO_NOSIGPIPE)	// Apple: per socket; Linux uses MSG_NOSIGNAL in Send
			int on = 1;
			setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#endif
			return s;
		}

		void Close(Socket s) { close(s); }

		bool ConnectStart(Socket s, const sockaddr* addr, int addrLen)
		{
			return connect(s, addr, static_cast<socklen_t>(addrLen)) == 0 || errno == EINPROGRESS || errno == EWOULDBLOCK;
		}

		int Send(Socket s, const void* data, int size)
		{
#if defined(MSG_NOSIGNAL)
			return static_cast<int>(send(s, data, static_cast<size_t>(size), MSG_NOSIGNAL));
#else
			return static_cast<int>(send(s, data, static_cast<size_t>(size), 0));
#endif
		}

		int Recv(Socket s, void* data, int size)
		{
			int r;
			do
				r = static_cast<int>(recv(s, data, static_cast<size_t>(size), 0));
			while (r < 0 && errno == EINTR);
			return r;
		}

		bool ConnectSucceeded(Socket s)
		{
			int error = 0;
			socklen_t size = sizeof(error);
			return getsockopt(s, SOL_SOCKET, SO_ERROR, &error, &size) == 0 && error == 0;
		}

		bool LastErrorWouldBlock() { return errno == EWOULDBLOCK || errno == EAGAIN || errno == EINTR; }
		void SetLastErrorAborted() { errno = ECONNABORTED; }

		bool Wait(Socket s, bool* readable, bool* writable, long timeoutUs)
		{
			pollfd fd = { s, static_cast<short>((readable ? POLLIN : 0) | (writable ? POLLOUT : 0)), 0 };
			const long timeoutMs = timeoutUs / 1000 + (timeoutUs % 1000 != 0);
			if (poll(&fd, 1, static_cast<int>(timeoutMs > INT_MAX ? INT_MAX : timeoutMs)) < 0)
			{
				// a signal is not an error: nothing ready this time
				if (readable) *readable = false;
				if (writable) *writable = false;
				return errno == EINTR;
			}
			if (readable) *readable = (fd.revents & (POLLIN | POLLERR | POLLHUP)) != 0;
			if (writable) *writable = (fd.revents & (POLLOUT | POLLERR | POLLHUP)) != 0;
			return (fd.revents & POLLNVAL) == 0;
		}
#endif
	}
}
