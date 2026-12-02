// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/net/Socket.h
//  Layer:  Network (POSIX sockets)
//
//  What this file does
//  -------------------
//  Plain TCP for IRC, DCC, the MCP HTTP server and the AI HTTP client:
//    - connectTcp / listenTcp / acceptTcp (IPv4 and IPv6, non-blocking);
//    - LineConn: a non-blocking connection that splits what arrives into
//      lines (CR LF or LF) and queues what is sent;
//    - Loop and Pollable: one poll() over every socket of every part of the
//      program (servers, DCC, MCP, stdin), then each part does its work.
//  No TLS: IRCx speaks plain TCP and documents a local TLS tunnel instead.
// ============================================================================
#ifndef IRCX_NET_SOCKET_H
#define IRCX_NET_SOCKET_H

#include <cstdint>
#include <string>
#include <vector>

struct pollfd;

namespace ircx {
namespace net {

// Starts a connection (non-blocking unless `blocking`); returns the socket or
// -1 with `error`.  A non-blocking connect completes later: see LineConn.
int connectTcp(const std::string& host, int port, std::string& error, bool blocking = false, double timeoutSeconds = 10);
// Listens on bindAddress:port (port 0: any free port, put in *actualPort).
int listenTcp(const std::string& bindAddress, int port, std::string& error, int* actualPort = 0);
// Accepts one pending client (non-blocking); -1 when none.  *peer: "ip:port".
int acceptTcp(int listenFd, std::string* peer = 0);
void closeFd(int& fd);
bool setNonBlocking(int fd);
std::string localAddress(int fd);  // the address this side of a socket uses
std::string peerAddress(int fd);
// DCC addresses: dotted IPv4 <-> the 32-bit number in network order.
std::uint32_t ipv4ToNumber(const std::string& dotted);
std::string numberToIpv4(std::uint32_t n);
// Waits until fd is readable (or writable) for at most `seconds`.
bool waitFd(int fd, bool forWrite, double seconds);
// Blocking whole-buffer write with a timeout.
bool writeAll(int fd, const std::string& data, double timeoutSeconds, std::string& error);

class LineConn {
public:
    LineConn() : fd_(-1), connecting_(false), maxLine_(16384) {}
    ~LineConn() { close(); }
    void attach(int fd, bool connecting);
    void close();
    bool open() const { return fd_ >= 0; }
    bool connecting() const { return connecting_; }
    int fd() const { return fd_; }
    // Queues a line (CR LF added).
    void sendLine(const std::string& line) { out_ += line + "\r\n"; }
    void sendRaw(const std::string& bytes) { out_ += bytes; }
    // Non-blocking work: finishes the connect, writes what is queued, reads
    // whole lines into `lines`.  False when the connection failed or closed
    // (`error` says why; "" for a clean close).
    bool process(std::vector<std::string>& lines, std::string& error);
    // Whether there is something to write (poll for POLLOUT).
    bool wantsWrite() const { return connecting_ || !out_.empty(); }
    std::size_t queued() const { return out_.size(); }

private:
    LineConn(const LineConn&);
    LineConn& operator=(const LineConn&);
    int fd_;
    bool connecting_;
    std::string in_, out_;
    std::size_t maxLine_;
};

// Something with sockets that the main loop polls.
class Pollable {
public:
    virtual ~Pollable() {}
    // Adds the descriptors to wait on (events: POLLIN, plus POLLOUT when writing).
    virtual void pollFds(std::vector<pollfd>& fds) = 0;
    // Does the work: reads, writes, timers.  Called after every poll().
    virtual void process(double now) = 0;
};

class Loop {
public:
    void add(Pollable* p);
    void remove(Pollable* p);
    // One poll() over every Pollable (waiting at most timeoutMs), then process().
    void runOnce(int timeoutMs);

private:
    std::vector<Pollable*> parts_;
};

}  // namespace net
}  // namespace ircx

#endif
