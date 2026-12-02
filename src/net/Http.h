// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/net/Http.h
//  Layer:  Network (HTTP/1.1)
//
//  What this file does
//  -------------------
//  Just enough HTTP/1.1 over plain TCP for two jobs:
//    - httpRequest(): the client the AI assistant uses for an OpenAI-
//      compatible API (one request per connection, Content-Length or
//      chunked answers, a deadline for the whole exchange);
//    - HttpServer: the MCP Streamable HTTP transport (a Pollable in the
//      main loop; one request per connection, bodies up to 4 MB, idle
//      connections closed after 30 s).
//  "https://" is refused with a pointer to the README's TLS tunnel section.
// ============================================================================
#ifndef IRCX_NET_HTTP_H
#define IRCX_NET_HTTP_H

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "net/Socket.h"

namespace ircx {
namespace net {

typedef std::vector<std::pair<std::string, std::string> > Headers;

struct HttpRequest {
    std::string method, path, version;
    Headers headers;
    std::string body;
    std::string peer;
    std::string header(const std::string& name) const;  // case-insensitive; "" when absent
};

struct HttpResponse {
    HttpResponse() : status(0) {}
    int status;
    std::string reason;
    Headers headers;
    std::string body;
    std::string header(const std::string& name) const;
};

struct Url {
    std::string scheme, host, path;
    int port;
    // http://host[:port][/path]; false (with error) for anything else.
    static bool parse(const std::string& url, Url& out, std::string& error);
};

// One request, waiting at most timeoutSeconds in all.
bool httpRequest(const std::string& method, const std::string& url, const Headers& headers, const std::string& body, double timeoutSeconds,
                 HttpResponse& out, std::string& error);

enum class ParseState { Incomplete, Complete, Bad };
// Parses a request at the start of `buffer`; on Complete, *consumed bytes were used.
ParseState parseRequest(const std::string& buffer, HttpRequest& out, std::size_t& consumed, std::string& error, std::size_t maxBody = 4u << 20);
// Parses a response (Content-Length, chunked, or to the end when `closed`).
ParseState parseResponse(const std::string& buffer, bool closed, HttpResponse& out, std::string& error);
std::string formatResponse(const HttpResponse& r);
const char* reasonPhrase(int status);

class HttpServer : public Pollable {
public:
    HttpServer();
    ~HttpServer();
    bool start(const std::string& bindAddress, int port, std::string& error);
    void stop();
    bool running() const { return listenFd_ >= 0; }
    int port() const { return port_; }
    std::function<HttpResponse(const HttpRequest&)> handler;
    void pollFds(std::vector<pollfd>& fds);
    void process(double now);

private:
    struct Conn {
        int fd;
        std::string in, out, peer;
        double last;
        bool closing;
    };
    int listenFd_, port_;
    std::vector<Conn> conns_;
};

}  // namespace net
}  // namespace ircx

#endif
