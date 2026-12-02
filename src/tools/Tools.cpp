// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/tools/Tools.cpp
//  Layer:  Services (the tools an AI uses, through MCP or the built-in assistant)
//
//  What this file does
//  -------------------
//  Tools.h: every tool's schema and body, and the log resources.
// ============================================================================
#include "tools/Tools.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

#include "irc/Mirc.h"
#include "script/ScriptHost.h"
#include "util/Strings.h"

namespace ircx {

namespace {

struct P {
    const char* name;
    const char* type;
    const char* description;
    bool required;
};

Json schema(std::initializer_list<P> ps) {
    Json props = Json::object(), req = Json::array();
    for (std::initializer_list<P>::const_iterator p = ps.begin(); p != ps.end(); ++p) {
        Json d = Json::object();
        d.set("type", p->type).set("description", p->description);
        props.set(p->name, d);
        if (p->required) req.push(Json(p->name));
    }
    Json s = Json::object();
    s.set("type", "object").set("properties", props);
    if (req.size()) s.set("required", req);
    return s;
}

ToolResult ok(const Json& j) {
    ToolResult r;
    r.text = j.isString() ? j.str() : j.pretty(1);
    return r;
}

ToolResult okText(const std::string& t) {
    ToolResult r;
    r.text = t;
    return r;
}

ToolResult bad(const std::string& e) {
    ToolResult r;
    r.text = e;
    r.isError = true;
    return r;
}

std::string arg(const Json& a, const char* k) { return a[k].isString() ? a[k].str() : a[k].isNumber() ? toString(a[k].number()) : std::string(); }

Json lineJson(const Line& l) {
    Json j = Json::object();
    j.set("time", isoTime(l.time)).set("kind", lineKindName(l.kind));
    if (!l.nick.empty()) j.set("nick", l.nick);
    j.set("text", stripMirc(l.text));
    if (l.self) j.set("self", true);
    if (l.highlight) j.set("highlight", true);
    return j;
}

}  // namespace

std::string Tools::uriEncode(const std::string& s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~' || c >= 0x80) out += static_cast<char>(c);
        else {
            char b[4];
            std::snprintf(b, sizeof b, "%%%02X", c);
            out += b;
        }
    }
    return out;
}

std::string Tools::uriDecode(const std::string& s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && std::isxdigit(static_cast<unsigned char>(s[i + 1])) && std::isxdigit(static_cast<unsigned char>(s[i + 2]))) {
            out += static_cast<char>(std::strtol(s.substr(i + 1, 2).c_str(), 0, 16));
            i += 2;
        } else out += s[i];
    }
    return out;
}

void Tools::add(const std::string& name, const std::string& description, const Json& s, bool readOnly, bool admin, std::function<ToolResult(const Json&)> run) {
    ToolDef d;
    d.name = name;
    d.description = description;
    d.inputSchema = s;
    d.readOnly = readOnly;
    d.admin = admin;
    d.run = run;
    tools_.push_back(d);
}

std::vector<const ToolDef*> Tools::list(bool readOnlyOnly) const {
    std::vector<const ToolDef*> out;
    const bool admin = client_.settings().getBool("mcp.allow_raw");
    for (std::size_t i = 0; i < tools_.size(); ++i) {
        if (tools_[i].admin && !admin) continue;
        if (readOnlyOnly && !tools_[i].readOnly) continue;
        out.push_back(&tools_[i]);
    }
    return out;
}

const ToolDef* Tools::find(const std::string& name) const {
    for (std::size_t i = 0; i < tools_.size(); ++i)
        if (tools_[i].name == name) return &tools_[i];
    return 0;
}

