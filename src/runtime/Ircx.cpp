// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/runtime/Ircx.cpp
//  Layer:  Runtime (the parts wired together)
//
//  What this file does
//  -------------------
//  Ircx.h.
// ============================================================================
#include "runtime/Ircx.h"

#include "util/Strings.h"

namespace ircx {

Ircx::Ircx() {}

Ircx::~Ircx() {
    // the parts that listen to the client go first
    ai.reset();
    mcpHttp.reset();
    mcp.reset();
    tools.reset();
    scripts.reset();
    client.reset();
}

bool Ircx::open(const std::string& configPath, std::string& error) {
    if (!configPath.empty() && !settings.load(configPath, error)) return false;
    client.reset(new Client(settings));
    client->loadServers();
    scripts.reset(new ScriptHost(*client));
    tools.reset(new Tools(*client, scripts.get()));
    mcp.reset(new McpServer(*tools, settings));
    mcpHttp.reset(new McpHttp(*mcp));
    ai.reset(new Assistant(*client, *tools));
    loop.add(client.get());
    loop.add(scripts.get());
    loop.add(mcpHttp.get());
    loop.add(ai.get());
    Client* c = client.get();
    mcp->onLog = [c](const std::string& what) { c->echo(c->system(), LineKind::Info, "mcp: " + what); };
    Ircx* self = this;
    client->addCommand("mcp", "/mcp [status | start | stop]", "the MCP server for AI agents (Streamable HTTP on mcp.bind:mcp.port; ircx mcp for stdio)",
                       [self, c](Buffer& w, const std::string& args) {
        const std::string a = lower(trim(args));
        std::string e;
        if (a == "start") {
            if (!self->startMcpHttp(e)) {
                Client::CommandError ce;
                ce.message = e;
                throw ce;
            }
        } else if (a == "stop") self->stopMcpHttp();
        c->echo(w, LineKind::Info, self->mcpHttp->running() ? "mcp: listening on http://" + self->settings.get("mcp.bind") + ":" + std::to_string(self->mcpHttp->port()) + "/mcp (" + std::to_string(self->tools->list().size()) + " tools)"
                                                            : std::string("mcp: HTTP server off (/mcp start)"));
    }, "AI");
    c->echo(c->system(), LineKind::Info, "IRCx 0.1 - settings in " + (configPath.empty() ? std::string("memory") : configPath) + " - /help lists the commands");
    return true;
}

bool Ircx::startMcpHttp(std::string& error) {
    if (mcpHttp->running()) return true;
    if (!mcpHttp->start(settings.get("mcp.bind"), settings.getInt("mcp.port"), error)) {
        client->echo(client->system(), LineKind::Error, "mcp: " + error);
        return false;
    }
    client->echo(client->system(), LineKind::Info, "mcp: listening on http://" + settings.get("mcp.bind") + ":" + std::to_string(mcpHttp->port()) + "/mcp");
    return true;
}

void Ircx::stopMcpHttp() {
    if (!mcpHttp->running()) return;
    mcpHttp->stop();
    client->echo(client->system(), LineKind::Info, "mcp: HTTP server stopped");
}

void Ircx::start(bool connect) {
    scripts->autoload();
    if (settings.getBool("mcp.http")) {
        std::string e;
        startMcpHttp(e);
    }
    if (connect) client->connectAutomatic();
}

}  // namespace ircx
