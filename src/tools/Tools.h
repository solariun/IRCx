// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/tools/Tools.h
//  Layer:  Services (the tools an AI uses, through MCP or the built-in assistant)
//
//  What this file does
//  -------------------
//  One registry of tools over the client, so an MCP client (Claude Desktop,
//  an IDE, any agent) and the built-in OpenAI-compatible assistant see the
//  same operations, described the same way (a name, a description and a
//  JSON Schema for the arguments):
//
//    read      list_servers list_channels list_users read_messages
//              search_messages list_scripts get_settings
//    act       send_message join_channel part_channel connect_server
//              disconnect_server set_away run_script set_setting
//    admin     run_command send_raw   (only while mcp.allow_raw is yes)
//
//  Each tool answers with text (usually JSON) and an error flag.  Tools
//  marked read-only change nothing: the AI bot gives only those to people
//  who are not in ai.bot_admins.
//
//  Resources (MCP resources/list, resources/read): every window's log as
//  "ircx://log/SERVER/WINDOW" ('#' written %23; SERVER "_" for the ircx
//  window): the end of its log file when logging is on, else the
//  scrollback, as plain text.
// ============================================================================
#ifndef IRCX_TOOLS_TOOLS_H
#define IRCX_TOOLS_TOOLS_H

#include <functional>
#include <string>
#include <vector>

#include "irc/Client.h"
#include "json/Json.h"

namespace ircx {

class ScriptHost;

struct ToolResult {
    std::string text;
    bool isError;
    ToolResult() : isError(false) {}
};

struct ToolDef {
    std::string name, description;
    Json inputSchema;
    bool readOnly;
    bool admin;
    std::function<ToolResult(const Json& args)> run;
};

struct ResourceInfo {
    std::string uri, name, description, mimeType;
};

class Tools {
public:
    Tools(Client& client, ScriptHost* scripts);
    // The tools on offer now (admin ones only while mcp.allow_raw).
    std::vector<const ToolDef*> list(bool readOnlyOnly = false) const;
    const ToolDef* find(const std::string& name) const;
    ToolResult call(const std::string& name, const Json& args, bool readOnlyOnly = false);
    std::vector<ResourceInfo> resources();
    bool readResource(const std::string& uri, std::string& text, std::string& mimeType, std::string& error);
    // Called after every tool call (the TUI shows them in the ircx window).
    std::function<void(const std::string& tool, const Json& args, const ToolResult& r)> onCall;

    static std::string uriEncode(const std::string& s);
    static std::string uriDecode(const std::string& s);

private:
    void add(const std::string& name, const std::string& description, const Json& schema, bool readOnly, bool admin,
             std::function<ToolResult(const Json&)> run);
    Buffer* window(const Json& args, std::string& error);
    Client& client_;
    ScriptHost* scripts_;
    std::vector<ToolDef> tools_;
};

}  // namespace ircx

#endif
