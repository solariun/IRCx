// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/app/main.cpp
//  Layer:  Program
//
//  What this file does
//  -------------------
//  The ircx command:
//    ircx [--config FILE]               the terminal interface
//    ircx --headless [--config FILE]    no interface: every line printed;
//                                       scripts, MCP HTTP and the AI bot run
//    ircx mcp [--no-connect]            an MCP server on stdin / stdout
//                                       (for Claude Desktop and other agents)
//    ircx ai models                     the models at ai.base_url
//    ircx ai "QUESTION"                 one question, tools allowed, answer printed
//    ircx --doc                         the README's reference tables (commands,
//                                       settings, script natives, MCP tools)
//    ircx --version | --help
// ============================================================================
#include <csignal>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "runtime/Ircx.h"
#include "app/Tui.h"
#include "util/Strings.h"

namespace {

volatile std::sig_atomic_t g_stop = 0;
void onSignal(int) { g_stop = 1; }

std::string cell(const std::string& s) { return ircx::replaceAll(ircx::replaceAll(s, "|", "\\|"), "\n", " "); }

// Markdown tables from the live registries, so the README never drifts.
void printDoc(ircx::Ircx& app) {
    std::printf("### Commands\n\n| Command | What it does |\n|---|---|\n");
    const std::vector<ircx::Client::Command>& cmds = app.client->commands();
    std::string group;
    for (std::size_t i = 0; i < cmds.size(); ++i) {
        if (cmds[i].group != group) {
            group = cmds[i].group;
            std::printf("| **%s** | |\n", group.c_str());
        }
        std::printf("| `%s` | %s |\n", cell(cmds[i].usage).c_str(), cell(cmds[i].help).c_str());
    }
    std::printf("\n### Settings\n\n| Key | Default | What it does |\n|---|---|---|\n");
    const std::vector<ircx::SettingDef>& defs = ircx::Settings::defs();
    for (std::size_t i = 0; i < defs.size(); ++i)
        std::printf("| `%s` | %s | %s |\n", defs[i].key, *defs[i].def ? ("`" + cell(defs[i].def) + "`").c_str() : "", cell(defs[i].help).c_str());
    std::printf("\n### Script natives (IRC)\n\n| Native | What it does |\n|---|---|\n");
    const std::vector<qbx11::Vm::NativeInfo> nat = app.scripts->natives();
    qbx11::Vm plain;  // the language's own built-ins are listed separately
    const std::vector<qbx11::Vm::NativeInfo> core = plain.natives();
    std::string builtins;
    for (std::size_t i = 0; i < nat.size(); ++i) {
        bool isCore = false;
        for (std::size_t k = 0; k < core.size(); ++k) isCore = isCore || core[k].name == nat[i].name;
        if (isCore) builtins += (builtins.empty() ? "" : " ") + nat[i].name;
        else std::printf("| `%s%s` | %s |\n", nat[i].name.c_str(), nat[i].function && nat[i].maxArgs != 0 ? "(...)" : "", cell(nat[i].doc).c_str());
    }
    std::printf("\nLanguage built-ins (QBX Core11): `%s`.\n", builtins.c_str());
    std::printf("\n### MCP tools\n\n| Tool | Arguments | What it does |\n|---|---|---|\n");
    const std::vector<const ircx::ToolDef*> tools = app.tools->list();
    for (std::size_t i = 0; i < tools.size(); ++i) {
        std::string args;
        const ircx::Json& props = tools[i]->inputSchema["properties"];
        const ircx::Json& req = tools[i]->inputSchema["required"];
        for (std::size_t k = 0; k < props.members().size(); ++k) {
            bool required = false;
            for (std::size_t r = 0; r < req.size(); ++r) required = required || req[r].str() == props.members()[k].first;
            args += (k ? ", " : "") + std::string("`") + props.members()[k].first + (required ? "`" : "`?");
        }
        std::printf("| `%s`%s | %s | %s |\n", tools[i]->name.c_str(), tools[i]->readOnly ? " (read-only)" : tools[i]->admin ? " (admin)" : "", args.c_str(), cell(tools[i]->description).c_str());
    }
}

void usage() {
    std::printf(
        "IRCx 0.1 - a complete IRC client for the terminal (Graphicx TUI, QBX scripts, MCP, AI)\n\n"
        "  ircx [--config FILE]              the terminal interface\n"
        "  ircx --headless [--config FILE]   no interface: lines printed; scripts, MCP HTTP, AI bot run\n"
        "  ircx mcp [--no-connect]           MCP server on stdin/stdout (JSON-RPC, one message per line)\n"
        "  ircx ai models                    list the models at ai.base_url\n"
        "  ircx ai \"QUESTION\"                ask the assistant once (it may use the tools)\n"
        "  ircx --version | --help\n\n"
        "  -t, --truecolor   the interface in 24-bit colors (default)\n"
        "  --256             the interface in the xterm 256-color palette (older terminals, slow links)\n\n"
        "Settings: $IRCX_CONFIG or ~/.config/ircx/ircx.ini (created on first run).\n");
}

}  // namespace

