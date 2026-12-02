// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   tests/test_mcp.cpp
//  Layer:  Tests
//
//  What this file does
//  -------------------
//  The MCP server: JSON-RPC 2.0 rules (parse errors, invalid requests,
//  unknown methods, notifications, batches), initialize and version
//  negotiation, tools/list and tools/call against a client connected to
//  FakeIrcd (send_message reaches another client, read_messages,
//  list_users, run_script, set_setting, run_command, argument checks),
//  resources; the stdio transport over pipes; the Streamable HTTP
//  transport over TCP (sessions, 202, 405, Origin, bearer token); and the
//  real program, "ircx mcp", driven over its stdin and stdout.
// ============================================================================
#include <cstdlib>
#include <thread>

#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include "Check.h"
#include "FakeIrcd.h"
#include "runtime/Ircx.h"
#include "json/Json.h"
#include "net/Http.h"
#include "util/Strings.h"

using namespace ircx;

namespace {

Json rpc(McpServer& m, const std::string& text) {
    std::string e;
    const std::string out = m.handle(text);
    return out.empty() ? Json() : Json::parse(out, e);
}

std::string call(const std::string& id, const std::string& tool, const std::string& args) {
    return "{\"jsonrpc\":\"2.0\",\"id\":" + id + ",\"method\":\"tools/call\",\"params\":{\"name\":\"" + tool + "\",\"arguments\":" + args + "}}";
}

int count(Buffer* b, const std::string& text) {
    int n = 0;
    if (b)
        for (std::size_t i = 0; i < b->lines.size(); ++i)
            if (b->lines[i].text.find(text) != std::string::npos) ++n;
    return n;
}

}  // namespace

