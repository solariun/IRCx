// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/runtime/Ircx.h
//  Layer:  Runtime (the parts wired together)
//
//  What this file does
//  -------------------
//  One object that owns every part of a running IRCx and their order of
//  construction: the settings, the IRC client, the script host, the tools,
//  the MCP server (and its HTTP transport when mcp.http is yes), the AI
//  assistant, and the main loop that polls all of them.  The TUI, the
//  headless daemon and the stdio MCP server (main.cpp) all start one; the
//  tests start one with an in-memory configuration.  It adds /mcp (status,
//  start, stop) to the client's commands.
// ============================================================================
#ifndef IRCX_RUNTIME_IRCX_H
#define IRCX_RUNTIME_IRCX_H

#include <memory>
#include <string>

#include "ai/Assistant.h"
#include "config/Settings.h"
#include "irc/Client.h"
#include "mcp/Mcp.h"
#include "net/Socket.h"
#include "script/ScriptHost.h"
#include "tools/Tools.h"

namespace ircx {

class Ircx {
public:
    Ircx();
    ~Ircx();
    // Loads the settings (path "" = in memory, for tests) and builds the parts.
    bool open(const std::string& configPath, std::string& error);
    // Scripts autoloaded, MCP HTTP started if asked, servers with autoconnect connected.
    void start(bool connect = true);
    // One turn of the main loop (waits at most timeoutMs for the network).
    void runOnce(int timeoutMs) { loop.runOnce(timeoutMs); }
    bool startMcpHttp(std::string& error);
    void stopMcpHttp();

    Settings settings;
    std::unique_ptr<Client> client;
    std::unique_ptr<ScriptHost> scripts;
    std::unique_ptr<Tools> tools;
    std::unique_ptr<McpServer> mcp;
    std::unique_ptr<McpHttp> mcpHttp;
    std::unique_ptr<Assistant> ai;
    net::Loop loop;

private:
    Ircx(const Ircx&);
    Ircx& operator=(const Ircx&);
};

}  // namespace ircx

#endif
