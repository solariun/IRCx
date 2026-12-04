// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/app/Tui.cpp
//  Layer:  Program (the terminal interface)
//
//  What this file does
//  -------------------
//  Tui.h.  Every frame tick() runs the main loop once (no waiting), then
//  brings the widgets up to date from the client: the chat view gets only
//  the lines added since the last frame (or the whole window after a
//  switch), the lists are refilled when a window's version changes.
// ============================================================================
#include "app/Tui.h"

#include <algorithm>
#include <cstdio>
#include <map>

#include "irc/Mirc.h"
#include "util/Strings.h"

namespace ircx {

using namespace gfx::ui;

namespace {

const char* kNickColors[] = {"ff8c69", "7fdbca", "c3e88d", "f78c6c", "82aaff", "c792ea", "ffcb6b", "89ddff", "f07178", "a6e22e", "fd971f", "66d9ef"};

std::string nickColor(const std::string& nick) {
    unsigned h = 5381;
    const std::string l = lower(nick);
    for (std::size_t i = 0; i < l.size(); ++i) h = h * 33 + static_cast<unsigned char>(l[i]);
    return kNickColors[h % (sizeof kNickColors / sizeof kNickColors[0])];
}

std::string esc(const std::string& s) { return escapeRich(s); }

// Byte offset of code point `cp` in UTF-8 text.
std::size_t byteOf(const std::string& s, std::size_t cp) {
    std::size_t i = 0, n = 0;
    while (i < s.size() && n < cp) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        i += c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : 4;
        ++n;
    }
    return std::min(i, s.size());
}

}  // namespace

struct Tui::Impl {
    App& app;
    Ircx& x;
    Client& c;
    Toolbar toolbar;
    RichLabel topic;
    ListBox windows, nicks;
    TextView chat;
    TextInput input;
    StatusBar status;
    Form form;
    TextView help;
    Panel settingsBox;
    int page;
    // what the chat view shows
    int shownId;
    unsigned long shownAdded;
    std::size_t shownCount;
    unsigned long listVersion;
    std::vector<int> windowIds;
    std::map<int, int> highlightsSeen;
    // input
    std::vector<std::string> history;
    int historyAt;
    std::string draft;
    // Tab completion
    std::vector<std::string> candidates;
    std::size_t candidateAt, wordStart;
    std::string completedText;
    // settings page fields
    std::string fNick, fAlt, fUser, fReal, fAway, fQuit, fStamp, fHighlight, fIgnore, fLogDir, fAiUrl, fAiModel, fAiKey, fAiTrigger, fAiAdmins, fAiPrompt,
        fMcpBind, fMcpToken, fScriptDir, fDccIp, fSrvName, fSrvHost, fSrvNick, fSrvJoin, fSrvSaslUser, fSrvSaslPass, fSrvPerform, fSrvPass;
    int fScrollback, fMcpPort, fSrvPort, fTheme, fBotLines, fSteps;
    double fTimeout;
    bool fLog, fJoins, fNicklist, fReconnect, fAiBot, fAiTools, fMcpHttp, fMcpRaw, fAutoload, fDccAuto, fSrvAuto;
    std::string themeName;
    bool helpToTop;

    Impl(App& a, Ircx& i)
        : app(a), x(i), c(*i.client), chat(std::string(), Border::Rounded), help("Help  (Esc: back)"), settingsBox("Settings  (Apply saves to the file; Esc: back)"), page(0),
          shownId(0), shownAdded(0), shownCount(0), listVersion(0), historyAt(-1), candidateAt(0), wordStart(0), fScrollback(0), fMcpPort(0), fSrvPort(6667), fTheme(0),
          fBotLines(4), fSteps(6), fTimeout(180), fLog(true), fJoins(true), fNicklist(true), fReconnect(true), fAiBot(false), fAiTools(true), fMcpHttp(false),
          fMcpRaw(true), fAutoload(true), fDccAuto(false), fSrvAuto(false), helpToTop(false) {}

