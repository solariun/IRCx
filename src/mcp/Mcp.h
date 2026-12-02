// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/mcp/Mcp.h
//  Layer:  Services (Model Context Protocol server)
//
//  What this file does
//  -------------------
//  An MCP server so an AI (Claude Desktop, an IDE, any MCP client) can
//  administer the running client: JSON-RPC 2.0 with the methods
//  initialize, ping, tools/list, tools/call, resources/list,
//  resources/templates/list, resources/read, prompts/list, logging/setLevel
//  and the notifications (ignored).  Protocol versions 2025-06-18,
//  2025-03-26 and 2024-11-05 (the client's when it is one of these).
//
//  Two transports:
//    McpStdio   newline-delimited JSON on stdin / stdout (ircx mcp);
//    McpHttp    Streamable HTTP: POST /mcp with one message or a batch,
//               answered as application/json (202 for notifications);
//               Mcp-Session-Id issued at initialize and checked when sent;
//               GET /mcp 405 (no server-initiated stream); DELETE ends a
//               session; an Origin that is not localhost is refused (DNS
//               rebinding); with mcp.token, "Authorization: Bearer TOKEN".
//  Both are net::Pollables in the client's main loop, so tools run on the
//  client's thread.
// ============================================================================
#ifndef IRCX_MCP_MCP_H
#define IRCX_MCP_MCP_H

#include <set>
#include <string>

#include "json/Json.h"
#include "net/Http.h"
#include "net/Socket.h"
#include "tools/Tools.h"

namespace ircx {

class McpServer {
public:
    McpServer(Tools& tools, Settings& settings);
    // One message or a batch (text) in; the answer (text), or "" when there
    // is nothing to answer (notifications only).
    std::string handle(const std::string& text);
    Json handleOne(const Json& message, bool& respond);
    net::HttpResponse handleHttp(const net::HttpRequest& r);
    static const char* latestVersion() { return "2025-06-18"; }
    std::function<void(const std::string&)> onLog;  // "tools/call send_message" ...

private:
    Json error(const Json& id, int code, const std::string& message);
    Tools& tools_;
    Settings& settings_;
    std::set<std::string> sessions_;
    std::string version_;
};

class McpStdio : public net::Pollable {
public:
    McpStdio(McpServer& server, int inFd = 0, int outFd = 1);
    bool finished() const { return eof_; }  // stdin closed
    void pollFds(std::vector<pollfd>& fds);
    void process(double now);

private:
    McpServer& server_;
    int in_, out_;
    std::string buf_;
    bool eof_;
};

class McpHttp : public net::Pollable {
public:
    explicit McpHttp(McpServer& server);
    bool start(const std::string& bindAddress, int port, std::string& error);
    void stop() { http_.stop(); }
    bool running() const { return http_.running(); }
    int port() const { return http_.port(); }
    void pollFds(std::vector<pollfd>& fds) { http_.pollFds(fds); }
    void process(double now) { http_.process(now); }

private:
    McpServer& server_;
    net::HttpServer http_;
};

}  // namespace ircx

#endif
