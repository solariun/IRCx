// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/net/Http.cpp
//  Layer:  Network (HTTP/1.1)
//
//  What this file does
//  -------------------
//  Http.h: the URL parser, request and response parsers (chunked bodies
//  included), the blocking client and the non-blocking server.
// ============================================================================
#include "net/Http.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>

#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include "util/Strings.h"

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

namespace ircx {
namespace net {

namespace {

std::string findHeader(const Headers& h, const std::string& name) {
    for (std::size_t i = 0; i < h.size(); ++i)
        if (iequals(h[i].first, name)) return h[i].second;
    return std::string();
}

// Splits "Name: value" lines after the first line; false when malformed.
bool parseHeaderLines(const std::string& block, std::string& first, Headers& headers) {
    std::vector<std::string> lines = split(block, '\n', true);
    if (lines.empty()) return false;
    for (std::size_t i = 0; i < lines.size(); ++i)
        if (!lines[i].empty() && lines[i][lines[i].size() - 1] == '\r') lines[i].erase(lines[i].size() - 1);
    first = lines[0];
    for (std::size_t i = 1; i < lines.size(); ++i) {
        if (lines[i].empty()) continue;
        const std::size_t colon = lines[i].find(':');
        if (colon == std::string::npos || colon == 0) return false;
        headers.push_back(std::make_pair(trim(lines[i].substr(0, colon)), trim(lines[i].substr(colon + 1))));
    }
    return true;
}

// Decodes a chunked body starting at buffer[at]; Incomplete until the last chunk.
ParseState dechunk(const std::string& buffer, std::size_t at, std::string& body, std::string& error) {
    body.clear();
    for (;;) {
        const std::size_t nl = buffer.find("\r\n", at);
        if (nl == std::string::npos) return ParseState::Incomplete;
        const std::string sizeLine = buffer.substr(at, nl - at);
        char* end = 0;
        const unsigned long n = std::strtoul(sizeLine.c_str(), &end, 16);
        if (end == sizeLine.c_str()) {
            error = "bad chunk size";
            return ParseState::Bad;
        }
        at = nl + 2;
        if (n == 0) return ParseState::Complete;  // trailers ignored
        if (buffer.size() < at + n + 2) return ParseState::Incomplete;
        body.append(buffer, at, n);
        at += n + 2;
    }
}

}  // namespace

std::string HttpRequest::header(const std::string& name) const { return findHeader(headers, name); }
std::string HttpResponse::header(const std::string& name) const { return findHeader(headers, name); }

bool Url::parse(const std::string& url, Url& out, std::string& error) {
    std::string rest;
    if (startsWith(lower(url), "http://")) {
        out.scheme = "http";
        rest = url.substr(7);
    } else if (startsWith(lower(url), "https://")) {
        error = "https is not built in (no TLS library): run a local TLS tunnel (README, \"TLS through stunnel\") and use http://127.0.0.1:PORT";
        return false;
    } else {
        error = "not an http:// URL: " + url;
        return false;
    }
    const std::size_t slash = rest.find('/');
    std::string hostPort = slash == std::string::npos ? rest : rest.substr(0, slash);
    out.path = slash == std::string::npos ? "/" : rest.substr(slash);
    out.port = 80;
    if (!hostPort.empty() && hostPort[0] == '[') {  // [ipv6]:port
        const std::size_t close = hostPort.find(']');
        if (close == std::string::npos) {
            error = "bad URL host";
            return false;
        }
        out.host = hostPort.substr(1, close - 1);
        if (close + 1 < hostPort.size() && hostPort[close + 1] == ':') out.port = std::atoi(hostPort.c_str() + close + 2);
    } else {
        const std::size_t colon = hostPort.rfind(':');
        out.host = colon == std::string::npos ? hostPort : hostPort.substr(0, colon);
        if (colon != std::string::npos) out.port = std::atoi(hostPort.c_str() + colon + 1);
    }
    if (out.host.empty() || out.port <= 0 || out.port > 65535) {
        error = "bad URL: " + url;
        return false;
    }
    return true;
}

ParseState parseRequest(const std::string& buffer, HttpRequest& out, std::size_t& consumed, std::string& error, std::size_t maxBody) {
    const std::size_t end = buffer.find("\r\n\r\n");
    if (end == std::string::npos) {
        if (buffer.size() > 65536) {
            error = "headers too large";
            return ParseState::Bad;
        }
        return ParseState::Incomplete;
    }
    std::string first;
    out = HttpRequest();
    if (!parseHeaderLines(buffer.substr(0, end), first, out.headers)) {
        error = "bad headers";
        return ParseState::Bad;
    }
    const std::vector<std::string> parts = words(first);
    if (parts.size() != 3 || !startsWith(parts[2], "HTTP/1.")) {
        error = "bad request line";
        return ParseState::Bad;
    }
    out.method = parts[0];
    out.path = parts[1];
    out.version = parts[2];
    const std::size_t bodyAt = end + 4;
    if (iequals(out.header("Transfer-Encoding"), "chunked")) {
        std::string body;
        const ParseState s = dechunk(buffer, bodyAt, body, error);
        if (s != ParseState::Complete) return s;
        if (body.size() > maxBody) {
            error = "body too large";
            return ParseState::Bad;
        }
        out.body = body;
        consumed = buffer.size();
        return ParseState::Complete;
    }
    const std::string cl = out.header("Content-Length");
    const std::size_t len = cl.empty() ? 0 : static_cast<std::size_t>(std::strtoul(cl.c_str(), 0, 10));
    if (len > maxBody) {
        error = "body too large";
        return ParseState::Bad;
    }
    if (buffer.size() < bodyAt + len) return ParseState::Incomplete;
    out.body = buffer.substr(bodyAt, len);
    consumed = bodyAt + len;
    return ParseState::Complete;
}

ParseState parseResponse(const std::string& buffer, bool closed, HttpResponse& out, std::string& error) {
    const std::size_t end = buffer.find("\r\n\r\n");
    if (end == std::string::npos) {
        if (closed) {
            error = buffer.empty() ? "the server closed the connection without answering" : "truncated answer";
            return ParseState::Bad;
        }
        return ParseState::Incomplete;
    }
    std::string first;
    out = HttpResponse();
    if (!parseHeaderLines(buffer.substr(0, end), first, out.headers)) {
        error = "bad answer headers";
        return ParseState::Bad;
    }
    const std::vector<std::string> parts = words(first, 3);
    if (parts.size() < 2 || !startsWith(parts[0], "HTTP/")) {
        error = "not an HTTP answer";
        return ParseState::Bad;
    }
    out.status = std::atoi(parts[1].c_str());
    out.reason = parts.size() > 2 ? parts[2] : std::string();
    const std::size_t bodyAt = end + 4;
    if (out.status == 204 || out.status == 304 || (out.status >= 100 && out.status < 200)) return ParseState::Complete;
    if (iequals(out.header("Transfer-Encoding"), "chunked")) {
        const ParseState s = dechunk(buffer, bodyAt, out.body, error);
        if (s == ParseState::Incomplete && closed) {
            error = "truncated chunked answer";
            return ParseState::Bad;
        }
        return s;
    }
    const std::string cl = out.header("Content-Length");
    if (!cl.empty()) {
        const std::size_t len = static_cast<std::size_t>(std::strtoul(cl.c_str(), 0, 10));
        if (buffer.size() < bodyAt + len) {
            if (closed) {
                error = "truncated answer";
                return ParseState::Bad;
            }
            return ParseState::Incomplete;
        }
        out.body = buffer.substr(bodyAt, len);
        return ParseState::Complete;
    }
    if (!closed) return ParseState::Incomplete;
    out.body = buffer.substr(bodyAt);
    return ParseState::Complete;
}

const char* reasonPhrase(int status) {
    switch (status) {
    case 200: return "OK";
    case 202: return "Accepted";
    case 204: return "No Content";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 406: return "Not Acceptable";
    case 413: return "Payload Too Large";
    case 415: return "Unsupported Media Type";
    case 500: return "Internal Server Error";
    default: return "Status";
    }
}

std::string formatResponse(const HttpResponse& r) {
    std::string out = "HTTP/1.1 " + std::to_string(r.status) + " " + (r.reason.empty() ? std::string(reasonPhrase(r.status)) : r.reason) + "\r\n";
    bool haveLength = false;
    for (std::size_t i = 0; i < r.headers.size(); ++i) {
        out += r.headers[i].first + ": " + r.headers[i].second + "\r\n";
        if (iequals(r.headers[i].first, "Content-Length")) haveLength = true;
    }
    if (!haveLength) out += "Content-Length: " + std::to_string(r.body.size()) + "\r\n";
    out += "Connection: close\r\n\r\n";
    return out + r.body;
}

bool httpRequest(const std::string& method, const std::string& url, const Headers& headers, const std::string& body, double timeoutSeconds,
                 HttpResponse& out, std::string& error) {
    Url u;
    if (!Url::parse(url, u, error)) return false;
    const double deadline = monotonicClock() + timeoutSeconds;
    int fd = connectTcp(u.host, u.port, error, true, std::min(timeoutSeconds, 15.0));
    if (fd < 0) return false;
    std::string req = method + " " + u.path + " HTTP/1.1\r\nHost: " + u.host + (u.port != 80 ? ":" + std::to_string(u.port) : std::string()) + "\r\n";
    bool haveType = false;
    for (std::size_t i = 0; i < headers.size(); ++i) {
        req += headers[i].first + ": " + headers[i].second + "\r\n";
        if (iequals(headers[i].first, "Content-Type")) haveType = true;
    }
    if (!body.empty() && !haveType) req += "Content-Type: application/json\r\n";
    if (!body.empty() || method == "POST" || method == "PUT") req += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    req += "Accept-Encoding: identity\r\nConnection: close\r\nUser-Agent: IRCx/0.1\r\n\r\n" + body;
    if (!writeAll(fd, req, timeoutSeconds, error)) {
        closeFd(fd);
        return false;
    }
    std::string in;
    char buf[16384];
    for (;;) {
        const double left = deadline - monotonicClock();
        if (left <= 0) {
            error = "no answer within " + toString(timeoutSeconds) + " s";
            closeFd(fd);
            return false;
        }
        if (!waitFd(fd, false, std::min(left, 1.0))) continue;
        const ssize_t n = ::recv(fd, buf, sizeof buf, 0);
        bool closed = false;
        if (n > 0) in.append(buf, static_cast<std::size_t>(n));
        else if (n == 0) closed = true;
        else if (errno == EAGAIN || errno == EINTR) continue;
        else {
            error = std::string("read failed: ") + std::strerror(errno);
            closeFd(fd);
            return false;
        }
        const ParseState s = parseResponse(in, closed, out, error);
        if (s == ParseState::Complete) {
            closeFd(fd);
            return true;
        }
        if (s == ParseState::Bad) {
            closeFd(fd);
            return false;
        }
        if (closed) {
            error = "connection closed early";
            closeFd(fd);
            return false;
        }
    }
}

// ---------------------------------------------------------------- HttpServer --

HttpServer::HttpServer() : listenFd_(-1), port_(0) {}
HttpServer::~HttpServer() { stop(); }

bool HttpServer::start(const std::string& bindAddress, int port, std::string& error) {
    stop();
    listenFd_ = listenTcp(bindAddress, port, error, &port_);
    return listenFd_ >= 0;
}

void HttpServer::stop() {
    closeFd(listenFd_);
    for (std::size_t i = 0; i < conns_.size(); ++i) closeFd(conns_[i].fd);
    conns_.clear();
}

void HttpServer::pollFds(std::vector<pollfd>& fds) {
    if (listenFd_ < 0) return;
    pollfd p;
    p.fd = listenFd_;
    p.events = POLLIN;
    p.revents = 0;
    fds.push_back(p);
    for (std::size_t i = 0; i < conns_.size(); ++i) {
        p.fd = conns_[i].fd;
        p.events = static_cast<short>(POLLIN | (conns_[i].out.empty() ? 0 : POLLOUT));
        fds.push_back(p);
    }
}

void HttpServer::process(double now) {
    if (listenFd_ < 0) return;
    for (;;) {
        std::string peer;
        const int fd = acceptTcp(listenFd_, &peer);
        if (fd < 0) break;
        Conn c;
        c.fd = fd;
        c.peer = peer;
        c.last = now;
        c.closing = false;
        conns_.push_back(c);
    }
    for (std::size_t i = 0; i < conns_.size(); ++i) {
        Conn& c = conns_[i];
        char buf[16384];
        for (;;) {
            const ssize_t n = ::recv(c.fd, buf, sizeof buf, 0);
            if (n > 0) {
                c.in.append(buf, static_cast<std::size_t>(n));
                c.last = now;
                continue;
            }
            if (n == 0) c.closing = c.out.empty();
            break;
        }
        if (c.out.empty() && !c.in.empty()) {
            HttpRequest req;
            std::size_t used = 0;
            std::string error;
            const ParseState s = parseRequest(c.in, req, used, error);
            if (s == ParseState::Complete) {
                req.peer = c.peer;
                c.in.erase(0, used);
                HttpResponse r;
                if (handler) r = handler(req);
                else r.status = 404;
                c.out = formatResponse(r);
            } else if (s == ParseState::Bad) {
                HttpResponse r;
                r.status = 400;
                r.body = error + "\n";
                c.out = formatResponse(r);
                c.in.clear();
            }
        }
        while (!c.out.empty()) {
            const ssize_t n = ::send(c.fd, c.out.data(), c.out.size(), MSG_NOSIGNAL);
            if (n > 0) {
                c.out.erase(0, static_cast<std::size_t>(n));
                c.last = now;
                if (c.out.empty()) c.closing = true;  // Connection: close
                continue;
            }
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) break;
            c.closing = true;
            c.out.clear();
            break;
        }
        if (now - c.last > 30) c.closing = true;
    }
    for (std::size_t i = conns_.size(); i-- > 0;)
        if (conns_[i].closing) {
            closeFd(conns_[i].fd);
            conns_.erase(conns_.begin() + static_cast<long>(i));
        }
}

}  // namespace net
}  // namespace ircx
