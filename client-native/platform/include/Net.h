// SPDX-License-Identifier: MIT
#pragma once
// Platform::Net: non-blocking TCP for the client, one interface for every
// system. Backends: Winsock (Windows) and BSD sockets (Linux, macOS, iOS,
// Android), both in Net.cpp. Calls behave like the Berkeley functions of the
// same name; the system differences live here:
//   - readiness: poll() on POSIX, select() on Winsock
//   - connect() on a non-blocking socket: EINPROGRESS (POSIX) vs WSAEWOULDBLOCK
//   - send() to a closed peer: SIGPIPE ends the process on POSIX unless suppressed
#include <cstdint>

struct sockaddr;

namespace Platform
{
	namespace Net
	{
#if defined(_WIN32)
		typedef std::uintptr_t Socket;	// SOCKET
#else
		typedef int Socket;
#endif
		const Socket c_InvalidSocket = static_cast<Socket>(~static_cast<Socket>(0));	// INVALID_SOCKET, -1

		bool Startup();
		void Cleanup();

		// writes the address of a dotted IPv4 text ("127.0.0.1") and a port into out (at least 16 bytes, a sockaddr_in)
		// for ConnectStart; returns its size, 0 for a text that is not such an address
		int Ipv4Address(const char* dotted, unsigned short port, void* out, int outSize);

		Socket OpenTcp();	// non-blocking; c_InvalidSocket on failure
		void Close(Socket s);
		// true: connected or still connecting (wait for Wait(..., writable))
		bool ConnectStart(Socket s, const sockaddr* addr, int addrLen);
#if !defined(_WIN32)
		// after Wait reports writable: SO_ERROR confirms the connection result
		bool ConnectSucceeded(Socket s);
#endif

		int Send(Socket s, const void* data, int size);	// like send(): bytes, or -1
		int Recv(Socket s, void* data, int size);		// like recv(): bytes, 0 closed, -1

		// after Send/Recv returned -1: only "try again later", not a failure
		bool LastErrorWouldBlock();
		void SetLastErrorAborted();

		// waits up to timeoutUs; readable/writable may be null. false on error
		bool Wait(Socket s, bool* readable, bool* writable, long timeoutUs);
	}
}