ToolResult Tools::call(const std::string& name, const Json& args, bool readOnlyOnly) {
    const ToolDef* d = find(name);
    ToolResult r;
    if (!d) r = bad("unknown tool " + name);
    else if (d->admin && !client_.settings().getBool("mcp.allow_raw")) r = bad(name + " is disabled (mcp.allow_raw = no)");
    else if (readOnlyOnly && !d->readOnly) r = bad(name + " is not allowed here (read-only tools only)");
    else {
        // models send "50" for 50 and "true" for true: normalise before checking
        Json a = Json::object();
        const Json& props = d->inputSchema["properties"];
        const Json& req = d->inputSchema["required"];
        std::string problem;
        if (args.isObject())
            for (std::size_t i = 0; i < args.members().size(); ++i) {
                const std::string& k = args.members()[i].first;
                Json v = args.members()[i].second;
                const std::string want = props[k]["type"].str();
                if (want == "integer" && v.isString()) {
                    char* end = 0;
                    const double n = std::strtod(v.str().c_str(), &end);
                    if (!v.str().empty() && !*end) v = Json(n);
                }
                if (want == "boolean" && v.isString()) v = Json(parseBool(v.str()));
                if (want == "string" && v.isNumber()) v = Json(toString(v.number()));
                if (props.has(k) && !v.isNull() &&
                    ((want == "string" && !v.isString()) || (want == "integer" && !v.isNumber()) || (want == "boolean" && !v.isBool())))
                    problem = k + " should be a" + (want == "integer" ? "n " : " ") + want;
                a.set(k, v);
            }
        for (std::size_t i = 0; i < req.size(); ++i)
            if (!a.has(req[i].str()) || a[req[i].str()].isNull()) problem += (problem.empty() ? "missing argument " : ", missing ") + req[i].str();
        if (!problem.empty()) r = bad(name + ": " + problem);
        else r = d->run(a);
    }
    if (onCall) onCall(name, args, r);
    return r;
}

Buffer* Tools::window(const Json& a, std::string& error) {
    const std::string srv = arg(a, "server"), name = arg(a, "window");
    if (name.empty() && srv.empty()) return &client_.current();
    if (name.empty() || name == "status") {
        if (srv.empty()) return &client_.system();
        if (!client_.server(srv)) {
            error = "no server " + srv;
            return 0;
        }
        return &client_.status(srv);
    }
    if (name == "ircx" && srv.empty()) return &client_.system();
    Buffer* b = client_.find(srv, name);
    if (!b && srv.empty()) {  // one server: the window name alone is enough
        const std::vector<Buffer*> bs = client_.buffers();
        for (std::size_t i = 0; i < bs.size() && !b; ++i)
            if (iequals(bs[i]->name, name)) b = bs[i];
    }
    if (!b) error = "no window " + name + (srv.empty() ? std::string() : " on " + srv) + " (list_channels shows them)";
    return b;
}