int main(int argc, char** argv) {
    std::signal(SIGPIPE, SIG_IGN);
    std::string config = ircx::Settings::defaultPath();
    std::vector<std::string> args;
    bool headless = false, noConnect = false, doc = false, trueColor = true;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--config" && i + 1 < argc) config = argv[++i];
        else if (a == "--headless") headless = true;
        else if (a == "--no-connect") noConnect = true;
        else if (a == "--doc") doc = true;
        else if (a == "-t" || a == "--truecolor") trueColor = true;
        else if (a == "--256") trueColor = false;
        else if (a == "--version" || a == "-v") {
            std::printf("IRCx 0.1\n");
            return 0;
        } else if (a == "--help" || a == "-h") {
            usage();
            return 0;
        } else args.push_back(a);
    }
    ircx::Ircx app;
    std::string error;
    if (doc) {
        app.open(std::string(), error);  // in memory: the defaults
        printDoc(app);
        return 0;
    }
    if (!app.open(config, error)) {
        std::fprintf(stderr, "ircx: %s\n", error.c_str());
        return 1;
    }
    if (!args.empty() && args[0] == "ai") {
        if (args.size() < 2) {
            usage();
            return 2;
        }
        if (args[1] == "models") {
            std::vector<std::string> ms;
            if (!app.ai->models(ms, error)) {
                std::fprintf(stderr, "ircx: %s (%s)\n", error.c_str(), app.settings.get("ai.base_url").c_str());
                return 1;
            }
            for (std::size_t i = 0; i < ms.size(); ++i) std::printf("%s\n", ms[i].c_str());
            return 0;
        }
        std::string prompt;
        for (std::size_t i = 1; i < args.size(); ++i) prompt += (i > 1 ? " " : "") + args[i];
        std::string answer;
        std::vector<std::string> trace;
        const bool ok = app.ai->askNow(prompt, answer, error, &trace);
        for (std::size_t i = 0; i < trace.size(); ++i) std::fprintf(stderr, "tool: %s\n", trace[i].c_str());
        if (!ok) {
            std::fprintf(stderr, "ircx: %s\n", error.c_str());
            return 1;
        }
        std::printf("%s\n", answer.c_str());
        return 0;
    }
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    if (!args.empty() && args[0] == "mcp") {
        ircx::McpStdio stdio(*app.mcp);
        app.loop.add(&stdio);
        app.client->onLine = [&app](const ircx::Buffer& b, const ircx::Line& l) {
            std::fprintf(stderr, "[%s] %s\n", (b.server.empty() ? b.name : b.server + "/" + b.name).c_str(), app.client->plainLine(l).c_str());
        };
        app.start(!noConnect);
        while (!g_stop && !stdio.finished() && !app.client->quitRequested()) app.runOnce(50);
        app.client->quitAll(std::string());
        for (int i = 0; i < 5; ++i) app.runOnce(20);
        return 0;
    }
    if (!args.empty()) {
        usage();
        return 2;
    }
    if (headless || !gfx::terminal::isTerminal()) {
        app.client->onLine = [&app](const ircx::Buffer& b, const ircx::Line& l) {
            std::printf("[%s] %s\n", (b.server.empty() ? b.name : b.server + "/" + b.name).c_str(), app.client->plainLine(l).c_str());
            std::fflush(stdout);
        };
        app.start(true);
        while (!g_stop && !app.client->quitRequested()) app.runOnce(50);
        app.client->quitAll(std::string());
        for (int i = 0; i < 5; ++i) app.runOnce(20);
        return 0;
    }
    return ircx::runTui(app, trueColor);
}
