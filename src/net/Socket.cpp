// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/net/Socket.cpp
//  Layer:  Network (POSIX sockets)
//
//  What this file does
//  -------------------
//  Socket.h on POSIX (Linux, macOS): getaddrinfo, non-blocking sockets,
//  poll(2).  SIGPIPE is avoided per write (MSG_NOSIGNAL / SO_NOSIGPIPE).
// ============================================================================
#include "net/Socket.h"

#include <algorithm>
#include <cerrno>
#include <cstring>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#include "util/Strings.h"

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

namespace ircx {
namespace net {

namespace {

void noSigPipe(int fd) {
#ifdef SO_NOSIGPIPE
    int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#else
    (void)fd;
#endif
}

std::string addrText(const sockaddr* sa) {
    char host[INET6_ADDRSTRLEN] = {0};
    if (sa->sa_family == AF_INET) {
        const sockaddr_in* in = reinterpret_cast<const sockaddr_in*>(sa);
        ::inet_ntop(AF_INET, &in->sin_addr, host, sizeof host);
    } else if (sa->sa_family == AF_INET6) {
        const sockaddr_in6* in = reinterpret_cast<const sockaddr_in6*>(sa);
        ::inet_ntop(AF_INET6, &in->sin6_addr, host, sizeof host);
        if (std::strncmp(host, "::ffff:", 7) == 0) return host + 7;  // an IPv4 address mapped into IPv6
    }
    return host;
}

int portOf(const sockaddr* sa) {
    if (sa->sa_family == AF_INET) return ntohs(reinterpret_cast<const sockaddr_in*>(sa)->sin_port);
    if (sa->sa_family == AF_INET6) return ntohs(reinterpret_cast<const sockaddr_in6*>(sa)->sin6_port);
    return 0;
}

}  // namespace

bool setNonBlocking(int fd) {
    const int flags = ::fcntl(fd, F_GETFL, 0);
    return flags >= 0 && ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

void closeFd(int& fd) {
    if (fd >= 0) ::close(fd);
    fd = -1;
}

bool waitFd(int fd, bool forWrite, double seconds) {
    pollfd p;
    p.fd = fd;
    p.events = static_cast<short>(forWrite ? POLLOUT : POLLIN);
    p.revents = 0;
    const int r = ::poll(&p, 1, static_cast<int>(seconds * 1000));
    return r > 0;
}

int connectTcp(const std::string& host, int port, std::string& error, bool blocking, double timeoutSeconds) {
    addrinfo hints;
    std::memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = 0;
    const std::string service = std::to_string(port);
    const int rc = ::getaddrinfo(host.c_str(), service.c_str(), &hints, &res);
    if (rc != 0) {
        error = "cannot resolve " + host + ": " + ::gai_strerror(rc);
        return -1;
    }
    int fd = -1;
    error = "no address for " + host;
    for (addrinfo* a = res; a; a = a->ai_next) {
        fd = ::socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0) continue;
        noSigPipe(fd);
        setNonBlocking(fd);
        int r = ::connect(fd, a->ai_addr, a->ai_addrlen);
        if (r == 0) break;
        if (errno == EINPROGRESS) {
            if (!blocking && !a->ai_next) break;  // the last address: let the caller finish it
            if (waitFd(fd, true, blocking ? timeoutSeconds : 3)) {
                int err = 0;
                socklen_t len = sizeof err;
                ::getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
                if (err == 0) break;
                error = "cannot connect to " + host + ":" + service + ": " + std::strerror(err);
            } else error = "cannot connect to " + host + ":" + service + ": timed out";
        } else error = "cannot connect to " + host + ":" + service + ": " + std::strerror(errno);
        ::close(fd);
        fd = -1;
    }
    ::freeaddrinfo(res);
    if (fd >= 0) {
        int one = 1;
        ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        error.clear();
    }
    return fd;
}

int listenTcp(const std::string& bindAddress, int port, std::string& error, int* actualPort) {
    addrinfo hints;
    std::memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;
    addrinfo* res = 0;
    const std::string service = std::to_string(port);
    const int rc = ::getaddrinfo(bindAddress.empty() ? 0 : bindAddress.c_str(), service.c_str(), &hints, &res);
    if (rc != 0) {
        error = "cannot resolve " + bindAddress + ": " + ::gai_strerror(rc);
        return -1;
    }
    int fd = -1;
    for (addrinfo* a = res; a; a = a->ai_next) {
        fd = ::socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0) continue;
        int one = 1;
        ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        if (::bind(fd, a->ai_addr, a->ai_addrlen) == 0 && ::listen(fd, 16) == 0) break;
        error = "cannot listen on " + bindAddress + ":" + service + ": " + std::strerror(errno);
        ::close(fd);
        fd = -1;
    }
    ::freeaddrinfo(res);
    if (fd < 0) return -1;
    setNonBlocking(fd);
    if (actualPort) {
        sockaddr_storage ss;
        socklen_t len = sizeof ss;
        ::getsockname(fd, reinterpret_cast<sockaddr*>(&ss), &len);
        *actualPort = portOf(reinterpret_cast<sockaddr*>(&ss));
    }
    error.clear();
    return fd;
}

int acceptTcp(int listenFd, std::string* peer) {
    sockaddr_storage ss;
    socklen_t len = sizeof ss;
    const int fd = ::accept(listenFd, reinterpret_cast<sockaddr*>(&ss), &len);
    if (fd < 0) return -1;
    noSigPipe(fd);
    setNonBlocking(fd);
    if (peer) *peer = addrText(reinterpret_cast<sockaddr*>(&ss)) + ":" + std::to_string(portOf(reinterpret_cast<sockaddr*>(&ss)));
    return fd;
}

std::string localAddress(int fd) {
    sockaddr_storage ss;
    socklen_t len = sizeof ss;
    if (::getsockname(fd, reinterpret_cast<sockaddr*>(&ss), &len) != 0) return std::string();
    return addrText(reinterpret_cast<sockaddr*>(&ss));
}

std::string peerAddress(int fd) {
    sockaddr_storage ss;
    socklen_t len = sizeof ss;
    if (::getpeername(fd, reinterpret_cast<sockaddr*>(&ss), &len) != 0) return std::string();
    return addrText(reinterpret_cast<sockaddr*>(&ss));
}

std::uint32_t ipv4ToNumber(const std::string& dotted) {
    in_addr a;
    if (::inet_pton(AF_INET, dotted.c_str(), &a) != 1) return 0;
    return ntohl(a.s_addr);
}

std::string numberToIpv4(std::uint32_t n) {
    in_addr a;
    a.s_addr = htonl(n);
    char b[INET_ADDRSTRLEN];
    ::inet_ntop(AF_INET, &a, b, sizeof b);
    return b;
}

bool writeAll(int fd, const std::string& data, double timeoutSeconds, std::string& error) {
    std::size_t at = 0;
    const double end = monotonicClock() + timeoutSeconds;
    while (at < data.size()) {
        const ssize_t n = ::send(fd, data.data() + at, data.size() - at, MSG_NOSIGNAL);
        if (n > 0) {
            at += static_cast<std::size_t>(n);
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
            const double left = end - monotonicClock();
            if (left <= 0 || !waitFd(fd, true, left)) {
                error = "write timed out";
                return false;
            }
            continue;
        }
        error = std::string("write failed: ") + std::strerror(errno);
        return false;
    }
    return true;
}

// ------------------------------------------------------------------ LineConn --

void LineConn::attach(int fd, bool connecting) {
    close();
    fd_ = fd;
    connecting_ = connecting;
    in_.clear();
    out_.clear();
}

void LineConn::close() {
    closeFd(fd_);
    connecting_ = false;
}

bool LineConn::process(std::vector<std::string>& lines, std::string& error) {
    error.clear();
    if (fd_ < 0) return false;
    if (connecting_) {
        pollfd p;
        p.fd = fd_;
        p.events = POLLOUT;
        p.revents = 0;
        if (::poll(&p, 1, 0) <= 0) return true;
        int err = 0;
        socklen_t len = sizeof err;
        ::getsockopt(fd_, SOL_SOCKET, SO_ERROR, &err, &len);
        if (err) {
            error = std::string("cannot connect: ") + std::strerror(err);
            close();
            return false;
        }
        connecting_ = false;
    }
    while (!out_.empty()) {
        const ssize_t n = ::send(fd_, out_.data(), out_.size(), MSG_NOSIGNAL);
        if (n > 0) {
            out_.erase(0, static_cast<std::size_t>(n));
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) break;
        error = std::string("write failed: ") + std::strerror(errno);
        close();
        return false;
    }
    char buf[8192];
    for (;;) {
        const ssize_t n = ::recv(fd_, buf, sizeof buf, 0);
        if (n > 0) {
            in_.append(buf, static_cast<std::size_t>(n));
            continue;
        }
        if (n == 0) {
            // what is left without an end of line still counts as a line
            if (!in_.empty()) lines.push_back(in_);
            in_.clear();
            close();
            return false;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) break;
        error = std::string("read failed: ") + std::strerror(errno);
        close();
        return false;
    }
    std::size_t start = 0, nl;
    while ((nl = in_.find('\n', start)) != std::string::npos) {
        std::size_t end = nl;
        if (end > start && in_[end - 1] == '\r') --end;
        lines.push_back(in_.substr(start, end - start));
        start = nl + 1;
    }
    in_.erase(0, start);
    if (in_.size() > maxLine_) {  // a line that never ends: keep the start
        lines.push_back(in_);
        in_.clear();
    }
    return true;
}

// ---------------------------------------------------------------------- Loop --

void Loop::add(Pollable* p) {
    if (std::find(parts_.begin(), parts_.end(), p) == parts_.end()) parts_.push_back(p);
}

void Loop::remove(Pollable* p) { parts_.erase(std::remove(parts_.begin(), parts_.end(), p), parts_.end()); }

void Loop::runOnce(int timeoutMs) {
    std::vector<pollfd> fds;
    const std::vector<Pollable*> parts = parts_;
    for (std::size_t i = 0; i < parts.size(); ++i) parts[i]->pollFds(fds);
    if (!fds.empty()) ::poll(&fds[0], static_cast<nfds_t>(fds.size()), timeoutMs);
    else if (timeoutMs > 0) ::poll(0, 0, timeoutMs);
    const double now = monotonicClock();
    for (std::size_t i = 0; i < parts.size(); ++i)
        if (std::find(parts_.begin(), parts_.end(), parts[i]) != parts_.end()) parts[i]->process(now);
}

}  // namespace net
}  // namespace ircx
