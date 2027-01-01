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
// 길이를 int 로, 기다리는 시간을 밀리초로 주는 윈도우의 모양도 받는다
#define SO_EXCLUSIVEADDRUSE SO_KEEPALIVE  // 맥은 SO_REUSEADDR 를 켜지 않으면 본래 혼자 쓴다. 해가 없는 것을 대신 켠다
inline int getsockname(int s, sockaddr* out, int* n) { socklen_t k = socklen_t(*n); const int r = getsockname(s, out, &k); return *n = int(k), r; }
inline int getsockopt(int s, int level, int name, char* out, int* n) { socklen_t k = socklen_t(*n); const int r = getsockopt(s, level, name, static_cast<void*>(out), &k); return *n = int(k), r; }
inline ssize_t recvfrom(int s, void* to, int n, int flags, sockaddr* from, int* size) { socklen_t k = socklen_t(*size); const ssize_t r = recvfrom(s, to, std::size_t(n), flags, from, &k); return *size = int(k), r; }
inline const char* InetNtopA(int family, const void* in, char* out, std::size_t n) { return inet_ntop(family, in, out, socklen_t(n)); }
inline int select(int, fd_set* r, fd_set* w, fd_set* e, const timeval* t) { timeval copy = t ? *t : timeval{}; return select(FD_SETSIZE, r, w, e, t ? &copy : nullptr); }
inline int setsockopt(int s, int level, int name, const char* v, std::size_t n) {
    if (level == SOL_SOCKET && (name == SO_RCVTIMEO || name == SO_SNDTIMEO) && n == sizeof(DWORD)) {
        const DWORD ms = *reinterpret_cast<const DWORD*>(v);
        const timeval t{time_t(ms / 1000), suseconds_t(ms % 1000 * 1000)};
        return setsockopt(s, level, name, static_cast<const void*>(&t), socklen_t(sizeof t));
    }
    return setsockopt(s, level, name, static_cast<const void*>(v), socklen_t(n));
}