    // ---------------------------------------------------------------- lines --
    std::string render(const Buffer& b, const Line& l) {
        const gfx::Theme& th = app.theme();
        (void)th;
        std::string out;
        const std::string stamp = x.settings.get("ircx.timestamp");
        if (!stamp.empty()) out += "[dim]" + esc(formatTime(l.time, stamp)) + "[/] ";
        const std::string text = mircToMarkup(l.text);
        const std::string who = esc(l.nick);
        switch (l.kind) {
        case LineKind::Message:
            if (l.self) out += "[b][accent]<" + esc(l.prefix) + who + ">[/][/] ";
            else out += "[#" + nickColor(l.nick) + "]<" + esc(l.prefix) + who + ">[/] ";
            out += l.highlight ? "[b][warn]" + text + "[/][/]" : text;
            break;
        case LineKind::Action: out += "[accent]*[/] [#" + nickColor(l.nick) + "]" + who + "[/] " + (l.highlight ? "[b][warn]" + text + "[/][/]" : text); break;
        case LineKind::Notice: out += "[warn]-" + who + "-[/] " + text; break;
        case LineKind::Join: out += "[good]-->[/] [dim]" + text + "[/]"; break;
        case LineKind::Part:
        case LineKind::Quit: out += "[bad]<--[/] [dim]" + text + "[/]"; break;
        case LineKind::Kick: out += "[bad]<-- " + text + "[/]"; break;
        case LineKind::Nick:
        case LineKind::Mode: out += "[accent]--[/] " + text; break;
        case LineKind::Topic: out += "[accent]--[/] [b]" + text + "[/]"; break;
        case LineKind::Error: out += "[bad]!! " + text + "[/]"; break;
        case LineKind::Ctcp: out += "[accent]ctcp[/] " + text; break;
        case LineKind::Ai: out += l.nick == "you" ? "[b][accent]you>[/][/] " + text : "[b][good]ai>[/][/] " + text; break;
        case LineKind::Info:
        default: out += "[dim]--[/] " + text; break;
        }
        (void)b;
        return out;
    }

    void syncChat() {
        Buffer& b = c.current();
        const std::size_t limit = static_cast<std::size_t>(std::max(100, x.settings.getInt("ircx.scrollback")));
        const std::size_t expected = std::min<std::size_t>(shownCount + static_cast<std::size_t>(b.added - shownAdded), limit);
        if (b.id != shownId || b.lines.size() < expected) {  // another window, or lines removed (/clear)
            std::string all;
            for (std::size_t i = 0; i < b.lines.size(); ++i) all += render(b, b.lines[i]) + "\n";
            chat.setMaxLines(static_cast<std::size_t>(std::max(200, x.settings.getInt("ircx.scrollback"))));
            chat.setText(all);
            shownId = b.id;
            shownAdded = b.added;
            shownCount = b.lines.size();
            return;
        }
        if (b.added != shownAdded) {
            const std::size_t n = static_cast<std::size_t>(std::min<unsigned long>(b.added - shownAdded, b.lines.size()));
            std::string more;
            for (std::size_t i = b.lines.size() - n; i < b.lines.size(); ++i) more += render(b, b.lines[i]) + "\n";
            chat.append(more);
            shownAdded = b.added;
            shownCount = b.lines.size();
        }
    }

    // ---------------------------------------------------------------- lists --
    void syncLists() {
        const std::vector<Buffer*> bs = c.buffers();
        unsigned long v = static_cast<unsigned long>(bs.size()) * 7919 + static_cast<unsigned long>(c.current().id);
        for (std::size_t i = 0; i < bs.size(); ++i) v = v * 31 + bs[i]->version + static_cast<unsigned long>(bs[i]->unread) * 17;
        const std::vector<Server*> ss = c.servers();
        for (std::size_t i = 0; i < ss.size(); ++i) v = v * 31 + static_cast<unsigned long>(ss[i]->state) + (ss[i]->away ? 7 : 0);
        if (v == listVersion) return;
        listVersion = v;
        const gfx::Theme& th = app.theme();
        windows.items.clear();
        windowIds.clear();
        int selected = 0;
        for (std::size_t i = 0; i < bs.size(); ++i) {
            const Buffer& b = *bs[i];
            ListBox::Item it;
            const std::string num = i < 9 ? std::to_string(i + 1) : i == 9 ? std::string("0") : std::string(" ");
            const bool child = b.kind == BufferKind::Channel || b.kind == BufferKind::Query || b.kind == BufferKind::Dcc;
            it.text = num + (child ? "  " : " ") + b.name;
            it.right = b.highlights ? std::to_string(b.highlights) + "!" : b.unread ? std::to_string(b.unread) : std::string();
            it.useColor = true;
            Server* s = b.server.empty() ? 0 : c.server(b.server);
            if (b.highlights) it.color = th.warn;
            else if (b.unread) it.color = th.accent;
            else if ((b.kind == BufferKind::Channel && !b.joined) || (b.kind == BufferKind::Status && s && !s->connected())) it.color = th.dim;
            else it.color = th.text;
            if (b.id == c.current().id) selected = static_cast<int>(i);
            windows.items.push_back(it);
            windowIds.push_back(b.id);
        }
        windows.selected = selected;
        windows.ensureVisible();
        // the nick list
        Buffer& cur = c.current();
        nicks.items.clear();
        Server* s = cur.server.empty() ? 0 : c.server(cur.server);
        if (cur.kind == BufferKind::Channel && s) {
            const std::vector<User> us = cur.sortedUsers(s->isupport);
            for (std::size_t i = 0; i < us.size(); ++i) {
                ListBox::Item it;
                it.text = (us[i].prefix() ? std::string(1, us[i].prefix()) : std::string(" ")) + us[i].nick;
                it.useColor = true;
                it.color = us[i].away ? th.dim : us[i].prefix() == '+' ? th.accent : us[i].prefix() ? th.good : th.text;
                nicks.items.push_back(it);
            }
            nicks.title = std::to_string(us.size()) + " users";
            if (nicks.selected >= static_cast<int>(nicks.items.size())) nicks.selected = -1;
        }
        // highlights in other windows: a notice
        for (std::size_t i = 0; i < bs.size(); ++i) {
            int& seen = highlightsSeen[bs[i]->id];
            if (bs[i]->highlights > seen && bs[i]->id != cur.id && !bs[i]->lines.empty()) {
                const Line& l = bs[i]->lines.back();
                app.notify((bs[i]->kind == BufferKind::Query ? "message from " : "highlight in " + bs[i]->name + " from ") + l.nick + ": " + stripMirc(l.text), 6, Tone::Warn);
            }
            seen = bs[i]->highlights;
        }
    }

