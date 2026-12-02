// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/irc/Commands.cpp
//  Layer:  IRC client engine (no interface)
//
//  What this file does
//  -------------------
//  The command line: execute() and the built-in commands (/join, /msg,
//  /server, /set, /search, /dcc ...), each with its usage and help text
//  (/help and the README's command table come from the same strings).
//  An unknown command is sent to the server as it is (/motd, /stats ...).
//  The program adds its own (/ai, /script, /eval, /mcp) with addCommand().
// ============================================================================
#include <algorithm>
#include <cstdlib>

#include "irc/Client.h"
#include "irc/Mirc.h"
#include "util/Strings.h"

namespace ircx {

namespace {

void fail(const std::string& m) {
    Client::CommandError e;
    e.message = m;
    throw e;
}

}  // namespace

void Client::addCommand(const std::string& name, const std::string& usage, const std::string& help, CommandFn run, const std::string& group) {
    Command c;
    c.name = lower(name);
    c.usage = usage;
    c.help = help;
    c.group = group;
    c.run = run;
    for (std::size_t i = 0; i < commands_.size(); ++i)
        if (commands_[i].name == c.name) {
            commands_[i] = c;
            return;
        }
    commands_.push_back(c);
}

void Client::removeCommand(const std::string& name) {
    for (std::size_t i = 0; i < commands_.size(); ++i)
        if (commands_[i].name == lower(name)) {
            commands_.erase(commands_.begin() + static_cast<long>(i));
            return;
        }
}

const Client::Command* Client::command(const std::string& name) const {
    for (std::size_t i = 0; i < commands_.size(); ++i)
        if (commands_[i].name == lower(name)) return &commands_[i];
    return 0;
}

std::string Client::helpText() const {
    std::vector<std::string> groups;
    for (std::size_t i = 0; i < commands_.size(); ++i)
        if (std::find(groups.begin(), groups.end(), commands_[i].group) == groups.end()) groups.push_back(commands_[i].group);
    std::string out;
    for (std::size_t g = 0; g < groups.size(); ++g) {
        out += (g ? "\n" : "") + groups[g] + ":\n";
        for (std::size_t i = 0; i < commands_.size(); ++i)
            if (commands_[i].group == groups[g]) {
                std::string u = commands_[i].usage;
                if (u.size() < 34) u += std::string(34 - u.size(), ' ');
                out += "  " + u + " " + commands_[i].help + "\n";
            }
    }
    return out;
}

bool Client::execute(const std::string& inputIn, Buffer& where, std::string* errorOut) {
    std::string input = inputIn;
    while (!input.empty() && (input[input.size() - 1] == '\r' || input[input.size() - 1] == '\n')) input.erase(input.size() - 1);
    if (input.empty()) return true;
    const int whereId = where.id;
    auto report = [&](const std::string& e) {
        Buffer* b = buffer(whereId);
        echo(b ? *b : current(), LineKind::Error, e);
        if (errorOut) *errorOut = e;
        return false;
    };
    if (input[0] == '/' && !(input.size() > 1 && input[1] == '/')) {
        const std::size_t sp = input.find(' ');
        const std::string name = lower(input.substr(1, sp == std::string::npos ? std::string::npos : sp - 1));
        const std::string args = sp == std::string::npos ? std::string() : input.substr(sp + 1);
        const Command* c = command(name);
        if (c) {
            CommandFn run = c->run;
            try {
                run(where, args);
            } catch (CommandError& e) {
                return report(e.message);
            }
            return true;
        }
        Server* s = serverFor(where);
        if (!s || !s->connected()) return report("unknown command /" + name + " (/help lists them)");
        sendRaw(*s, upperAscii(name) + (args.empty() ? std::string() : " " + args));
        return true;
    }
    if (input.size() > 1 && input[0] == '/' && input[1] == '/') input.erase(0, 1);
    const std::string text = encodeInput(input);
    std::string err;
    if (where.kind == BufferKind::Channel || where.kind == BufferKind::Query) {
        if (!say(where.server, where.name, text, err)) return report(err);
        return true;
    }
    if (where.kind == BufferKind::Dcc) {
        if (!say(where.server, where.name, text, err)) return report(err);
        return true;
    }
    return report("this window is not a channel or a query: /msg TARGET TEXT, or /join #channel");
}

void Client::registerCommands() {
    Client& c = *this;
    auto needServer = [&c](Buffer& w) -> Server& {
        Server* s = c.serverFor(w);
        if (!s) fail("no server here: switch to a server's window, or /server NAME");
        if (!s->connected()) fail("not connected to " + s->cfg.name + " (/connect " + s->cfg.name + ")");
        return *s;
    };
    auto chanOf = [](Buffer& w, std::vector<std::string>& a, Server& s) -> std::string {
        if (!a.empty() && s.isupport.isChannel(a[0])) {
            const std::string ch = a[0];
            a.erase(a.begin());
            return ch;
        }
        if (w.kind != BufferKind::Channel) fail("not in a channel window: give the channel");
        return w.name;
    };
    auto modeOn = [&c, needServer, chanOf](char sign, char mode) {
        return [&c, needServer, chanOf, sign, mode](Buffer& w, const std::string& args) {
            Server& s = needServer(w);
            std::vector<std::string> a = words(args);
            const std::string ch = chanOf(w, a, s);
            if (a.empty()) fail("which nick?");
            for (std::size_t i = 0; i < a.size(); i += 4) {
                std::vector<std::string> chunk(a.begin() + static_cast<long>(i), a.begin() + static_cast<long>(std::min(a.size(), i + 4)));
                c.sendRaw(s, "MODE " + ch + " " + std::string(1, sign) + std::string(chunk.size(), mode) + " " + ircx::join(chunk, " "));
            }
        };
    };

    // ---- servers
    addCommand("server", "/server [NAME | add NAME HOST [PORT] | remove NAME]",
               "list servers, connect to one, or add / remove one (saved in the settings)", [&c](Buffer&, const std::string& args) {
        const std::vector<std::string> a = words(args);
        if (a.empty()) {
            const std::vector<Server*> ss = c.servers();
            if (ss.empty()) c.info("no servers: /server add NAME HOST [PORT]");
            for (std::size_t i = 0; i < ss.size(); ++i)
                c.info(ss[i]->cfg.name + "  " + ss[i]->cfg.host + ":" + std::to_string(ss[i]->cfg.port) + "  " + serverStateName(ss[i]->state) +
                       (ss[i]->connected() ? "  as " + ss[i]->nick : std::string()));
            return;
        }
        std::string err;
        if (a[0] == "add") {
            if (a.size() < 3) fail("/server add NAME HOST [PORT]");
            const std::string p = "server." + a[1] + ".";
            if (!c.settings().set(p + "host", a[2], err) || !c.settings().set(p + "port", a.size() > 3 ? a[3] : "6667", err)) fail(err);
            c.settings().save(err);
            c.addServer(c.configFor(a[1]));
            c.info("server " + a[1] + " added: /connect " + a[1]);
            return;
        }
        if (a[0] == "remove") {
            if (a.size() < 2) fail("/server remove NAME");
            c.disconnect(a[1], std::string());
            c.settings().removeServer(a[1]);
            c.settings().save(err);
            for (std::size_t i = 0; i < c.servers_.size(); ++i)
                if (iequals(c.servers_[i]->cfg.name, a[1])) {
                    c.servers_.erase(c.servers_.begin() + static_cast<long>(i));
                    break;
                }
            c.info("server " + a[1] + " removed");
            return;
        }
        if (!c.server(a[0])) {
            const std::vector<std::string> known = c.settings().serverNames();
            bool configured = false;
            for (std::size_t i = 0; i < known.size(); ++i) configured = configured || iequals(known[i], a[0]);
            if (!configured) {  // a host name: add it under its first label
                std::string host = a[0];
                int port = a.size() > 1 ? std::atoi(a[1].c_str()) : 6667;
                const std::size_t colon = host.rfind(':');
                if (colon != std::string::npos && host.find(':') == colon) {
                    port = std::atoi(host.c_str() + colon + 1);
                    host = host.substr(0, colon);
                }
                std::string name = split(host, '.').empty() ? host : split(host, '.')[0];
                if (name == "irc" && split(host, '.').size() > 1) name = split(host, '.')[1];
                c.settings().set("server." + name + ".host", host, err);
                c.settings().set("server." + name + ".port", std::to_string(port > 0 ? port : 6667), err);
                c.settings().save(err);
                c.addServer(c.configFor(name));
                if (!c.connect(name, err)) fail(err);
                return;
            }
        }
        if (!c.connect(a[0], err)) fail(err);
    }, "Servers");
    addCommand("connect", "/connect [NAME]", "connect to a configured server (default: this window's)", [&c](Buffer& w, const std::string& args) {
        std::string name = trim(args);
        if (name.empty()) {
            Server* s = c.serverFor(w);
            if (!s) fail("/connect NAME");
            name = s->cfg.name;
        }
        std::string err;
        if (!c.connect(name, err)) fail(err);
    }, "Servers");
    addCommand("disconnect", "/disconnect [NAME] [REASON]", "leave a server (no reconnect)", [&c](Buffer& w, const std::string& args) {
        std::vector<std::string> a = words(args, 2);
        Server* s = !a.empty() ? c.server(a[0]) : 0;
        std::string reason = a.size() > 1 ? a[1] : std::string();
        if (!s) {
            s = c.serverFor(w);
            reason = trim(args);
        }
        if (!s) fail("/disconnect NAME");
        c.disconnect(s->cfg.name, reason);
    }, "Servers");
    addCommand("reconnect", "/reconnect [NAME]", "drop and connect again", [&c](Buffer& w, const std::string& args) {
        Server* s = trim(args).empty() ? c.serverFor(w) : c.server(trim(args));
        if (!s) fail("/reconnect NAME");
        const std::string name = s->cfg.name;
        c.disconnect(name, "reconnecting");
        std::string err;
        if (!c.connect(name, err)) fail(err);
    }, "Servers");
    addCommand("quit", "/quit [MESSAGE]", "leave every server and exit", [&c](Buffer&, const std::string& args) {
        c.quitAll(trim(args));
        c.requestQuit();
        if (c.onQuit) c.onQuit();
    }, "Servers");
    addCommand("raw", "/raw LINE", "send a line to the server as it is (also /quote)", [&c, needServer](Buffer& w, const std::string& args) {
        Server& s = needServer(w);
        if (trim(args).empty()) fail("/raw LINE");
        c.sendRaw(s, args);
        c.echo(c.replyBuffer(s), LineKind::Info, "-> " + args);
    }, "Servers");
    addCommand("quote", "/quote LINE", "the same as /raw", [&c](Buffer& w, const std::string& args) { c.execute("/raw " + args, w); }, "Servers");

    // ---- channels and messages
    addCommand("join", "/join #CHANNEL[,#CHANNEL] [KEY]", "join channels", [&c, needServer](Buffer& w, const std::string& args) {
        Server& s = needServer(w);
        const std::vector<std::string> a = words(args);
        if (a.empty()) fail("/join #channel");
        std::vector<std::string> chans = split(a[0], ',');
        for (std::size_t i = 0; i < chans.size(); ++i)
            if (!s.isupport.isChannel(chans[i])) chans[i] = "#" + chans[i];
        c.sendRaw(s, "JOIN " + ircx::join(chans, ",") + (a.size() > 1 ? " " + a[1] : std::string()));
    });
    addCommand("part", "/part [#CHANNEL] [REASON]", "leave a channel (default: this one)", [&c, needServer, chanOf](Buffer& w, const std::string& args) {
        Server& s = needServer(w);
        std::vector<std::string> a = words(args, 2);
        const std::string ch = chanOf(w, a, s);
        std::string err;
        std::string reason = a.empty() ? std::string() : (a.size() > 1 ? a[0] + " " + a[1] : a[0]);
        if (!c.part(s.cfg.name, ch, reason, err)) fail(err);
    });
    addCommand("cycle", "/cycle [#CHANNEL]", "part and join again", [&c, needServer, chanOf](Buffer& w, const std::string& args) {
        Server& s = needServer(w);
        std::vector<std::string> a = words(args);
        const std::string ch = chanOf(w, a, s);
        c.sendRaw(s, "PART " + ch);
        c.sendRaw(s, "JOIN " + ch);
    });
    addCommand("msg", "/msg TARGET TEXT", "send a message to a nick or channel", [&c, needServer](Buffer& w, const std::string& args) {
        const std::vector<std::string> a = words(args, 2);
        if (a.size() < 2) fail("/msg TARGET TEXT");
        std::string err;
        if (!a[0].empty() && a[0][0] == '=') {
            if (!c.say(std::string(), a[0], encodeInput(a[1]), err)) fail(err);
            return;
        }
        Server& s = needServer(w);
        if (!c.say(s.cfg.name, a[0], encodeInput(a[1]), err)) fail(err);
    });
    addCommand("query", "/query NICK [TEXT]", "open a private window (and send TEXT)", [&c, needServer](Buffer& w, const std::string& args) {
        Server& s = needServer(w);
        const std::vector<std::string> a = words(args, 2);
        if (a.empty()) fail("/query NICK");
        Buffer& q = c.open(s.cfg.name, a[0], BufferKind::Query);
        c.setCurrent(q.id);
        std::string err;
        if (a.size() > 1 && !c.say(s.cfg.name, a[0], encodeInput(a[1]), err)) fail(err);
    });
    addCommand("me", "/me ACTION", "an action in this window (* nick waves)", [&c](Buffer& w, const std::string& args) {
        if (w.kind != BufferKind::Channel && w.kind != BufferKind::Query && w.kind != BufferKind::Dcc) fail("/me works in a channel, query or DCC window");
        std::string err;
        if (!c.action(w.server, w.name, encodeInput(args), err)) fail(err);
    });
    addCommand("notice", "/notice TARGET TEXT", "send a notice", [&c, needServer](Buffer& w, const std::string& args) {
        Server& s = needServer(w);
        const std::vector<std::string> a = words(args, 2);
        if (a.size() < 2) fail("/notice TARGET TEXT");
        std::string err;
        if (!c.notice(s.cfg.name, a[0], encodeInput(a[1]), err)) fail(err);
    });
    addCommand("nick", "/nick NEWNICK", "change your nick", [&c](Buffer& w, const std::string& args) {
        Server* s = c.serverFor(w);
        if (!s) fail("no server here");
        const std::string n = trim(args);
        if (n.empty()) fail("/nick NEWNICK");
        if (s->state == ServerState::Disconnected) {
            s->cfg.nick = n;
            s->nick = n;
            c.info("nick for " + s->cfg.name + " set to " + n);
            return;
        }
        c.sendRaw(*s, "NICK " + n);
    });
    addCommand("topic", "/topic [#CHANNEL] [TEXT]", "show or set the topic", [&c, needServer](Buffer& w, const std::string& args) {
        Server& s = needServer(w);
        std::vector<std::string> a = words(args, 2);
        std::string ch;
        std::string text = args;
        if (!a.empty() && s.isupport.isChannel(a[0])) {
            ch = a[0];
            text = a.size() > 1 ? a[1] : std::string();
        } else {
            if (w.kind != BufferKind::Channel) fail("/topic #channel [text]");
            ch = w.name;
        }
        if (trim(text).empty()) {
            Buffer* b = c.find(s.cfg.name, ch);
            if (b && !b->topic.empty()) c.echo(*b, LineKind::Topic, "topic: " + b->topic + (b->topicBy.empty() ? std::string() : " (set by " + b->topicBy + ")"));
            else c.sendRaw(s, "TOPIC " + ch);
        } else c.sendRaw(s, "TOPIC " + ch + " :" + encodeInput(text));
    });
    addCommand("kick", "/kick [#CHANNEL] NICK [REASON]", "remove someone from a channel", [&c, needServer, chanOf](Buffer& w, const std::string& args) {
        Server& s = needServer(w);
        std::vector<std::string> a = words(args);
        const std::string ch = chanOf(w, a, s);
        if (a.empty()) fail("/kick NICK [reason]");
        const std::string nick = a[0];
        a.erase(a.begin());
        c.sendRaw(s, "KICK " + ch + " " + nick + " :" + (a.empty() ? nick : ircx::join(a, " ")));
    });
    addCommand("ban", "/ban [#CHANNEL] NICK|MASK", "ban (a nick becomes *!*@host when known)", [&c, needServer, chanOf](Buffer& w, const std::string& args) {
        Server& s = needServer(w);
        std::vector<std::string> a = words(args);
        const std::string ch = chanOf(w, a, s);
        if (a.empty()) fail("/ban NICK|MASK");
        std::string mask = a[0];
        if (mask.find('!') == std::string::npos && mask.find('@') == std::string::npos) {
            Buffer* b = c.find(s.cfg.name, ch);
            const User* u = b ? b->user(mask, s.casemap()) : 0;
            mask = u && !u->host.empty() ? "*!*@" + u->host : mask + "!*@*";
        }
        c.sendRaw(s, "MODE " + ch + " +b " + mask);
    });
    addCommand("unban", "/unban [#CHANNEL] MASK", "remove a ban", [&c, needServer, chanOf](Buffer& w, const std::string& args) {
        Server& s = needServer(w);
        std::vector<std::string> a = words(args);
        const std::string ch = chanOf(w, a, s);
        if (a.empty()) fail("/unban MASK");
        c.sendRaw(s, "MODE " + ch + " -b " + a[0]);
    });
    addCommand("mode", "/mode [TARGET] MODES [ARGS]", "set or show modes (default target: this channel)", [&c, needServer](Buffer& w, const std::string& args) {
        Server& s = needServer(w);
        std::vector<std::string> a = words(args);
        if (a.empty() || (!s.isupport.isChannel(a[0]) && s.fold(a[0]) != s.fold(s.nick))) {
            if (w.kind != BufferKind::Channel) fail("/mode TARGET MODES");
            a.insert(a.begin(), w.name);
        }
        c.sendRaw(s, "MODE " + ircx::join(a, " "));
    });
    addCommand("op", "/op NICK...", "give channel operator", modeOn('+', 'o'));
    addCommand("deop", "/deop NICK...", "take channel operator", modeOn('-', 'o'));
    addCommand("voice", "/voice NICK...", "give voice", modeOn('+', 'v'));
    addCommand("devoice", "/devoice NICK...", "take voice", modeOn('-', 'v'));
    addCommand("invite", "/invite NICK [#CHANNEL]", "invite someone", [&c, needServer](Buffer& w, const std::string& args) {
        Server& s = needServer(w);
        const std::vector<std::string> a = words(args);
        if (a.empty()) fail("/invite NICK [#channel]");
        const std::string ch = a.size() > 1 ? a[1] : (w.kind == BufferKind::Channel ? w.name : std::string());
        if (ch.empty()) fail("/invite NICK #channel");
        c.sendRaw(s, "INVITE " + a[0] + " " + ch);
    });
    addCommand("whois", "/whois NICK", "who someone is", [&c, needServer](Buffer& w, const std::string& args) {
        Server& s = needServer(w);
        if (trim(args).empty()) fail("/whois NICK");
        c.sendRaw(s, "WHOIS " + trim(args));
    });
    addCommand("who", "/who MASK", "list users matching a mask or in a channel", [&c, needServer](Buffer& w, const std::string& args) {
        Server& s = needServer(w);
        c.sendRaw(s, "WHO " + (trim(args).empty() && w.kind == BufferKind::Channel ? w.name : trim(args)));
    });
    addCommand("names", "/names [#CHANNEL]", "list a channel's users", [&c, needServer](Buffer& w, const std::string& args) {
        Server& s = needServer(w);
        const std::string ch = trim(args).empty() ? w.name : trim(args);
        Buffer* b = c.find(s.cfg.name, ch);
        if (b && b->joined) {
            const std::vector<User> us = b->sortedUsers(s.isupport);
            std::string line;
            for (std::size_t i = 0; i < us.size(); ++i) line += (i ? " " : "") + us[i].prefixes.substr(0, 1) + us[i].nick;
            c.echo(c.replyBuffer(s), LineKind::Info, ch + " (" + std::to_string(us.size()) + "): " + line);
        } else c.sendRaw(s, "NAMES " + ch);
    });
    addCommand("list", "/list [ARGS]", "list the server's channels", [&c, needServer](Buffer& w, const std::string& args) {
        Server& s = needServer(w);
        c.sendRaw(s, "LIST" + (trim(args).empty() ? std::string() : " " + trim(args)));
    });
    addCommand("away", "/away [MESSAGE]", "mark yourself away on every server", [&c](Buffer&, const std::string& args) {
        const std::string msg = trim(args).empty() ? c.settings().get("ircx.away_message") : trim(args);
        const std::vector<Server*> ss = c.servers();
        for (std::size_t i = 0; i < ss.size(); ++i) {
            ss[i]->away = true;
            ss[i]->awayMessage = msg;
            if (ss[i]->connected()) c.sendRaw(*ss[i], "AWAY :" + msg);
        }
        c.info("away: " + msg);
    });
    addCommand("back", "/back", "no longer away", [&c](Buffer&, const std::string&) {
        const std::vector<Server*> ss = c.servers();
        for (std::size_t i = 0; i < ss.size(); ++i) {
            ss[i]->away = false;
            if (ss[i]->connected()) c.sendRaw(*ss[i], "AWAY");
        }
        c.info("back");
    });
    addCommand("ctcp", "/ctcp NICK COMMAND [ARGS]", "send a CTCP request", [&c, needServer](Buffer& w, const std::string& args) {
        Server& s = needServer(w);
        const std::vector<std::string> a = words(args, 3);
        if (a.size() < 2) fail("/ctcp NICK COMMAND [ARGS]");
        std::string err;
        if (!c.ctcp(s.cfg.name, a[0], a[1], a.size() > 2 ? a[2] : std::string(), err)) fail(err);
    });
    addCommand("ping", "/ping NICK", "CTCP PING: the round trip to someone", [&c, needServer](Buffer& w, const std::string& args) {
        Server& s = needServer(w);
        if (trim(args).empty()) fail("/ping NICK");
        std::string err;
        char stamp[32];
        std::snprintf(stamp, sizeof stamp, "%.3f", wallClock());
        if (!c.ctcp(s.cfg.name, trim(args), "PING", stamp, err)) fail(err);
    });
    addCommand("version", "/version NICK", "CTCP VERSION: someone's client", [&c, needServer](Buffer& w, const std::string& args) {
        Server& s = needServer(w);
        if (trim(args).empty()) fail("/version NICK");
        std::string err;
        if (!c.ctcp(s.cfg.name, trim(args), "VERSION", std::string(), err)) fail(err);
    });
    addCommand("dcc", "/dcc chat NICK | accept NICK | close NICK | list", "DCC CHAT: a direct connection to someone", [&c, needServer](Buffer& w, const std::string& args) {
        const std::vector<std::string> a = words(args);
        if (a.empty() || a[0] == "list") {
            const std::vector<const Dcc*> ds = c.dccs();
            if (ds.empty()) c.info("no DCC chats");
            static const char* st[] = {"offering", "offered to you", "connecting", "open", "closed"};
            for (std::size_t i = 0; i < ds.size(); ++i) c.info("DCC CHAT " + ds[i]->nick + " (" + ds[i]->server + ") " + st[ds[i]->state] + " " + ds[i]->ip + ":" + std::to_string(ds[i]->port));
            return;
        }
        if (a.size() < 2) fail("/dcc chat|accept|close NICK");
        std::string err;
        if (a[0] == "chat") {
            Server& s = needServer(w);
            if (!c.dccChat(s.cfg.name, a[1], err)) fail(err);
        } else if (a[0] == "accept") {
            if (!c.dccAccept(a[1], err)) fail(err);
        } else if (a[0] == "close") {
            if (!c.dccClose(a[1])) fail("no DCC chat with " + a[1]);
        } else if (a[0] == "send") {
            fail("DCC SEND is not supported (only DCC CHAT)");
        } else fail("/dcc chat|accept|close|list");
    });

    // ---- windows
    addCommand("close", "/close", "close this window (parts a channel, disconnects a server)", [&c](Buffer& w, const std::string&) {
        if (w.kind == BufferKind::System) fail("the ircx window stays open");
        c.close(w.id);
    }, "Windows");
    addCommand("clear", "/clear", "clear this window's lines", [](Buffer& w, const std::string&) {
        w.lines.clear();
        ++w.version;
    }, "Windows");
    addCommand("window", "/window N|NAME", "go to a window by number (as listed) or name (also /w, /buffer)", [&c](Buffer&, const std::string& args) {
        const std::string a = trim(args);
        const std::vector<Buffer*> bs = c.buffers();
        const int n = std::atoi(a.c_str());
        if (n > 0 && n <= static_cast<int>(bs.size()) && std::to_string(n) == a) {
            c.setCurrent(bs[static_cast<std::size_t>(n - 1)]->id);
            return;
        }
        for (std::size_t i = 0; i < bs.size(); ++i)
            if (iequals(bs[i]->name, a)) {
                c.setCurrent(bs[i]->id);
                return;
            }
        for (std::size_t i = 0; i < bs.size(); ++i)
            if (lower(bs[i]->name).find(lower(a)) != std::string::npos) {
                c.setCurrent(bs[i]->id);
                return;
            }
        fail("no window " + a);
    }, "Windows");
    addCommand("w", "/w N|NAME", "the same as /window", [&c](Buffer& w, const std::string& args) { c.execute("/window " + args, w); }, "Windows");
    addCommand("buffer", "/buffer N|NAME", "the same as /window", [&c](Buffer& w, const std::string& args) { c.execute("/window " + args, w); }, "Windows");
    addCommand("next", "/next", "the next window (Ctrl+N, Alt+Right)", [&c](Buffer&, const std::string&) {
        const std::vector<Buffer*> bs = c.buffers();
        for (std::size_t i = 0; i < bs.size(); ++i)
            if (bs[i]->id == c.current().id) {
                c.setCurrent(bs[(i + 1) % bs.size()]->id);
                return;
            }
    }, "Windows");
    addCommand("prev", "/prev", "the previous window (Ctrl+P, Alt+Left)", [&c](Buffer&, const std::string&) {
        const std::vector<Buffer*> bs = c.buffers();
        for (std::size_t i = 0; i < bs.size(); ++i)
            if (bs[i]->id == c.current().id) {
                c.setCurrent(bs[(i + bs.size() - 1) % bs.size()]->id);
                return;
            }
    }, "Windows");
    addCommand("search", "/search [-here] TEXT", "search the scrollback of every window (or this one); results in the search window", [&c](Buffer& w, const std::string& args) {
        std::string q = trim(args);
        int only = 0;
        if (startsWith(q, "-here ")) {
            only = w.id;
            q = trim(q.substr(6));
        }
        if (q.empty()) fail("/search TEXT");
        const std::vector<Hit> hits = c.search(q, only);
        Buffer& r = c.open(std::string(), "search", BufferKind::Special);
        r.lines.clear();
        c.echo(r, LineKind::Info, std::to_string(hits.size()) + " lines with \"" + q + "\"" + (only ? " in " + w.name : std::string()) + ":");
        for (std::size_t i = 0; i < hits.size(); ++i) {
            Buffer* b = c.buffer(hits[i].bufferId);
            Line l = hits[i].line;
            l.text = "[" + (b ? (b->server.empty() ? b->name : b->server + "/" + b->name) : std::string("?")) + "] " + l.text;
            l.highlight = false;
            c.addLine(r, l);
        }
        c.setCurrent(r.id);
    }, "Windows");
    addCommand("lastlog", "/lastlog TEXT", "search this window only", [&c](Buffer& w, const std::string& args) { c.execute("/search -here " + args, w); }, "Windows");
    addCommand("echo", "/echo TEXT", "show text in this window", [&c](Buffer& w, const std::string& args) { c.echo(w, LineKind::Info, encodeInput(args)); }, "Windows");
    addCommand("help", "/help [COMMAND]", "every command, or one", [&c](Buffer& w, const std::string& args) {
        const std::string n = lower(trim(args));
        if (!n.empty()) {
            const Command* cmd = c.command(startsWith(n, "/") ? n.substr(1) : n);
            if (!cmd) fail("no command /" + n);
            c.echo(w, LineKind::Info, cmd->usage + "\n  " + cmd->help);
            return;
        }
        c.echo(w, LineKind::Info, c.helpText() + "\nKeys: F1 help, F2 settings, Ctrl+N / Ctrl+P or Alt+1..9 windows, PgUp / PgDn scroll, Tab completes, Up / Down history, Ctrl+F search, Ctrl+Q quit.");
    }, "Windows");

    // ---- settings
    addCommand("set", "/set [KEY [VALUE]]", "show or change settings (saved at once); /set lists them all", [&c](Buffer& w, const std::string& args) {
        const std::vector<std::string> a = words(args, 2);
        if (a.empty()) {
            const std::vector<std::pair<std::string, std::string> > all = c.settings().all();
            std::string out;
            for (std::size_t i = 0; i < all.size(); ++i) out += all[i].first + " = " + all[i].second + "\n";
            c.echo(w, LineKind::Info, out);
            return;
        }
        if (a.size() == 1) {
            const SettingDef* d = Settings::def(a[0]);
            std::string v = c.settings().get(a[0]);
            if (d && d->kind == SettingDef::Secret && !v.empty()) v = "********";
            c.echo(w, LineKind::Info, a[0] + " = " + v + (d ? "   (" + std::string(d->help) + ")" : std::string()));
            return;
        }
        std::string err;
        std::string value = a[1];
        if (value == "\"\"") value.clear();
        if (!c.settings().set(a[0], value, err)) fail(err);
        if (!c.settings().save(err)) fail(err);
        if (startsWith(lower(a[0]), "server.")) {
            const std::string rest = a[0].substr(7);
            const std::string name = rest.substr(0, rest.rfind('.'));
            Server* s = c.server(name);
            if (s) {
                const ServerState keep = s->state;
                s->cfg = c.configFor(name);
                s->state = keep;
            } else c.addServer(c.configFor(name));
        }
        const SettingDef* d = Settings::def(a[0]);
        c.echo(w, LineKind::Info, a[0] + " = " + (d && d->kind == SettingDef::Secret ? std::string("********") : value) + "  (saved)");
    }, "Settings");
    addCommand("unset", "/unset KEY", "back to the default", [&c](Buffer& w, const std::string& args) {
        if (!c.settings().unset(trim(args))) fail(trim(args) + " was not set");
        std::string err;
        c.settings().save(err);
        c.echo(w, LineKind::Info, trim(args) + " = " + c.settings().get(trim(args)) + "  (default)");
    }, "Settings");
    addCommand("ignore", "/ignore [MASK]", "hide messages from nick or nick!user@host (wildcards); no mask: the list", [&c](Buffer& w, const std::string& args) {
        const std::string m = trim(args);
        std::vector<std::string> masks = split(c.settings().get("ircx.ignore"), ',');
        if (m.empty()) {
            c.echo(w, LineKind::Info, masks.empty() ? std::string("ignoring nobody") : "ignoring: " + ircx::join(masks, ", "));
            return;
        }
        masks.push_back(m);
        std::string err;
        c.settings().set("ircx.ignore", ircx::join(masks, ","), err);
        c.settings().save(err);
        c.echo(w, LineKind::Info, "ignoring " + m);
    }, "Settings");
    addCommand("unignore", "/unignore MASK", "stop ignoring", [&c](Buffer& w, const std::string& args) {
        const std::string m = trim(args);
        std::vector<std::string> masks = split(c.settings().get("ircx.ignore"), ','), keep;
        for (std::size_t i = 0; i < masks.size(); ++i)
            if (!iequals(trim(masks[i]), m)) keep.push_back(trim(masks[i]));
        if (keep.size() == masks.size()) fail(m + " is not ignored");
        std::string err;
        c.settings().set("ircx.ignore", ircx::join(keep, ","), err);
        c.settings().save(err);
        c.echo(w, LineKind::Info, "no longer ignoring " + m);
    }, "Settings");
}

}  // namespace ircx