Tools::Tools(Client& client, ScriptHost* scripts) : client_(client), scripts_(scripts) {
    Client& c = client_;
    Tools* self = this;
    ScriptHost* sh = scripts_;

    add("list_servers", "List the configured IRC servers with their connection state, our nick, network name and lag.", schema({}), true, false, [&c](const Json&) {
        Json out = Json::array();
        const std::vector<Server*> ss = c.servers();
        for (std::size_t i = 0; i < ss.size(); ++i) {
            Json s = Json::object();
            s.set("name", ss[i]->cfg.name).set("host", ss[i]->cfg.host).set("port", ss[i]->cfg.port).set("state", serverStateName(ss[i]->state));
            s.set("nick", ss[i]->nick).set("network", ss[i]->isupport.network).set("away", ss[i]->away);
            if (ss[i]->lag >= 0) s.set("lag_ms", static_cast<int>(ss[i]->lag * 1000));
            if (!ss[i]->lastError.empty() && !ss[i]->connected()) s.set("last_error", ss[i]->lastError);
            out.push(s);
        }
        return ok(out);
    });
    add("list_channels", "List the open windows: channels (joined or not, topic, user count), private queries, DCC chats, with unread and highlight counts.",
        schema({{"server", "string", "only this server (optional)", false}}), true, false, [&c](const Json& a) {
        const std::string srv = arg(a, "server");
        Json out = Json::array();
        const std::vector<Buffer*> bs = c.buffers();
        for (std::size_t i = 0; i < bs.size(); ++i) {
            const Buffer& b = *bs[i];
            if (b.kind != BufferKind::Channel && b.kind != BufferKind::Query && b.kind != BufferKind::Dcc) continue;
            if (!srv.empty() && !iequals(b.server, srv)) continue;
            Json j = Json::object();
            j.set("server", b.server).set("window", b.name).set("kind", bufferKindName(b.kind));
            if (b.kind == BufferKind::Channel) j.set("joined", b.joined).set("topic", stripMirc(b.topic)).set("users", static_cast<int>(b.users.size()));
            j.set("unread", b.unread).set("highlights", b.highlights).set("current", b.id == c.current().id);
            out.push(j);
        }
        return ok(out);
    });
    add("list_users", "List the users of a channel with their prefixes (@ operator, + voice) and away state.",
        schema({{"server", "string", "server name", true}, {"channel", "string", "channel, e.g. #ircx", true}}), true, false, [&c](const Json& a) {
        Server* s = c.server(arg(a, "server"));
        if (!s) return bad("no server " + arg(a, "server"));
        Buffer* b = c.find(s->cfg.name, arg(a, "channel"));
        if (!b || b->kind != BufferKind::Channel) return bad("not in channel " + arg(a, "channel"));
        Json out = Json::array();
        const std::vector<User> us = b->sortedUsers(s->isupport);
        for (std::size_t i = 0; i < us.size(); ++i) {
            Json u = Json::object();
            u.set("nick", us[i].nick).set("prefixes", us[i].prefixes);
            if (us[i].away) u.set("away", true);
            if (!us[i].host.empty()) u.set("userhost", us[i].user + "@" + us[i].host);
            out.push(u);
        }
        return ok(out);
    });
    add("read_messages", "Read the most recent lines of a window (channel, query, =nick for DCC, \"status\" for a server's window); "
                         "times are UTC ISO 8601, colours stripped. Without server and window: the window shown in the client.",
        schema({{"server", "string", "server name (optional with one server)", false},
                {"window", "string", "channel or nick (or \"status\")", false},
                {"limit", "integer", "how many lines, newest last (default 50, at most 500)", false},
                {"contains", "string", "only lines containing this text (case-insensitive)", false}}),
        true, false, [self](const Json& a) {
            std::string e;
            Buffer* b = self->window(a, e);
            if (!b) return bad(e);
            int limit = a["limit"].isNumber() ? static_cast<int>(a["limit"].number()) : 50;
            limit = std::max(1, std::min(500, limit));
            const std::string want = lower(arg(a, "contains"));
            std::vector<const Line*> picked;
            for (std::size_t i = b->lines.size(); i-- > 0 && static_cast<int>(picked.size()) < limit;) {
                const Line& l = b->lines[i];
                if (!want.empty() && lower(stripMirc(l.text)).find(want) == std::string::npos && lower(l.nick) != want) continue;
                picked.push_back(&l);
            }
            Json lines = Json::array();
            for (std::size_t i = picked.size(); i-- > 0;) lines.push(lineJson(*picked[i]));
            Json out = Json::object();
            out.set("server", b->server).set("window", b->name).set("kind", bufferKindName(b->kind));
            if (b->kind == BufferKind::Channel) out.set("topic", stripMirc(b->topic));
            out.set("lines", lines);
            return ok(out);
        });
    add("search_messages", "Search every window's scrollback (or one window) for a text; oldest first.",
        schema({{"text", "string", "text to find (case-insensitive)", true},
                {"server", "string", "with window: only that window", false},
                {"window", "string", "only this window", false},
                {"limit", "integer", "most results (default 100)", false}}),
        true, false, [self, &c](const Json& a) {
            int only = 0;
            if (!arg(a, "window").empty()) {
                std::string e;
                Buffer* b = self->window(a, e);
                if (!b) return bad(e);
                only = b->id;
            }
            const int limit = a["limit"].isNumber() ? std::max(1, std::min(1000, static_cast<int>(a["limit"].number()))) : 100;
            const std::vector<Client::Hit> hits = c.search(arg(a, "text"), only, static_cast<std::size_t>(limit));
            Json out = Json::array();
            for (std::size_t i = 0; i < hits.size(); ++i) {
                Json j = lineJson(hits[i].line);
                Buffer* b = c.buffer(hits[i].bufferId);
                if (b) j.set("server", b->server).set("window", b->name);
                out.push(j);
            }
            return ok(out);
        });
    add("send_message", "Send a message (or an action, or a notice) to a channel or a nick; =nick sends over a DCC chat. Newlines send several lines.",
        schema({{"server", "string", "server name", true},
                {"target", "string", "channel or nick", true},
                {"text", "string", "the message (mIRC codes allowed)", true},
                {"kind", "string", "message (default), action or notice", false}}),
        false, false, [&c](const Json& a) {
            std::string e;
            const std::string kind = arg(a, "kind").empty() ? std::string("message") : arg(a, "kind");
            bool done;
            if (kind == "action") done = c.action(arg(a, "server"), arg(a, "target"), arg(a, "text"), e);
            else if (kind == "notice") done = c.notice(arg(a, "server"), arg(a, "target"), arg(a, "text"), e);
            else if (kind == "message") done = c.say(arg(a, "server"), arg(a, "target"), arg(a, "text"), e);
            else return bad("kind is message, action or notice");
            return done ? okText("sent to " + arg(a, "target")) : bad(e);
        });
    add("join_channel", "Join a channel.", schema({{"server", "string", "server name", true}, {"channel", "string", "#channel", true}, {"key", "string", "channel key (optional)", false}}),
        false, false, [&c](const Json& a) {
            std::string e;
            return c.join(arg(a, "server"), arg(a, "channel"), arg(a, "key"), e) ? okText("joining " + arg(a, "channel")) : bad(e);
        });
    add("part_channel", "Leave a channel.", schema({{"server", "string", "server name", true}, {"channel", "string", "#channel", true}, {"reason", "string", "part message (optional)", false}}),
        false, false, [&c](const Json& a) {
            std::string e;
            return c.part(arg(a, "server"), arg(a, "channel"), arg(a, "reason"), e) ? okText("leaving " + arg(a, "channel")) : bad(e);
        });
    add("connect_server", "Connect to a configured server, or add one (give host, and port if not 6667) and connect. Plain TCP only.",
        schema({{"name", "string", "server name", true}, {"host", "string", "address, to add a server", false}, {"port", "integer", "port (default 6667)", false},
                {"nick", "string", "nick for this server (optional)", false}}),
        false, false, [&c](const Json& a) {
            std::string e;
            const std::string name = arg(a, "name");
            if (!arg(a, "host").empty()) {
                const std::string p = "server." + name + ".";
                if (!c.settings().set(p + "host", arg(a, "host"), e) || !c.settings().set(p + "port", arg(a, "port").empty() ? "6667" : arg(a, "port"), e)) return bad(e);
                if (!arg(a, "nick").empty()) c.settings().set(p + "nick", arg(a, "nick"), e);
                c.settings().save(e);
                c.addServer(c.configFor(name));
            }
            return c.connect(name, e) ? okText("connecting to " + name + " (list_servers shows when it is connected)") : bad(e);
        });
    add("disconnect_server", "Disconnect from a server (it will not reconnect by itself).", schema({{"name", "string", "server name", true}, {"reason", "string", "quit message", false}}),
        false, false, [&c](const Json& a) {
            if (!c.server(arg(a, "name"))) return bad("no server " + arg(a, "name"));
            c.disconnect(arg(a, "name"), arg(a, "reason"));
            return okText("disconnected from " + arg(a, "name"));
        });
    add("set_away", "Mark yourself away on every server with a message, or back when the message is empty.", schema({{"message", "string", "away message; empty = back", false}}),
        false, false, [&c](const Json& a) {
            c.execute(arg(a, "message").empty() ? std::string("/back") : "/away " + arg(a, "message"), c.system());
            return okText(arg(a, "message").empty() ? std::string("back") : "away: " + arg(a, "message"));
        });
    add("run_script", "Run QBX BASIC code in the client's script console (variables persist between calls; IRC natives such as SAY, USERS, ME$ "
                      "are available) and return what it PRINTs. With file: load a script file from script.dir instead.",
        schema({{"code", "string", "QBX code, e.g. PRINT JOIN$(USERS(\"#ircx\"), \",\")", false}, {"file", "string", "script file to load (instead of code)", false},
                {"server", "string", "default server for the code's commands", false}}),
        false, false, [sh, &c](const Json& a) {
            if (!sh) return bad("scripting is not available");
            std::string out, e;
            if (!arg(a, "file").empty()) return sh->load(arg(a, "file"), e) ? okText("loaded " + arg(a, "file")) : bad(e);
            if (arg(a, "code").empty()) return bad("give code or file");
            if (!arg(a, "server").empty() && c.server(arg(a, "server"))) {
                std::string ignore;
                sh->eval("USE \"" + replaceAll(arg(a, "server"), "\"", "") + "\"", ignore, e);
            }
            const bool done = sh->eval(arg(a, "code"), out, e);
            if (!done) return bad((out.empty() ? std::string() : out + "\n") + e);
            return okText(out.empty() ? std::string("(no output)") : out);
        });
    add("list_scripts", "List the loaded scripts and the script natives.", schema({}), true, false, [sh](const Json&) {
        Json out = Json::object(), names = Json::array(), nat = Json::array();
        if (sh) {
            const std::vector<std::string> n = sh->names();
            for (std::size_t i = 0; i < n.size(); ++i) {
                Json s = Json::object();
                s.set("name", n[i]).set("path", sh->pathOf(n[i]));
                names.push(s);
            }
            const std::vector<qbx11::Vm::NativeInfo> ni = sh->natives();
            for (std::size_t i = 0; i < ni.size(); ++i) nat.push(Json(ni[i].name + ": " + ni[i].doc));
        }
        out.set("scripts", names).set("natives", nat);
        return ok(out);
    });
    add("get_settings", "Read settings (all, or one key such as ai.model or server.libera.host); secrets are masked.", schema({{"key", "string", "one key (optional)", false}}),
        true, false, [&c](const Json& a) {
            const std::string k = arg(a, "key");
            Json out = Json::object();
            const std::vector<std::pair<std::string, std::string> > all = c.settings().all();
            for (std::size_t i = 0; i < all.size(); ++i)
                if (k.empty() || iequals(all[i].first, k)) out.set(all[i].first, all[i].second);
            if (!k.empty() && !out.size()) {
                if (!Settings::def(k)) return bad("unknown setting " + k);
                out.set(k, c.settings().get(k));
            }
            return ok(out);
        });
    add("set_setting", "Change a setting and save it (README lists every key; e.g. ircx.away_message, server.NAME.autojoin, ai.bot).",
        schema({{"key", "string", "section.key", true}, {"value", "string", "new value", true}}), false, false, [&c](const Json& a) {
            std::string e;
            if (!c.settings().set(arg(a, "key"), arg(a, "value"), e) || !c.settings().save(e)) return bad(e);
            if (startsWith(lower(arg(a, "key")), "server.")) {
                const std::string rest = arg(a, "key").substr(7);
                const std::string name = rest.substr(0, rest.rfind('.'));
                Server* s = c.server(name);
                if (s) {
                    const ServerState keep = s->state;
                    s->cfg = c.configFor(name);
                    s->state = keep;
                } else c.addServer(c.configFor(name));
            }
            return okText(arg(a, "key") + " saved");
        });
    add("run_command", "Run a client command line exactly as typed (e.g. \"/whois bob\", \"/mode #c +m\", \"/topic #c text\") in a window; returns the lines it produced.",
        schema({{"command", "string", "the command line, starting with /", true}, {"server", "string", "server of the window (optional)", false},
                {"window", "string", "window to run it in (default: the ircx window or the server's status)", false}}),
        false, true, [self, &c](const Json& a) {
            std::string e;
            Buffer* b = (arg(a, "server").empty() && arg(a, "window").empty()) ? &c.system() : self->window(a, e);
            if (!b) return bad(e);
            std::string cmd = arg(a, "command");
            if (cmd.empty() || cmd[0] != '/') cmd = "/" + cmd;
            const std::string first = lower(words(cmd).empty() ? cmd : words(cmd)[0]);
            if (first == "/quit") return bad("/quit is not allowed through tools");
            std::vector<std::pair<int, unsigned long> > before;
            const std::vector<Buffer*> bs = c.buffers();
            for (std::size_t i = 0; i < bs.size(); ++i) before.push_back(std::make_pair(bs[i]->id, bs[i]->added));
            const bool done = c.execute(cmd, *b, &e);
            std::string out;
            for (std::size_t i = 0; i < before.size(); ++i) {
                Buffer* x = c.buffer(before[i].first);
                if (!x || x->added == before[i].second) continue;
                const std::size_t n = static_cast<std::size_t>(std::min<unsigned long>(x->added - before[i].second, x->lines.size()));
                for (std::size_t k = x->lines.size() - n; k < x->lines.size(); ++k) out += c.plainLine(x->lines[k]) + "\n";
            }
            if (!done) return bad(e);
            return okText(out.empty() ? std::string("done (replies from the server arrive later: read_messages)") : out);
        });
    add("send_raw", "Send a raw IRC protocol line to a server (e.g. \"PRIVMSG ChanServ :OP #c\").",
        schema({{"server", "string", "server name", true}, {"line", "string", "the IRC line", true}}), false, true, [&c](const Json& a) {
            Server* s = c.server(arg(a, "server"));
            if (!s || !s->connected()) return bad("not connected to " + arg(a, "server"));
            c.sendRaw(*s, arg(a, "line"));
            return okText("sent");
        });
}