    void syncTop() {
        Buffer& b = c.current();
        Server* s = c.serverFor(b);
        std::string t;
        if (b.kind == BufferKind::Channel) {
            t = "[b]" + esc(b.name) + "[/]" + (b.modes.empty() ? std::string() : " [dim](" + esc(b.modes) + ")[/]") + (b.joined ? std::string() : " [bad](not joined)[/]") + "  " +
                (b.topic.empty() ? std::string("[dim]no topic[/]") : mircToMarkup(b.topic));
        } else if (b.kind == BufferKind::Query) t = "[b]" + esc(b.name) + "[/]  [dim]private conversation on " + esc(b.server) + "[/]";
        else if (b.kind == BufferKind::Dcc) t = "[b]" + esc(b.name) + "[/]  [dim]DCC CHAT (direct connection)[/]";
        else if (b.kind == BufferKind::Status && s)
            t = "[b]" + esc(s->cfg.name) + "[/]  " + esc(s->cfg.host) + ":" + std::to_string(s->cfg.port) + "  " + serverStateName(s->state) +
                (s->isupport.network.empty() ? std::string() : "  [dim]" + esc(s->isupport.network) + "[/]");
        else if (b.kind == BufferKind::Special) t = "[b]" + esc(b.name) + "[/]  [dim]results (/search TEXT)[/]";
        else t = "[b]IRCx[/]  [dim]/server add NAME HOST [[PORT], /connect NAME, /join #channel, /help, F1 help, F2 settings[/]";
        topic.setText(t);
        chat.setTitle(b.server.empty() ? b.name : b.server + " / " + b.name);
        input.label = s ? "[" + s->nick + "]" : std::string("[ircx]");
        status.clear();
        const gfx::Theme& th = app.theme();
        if (s) {
            if (s->connected()) status.addLeft(" " + s->cfg.name + " ", th.accentText, th.good);
            else status.addLeft(" " + s->cfg.name + " " + serverStateName(s->state) + " ", th.accentText, s->state == ServerState::Disconnected ? th.bad : th.warn);
            status.addLeft(s->nick + (s->away ? " (away)" : std::string()) + (s->lag >= 0 ? "  lag " + toString(std::floor(s->lag * 1000)) + " ms" : std::string()));
        } else status.addLeft(" ircx ", th.accentText, th.accent);
        if (b.kind == BufferKind::Channel) status.addLeft(b.name + " " + std::to_string(b.users.size()) + " users");
        if (x.ai->busy()) status.addLeft("ai thinking...", th.accentText, th.warn);
        if (x.mcpHttp->running()) status.addLeft("mcp :" + std::to_string(x.mcpHttp->port()));
        if (!chat.following()) status.addRight("scrolled (End)");
        status.addRight(formatTime(wallClock(), "%H:%M") + "  F1 help  F2 settings  Ctrl+Q quit");
    }

    // -------------------------------------------------------------- input --
    void submit(const std::string textIn) {  // a copy: it is the input's own text, cleared below
        const std::string text = textIn;
        if (text.empty()) return;
        if (history.empty() || history.back() != text) history.push_back(text);
        if (history.size() > 500) history.erase(history.begin());
        historyAt = -1;
        input.setText(std::string());
        candidates.clear();
        Buffer& b = c.current();
        c.execute(text, b);
        chat.follow();
    }

    void historyMove(int dir) {
        if (history.empty()) return;
        if (historyAt < 0) {
            if (dir > 0) return;
            draft = input.text;
            historyAt = static_cast<int>(history.size());
        }
        historyAt += dir;
        if (historyAt < 0) historyAt = 0;
        if (historyAt >= static_cast<int>(history.size())) {
            historyAt = -1;
            input.setText(draft);
            return;
        }
        input.setText(history[static_cast<std::size_t>(historyAt)]);
    }