int main() {
    FakeIrcd ircd;
    CHECK(ircd.start(), "fake server");
    Ircx x;
    std::string e;
    CHECK(x.open(std::string(), e), "open in memory");
    Settings& st = x.settings;
    st.set("ircx.nick", "agent", e);
    st.set("ircx.log", "no", e);
    st.set("ircx.flood_delay", "0", e);
    st.set("server.fake.host", "127.0.0.1", e);
    st.set("server.fake.port", std::to_string(ircd.port), e);
    st.set("server.fake.autojoin", "#ops", e);
    st.set("script.autoload", "no", e);
    x.client->addServer(x.client->configFor("fake"));
    Settings ps;
    ps.set("ircx.nick", "person", e);
    ps.set("ircx.log", "no", e);
    ps.set("server.fake.host", "127.0.0.1", e);
    ps.set("server.fake.port", std::to_string(ircd.port), e);
    ps.set("server.fake.autojoin", "#ops", e);
    Client person(ps);
    person.loadServers();
    x.loop.add(&person);
    auto step = [&x]() { x.runOnce(10); };
    x.client->connect("fake", e);
    person.connect("fake", e);
    CHECK(testing::waitFor([&]() {
        Buffer* a = x.client->find("fake", "#ops");
        return a && a->users.size() == 2 && person.find("fake", "#ops") && person.find("fake", "#ops")->joined;
    }, step), "both in #ops");
    person.execute("good morning agent", *person.find("fake", "#ops"));
    CHECK(testing::waitFor([&]() { return count(x.client->find("fake", "#ops"), "good morning") == 1; }, step), "a line to read");

    McpServer& m = *x.mcp;
    // ---- JSON-RPC rules
    Json r = rpc(m, "{not json");
    CHECK(r["error"]["code"].number() == -32700 && r["id"].isNull(), "parse error");
    r = rpc(m, "{\"id\":1,\"method\":\"ping\"}");
    CHECK(r["error"]["code"].number() == -32600, "missing jsonrpc: invalid request");
    r = rpc(m, "{\"jsonrpc\":\"2.0\",\"id\":\"a\",\"method\":\"no/such\"}");
    CHECK(r["error"]["code"].number() == -32601 && r["id"].str() == "a", "method not found keeps a string id");
    CHECK(m.handle("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}").empty(), "notification: no answer");
    r = rpc(m, "{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"ping\"}");
    CHECK(r["id"].number() == 7 && r["result"].isObject() && !r.has("error"), "ping");
    // ---- initialize
    r = rpc(m, "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-03-26\",\"capabilities\":{},\"clientInfo\":{\"name\":\"t\",\"version\":\"1\"}}}");
    CHECK(r["result"]["protocolVersion"].str() == "2025-03-26" && r["result"]["serverInfo"]["name"].str() == "ircx", "initialize, version echoed");
    CHECK(r["result"]["capabilities"]["tools"].isObject() && r["result"]["capabilities"]["resources"].isObject(), "capabilities");
    r = rpc(m, "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"1999-01-01\"}}");
    CHECK(r["result"]["protocolVersion"].str() == McpServer::latestVersion(), "unknown version: our latest");
    // ---- tools/list
    r = rpc(m, "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/list\"}");
    const Json& tools = r["result"]["tools"];
    bool haveSend = false, schemas = true;
    for (std::size_t i = 0; i < tools.size(); ++i) {
        haveSend = haveSend || tools[i]["name"].str() == "send_message";
        schemas = schemas && tools[i]["inputSchema"]["type"].str() == "object" && !tools[i]["description"].str().empty();
    }
    CHECK(tools.size() == 17 && haveSend && schemas, "17 tools with schemas: " + std::to_string(tools.size()));
    st.set("mcp.allow_raw", "no", e);
    CHECK(rpc(m, "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/list\"}")["result"]["tools"].size() == 15, "admin tools hidden with mcp.allow_raw = no");
    CHECK(rpc(m, call("4", "send_raw", "{\"server\":\"fake\",\"line\":\"PING x\"}"))["error"]["code"].number() == -32602, "and refused");
    st.set("mcp.allow_raw", "yes", e);
    // ---- tools/call
    r = rpc(m, call("5", "list_servers", "{}"));
    std::string pe;
    Json servers = Json::parse(r["result"]["content"][0]["text"].str(), pe);
    CHECK(servers[0]["name"].str() == "fake" && servers[0]["state"].str() == "connected" && servers[0]["nick"].str() == "agent", "list_servers");
    r = rpc(m, call("6", "list_users", "{\"server\":\"fake\",\"channel\":\"#ops\"}"));
    Json users = Json::parse(r["result"]["content"][0]["text"].str(), pe);
    CHECK(users.size() == 2 && users[0]["nick"].str() == "agent" && users[0]["prefixes"].str() == "@", "list_users");
    r = rpc(m, call("7", "read_messages", "{\"server\":\"fake\",\"window\":\"#ops\",\"limit\":\"5\"}"));
    Json read = Json::parse(r["result"]["content"][0]["text"].str(), pe);
    bool heard = false;
    for (std::size_t i = 0; i < read["lines"].size(); ++i) heard = heard || (read["lines"][i]["nick"].str() == "person" && read["lines"][i]["text"].str() == "good morning agent");
    CHECK(heard && read["lines"].size() <= 5, "read_messages (limit given as a string)");
    r = rpc(m, call("8", "send_message", "{\"server\":\"fake\",\"target\":\"#ops\",\"text\":\"hello from MCP\"}"));
    CHECK(!r["result"]["isError"].boolean(true), "send_message ok");
    CHECK(testing::waitFor([&]() { return count(person.find("fake", "#ops"), "hello from MCP") == 1; }, step), "the other client heard it");
    r = rpc(m, call("9", "send_message", "{\"server\":\"fake\",\"target\":\"#ops\"}"));
    CHECK(r["result"]["isError"].boolean() && r["result"]["content"][0]["text"].str().find("missing argument text") != std::string::npos, "missing argument: tool error");
    r = rpc(m, call("10", "run_script", "{\"code\":\"PRINT JOIN$(USERS(\\\"#ops\\\"), \\\"+\\\")\",\"server\":\"fake\"}"));
    CHECK(r["result"]["content"][0]["text"].str() == "agent+person", "run_script: " + r["result"]["content"][0]["text"].str());
    r = rpc(m, call("11", "run_script", "{\"code\":\"PRINT 1 /\"}"));
    CHECK(r["result"]["isError"].boolean(), "run_script syntax error is a tool error");
    r = rpc(m, call("12", "set_setting", "{\"key\":\"ircx.away_message\",\"value\":\"out for lunch\"}"));
    CHECK(!r["result"]["isError"].boolean(true) && st.get("ircx.away_message") == "out for lunch", "set_setting");
    r = rpc(m, call("13", "get_settings", "{\"key\":\"ircx.away_message\"}"));
    CHECK(r["result"]["content"][0]["text"].str().find("out for lunch") != std::string::npos, "get_settings");
    r = rpc(m, call("14", "set_setting", "{\"key\":\"ircx.nope\",\"value\":\"1\"}"));
    CHECK(r["result"]["isError"].boolean(), "set_setting validates");
    r = rpc(m, call("15", "run_command", "{\"command\":\"/topic #ops managed by an agent\",\"server\":\"fake\",\"window\":\"#ops\"}"));
    CHECK(!r["result"]["isError"].boolean(true), "run_command");
    CHECK(testing::waitFor([&]() { return person.find("fake", "#ops")->topic == "managed by an agent"; }, step), "the topic changed");
    CHECK(rpc(m, call("16", "run_command", "{\"command\":\"/quit\"}"))["result"]["isError"].boolean(), "no /quit through tools");
    r = rpc(m, call("17", "join_channel", "{\"server\":\"fake\",\"channel\":\"#second\"}"));
    CHECK(testing::waitFor([&]() { return x.client->find("fake", "#second") && x.client->find("fake", "#second")->joined; }, step), "join_channel");
    r = rpc(m, call("18", "list_channels", "{}"));
    CHECK(r["result"]["content"][0]["text"].str().find("#second") != std::string::npos, "list_channels");
    r = rpc(m, call("19", "search_messages", "{\"text\":\"morning\"}"));
    CHECK(r["result"]["content"][0]["text"].str().find("good morning agent") != std::string::npos, "search_messages");
    CHECK(rpc(m, call("20", "no_tool", "{}"))["error"]["code"].number() == -32602, "unknown tool");
    // ---- resources
    r = rpc(m, "{\"jsonrpc\":\"2.0\",\"id\":21,\"method\":\"resources/list\"}");
    std::string uri;
    for (std::size_t i = 0; i < r["result"]["resources"].size(); ++i)
        if (r["result"]["resources"][i]["name"].str() == "fake #ops") uri = r["result"]["resources"][i]["uri"].str();
    CHECK(uri == "ircx://log/fake/%23ops", "resource URI: " + uri);
    r = rpc(m, "{\"jsonrpc\":\"2.0\",\"id\":22,\"method\":\"resources/read\",\"params\":{\"uri\":\"" + uri + "\"}}");
    CHECK(r["result"]["contents"][0]["text"].str().find("<person> good morning agent") != std::string::npos && r["result"]["contents"][0]["mimeType"].str() == "text/plain", "resources/read");
    CHECK(rpc(m, "{\"jsonrpc\":\"2.0\",\"id\":23,\"method\":\"resources/read\",\"params\":{\"uri\":\"ircx://log/fake/nowhere\"}}")["error"]["code"].number() == -32002, "missing resource");
    CHECK(rpc(m, "{\"jsonrpc\":\"2.0\",\"id\":24,\"method\":\"resources/templates/list\"}")["result"]["resourceTemplates"].size() == 1, "templates");
    // ---- batch
    r = rpc(m, "[{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\"},{\"jsonrpc\":\"2.0\",\"method\":\"notifications/x\"},{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"nope\"}]");
    CHECK(r.isArray() && r.size() == 2 && r[1]["error"]["code"].number() == -32601, "batch: two answers");

    // ---- stdio transport over pipes
    {
        int toServer[2], fromServer[2];
        CHECK(pipe(toServer) == 0 && pipe(fromServer) == 0, "pipes");
        McpStdio stdio(m, toServer[0], fromServer[1]);
        x.loop.add(&stdio);
        const std::string in = "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\"}\n\n" + call("2", "list_servers", "{}") + "\n{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\n";
        CHECK(write(toServer[1], in.data(), in.size()) == static_cast<ssize_t>(in.size()), "write requests");
        net::setNonBlocking(fromServer[0]);
        std::string got;
        CHECK(testing::waitFor([&]() {
            char b[4096];
            const ssize_t n = ::read(fromServer[0], b, sizeof b);
            if (n > 0) got.append(b, static_cast<std::size_t>(n));
            return std::count(got.begin(), got.end(), '\n') >= 2;
        }, step), "two answers on stdout");
        const std::vector<std::string> lines = split(got, '\n');
        CHECK(lines.size() == 2 && Json::parse(lines[0], pe)["id"].number() == 1 && Json::parse(lines[1], pe)["result"]["content"][0]["text"].str().find("fake") != std::string::npos,
              "stdio answers in order, one per line");
        close(toServer[1]);
        CHECK(testing::waitFor([&]() { return stdio.finished(); }, step), "EOF ends the transport");
        x.loop.remove(&stdio);
        close(toServer[0]);
        close(fromServer[0]);
        close(fromServer[1]);
    }

    // ---- Streamable HTTP
    st.set("mcp.bind", "127.0.0.1", e);
    st.set("mcp.port", "0", e);
    CHECK(x.startMcpHttp(e), "HTTP server: " + e);
    const std::string url = "http://127.0.0.1:" + std::to_string(x.mcpHttp->port()) + "/mcp";
    // the HTTP client blocks, so it runs on a thread while the main loop serves
    auto http = [&](const std::string& method, const std::string& body, const net::Headers& h, net::HttpResponse& resp) {
        bool done = false, ok = false;
        std::string err;
        std::thread t([&]() {
            ok = net::httpRequest(method, url, h, body, 5, resp, err);
            done = true;
        });
        testing::waitFor([&]() { return done; }, step, 6);
        t.join();
        return ok;
    };
    net::HttpResponse resp;
    net::Headers h;
    h.push_back(std::make_pair(std::string("Accept"), std::string("application/json, text/event-stream")));
    CHECK(http("POST", "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-06-18\"}}", h, resp) && resp.status == 200, "HTTP initialize");
    const std::string session = resp.header("Mcp-Session-Id");
    CHECK(session.size() == 32 && resp.header("Content-Type") == "application/json", "session id issued");
    net::Headers hs = h;
    hs.push_back(std::make_pair(std::string("Mcp-Session-Id"), session));
    CHECK(http("POST", "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}", hs, resp) && resp.status == 202 && resp.body.empty(), "notification: 202");
    CHECK(http("POST", call("3", "list_channels", "{}"), hs, resp) && resp.status == 200 && Json::parse(resp.body, pe)["result"]["content"][0]["text"].str().find("#ops") != std::string::npos, "HTTP tools/call");
    net::Headers bad = h;
    bad.push_back(std::make_pair(std::string("Mcp-Session-Id"), std::string("nope")));
    CHECK(http("POST", "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"ping\"}", bad, resp) && resp.status == 404, "unknown session: 404");
    CHECK(http("GET", std::string(), hs, resp) && resp.status == 405, "GET: 405");
    net::Headers evil = hs;
    evil.push_back(std::make_pair(std::string("Origin"), std::string("http://evil.example")));
    CHECK(http("POST", "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"ping\"}", evil, resp) && resp.status == 403, "foreign Origin: 403");
    net::Headers local = hs;
    local.push_back(std::make_pair(std::string("Origin"), std::string("http://localhost:3000")));
    CHECK(http("POST", "{\"jsonrpc\":\"2.0\",\"id\":6,\"method\":\"ping\"}", local, resp) && resp.status == 200, "localhost Origin allowed");
    st.set("mcp.token", "t0ken", e);
    CHECK(http("POST", "{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"ping\"}", hs, resp) && resp.status == 401, "token required: 401");
    net::Headers auth = hs;
    auth.push_back(std::make_pair(std::string("Authorization"), std::string("Bearer t0ken")));
    CHECK(http("POST", "{\"jsonrpc\":\"2.0\",\"id\":8,\"method\":\"ping\"}", auth, resp) && resp.status == 200, "with the token: 200");
    st.set("mcp.token", "", e);
    CHECK(http("DELETE", std::string(), hs, resp) && resp.status == 200, "DELETE ends the session");
    CHECK(http("POST", "{\"jsonrpc\":\"2.0\",\"id\":9,\"method\":\"ping\"}", hs, resp) && resp.status == 404, "ended session: 404");
    CHECK(http("POST", "{\"jsonrpc\":\"2.0\",\"id\":9,\"method\":\"ping\"}", h, resp) && resp.status == 200, "no session header: accepted");

    // ---- the real program: ircx mcp over stdin / stdout
    const char* bins[] = {"bin/ircx", "../bin/ircx", 0};
    const char* bin = 0;
    for (int i = 0; bins[i]; ++i)
        if (access(bins[i], X_OK) == 0) bin = bins[i];
    if (bin) {
        char dir[] = "/tmp/ircx-mcp-XXXXXX";
        mkdtemp(dir);
        const std::string cfg = std::string(dir) + "/ircx.ini";
        writeFile(cfg, "[ircx]\nnick = stdio\nlog = no\n[script]\nautoload = no\n[server.fake]\nhost = 127.0.0.1\nport = " + std::to_string(ircd.port) + "\nautoconnect = yes\nautojoin = #ops\n");
        int in[2], out[2];
        pipe(in);
        pipe(out);
        const pid_t pid = fork();
        if (pid == 0) {
            dup2(in[0], 0);
            dup2(out[1], 1);
            const int devnull = open("/dev/null", O_WRONLY);
            dup2(devnull, 2);
            close(in[1]);
            close(out[0]);
            execl(bin, bin, "--config", cfg.c_str(), "mcp", static_cast<char*>(0));
            _exit(127);
        }
        close(in[0]);
        close(out[1]);
        const std::string req = "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},\"clientInfo\":{\"name\":\"test\",\"version\":\"1\"}}}\n"
                                "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\n";
        write(in[1], req.data(), req.size());
        net::setNonBlocking(out[0]);
        std::string got;
        auto readOut = [&]() {
            char b[8192];
            const ssize_t n = ::read(out[0], b, sizeof b);
            if (n > 0) got.append(b, static_cast<std::size_t>(n));
        };
        CHECK(testing::waitFor([&]() { return got.find('\n') != std::string::npos; }, [&]() { readOut(); step(); }), "ircx mcp answers initialize");
        CHECK(Json::parse(got.substr(0, got.find('\n')), pe)["result"]["serverInfo"]["name"].str() == "ircx", "it is ircx");
        got.clear();
        // wait until it is in #ops (the fake server sees it), then ask it to talk
        CHECK(testing::waitFor([&]() { return person.find("fake", "#ops")->user("stdio", "rfc1459") != 0; }, step, 8), "ircx mcp connected and joined");
        const std::string say = call("2", "send_message", "{\"server\":\"fake\",\"target\":\"#ops\",\"text\":\"hi from the ircx process\"}") + "\n";
        write(in[1], say.data(), say.size());
        CHECK(testing::waitFor([&]() { return count(person.find("fake", "#ops"), "hi from the ircx process") == 1; }, [&]() { readOut(); step(); }, 8), "the process spoke on IRC");
        close(in[1]);
        int status = 0;
        CHECK(testing::waitFor([&]() { return waitpid(pid, &status, WNOHANG) == pid; }, [&]() { readOut(); step(); }, 8), "stdin closed: the process exits");
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0, "exit status 0");
        close(out[0]);
        std::system((std::string("rm -rf ") + dir).c_str());
    } else std::printf("(bin/ircx not built: the process test is skipped)\n");

    x.client->quitAll("bye");
    person.quitAll("bye");
    ircd.stop();
    return testing::summary();
}
