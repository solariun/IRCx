// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/mcp/Mcp.cpp
//  Layer:  Services (Model Context Protocol server)
//
//  What this file does
//  -------------------
//  Mcp.h: the JSON-RPC dispatcher and the two transports.
// ============================================================================
#include "mcp/Mcp.h"

#include <cerrno>
#include <cstdio>
#include <random>

#include <poll.h>
#include <unistd.h>

#include "util/Strings.h"

namespace ircx {

namespace {

const char* kVersions[] = {"2025-06-18", "2025-03-26", "2024-11-05", 0};

std::string randomId() {
    std::random_device rd;
    char b[40];
    std::snprintf(b, sizeof b, "%08x%08x%08x%08x", rd(), rd(), rd(), rd());
    return b;
}

bool localOrigin(const std::string& origin) {
    if (origin.empty() || origin == "null") return true;
    net::Url u;
    std::string e;
    if (!net::Url::parse(startsWith(lower(origin), "https://") ? "http://" + origin.substr(8) : origin, u, e)) return false;
    const std::string h = lower(u.host);
    return h == "localhost" || h == "127.0.0.1" || h == "::1" || endsWith(h, ".localhost");
}

}  // namespace

McpServer::McpServer(Tools& tools, Settings& settings) : tools_(tools), settings_(settings), version_(latestVersion()) {}

Json McpServer::error(const Json& id, int code, const std::string& message) {
    Json e = Json::object(), out = Json::object();
    e.set("code", code).set("message", message);
    out.set("jsonrpc", "2.0").set("id", id).set("error", e);
    return out;
}

std::string McpServer::handle(const std::string& text) {
    std::string perr;
    const Json msg = Json::parse(text, perr);
    if (!perr.empty()) return error(Json(), -32700, "parse error: " + perr).dump();
    if (msg.isArray()) {
        if (!msg.size()) return error(Json(), -32600, "empty batch").dump();
        Json out = Json::array();
        for (std::size_t i = 0; i < msg.size(); ++i) {
            bool respond = false;
            const Json r = handleOne(msg[i], respond);
            if (respond) out.push(r);
        }
        return out.size() ? out.dump() : std::string();
    }
    bool respond = false;
    const Json r = handleOne(msg, respond);
    return respond ? r.dump() : std::string();
}

Json McpServer::handleOne(const Json& m, bool& respond) {
    respond = false;
    if (!m.isObject() || m["jsonrpc"].str() != "2.0") {
        respond = true;
        return error(m["id"], -32600, "invalid request: not a JSON-RPC 2.0 object");
    }
    const bool isRequest = m.has("id") && !m["id"].isNull();
    if (!m.has("method")) return Json();  // a response to us: nothing to do
    if (!m["method"].isString()) {
        respond = isRequest;
        return error(m["id"], -32600, "invalid request: method is not a string");
    }
    const std::string method = m["method"].str();
    const Json& params = m["params"];
    if (!isRequest) {  // notifications: initialized, cancelled ...
        if (onLog) onLog("notification " + method);
        return Json();
    }
    respond = true;
    const Json& id = m["id"];
    Json result = Json::object();
    if (method == "initialize") {
        const std::string want = params["protocolVersion"].str();
        version_ = latestVersion();
        for (int i = 0; kVersions[i]; ++i)
            if (want == kVersions[i]) version_ = want;
        Json caps = Json::object(), tools = Json::object(), res = Json::object(), info = Json::object();
        tools.set("listChanged", false);
        res.set("subscribe", false).set("listChanged", false);
        caps.set("tools", tools).set("resources", res).set("logging", Json::object()).set("prompts", Json::object());
        info.set("name", "ircx").set("title", "IRCx").set("version", "0.1.0");
        result.set("protocolVersion", version_).set("capabilities", caps).set("serverInfo", info);
        result.set("instructions",
                   "IRCx is a running IRC client. Use list_servers and list_channels to see where it is, read_messages to read a "
                   "window, send_message to talk, join_channel / part_channel, run_script for QBX BASIC automation, get_settings / "
                   "set_setting for its configuration. Resources ircx://log/SERVER/WINDOW hold each window's log.");
        if (onLog) onLog("initialize from " + params["clientInfo"]["name"].str(params["clientInfo"]["name"].str()));
    } else if (method == "ping") {
    } else if (method == "tools/list") {
        Json list = Json::array();
        const std::vector<const ToolDef*> ts = tools_.list();
        for (std::size_t i = 0; i < ts.size(); ++i) {
            Json t = Json::object(), ann = Json::object();
            ann.set("readOnlyHint", ts[i]->readOnly).set("destructiveHint", ts[i]->admin).set("openWorldHint", !ts[i]->readOnly);
            t.set("name", ts[i]->name).set("description", ts[i]->description).set("inputSchema", ts[i]->inputSchema).set("annotations", ann);
            list.push(t);
        }
        result.set("tools", list);
    } else if (method == "tools/call") {
        const std::string name = params["name"].str();
        if (!tools_.find(name) || (tools_.find(name)->admin && !settings_.getBool("mcp.allow_raw"))) return error(id, -32602, "unknown tool: " + name);
        if (onLog) onLog("tools/call " + name);
        const ToolResult r = tools_.call(name, params["arguments"]);
        Json content = Json::array(), text = Json::object();
        text.set("type", "text").set("text", r.text);
        content.push(text);
        result.set("content", content).set("isError", r.isError);
    } else if (method == "resources/list") {
        Json list = Json::array();
        const std::vector<ResourceInfo> rs = tools_.resources();
        for (std::size_t i = 0; i < rs.size(); ++i) {
            Json r = Json::object();
            r.set("uri", rs[i].uri).set("name", rs[i].name).set("description", rs[i].description).set("mimeType", rs[i].mimeType);
            list.push(r);
        }
        result.set("resources", list);
    } else if (method == "resources/templates/list") {
        Json list = Json::array(), t = Json::object();
        t.set("uriTemplate", "ircx://log/{server}/{window}").set("name", "window log").set("description", "a window's log; server \"_\" for the ircx window, '#' as %23").set("mimeType", "text/plain");
        list.push(t);
        result.set("resourceTemplates", list);
    } else if (method == "resources/read") {
        std::string text, mime, e;
        const std::string uri = params["uri"].str();
        if (!tools_.readResource(uri, text, mime, e)) return error(id, -32002, "resource not found: " + e);
        Json contents = Json::array(), c = Json::object();
        c.set("uri", uri).set("mimeType", mime).set("text", text);
        contents.push(c);
        result.set("contents", contents);
    } else if (method == "prompts/list") {
        result.set("prompts", Json::array());
    } else if (method == "logging/setLevel") {
    } else {
        return error(id, -32601, "method not found: " + method);
    }
    Json out = Json::object();
    out.set("jsonrpc", "2.0").set("id", id).set("result", result);
    return out;
}

net::HttpResponse McpServer::handleHttp(const net::HttpRequest& r) {
    net::HttpResponse out;
    out.headers.push_back(std::make_pair(std::string("Content-Type"), std::string("application/json")));
    const std::string path = r.path.substr(0, r.path.find('?'));
    if (path != "/mcp" && path != "/mcp/") {
        out.status = 404;
        out.body = "{\"error\":\"the MCP endpoint is /mcp\"}";
        return out;
    }
    if (!localOrigin(r.header("Origin"))) {
        out.status = 403;
        out.body = "{\"error\":\"origin not allowed\"}";
        return out;
    }
    const std::string token = settings_.get("mcp.token");
    if (!token.empty() && r.header("Authorization") != "Bearer " + token) {
        out.status = 401;
        out.headers.push_back(std::make_pair(std::string("WWW-Authenticate"), std::string("Bearer")));
        out.body = "{\"error\":\"a bearer token is required (mcp.token)\"}";
        return out;
    }
    const std::string session = r.header("Mcp-Session-Id");
    if (r.method == "DELETE") {
        out.status = sessions_.erase(session) ? 200 : 404;
        out.body = "{}";
        return out;
    }
    if (r.method != "POST") {
        out.status = 405;
        out.headers.push_back(std::make_pair(std::string("Allow"), std::string("POST, DELETE")));
        out.body = "{\"error\":\"POST JSON-RPC messages to /mcp (no server-sent event stream)\"}";
        return out;
    }
    std::string perr;
    const Json msg = Json::parse(r.body, perr);
    bool initialize = msg.isObject() && msg["method"].str() == "initialize";
    for (std::size_t i = 0; msg.isArray() && i < msg.size(); ++i) initialize = initialize || msg[i]["method"].str() == "initialize";
    if (!session.empty() && !initialize && !sessions_.count(session)) {
        out.status = 404;
        out.body = error(Json(), -32001, "unknown session (initialize again)").dump();
        return out;
    }
    const std::string answer = handle(r.body);
    if (answer.empty()) {
        out.status = 202;
        out.body.clear();
        return out;
    }
    out.status = 200;
    out.body = answer;
    if (initialize) {
        const std::string id = randomId();
        sessions_.insert(id);
        out.headers.push_back(std::make_pair(std::string("Mcp-Session-Id"), id));
    }
    return out;
}

// ------------------------------------------------------------------ McpStdio --

McpStdio::McpStdio(McpServer& server, int inFd, int outFd) : server_(server), in_(inFd), out_(outFd), eof_(false) { net::setNonBlocking(in_); }

void McpStdio::pollFds(std::vector<pollfd>& fds) {
    if (eof_) return;
    pollfd p;
    p.fd = in_;
    p.events = POLLIN;
    p.revents = 0;
    fds.push_back(p);
}

void McpStdio::process(double) {
    if (eof_) return;
    char b[16384];
    for (;;) {
        const ssize_t n = ::read(in_, b, sizeof b);
        if (n > 0) {
            buf_.append(b, static_cast<std::size_t>(n));
            continue;
        }
        if (n == 0) eof_ = true;
        else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) eof_ = true;
        break;
    }
    std::size_t nl;
    while ((nl = buf_.find('\n')) != std::string::npos) {
        const std::string line = trim(buf_.substr(0, nl));
        buf_.erase(0, nl + 1);
        if (line.empty()) continue;
        const std::string answer = server_.handle(line);
        if (answer.empty()) continue;
        std::string e;
        const std::string data = answer + "\n";
        std::size_t at = 0;
        while (at < data.size()) {
            const ssize_t w = ::write(out_, data.data() + at, data.size() - at);
            if (w > 0) at += static_cast<std::size_t>(w);
            else if (w < 0 && (errno == EAGAIN || errno == EINTR)) net::waitFd(out_, true, 1);
            else break;
        }
    }
}

// ------------------------------------------------------------------- McpHttp --

McpHttp::McpHttp(McpServer& server) : server_(server) {
    http_.handler = [this](const net::HttpRequest& r) { return server_.handleHttp(r); };
}

bool McpHttp::start(const std::string& bindAddress, int port, std::string& error) { return http_.start(bindAddress, port, error); }

}  // namespace ircx