    void complete() {
        const std::string text = input.text;
        const std::size_t cur = byteOf(text, input.cursor());
        if (!candidates.empty() && text == completedText) {  // Tab again: the next candidate
            candidateAt = (candidateAt + 1) % candidates.size();
        } else {
            std::size_t start = cur;
            while (start > 0 && text[start - 1] != ' ') --start;
            const std::string word = text.substr(start, cur - start);
            wordStart = start;
            candidates.clear();
            candidateAt = 0;
            const std::string lw = lower(word);
            Buffer& b = c.current();
            Server* s = c.serverFor(b);
            if (start == 0 && !word.empty() && word[0] == '/') {
                const std::vector<Client::Command>& cmds = c.commands();
                for (std::size_t i = 0; i < cmds.size(); ++i)
                    if (startsWith("/" + cmds[i].name, lw)) candidates.push_back("/" + cmds[i].name + " ");
            } else if (startsWith(lower(text), "/set ") && start == 5) {
                const std::vector<std::pair<std::string, std::string> > all = x.settings.all();
                for (std::size_t i = 0; i < all.size(); ++i)
                    if (startsWith(all[i].first, lw)) candidates.push_back(all[i].first + " ");
            } else if (!word.empty() && s && s->isupport.isChannel(word)) {
                const std::vector<Buffer*> bs = c.buffers();
                for (std::size_t i = 0; i < bs.size(); ++i)
                    if (bs[i]->kind == BufferKind::Channel && startsWith(lower(bs[i]->name), lw)) candidates.push_back(bs[i]->name + " ");
            } else if (!word.empty()) {
                std::vector<std::string> names;
                if (b.kind == BufferKind::Channel && s) {
                    // most recent speakers first, then everyone
                    for (std::size_t i = b.lines.size(); i-- > 0 && names.size() < 50;)
                        if (!b.lines[i].nick.empty() && b.user(b.lines[i].nick, s->casemap()) && std::find(names.begin(), names.end(), b.lines[i].nick) == names.end())
                            names.push_back(b.lines[i].nick);
                    const std::vector<User> us = b.sortedUsers(s->isupport);
                    for (std::size_t i = 0; i < us.size(); ++i)
                        if (std::find(names.begin(), names.end(), us[i].nick) == names.end()) names.push_back(us[i].nick);
                } else if (b.kind == BufferKind::Query) names.push_back(b.name);
                for (std::size_t i = 0; i < names.size(); ++i)
                    if (startsWith(lower(names[i]), lw) && (!s || s->fold(names[i]) != s->fold(s->nick)))
                        candidates.push_back(names[i] + (start == 0 ? ": " : " "));
            }
            if (candidates.empty()) return;
            completedText.clear();
        }
        const std::string base = completedText.empty() ? text : completedText;
        // replace from wordStart to the end of the completed word
        std::size_t end = cur;
        if (!completedText.empty()) end = base.size();
        const std::string before = text.substr(0, wordStart);
        const std::string after = completedText.empty() ? text.substr(cur) : std::string();
        const std::string next = before + candidates[candidateAt] + after;
        (void)end;
        input.setText(next);
        completedText = next;
    }

    // ------------------------------------------------------------ settings --
    std::string serverOfCurrent() {
        Server* s = c.serverFor(c.current());
        if (s) return s->cfg.name;
        const std::vector<Server*> ss = c.servers();
        return ss.empty() ? std::string() : ss[0]->cfg.name;
    }