std::vector<ResourceInfo> Tools::resources() {
    std::vector<ResourceInfo> out;
    const std::vector<Buffer*> bs = client_.buffers();
    for (std::size_t i = 0; i < bs.size(); ++i) {
        const Buffer& b = *bs[i];
        if (b.kind == BufferKind::Special) continue;
        ResourceInfo r;
        r.uri = "ircx://log/" + (b.server.empty() ? std::string("_") : uriEncode(b.server)) + "/" + uriEncode(b.name);
        r.name = (b.server.empty() ? std::string() : b.server + " ") + b.name;
        r.description = std::string(bufferKindName(b.kind)) + " log" + (b.kind == BufferKind::Channel ? " (" + std::to_string(b.users.size()) + " users)" : std::string());
        r.mimeType = "text/plain";
        out.push_back(r);
    }
    return out;
}

bool Tools::readResource(const std::string& uri, std::string& text, std::string& mimeType, std::string& error) {
    const std::string pre = "ircx://log/";
    if (!startsWith(uri, pre)) {
        error = "unknown resource " + uri;
        return false;
    }
    const std::string rest = uri.substr(pre.size());
    const std::size_t slash = rest.find('/');
    if (slash == std::string::npos) {
        error = "resource URIs are ircx://log/SERVER/WINDOW";
        return false;
    }
    std::string srv = uriDecode(rest.substr(0, slash));
    if (srv == "_") srv.clear();
    const std::string name = uriDecode(rest.substr(slash + 1));
    Buffer* b = srv.empty() && name == "ircx" ? &client_.system() : client_.find(srv, name);
    if (!b && !srv.empty() && iequals(name, srv)) b = &client_.status(srv);
    mimeType = "text/plain";
    std::string file;
    const std::string path = b ? client_.logPath(*b) : std::string();
    if (b && client_.settings().getBool("ircx.log") && readFile(path, file) && !file.empty()) {
        const std::size_t keep = 256 * 1024;
        if (file.size() > keep) {
            file = file.substr(file.size() - keep);
            file = file.substr(file.find('\n') + 1);
        }
        text = file;
        return true;
    }
    if (!b) {
        error = "no window " + name;
        return false;
    }
    text.clear();
    for (std::size_t i = 0; i < b->lines.size(); ++i) text += client_.plainLine(b->lines[i], true) + "\n";
    return true;
}

}  // namespace ircx
