#pragma once
// 맥의 빌드에서만: 윈도우의 소켓 이름들을 BSD 소켓으로
#include <windows.h>
#include <arpa/inet.h>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
using SOCKET = int;
using u_long = unsigned long;
using WSAPOLLFD = pollfd;
struct WSADATA {};
constexpr int INVALID_SOCKET = -1, SOCKET_ERROR = -1, SD_BOTH = SHUT_RDWR, SD_SEND = SHUT_WR, SD_RECEIVE = SHUT_RD;
#define MAKEWORD(a, b) ((a) | (b) << 8)
#define WSAECONNREFUSED ECONNREFUSED
#define WSAECONNRESET ECONNRESET
#define WSAECONNABORTED ECONNABORTED
#define WSAETIMEDOUT ETIMEDOUT
#define WSAENETUNREACH ENETUNREACH
#define WSAEHOSTUNREACH EHOSTUNREACH
#define WSAEADDRNOTAVAIL EADDRNOTAVAIL
#define WSAEWOULDBLOCK EINPROGRESS
#define WSAEMSGSIZE EMSGSIZE
#define WSAEINTR EINTR
inline int WSAStartup(int, WSADATA*) { static const bool quiet = (signal(SIGPIPE, SIG_IGN), true); return !quiet; }  // 끊긴 소켓에 쓰면 프로그램이 꺼지는 것을 막는다
inline int WSACleanup() { return 0; }
inline int WSAGetLastError() { return errno == EWOULDBLOCK ? EINPROGRESS : errno; }
inline int WSAPoll(WSAPOLLFD* fds, unsigned n, int ms) { return poll(fds, nfds_t(n), ms); }
inline int closesocket(SOCKET s) { return close(s); }
inline int ioctlsocket(SOCKET s, unsigned long what, u_long* on) { int v = int(*on); return ioctl(s, what, &v); }