    void buildSettings() {
        Settings& st = x.settings;
        fNick = st.get("ircx.nick");
        fAlt = st.get("ircx.altnick");
        fUser = st.get("ircx.user");
        fReal = st.get("ircx.realname");
        fAway = st.get("ircx.away_message");
        fQuit = st.get("ircx.quit_message");
        fStamp = st.get("ircx.timestamp");
        fHighlight = st.get("ircx.highlight");
        fIgnore = st.get("ircx.ignore");
        fLogDir = st.get("ircx.log_dir");
        fScrollback = st.getInt("ircx.scrollback");
        fLog = st.getBool("ircx.log");
        fJoins = st.getBool("ircx.show_joins");
        fNicklist = st.getBool("ircx.nicklist");
        fReconnect = st.getBool("ircx.autoreconnect");
        const std::vector<std::string> themes = gfx::themeNames();
        fTheme = 0;
        for (std::size_t i = 0; i < themes.size(); ++i)
            if (themes[i] == st.get("ircx.theme")) fTheme = static_cast<int>(i);
        fAiUrl = st.get("ai.base_url");
        fAiModel = st.get("ai.model");
        fAiKey = st.get("ai.api_key");
        fAiTrigger = st.get("ai.bot_trigger");
        fAiAdmins = st.get("ai.bot_admins");
        fAiPrompt = st.get("ai.system_prompt");
        fAiBot = st.getBool("ai.bot");
        fAiTools = st.getBool("ai.tools");
        fTimeout = st.getNum("ai.timeout");
        fBotLines = st.getInt("ai.bot_max_lines");
        fSteps = st.getInt("ai.max_steps");
        fMcpHttp = st.getBool("mcp.http");
        fMcpBind = st.get("mcp.bind");
        fMcpPort = st.getInt("mcp.port");
        fMcpToken = st.get("mcp.token");
        fMcpRaw = st.getBool("mcp.allow_raw");
        fScriptDir = st.get("script.dir");
        fAutoload = st.getBool("script.autoload");
        fDccIp = st.get("dcc.ip");
        fDccAuto = st.getBool("dcc.auto_accept");
        fSrvName = serverOfCurrent();
        const std::string p = "server." + fSrvName + ".";
        fSrvHost = st.get(p + "host");
        fSrvPort = st.getInt(p + "port");
        fSrvNick = st.isSet(p + "nick") ? st.get(p + "nick") : std::string();
        fSrvJoin = st.get(p + "autojoin");
        fSrvAuto = st.getBool(p + "autoconnect");
        fSrvSaslUser = st.get(p + "sasl_user");
        fSrvSaslPass = st.get(p + "sasl_password");
        fSrvPass = st.get(p + "password");
        fSrvPerform = st.get(p + "perform");

        form.clear();
        form.section("Server" + (fSrvName.empty() ? std::string(" (none yet: give a name to add one)") : " " + fSrvName))
            .text("Name", &fSrvName, "e.g. libera")
            .text("Host", &fSrvHost, "irc.libera.chat (plain TCP; TLS: stunnel, see README)")
            .number("Port", &fSrvPort, 1, 65535)
            .text("Nick here", &fSrvNick, "default: the nick below")
            .text("Autojoin", &fSrvJoin, "#chan1,#chan2 key")
            .check("Connect at start", &fSrvAuto)
            .text("SASL account", &fSrvSaslUser, "empty: no SASL")
            .text("SASL password", &fSrvSaslPass)
            .text("Server password", &fSrvPass)
            .text("Perform", &fSrvPerform, "/msg NickServ IDENTIFY ...; /mode me +x")
            .section("Identity")
            .text("Nick", &fNick)
            .text("Alternative nick", &fAlt)
            .text("User name", &fUser)
            .text("Real name", &fReal)
            .text("Away message", &fAway)
            .text("Quit message", &fQuit)
            .section("Display and logs")
            .choice("Theme", themes, &fTheme)
            .text("Time stamp", &fStamp, "%H:%M (strftime; empty: none)")
            .number("Scrollback lines", &fScrollback, 100, 100000, 100)
            .check("Show joins and parts", &fJoins)
            .check("Nick list", &fNicklist)
            .text("Highlight words", &fHighlight, "comma separated")
            .text("Ignore masks", &fIgnore, "nick!user@host, comma separated")
            .check("Log windows", &fLog)
            .text("Log directory", &fLogDir)
            .check("Reconnect", &fReconnect)
            .section("AI assistant", false)
            .text("API base URL", &fAiUrl, "http://host:port/v1")
            .text("Model", &fAiModel, "empty: the first listed")
            .text("API key", &fAiKey, "empty: none")
            .number("Timeout (s)", &fTimeout, 5, 3600, 5, 0)
            .number("Tool rounds", &fSteps, 1, 50)
            .check("Use tools", &fAiTools)
            .text("Extra instructions", &fAiPrompt)
            .check("Channel bot", &fAiBot)
            .text("Bot trigger", &fAiTrigger, "!ai")
            .text("Bot admins", &fAiAdmins, "nick!*@host, comma separated")
            .number("Bot lines", &fBotLines, 1, 20)
            .section("MCP server", false)
            .check("HTTP server", &fMcpHttp)
            .text("Listen on", &fMcpBind, "127.0.0.1")
            .number("Port", &fMcpPort, 1, 65535)
            .text("Bearer token", &fMcpToken, "empty: none")
            .check("Admin tools (raw, commands)", &fMcpRaw)
            .section("Scripts and DCC", false)
            .text("Script folder", &fScriptDir)
            .check("Load scripts at start", &fAutoload)
            .text("DCC address", &fDccIp, "empty: the server connection's")
            .check("Accept DCC CHAT offers", &fDccAuto)
            .separator()
            .button("Apply and save", [this]() { applySettings(); })
            .button("Back", [this]() { showPage(0); });
    }

