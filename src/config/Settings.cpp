// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/config/Settings.cpp
//  Layer:  Configuration
//
//  What this file does
//  -------------------
//  Settings.h, and the table of every setting with its default.
// ============================================================================
#include "config/Settings.h"

#include <cstdlib>

#include "util/Strings.h"

namespace ircx {

namespace {

std::string sectionOf(const std::string& dotted) {
    const std::size_t dot = dotted.rfind('.');
    return dot == std::string::npos ? std::string("ircx") : dotted.substr(0, dot);
}

std::string keyOf(const std::string& dotted) {
    const std::size_t dot = dotted.rfind('.');
    return dot == std::string::npos ? dotted : dotted.substr(dot + 1);
}

const char* kSample =
    "; IRCx settings.  Edit here, with /set in the client, in the settings page (F2)\n"
    "; or through the MCP tool set_setting.  Every key: README.md, \"Settings\".\n"
    "\n"
    "[ircx]\n"
    "nick = %NICK%\n"
    "\n"
    "[server.libera]\n"
    "host = irc.libera.chat\n"
    "port = 6667\n"
    "autojoin = #ircx\n"
    "autoconnect = no\n"
    "\n"
    "[ai]\n"
    "base_url = http://ai-pro.local:11434/v1\n"
    "\n"
    "[mcp]\n"
    "http = no\n";

}  // namespace

bool parseBool(const std::string& v, bool fallback) {
    const std::string l = lower(trim(v));
    if (l == "yes" || l == "true" || l == "on" || l == "1") return true;
    if (l == "no" || l == "false" || l == "off" || l == "0") return false;
    return fallback;
}

const std::vector<SettingDef>& Settings::defs() {
    static std::vector<SettingDef> d;
    if (!d.empty()) return d;
    const SettingDef table[] = {
        {"ircx.nick", "", SettingDef::Text, "your nickname (default: the login name)"},
        {"ircx.altnick", "", SettingDef::Text, "tried when the nickname is taken (then nick_, nick__ ...)"},
        {"ircx.user", "ircx", SettingDef::Text, "the user name sent at registration"},
        {"ircx.realname", "IRCx user", SettingDef::Text, "the real name (gecos)"},
        {"ircx.quit_message", "IRCx - a terminal IRC client", SettingDef::Text, "sent with /quit and on exit"},
        {"ircx.away_message", "away", SettingDef::Text, "/away with no text"},
        {"ircx.part_message", "", SettingDef::Text, "sent with /part when none is given"},
        {"ircx.theme", "amber", SettingDef::Text, "Graphicx theme: amber orange lime green cyan vfd blue violet rose mono light"},
        {"ircx.timestamp", "%H:%M", SettingDef::Text, "strftime format of the time before each line (empty: none)"},
        {"ircx.scrollback", "3000", SettingDef::Number, "lines kept per window"},
        {"ircx.highlight", "", SettingDef::Text, "words that highlight a line besides your nick (comma separated)"},
        {"ircx.ignore", "", SettingDef::Text, "masks whose messages are hidden: nick!user@host wildcards, comma separated"},
        {"ircx.log", "yes", SettingDef::Bool, "log every window to a file"},
        {"ircx.log_dir", "~/.local/share/ircx/logs", SettingDef::Text, "where logs go: LOG_DIR/SERVER/WINDOW.log"},
        {"ircx.autoreconnect", "yes", SettingDef::Bool, "reconnect after a dropped connection (10 s, doubling to 5 min)"},
        {"ircx.show_joins", "yes", SettingDef::Bool, "show joins, parts and quits"},
        {"ircx.nicklist", "yes", SettingDef::Bool, "show the nick list beside channels"},
        {"ircx.flood_lines", "5", SettingDef::Number, "lines sent at once before throttling"},
        {"ircx.flood_delay", "0.7", SettingDef::Number, "seconds between lines once throttled"},
        {"ircx.ctcp_version", "IRCx 0.1 (C++11, Graphicx TUI, QBX scripts, MCP)", SettingDef::Text, "the CTCP VERSION reply"},
        {"dcc.ip", "", SettingDef::Text, "address offered in DCC CHAT (empty: the address of the server connection)"},
        {"dcc.auto_accept", "no", SettingDef::Bool, "accept DCC CHAT offers without /dcc accept"},
        {"script.dir", "~/.config/ircx/scripts", SettingDef::Text, "where scripts are looked up and autoloaded from"},
        {"script.autoload", "yes", SettingDef::Bool, "load every *.bas in script.dir at start"},
        {"script.budget", "2000000", SettingDef::Number, "statements a script may run per event before it is stopped"},
        {"mcp.http", "no", SettingDef::Bool, "serve MCP (Streamable HTTP) while the client runs"},
        {"mcp.bind", "127.0.0.1", SettingDef::Text, "address the MCP HTTP server listens on"},
        {"mcp.port", "6677", SettingDef::Number, "port of the MCP HTTP server (POST /mcp)"},
        {"mcp.token", "", SettingDef::Secret, "if set, clients must send Authorization: Bearer TOKEN"},
        {"mcp.allow_raw", "yes", SettingDef::Bool, "offer the send_raw and run_command tools"},
        {"ai.base_url", "http://ai-pro.local:11434/v1", SettingDef::Text, "OpenAI-compatible API base (http only; https through a local TLS tunnel)"},
        {"ai.model", "", SettingDef::Text, "model name (empty: the first one /v1/models lists)"},
        {"ai.api_key", "", SettingDef::Secret, "sent as Authorization: Bearer KEY (empty: none)"},
        {"ai.timeout", "180", SettingDef::Number, "seconds to wait for an answer"},
        {"ai.max_steps", "6", SettingDef::Number, "tool-call rounds per question"},
        {"ai.temperature", "0.3", SettingDef::Text, "sampling temperature (empty: the server's default)"},
        {"ai.tools", "yes", SettingDef::Bool, "let the assistant call the client's tools"},
        {"ai.tool_list", "", SettingDef::Text, "only these tools (comma separated; empty: all): fewer tools, shorter prompts for small local models"},
        {"ai.system_prompt", "", SettingDef::Text, "extra instructions added to the built-in system prompt"},
        {"ai.bot", "no", SettingDef::Bool, "answer channel messages that start with ai.bot_trigger"},
        {"ai.bot_trigger", "!ai", SettingDef::Text, "prefix that addresses the bot"},
        {"ai.bot_admins", "", SettingDef::Text, "masks (nick!user@host) whose requests may use every tool; others get read-only tools"},
        {"ai.bot_max_lines", "4", SettingDef::Number, "most lines the bot sends per answer"},
        {"server.*.host", "", SettingDef::Text, "server address"},
        {"server.*.port", "6667", SettingDef::Number, "plain TCP port (TLS: README, \"TLS through stunnel\")"},
        {"server.*.nick", "", SettingDef::Text, "nickname on this server (default ircx.nick)"},
        {"server.*.password", "", SettingDef::Secret, "server password (PASS)"},
        {"server.*.sasl_user", "", SettingDef::Text, "SASL PLAIN account (empty: no SASL)"},
        {"server.*.sasl_password", "", SettingDef::Secret, "SASL PLAIN password"},
        {"server.*.autojoin", "", SettingDef::Text, "channels joined after connecting (comma separated; #chan key)"},
        {"server.*.autoconnect", "no", SettingDef::Bool, "connect at start"},
        {"server.*.perform", "", SettingDef::Text, "commands run after connecting, separated by ';' (/msg NickServ ...)"},
    };
    d.assign(table, table + sizeof table / sizeof table[0]);
    return d;
}

const SettingDef* Settings::def(const std::string& dotted) {
    const std::vector<SettingDef>& d = defs();
    const std::string l = lower(dotted);
    for (std::size_t i = 0; i < d.size(); ++i)
        if (l == d[i].key) return &d[i];
    if (startsWith(l, "server.")) {
        const std::string k = "server.*." + keyOf(l);
        for (std::size_t i = 0; i < d.size(); ++i)
            if (k == d[i].key) return &d[i];
    }
    return 0;
}

Settings::Settings() {}

std::string Settings::defaultPath() {
    const char* env = std::getenv("IRCX_CONFIG");
    if (env && *env) return env;
    return expandHome("~/.config/ircx/ircx.ini");
}

bool Settings::load(const std::string& path, std::string& error) {
    path_ = path;
    std::string text;
    if (!readFile(path, text)) {
        const char* user = std::getenv("USER");
        std::string nick = user && *user ? user : "ircx_user";
        ini_.parse(replaceAll(kSample, "%NICK%", nick));
        return save(error);
    }
    ini_.parse(text);
    return true;
}

bool Settings::save(std::string& error) const {
    if (path_.empty()) return true;  // in memory (tests)
    return ini_.save(path_, error);
}

std::string Settings::get(const std::string& dotted) const {
    const std::string s = sectionOf(dotted), k = keyOf(dotted);
    if (ini_.has(s, k)) return ini_.get(s, k);
    if (lower(dotted) == "ircx.nick") {
        const char* user = std::getenv("USER");
        return user && *user ? user : "ircx_user";
    }
    const SettingDef* d = def(dotted);
    return d ? d->def : std::string();
}

int Settings::getInt(const std::string& dotted) const { return std::atoi(get(dotted).c_str()); }
double Settings::getNum(const std::string& dotted) const { return std::atof(get(dotted).c_str()); }
bool Settings::getBool(const std::string& dotted) const { return parseBool(get(dotted)); }
bool Settings::isSet(const std::string& dotted) const { return ini_.has(sectionOf(dotted), keyOf(dotted)); }

bool Settings::set(const std::string& dotted, const std::string& value, std::string& error) {
    if (dotted.find('.') == std::string::npos) {
        error = "settings are named section.key, e.g. ircx.nick or server.libera.host";
        return false;
    }
    const SettingDef* d = def(dotted);
    const std::string sec = lower(sectionOf(dotted));
    if (!d && !startsWith(sec, "server.")) {
        error = "unknown setting " + dotted + " (/set lists them)";
        return false;
    }
    if (startsWith(sec, "server.") && sec.size() <= 7) {
        error = "a server key is server.NAME.key";
        return false;
    }
    std::string v = trim(value);
    if (d && d->kind == SettingDef::Number) {
        char* end = 0;
        std::strtod(v.c_str(), &end);
        if (v.empty() || *end) {
            error = dotted + " takes a number";
            return false;
        }
    }
    if (d && d->kind == SettingDef::Bool) {
        const std::string l = lower(v);
        if (l != "yes" && l != "no" && l != "on" && l != "off" && l != "true" && l != "false" && l != "1" && l != "0") {
            error = dotted + " takes yes or no";
            return false;
        }
        v = parseBool(v) ? "yes" : "no";
    }
    ini_.set(sectionOf(dotted), keyOf(dotted), v);
    return true;
}

bool Settings::unset(const std::string& dotted) { return ini_.remove(sectionOf(dotted), keyOf(dotted)); }

std::vector<std::pair<std::string, std::string> > Settings::all(bool showSecrets) const {
    std::vector<std::pair<std::string, std::string> > out;
    const std::vector<SettingDef>& d = defs();
    for (std::size_t i = 0; i < d.size(); ++i) {
        if (startsWith(d[i].key, "server.*")) continue;
        std::string v = get(d[i].key);
        if (d[i].kind == SettingDef::Secret && !v.empty() && !showSecrets) v = "********";
        out.push_back(std::make_pair(std::string(d[i].key), v));
    }
    const std::vector<std::string> servers = serverNames();
    for (std::size_t s = 0; s < servers.size(); ++s) {
        const std::vector<std::string> ks = ini_.keys("server." + servers[s]);
        for (std::size_t k = 0; k < ks.size(); ++k) {
            const std::string name = "server." + servers[s] + "." + ks[k];
            std::string v = ini_.get("server." + servers[s], ks[k]);
            const SettingDef* sd = def(name);
            if (sd && sd->kind == SettingDef::Secret && !v.empty() && !showSecrets) v = "********";
            out.push_back(std::make_pair(name, v));
        }
    }
    return out;
}

std::vector<std::string> Settings::serverNames() const {
    std::vector<std::string> out;
    const std::vector<std::string> s = ini_.sections();
    for (std::size_t i = 0; i < s.size(); ++i)
        if (startsWith(lower(s[i]), "server.") && s[i].size() > 7) out.push_back(s[i].substr(7));
    return out;
}

void Settings::removeServer(const std::string& name) { ini_.removeSection("server." + name); }

}  // namespace ircx
