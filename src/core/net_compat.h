// Small socket compatibility layer: WinSock on Windows, BSD sockets on Linux/macOS.
#pragma once
#include <mutex>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#endif

namespace cppterm {
namespace net {

#ifdef _WIN32
using socket_t = SOCKET;
inline socket_t invalidSocket() {
    return INVALID_SOCKET;
}
inline int closeSocket(socket_t s) {
    return closesocket(s);
}
inline int setNonBlocking(socket_t s, bool on) {
    u_long v = on ? 1 : 0;
    return ioctlsocket(s, FIONBIO, &v);
}
inline bool wouldBlock() {
    int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK;
}
inline bool connectInProgress() {
    return WSAGetLastError() == WSAEWOULDBLOCK;
}
inline int lastConnectResult() {
    return SOCKET_ERROR;
}
inline int selectSockets(fd_set* r, fd_set* w, fd_set* e, timeval* tv) {
    return select(0, r, w, e, tv);
}
inline void globalInit() {
    static std::once_flag once;
    std::call_once(once, []() {
        WSADATA wsa;
        WSAStartup(MAKEWORD(2, 2), &wsa);
    });
}
inline void closeFd(socket_t s) {
    closesocket(s);
}
#else
using socket_t = int;
inline socket_t invalidSocket() {
    return -1;
}
inline int closeSocket(socket_t s) {
    return ::close(s);
}
inline int setNonBlocking(socket_t s, bool on) {
    int fl = fcntl(s, F_GETFL, 0);
    if (fl < 0)
        return -1;
    fl = on ? (fl | O_NONBLOCK) : (fl & ~O_NONBLOCK);
    return fcntl(s, F_SETFL, fl);
}
inline bool wouldBlock() {
    return errno == EAGAIN || errno == EWOULDBLOCK;
}
inline bool connectInProgress() {
    return errno == EINPROGRESS || errno == EWOULDBLOCK;
}
inline int lastConnectResult() {
    return -1;
}
inline int selectSockets(fd_set* r, fd_set* w, fd_set* e, timeval* tv) {
    int nfds = 0;
    for (int fd = 0; fd < FD_SETSIZE; ++fd) {
        if ((r && FD_ISSET(fd, r)) || (w && FD_ISSET(fd, w)) || (e && FD_ISSET(fd, e)))
            nfds = fd + 1;
    }
    return select(nfds, r, w, e, tv);
}
inline void globalInit() {}
inline void closeFd(socket_t s) {
    ::close(s);
}
#endif

}  // namespace net
}  // namespace cppterm