    void applySettings() {
        Settings& st = x.settings;
        std::string e, errors;
        auto set = [&](const std::string& k, const std::string& v) {
            if (!st.set(k, v, e)) errors += e + "; ";
        };
        auto yes = [](bool b) { return std::string(b ? "yes" : "no"); };
        set("ircx.nick", fNick);
        set("ircx.altnick", fAlt);
        set("ircx.user", fUser);
        set("ircx.realname", fReal);
        set("ircx.away_message", fAway);
        set("ircx.quit_message", fQuit);
        const std::vector<std::string> themes = gfx::themeNames();
        if (fTheme >= 0 && fTheme < static_cast<int>(themes.size())) set("ircx.theme", themes[static_cast<std::size_t>(fTheme)]);
        set("ircx.timestamp", fStamp);
        set("ircx.scrollback", std::to_string(fScrollback));
        set("ircx.show_joins", yes(fJoins));
        set("ircx.nicklist", yes(fNicklist));
        set("ircx.highlight", fHighlight);
        set("ircx.ignore", fIgnore);
        set("ircx.log", yes(fLog));
        set("ircx.log_dir", fLogDir);
        set("ircx.autoreconnect", yes(fReconnect));
        set("ai.base_url", fAiUrl);
        set("ai.model", fAiModel);
        set("ai.api_key", fAiKey);
        set("ai.timeout", toString(fTimeout));
        set("ai.max_steps", std::to_string(fSteps));
        set("ai.tools", yes(fAiTools));
        set("ai.system_prompt", fAiPrompt);
        set("ai.bot", yes(fAiBot));
        set("ai.bot_trigger", fAiTrigger);
        set("ai.bot_admins", fAiAdmins);
        set("ai.bot_max_lines", std::to_string(fBotLines));
        set("mcp.http", yes(fMcpHttp));
        set("mcp.bind", fMcpBind);
        set("mcp.port", std::to_string(fMcpPort));
        set("mcp.token", fMcpToken);
        set("mcp.allow_raw", yes(fMcpRaw));
        set("script.dir", fScriptDir);
        set("script.autoload", yes(fAutoload));
        set("dcc.ip", fDccIp);
        set("dcc.auto_accept", yes(fDccAuto));
        const std::string name = trim(fSrvName);
        if (!name.empty() && name.find(' ') == std::string::npos && !fSrvHost.empty()) {
            const std::string p = "server." + name + ".";
            set(p + "host", fSrvHost);
            set(p + "port", std::to_string(fSrvPort));
            if (fSrvNick.empty()) st.unset(p + "nick");
            else set(p + "nick", fSrvNick);
            set(p + "autojoin", fSrvJoin);
            set(p + "autoconnect", yes(fSrvAuto));
            set(p + "sasl_user", fSrvSaslUser);
            set(p + "sasl_password", fSrvSaslPass);
            set(p + "password", fSrvPass);
            set(p + "perform", fSrvPerform);
            Server* s = c.server(name);
            if (s) {
                const ServerState keep = s->state;
                s->cfg = c.configFor(name);
                s->state = keep;
            } else c.addServer(c.configFor(name));
        }
        if (!st.save(e)) errors += e;
        app.setTheme(gfx::theme(st.get("ircx.theme")));
        themeName = st.get("ircx.theme");
        if (fMcpHttp && !x.mcpHttp->running()) x.startMcpHttp(e);
        if (!fMcpHttp && x.mcpHttp->running()) x.stopMcpHttp();
        shownId = 0;  // time stamps may have changed: draw the chat again
        listVersion = 0;
        if (errors.empty()) app.notify("settings saved to " + st.path(), 4, Tone::Good);
        else app.notify("not saved: " + errors, 8, Tone::Bad);
    }

    void showPage(int p) {
        page = p;
        if (p == 1) {
            buildSettings();
            app.focus(form);
            form.focusFirst();
        } else if (p == 2) {
            help.setText("[b]Keys[/]\n"
                         "  Enter            send the line (text to the window, /command)\n"
                         "  Up / Down        input history\n"
                         "  Tab              complete a nick, #channel, /command or setting name (again: the next one)\n"
                         "  PgUp / PgDn      scroll the chat; End (in the chat) or sending follows the newest line again\n"
                         "  Ctrl+N / Ctrl+P  next / previous window (also Alt+Right / Alt+Left)\n"
                         "  Alt+1 .. Alt+9   window 1-9, Alt+0 window 10\n"
                         "  Ctrl+F           search every window's scrollback\n"
                         "  F1 / F2 / Esc    help / settings / back to the chat\n"
                         "  Ctrl+Q           quit\n"
                         "\n[b]Formatting what you type[/]  %B bold  %I italic  %U underline  %S strike  %R reverse  %C4,1 colours  %O reset  %% a percent sign\n\n[b]Commands[/]  (/help COMMAND for one)\n" + esc(c.helpText()));
            app.focus(help);
            helpToTop = true;  // after the next frame has laid the text out
        } else app.focus(input);
    }

    bool filter(const gfx::terminal::Event& e) {
        if (e.type != gfx::terminal::EventType::Key || app.popupOpen()) return false;
        using namespace gfx::terminal;
        if (e.isKey(KeyF1)) {
            showPage(page == 2 ? 0 : 2);
            return true;
        }
        if (e.isKey(KeyF2)) {
            showPage(page == 1 ? 0 : 1);
            return true;
        }
        if (e.ctrl && (e.key == 'q' || e.key == 'Q')) {
            app.trigger("quit");
            return true;
        }
        if (page != 0) {
            if (e.isKey(KeyEscape)) {
                showPage(0);
                return true;
            }
            return false;
        }
        if (e.ctrl && (e.key == 'n' || e.key == 'N')) {
            c.execute("/next", c.current());
            return true;
        }
        if (e.ctrl && (e.key == 'p' || e.key == 'P')) {
            c.execute("/prev", c.current());
            return true;
        }
        if (e.alt && e.key == KeyRight) {
            c.execute("/next", c.current());
            return true;
        }
        if (e.alt && e.key == KeyLeft) {
            c.execute("/prev", c.current());
            return true;
        }
        if (e.alt && e.key >= '0' && e.key <= '9') {
            const int n = e.key == '0' ? 10 : e.key - '0';
            const std::vector<Buffer*> bs = c.buffers();
            if (n <= static_cast<int>(bs.size())) c.setCurrent(bs[static_cast<std::size_t>(n - 1)]->id);
            return true;
        }
        if (e.ctrl && (e.key == 'f' || e.key == 'F')) {
            app.ask("Search", "Text:", std::string(), [this](const std::string& t) {
                if (!trim(t).empty()) c.execute("/search " + t, c.current());
            }, "every window's scrollback");
            return true;
        }
        if (e.isKey(KeyPageUp) || e.isKey(KeyPageDown)) {
            chat.scrollBy((e.isKey(KeyPageUp) ? -1 : 1) * std::max(1, chat.visibleRows() - 1));
            return true;
        }
        if (app.focused() == &input) {
            if (e.isKey(KeyTab)) {
                complete();
                return true;
            }
            if (!e.isKey(KeyTab) && !e.isKey(KeyBackTab)) {
                if (!candidates.empty() && !e.isKey(KeyTab)) candidates.clear(), completedText.clear();
            }
            if (e.isKey(KeyUp)) {
                historyMove(-1);
                return true;
            }
            if (e.isKey(KeyDown)) {
                historyMove(1);
                return true;
            }
        }
        return false;
    }
};

Tui::Tui(App& app, Ircx& ircx) : impl_(new Impl(app, ircx)) {
    Impl& m = *impl_;
    Client& c = m.c;
    app.setTheme(gfx::theme(ircx.settings.get("ircx.theme")));
    m.themeName = ircx.settings.get("ircx.theme");
    m.windows.border = true;
    m.windows.title = "Windows";
    m.nicks.border = true;
    m.nicks.title = "Users";
    m.chat.setMarkup(true).setPlaceholder("nothing here yet");
    m.chat.setMaxLines(static_cast<std::size_t>(std::max(200, ircx.settings.getInt("ircx.scrollback"))));
    m.chat.setMaxBytes(0);
    m.input.placeholder = "type a message, or /help";
    m.input.maxLength = 2000;
    m.input.onSubmit = [&m](const std::string& t) { m.submit(t); };
    m.windows.onSelect = [&m, &c](int i) {
        if (i >= 0 && i < static_cast<int>(m.windowIds.size())) c.setCurrent(m.windowIds[static_cast<std::size_t>(i)]);
    };
    m.windows.onActivate = [&m, &app](int) { app.focus(m.input); };
    m.nicks.onActivate = [&m, &c](int i) {
        if (i < 0 || i >= static_cast<int>(m.nicks.items.size())) return;
        std::string n = m.nicks.items[static_cast<std::size_t>(i)].text.substr(1);
        c.execute("/query " + n, c.current());
        m.app.focus(m.input);
    };
    m.status.showNotices = true;

    Actions& acts = app.actions();
    acts.add("quit", "Quit", [&c, &app]() {
        c.quitAll(std::string());
        app.quit();
    }).ctrlKey('q').group("IRCx");
    acts.add("settings", "Settings", [&m]() { m.showPage(m.page == 1 ? 0 : 1); }).key(gfx::terminal::KeyF2).group("IRCx");
    acts.add("help", "Help", [&m]() { m.showPage(m.page == 2 ? 0 : 2); }).key(gfx::terminal::KeyF1).group("IRCx");
    acts.add("search", "Search...", [&c, &app]() {
        app.ask("Search", "Text:", std::string(), [&c](const std::string& t) {
            if (!trim(t).empty()) c.execute("/search " + t, c.current());
        }, "every window's scrollback");
    }).group("IRCx");
    acts.add("connect", "Connect...", [&c, &app]() {
        app.ask("Connect", "Server name or host[:port]:", std::string(), [&c](const std::string& t) {
            if (!trim(t).empty()) c.execute("/server " + trim(t), c.current());
        }, "a configured name, or a new host (added to the settings)");
    }).group("Servers");
    acts.add("join", "Join...", [&c, &app]() {
        app.ask("Join", "Channel:", "#", [&c](const std::string& t) {
            if (trim(t).size() > 1) c.execute("/join " + trim(t), c.current());
        });
    }).group("Servers");
    acts.add("close", "Close window", [&c]() { c.execute("/close", c.current()); }).group("Windows");
    acts.add("ai.ask", "Ask the AI...", [&c, &app]() {
        app.ask("AI assistant", "Question:", std::string(), [&c](const std::string& t) {
            if (!trim(t).empty()) c.execute("/ai " + t, c.current());
        }, "it can read and act on the client (/ai summarize #channel)");
    }).group("AI");
    acts.add("ai.summary", "Summarize this window", [&c]() {
        Buffer& b = c.current();
        c.execute("/ai summarize the recent conversation in " + b.name + (b.server.empty() ? std::string() : " on " + b.server), b);
    }).group("AI");
    acts.add("mcp", "MCP server status", [&c]() { c.execute("/mcp", c.current()); }).group("AI");

    m.toolbar.menu("Servers", [&c, &app](Menu& menu) {
        menu.items.clear();
        const std::vector<Server*> ss = c.servers();
        for (std::size_t i = 0; i < ss.size(); ++i) menu.addItem((ss[i]->connected() ? "Disconnect " : "Connect ") + ss[i]->cfg.name, serverStateName(ss[i]->state));
        menu.addSeparator();
        menu.addItem("Connect to...");
        menu.addItem("Join a channel...");
        menu.onPick = [&c, &app, ss](int i) {
            if (i >= 0 && i < static_cast<int>(ss.size())) {
                Server* s = ss[static_cast<std::size_t>(i)];
                c.execute((s->connected() ? "/disconnect " : "/connect ") + s->cfg.name, c.current());
            } else if (i == static_cast<int>(ss.size()) + 1) app.trigger("connect");
            else if (i == static_cast<int>(ss.size()) + 2) app.trigger("join");
        };
    });
    m.toolbar.menu("Windows", [&c](Menu& menu) {
        menu.items.clear();
        const std::vector<Buffer*> bs = c.buffers();
        for (std::size_t i = 0; i < bs.size(); ++i) menu.addItem((bs[i]->server.empty() ? std::string() : bs[i]->server + " / ") + bs[i]->name, i < 9 ? "Alt+" + std::to_string(i + 1) : std::string(), bs[i]->id == c.current().id);
        std::vector<int> ids;
        for (std::size_t i = 0; i < bs.size(); ++i) ids.push_back(bs[i]->id);
        menu.onPick = [&c, ids](int i) {
            if (i >= 0 && i < static_cast<int>(ids.size())) c.setCurrent(ids[static_cast<std::size_t>(i)]);
        };
    });
    m.toolbar.menu("AI", std::vector<std::string>{"ai.ask", "ai.summary", "-", "mcp"});
    m.toolbar.action("search").action("settings").action("help").action("quit");

    Layout main = column()
                      .add(m.topic, fixed(1))
                      .add(row().add(m.windows, fixed(24)).add(m.chat, flex()).add(row().add(m.nicks, fixed(22)).showIf([&c, &ircx]() {
                          return c.current().kind == BufferKind::Channel && ircx.settings.getBool("ircx.nicklist");
                      }),
                                                                                              fit()),
                           flex())
                      .add(m.input, fixed(1));
    app.autoFocus = false;
    app.setLayout(column()
                      .add(m.toolbar, fit())
                      .add(stack().add(main).add(framed(m.settingsBox, m.form)).add(m.help).page([&m]() { return m.page; }), flex())
                      .add(m.status, fixed(1)));
    app.focus(m.input);
    app.eventFilter = [&m](const gfx::terminal::Event& e) { return m.filter(e); };
    c.onQuit = [&app]() { app.quit(); };
    tick();
}

Tui::~Tui() {}

int Tui::page() const { return impl_->page; }
void Tui::showPage(int p) { impl_->showPage(p); }

void Tui::tick() {
    Impl& m = *impl_;
    m.x.runOnce(0);
    if (m.x.settings.get("ircx.theme") != m.themeName) {
        m.themeName = m.x.settings.get("ircx.theme");
        m.app.setTheme(gfx::theme(m.themeName));
        m.listVersion = 0;
    }
    if (m.helpToTop) {
        m.help.scrollTo(0);
        m.helpToTop = false;
    }
    m.syncChat();
    m.syncLists();
    m.syncTop();
    // the keys belong to the input line unless the user went to a list or the chat
    if (m.page == 0 && !m.app.popupOpen() && (m.app.focused() == 0 || m.app.focused() == &m.toolbar)) m.app.focus(m.input);
}

void Tui::applySettings() { impl_->applySettings(); }

int runTui(Ircx& ircx, bool trueColor) {
    App app(gfx::theme(ircx.settings.get("ircx.theme")));
    app.setColorMode(trueColor ? gfx::ColorMode::TrueColor : gfx::ColorMode::Palette256);
    Tui tui(app, ircx);
    ircx.start(true);
    app.run(30, [&tui]() { tui.tick(); });
    ircx.client->quitAll(std::string());
    for (int i = 0; i < 5; ++i) ircx.runOnce(20);  // let the QUITs go out
    return 0;
}

}  // namespace ircx
