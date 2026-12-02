// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/script/ScriptHost.cpp
//  Layer:  Scripting (QBX, through the qbx submodule's Core11 engine)
//
//  What this file does
//  -------------------
//  ScriptHost.h: loading, the IRC natives, events to handlers, timers,
//  aliases, the console, and the /script and /eval commands.
// ============================================================================
#include "script/ScriptHost.h"

#include <algorithm>
#include <cstdlib>

#include <dirent.h>

#include "irc/Mirc.h"
#include "util/Strings.h"

namespace ircx {

namespace {

std::string baseName(const std::string& path) {
    std::string n = path.substr(path.rfind('/') == std::string::npos ? 0 : path.rfind('/') + 1);
    if (endsWith(lower(n), ".bas")) n = n.substr(0, n.size() - 4);
    return n;
}

std::vector<qbx11::Value> strings(const std::vector<std::string>& v) {
    std::vector<qbx11::Value> out;
    for (std::size_t i = 0; i < v.size(); ++i) out.push_back(qbx11::Value(v[i]));
    return out;
}

}  // namespace

ScriptHost::ScriptHost(Client& client) : client_(client), listenId_(0), depth_(0), ctxWindow_(0) {
    console_.reset(new Script);
    console_->name = "console";
    console_->vm.reset(new qbx11::Vm);
    install(*console_);
    listenId_ = client_.listen([this](const ClientEvent& e) { onEvent(e); });
    registerCommands();
}

ScriptHost::~ScriptHost() {
    client_.unlisten(listenId_);
    for (std::size_t i = 0; i < scripts_.size(); ++i)
        for (std::size_t k = 0; k < scripts_[i]->aliases.size(); ++k) client_.removeCommand(scripts_[i]->aliases[k]);
}

ScriptHost::Script* ScriptHost::find(const std::string& name) {
    for (std::size_t i = 0; i < scripts_.size(); ++i)
        if (iequals(scripts_[i]->name, name)) return scripts_[i].get();
    return 0;
}

std::vector<std::string> ScriptHost::names() const {
    std::vector<std::string> out;
    for (std::size_t i = 0; i < scripts_.size(); ++i) out.push_back(scripts_[i]->name);
    return out;
}

std::string ScriptHost::pathOf(const std::string& name) const {
    for (std::size_t i = 0; i < scripts_.size(); ++i)
        if (iequals(scripts_[i]->name, name)) return scripts_[i]->path;
    return std::string();
}

Server* ScriptHost::contextServer() {
    if (!ctxServer_.empty()) {
        Server* s = client_.server(ctxServer_);
        if (s) return s;
    }
    Server* s = client_.serverFor(client_.current());
    if (s) return s;
    const std::vector<Server*> all = client_.servers();
    for (std::size_t i = 0; i < all.size(); ++i)
        if (all[i]->connected()) return all[i];
    return all.empty() ? 0 : all[0];
}

Buffer& ScriptHost::contextWindow() {
    Buffer* b = ctxWindow_ ? client_.buffer(ctxWindow_) : 0;
    return b ? *b : client_.system();
}

void ScriptHost::report(Script& s, const std::string& error) {
    client_.echo(contextWindow(), LineKind::Error, "[" + s.name + "] " + error);
}

bool ScriptHost::load(const std::string& file, std::string& error) {
    std::string path = expandHome(file);
    if (path.find('/') == std::string::npos) path = expandHome(client_.settings().get("script.dir")) + "/" + path;
    std::string text;
    if (!readFile(path, text) && !readFile(path + ".bas", text)) {
        error = "cannot read " + path;
        return false;
    }
    if (!endsWith(lower(path), ".bas") && readFile(path + ".bas", text)) path += ".bas";
    const bool ok = loadSource(baseName(path), text, error);
    if (ok) find(baseName(path))->path = path;
    return ok;
}

bool ScriptHost::loadSource(const std::string& name, const std::string& source, std::string& error) {
    std::unique_ptr<Script> s(new Script);
    s->name = name;
    s->vm.reset(new qbx11::Vm);
    install(*s);
    if (!s->vm->load_source(source, name + ".bas", error)) return false;
    unload(name);
    Script& ref = *s;
    scripts_.push_back(std::move(s));
    const int keepWindow = ctxWindow_;
    ctxWindow_ = 0;
    if (!ref.vm->run(error) || (ref.vm->has_routine("SETUP") && !ref.vm->call("SETUP", std::vector<qbx11::Value>(), 0, error))) {
        ctxWindow_ = keepWindow;
        unload(name);
        return false;
    }
    ctxWindow_ = keepWindow;
    return true;
}

bool ScriptHost::unload(const std::string& name) {
    for (std::size_t i = 0; i < scripts_.size(); ++i)
        if (iequals(scripts_[i]->name, name)) {
            Script& s = *scripts_[i];
            std::string e;
            if (s.vm->has_routine("SHUTDOWN")) s.vm->call("SHUTDOWN", std::vector<qbx11::Value>(), 0, e);
            for (std::size_t k = 0; k < s.aliases.size(); ++k) client_.removeCommand(s.aliases[k]);
            scripts_.erase(scripts_.begin() + static_cast<long>(i));
            return true;
        }
    return false;
}

bool ScriptHost::reload(const std::string& name, std::string& error) {
    Script* s = find(name);
    if (!s || s->path.empty()) {
        error = "no script " + name + " loaded from a file";
        return false;
    }
    const std::string path = s->path;
    return load(path, error);
}

int ScriptHost::autoload() {
    if (!client_.settings().getBool("script.autoload")) return 0;
    const std::string dir = expandHome(client_.settings().get("script.dir"));
    DIR* d = ::opendir(dir.c_str());
    if (!d) return 0;
    std::vector<std::string> files;
    while (dirent* e = ::readdir(d)) {
        const std::string n = e->d_name;
        if (endsWith(lower(n), ".bas")) files.push_back(dir + "/" + n);
    }
    ::closedir(d);
    std::sort(files.begin(), files.end());
    int n = 0;
    for (std::size_t i = 0; i < files.size(); ++i) {
        std::string error;
        if (load(files[i], error)) ++n;
        else client_.echo(client_.system(), LineKind::Error, "script " + files[i] + ": " + error);
    }
    if (n) client_.echo(client_.system(), LineKind::Info, std::to_string(n) + " script(s) loaded from " + dir);
    return n;
}

bool ScriptHost::eval(const std::string& code, std::string& output, std::string& error) {
    output.clear();
    console_->capture = &output;
    const bool ok = console_->vm->define(code, error);
    console_->capture = 0;
    if (!output.empty() && output[output.size() - 1] == '\n') output.erase(output.size() - 1);
    return ok;
}

std::vector<qbx11::Vm::NativeInfo> ScriptHost::natives() const { return console_->vm->natives(); }

void ScriptHost::process(double) {
    const std::string keepServer = ctxServer_;
    const int keepWindow = ctxWindow_;
    for (std::size_t i = 0; i < scripts_.size(); ++i) {
        ctxServer_.clear();
        ctxWindow_ = 0;
        scripts_[i]->vm->budget = std::max(1000L, static_cast<long>(client_.settings().getNum("script.budget")));
        scripts_[i]->vm->pump(scripts_[i]->vm->now());
    }
    ctxServer_.clear();
    ctxWindow_ = 0;
    console_->vm->pump(console_->vm->now());
    ctxServer_ = keepServer;
    ctxWindow_ = keepWindow;
}

void ScriptHost::onEvent(const ClientEvent& e) {
    if (scripts_.empty() || depth_ >= 4) return;
    std::vector<std::string> a;
    a.push_back(e.server);
    switch (e.type) {
    case ClientEvent::Text: a.push_back(e.target); a.push_back(e.nick); a.push_back(e.text); break;
    case ClientEvent::Query: a.push_back(e.nick); a.push_back(e.text); break;
    case ClientEvent::Action:
    case ClientEvent::Notice: a.push_back(e.target); a.push_back(e.nick); a.push_back(e.text); break;
    case ClientEvent::Join: a.push_back(e.target); a.push_back(e.nick); a.push_back(e.userhost); break;
    case ClientEvent::Part: a.push_back(e.target); a.push_back(e.nick); a.push_back(e.text); break;
    case ClientEvent::Quit: a.push_back(e.nick); a.push_back(e.text); break;
    case ClientEvent::Kick: a.push_back(e.target); a.push_back(e.nick); a.push_back(e.extra); a.push_back(e.text); break;
    case ClientEvent::Nick: a.push_back(e.nick); a.push_back(e.extra); break;
    case ClientEvent::Topic: a.push_back(e.target); a.push_back(e.nick); a.push_back(e.text); break;
    case ClientEvent::Mode: a.push_back(e.target); a.push_back(e.nick); a.push_back(e.text); break;
    case ClientEvent::Invite: a.push_back(e.target); a.push_back(e.nick); break;
    case ClientEvent::Ctcp:
    case ClientEvent::CtcpReply: a.push_back(e.nick); a.push_back(e.extra); a.push_back(e.text); break;
    case ClientEvent::Connect: break;
    case ClientEvent::Disconnect: a.push_back(e.text); break;
    case ClientEvent::Own: a.push_back(e.target); a.push_back(e.text); break;
    case ClientEvent::Numeric: a.push_back(e.extra); a.push_back(e.text); break;
    case ClientEvent::DccChat: a.push_back(e.nick); break;
    }
    const std::string keepServer = ctxServer_;
    const int keepWindow = ctxWindow_;
    ++depth_;
    for (std::size_t i = 0; i < scripts_.size(); ++i) {
        Script& s = *scripts_[i];
        if (s.vm->handlers(eventTypeName(e.type)).empty()) continue;
        ctxServer_ = e.server;
        ctxWindow_ = e.bufferId ? e.bufferId : (e.server.empty() ? 0 : client_.status(e.server).id);
        s.vm->budget = std::max(1000L, static_cast<long>(client_.settings().getNum("script.budget")));
        s.vm->emit(eventTypeName(e.type), strings(a));
        s.vm->pump(s.vm->now());
        if (i < scripts_.size() && scripts_[i].get() != &s) break;  // a handler unloaded scripts
    }
    --depth_;
    ctxServer_ = keepServer;
    ctxWindow_ = keepWindow;
}

void ScriptHost::install(Script& s) {
    qbx11::Vm& vm = *s.vm;
    ScriptHost* self = this;
    Client& c = client_;
    Script* sp = &s;
    vm.onPrint = [self, sp](const std::string& line) {
        if (sp->capture) {
            *sp->capture += line + "\n";
            return;
        }
        self->client_.echo(self->contextWindow(), LineKind::Info, "[" + sp->name + "] " + line);
    };
    vm.onError = [self, sp](const std::string& e) { self->report(*sp, e); };
    vm.budget = std::max(1000L, static_cast<long>(c.settings().getNum("script.budget")));
    vm.set_global("BOLD$", qbx11::Value(std::string("\x02")));
    vm.set_global("ITALIC$", qbx11::Value(std::string("\x1D")));
    vm.set_global("UNDERLINE$", qbx11::Value(std::string("\x1F")));
    vm.set_global("REVERSE$", qbx11::Value(std::string("\x16")));
    vm.set_global("RESET$", qbx11::Value(std::string("\x0F")));
    vm.set_global("VERSION$", qbx11::Value(c.settings().get("ircx.ctcp_version")));

    auto server = [self](qbx11::Ctx& x) -> Server& {
        Server* s = self->contextServer();
        if (!s) x.fail("no server (USE \"name\" or connect first)");
        if (!s->connected()) x.fail("not connected to " + s->cfg.name);
        return *s;
    };
    auto check = [](qbx11::Ctx& x, bool ok, const std::string& e) {
        if (!ok) x.fail(e);
    };
    // ---- statements
    vm.sub("SAY", [&c, server, check](qbx11::Ctx& x) {
        std::string e;
        const std::string t = x.str(0);
        check(x, c.say(t.size() && t[0] == '=' ? std::string() : server(x).cfg.name, t, x.str(1), e), e);
    }, 2, 2, "SAY target$, text$: a message to a channel, a nick or =nick (DCC)");
    vm.sub("MSG", [&c, server, check](qbx11::Ctx& x) {
        std::string e;
        const std::string t = x.str(0);
        check(x, c.say(t.size() && t[0] == '=' ? std::string() : server(x).cfg.name, t, x.str(1), e), e);
    }, 2, 2, "MSG target$, text$: the same as SAY");
    vm.sub("ACTION", [&c, server, check](qbx11::Ctx& x) {
        std::string e;
        const std::string t = x.str(0);
        check(x, c.action(t.size() && t[0] == '=' ? std::string() : server(x).cfg.name, t, x.str(1), e), e);
    }, 2, 2, "ACTION target$, text$: /me");
    vm.sub("NOTICE", [&c, server, check](qbx11::Ctx& x) {
        std::string e;
        check(x, c.notice(server(x).cfg.name, x.str(0), x.str(1), e), e);
    }, 2, 2, "NOTICE target$, text$");
    vm.sub("CTCP", [&c, server, check](qbx11::Ctx& x) {
        std::string e;
        check(x, c.ctcp(server(x).cfg.name, x.str(0), x.str(1), x.opt_str(2, std::string()), e), e);
    }, 2, 3, "CTCP nick$, command$[, args$]");
    vm.sub("JOIN", [&c, server, check](qbx11::Ctx& x) {
        std::string e;
        check(x, c.join(server(x).cfg.name, x.str(0), x.opt_str(1, std::string()), e), e);
    }, 1, 2, "JOIN channel$[, key$]");
    vm.sub("PART", [&c, server, check](qbx11::Ctx& x) {
        std::string e;
        check(x, c.part(server(x).cfg.name, x.str(0), x.opt_str(1, std::string()), e), e);
    }, 1, 2, "PART channel$[, reason$]");
    vm.sub("TOPIC", [&c, server](qbx11::Ctx& x) { c.sendRaw(server(x), "TOPIC " + x.str(0) + " :" + x.str(1)); }, 2, 2, "TOPIC channel$, text$");
    vm.sub("KICK", [&c, server](qbx11::Ctx& x) { c.sendRaw(server(x), "KICK " + x.str(0) + " " + x.str(1) + " :" + x.opt_str(2, x.str(1))); }, 2, 3,
           "KICK channel$, nick$[, reason$]");
    vm.sub("MODE", [&c, server](qbx11::Ctx& x) { c.sendRaw(server(x), "MODE " + x.str(0) + " " + x.str(1)); }, 2, 2, "MODE target$, modes$ (\"+o bob\")");
    vm.sub("NICK", [&c, server](qbx11::Ctx& x) { c.sendRaw(server(x), "NICK " + x.str(0)); }, 1, 1, "NICK newnick$: change your nick");
    vm.sub("RAW", [&c, server](qbx11::Ctx& x) { c.sendRaw(server(x), x.str(0)); }, 1, 1, "RAW line$: a line to the server as it is");
    vm.sub("COMMAND", [&c, self](qbx11::Ctx& x) {
        std::string e;
        std::string line = x.str(0);
        if (line.empty() || line[0] != '/') line = "/" + line;
        if (!c.execute(line, self->contextWindow(), &e)) x.fail(e);
    }, 1, 1, "COMMAND line$: a client command (\"/whois bob\") in the event's window");
    vm.sub("ECHO", [&c, self](qbx11::Ctx& x) { c.echo(self->contextWindow(), LineKind::Info, x.str(0)); }, 1, 1, "ECHO text$: show text in the event's window (no one else sees it)");
    vm.sub("USE", [self](qbx11::Ctx& x) {
        if (!self->client_.server(x.str(0))) x.fail("no server " + x.str(0));
        self->ctxServer_ = x.str(0);
    }, 1, 1, "USE server$: the server the following commands go to");
    vm.sub("ALIAS", [self, sp](qbx11::Ctx& x) {
        const std::string name = lower(x.str(0)), handler = x.str(1);
        if (name.empty() || name.find(' ') != std::string::npos) x.fail("bad alias name");
        const Client::Command* existing = self->client_.command(name);
        if (existing && existing->group != "Aliases") x.fail("/" + name + " is a built-in command");
        Script* owner = sp;
        self->client_.addCommand(name, "/" + name + " [ARGS]", x.opt_str(2, "alias from " + sp->name + ".bas"), [self, owner, handler](Buffer& w, const std::string& args) {
            const std::string keepServer = self->ctxServer_;
            const int keepWindow = self->ctxWindow_;
            self->ctxServer_ = w.server;
            self->ctxWindow_ = w.id;
            std::vector<qbx11::Value> a;
            a.push_back(qbx11::Value(args));
            a.push_back(qbx11::Value(w.name));
            std::string e;
            const bool ok = owner->vm->call(handler, a, 0, e);
            self->ctxServer_ = keepServer;
            self->ctxWindow_ = keepWindow;
            if (!ok) {
                Client::CommandError ce;
                ce.message = "[" + owner->name + "] " + e;
                throw ce;
            }
        }, "Aliases");
        if (std::find(sp->aliases.begin(), sp->aliases.end(), name) == sp->aliases.end()) sp->aliases.push_back(name);
    }, 2, 3, "ALIAS name$, handler$[, help$]: /name ARGS calls SUB handler(args$, window$)");
    vm.sub("UNALIAS", [self, sp](qbx11::Ctx& x) {
        const std::string name = lower(x.str(0));
        std::vector<std::string>::iterator it = std::find(sp->aliases.begin(), sp->aliases.end(), name);
        if (it == sp->aliases.end()) x.fail("no alias " + name + " from this script");
        sp->aliases.erase(it);
        self->client_.removeCommand(name);
    }, 1, 1, "UNALIAS name$");
    vm.sub("SETTING.SET", [&c](qbx11::Ctx& x) {
        std::string e;
        if (!c.settings().set(x.str(0), x.str(1), e)) x.fail(e);
        c.settings().save(e);
    }, 2, 2, "SETTING.SET key$, value$: change a setting (saved)");
    // ---- functions
    vm.fn("ME$", [self](qbx11::Ctx&) {
        Server* s = self->contextServer();
        return qbx11::Value(s ? s->nick : std::string());
    }, 0, 0, "your nick on the current server");
    vm.fn("NICK$", [self](qbx11::Ctx&) {
        Server* s = self->contextServer();
        return qbx11::Value(s ? s->nick : std::string());
    }, 0, 0, "the same as ME$ (but a parameter named nick$ hides it: names ignore case)");
    vm.fn("SERVER$", [self](qbx11::Ctx&) {
        Server* s = self->contextServer();
        return qbx11::Value(s ? s->cfg.name : std::string());
    }, 0, 0, "the current server's name");
    vm.fn("WINDOW$", [self](qbx11::Ctx&) { return qbx11::Value(self->contextWindow().name); }, 0, 0, "the name of the event's window");
    vm.fn("SERVERS", [&c](qbx11::Ctx&) {
        std::vector<std::string> n;
        const std::vector<Server*> ss = c.servers();
        for (std::size_t i = 0; i < ss.size(); ++i) n.push_back(ss[i]->cfg.name);
        return qbx11::Value(qbx11::Array::from_strings(n));
    }, 0, 0, "every configured server (an array)");
    vm.fn("CHANNELS", [&c, self](qbx11::Ctx& x) {
        std::string srv = x.has(0) ? x.str(0) : std::string();
        if (srv.empty() && self->contextServer()) srv = self->contextServer()->cfg.name;
        std::vector<std::string> n;
        const std::vector<Buffer*> bs = c.buffers();
        for (std::size_t i = 0; i < bs.size(); ++i)
            if (bs[i]->kind == BufferKind::Channel && bs[i]->joined && iequals(bs[i]->server, srv)) n.push_back(bs[i]->name);
        return qbx11::Value(qbx11::Array::from_strings(n));
    }, 0, 1, "CHANNELS([server$]): the channels joined (an array)");
    vm.fn("USERS", [&c, self](qbx11::Ctx& x) {
        Server* s = self->contextServer();
        Buffer* b = s ? c.find(s->cfg.name, x.str(0)) : 0;
        std::vector<std::string> n;
        if (b && s) {
            const std::vector<User> us = b->sortedUsers(s->isupport);
            for (std::size_t i = 0; i < us.size(); ++i) n.push_back(us[i].nick);
        }
        return qbx11::Value(qbx11::Array::from_strings(n));
    }, 1, 1, "USERS(channel$): the nicks in a channel, operators first (an array)");
    auto userIn = [&c, self](qbx11::Ctx& x) -> const User* {
        Server* s = self->contextServer();
        Buffer* b = s ? c.find(s->cfg.name, x.str(0)) : 0;
        return b && s ? b->user(x.str(1), s->casemap()) : 0;
    };
    vm.fn("ISON", [userIn](qbx11::Ctx& x) { return qbx11::Value(userIn(x) != 0); }, 2, 2, "ISON(channel$, nick$): true when nick is in the channel");
    vm.fn("ISOP", [userIn, self](qbx11::Ctx& x) {
        const User* u = userIn(x);
        Server* s = self->contextServer();
        return qbx11::Value(u && s && u->prefix() && s->isupport.rank(u->prefix()) < s->isupport.rank('+') && u->prefix() != '+');
    }, 2, 2, "ISOP(channel$, nick$): true for an operator (or higher)");
    vm.fn("ISVOICE", [userIn](qbx11::Ctx& x) {
        const User* u = userIn(x);
        return qbx11::Value(u && u->prefixes.find('+') != std::string::npos);
    }, 2, 2, "ISVOICE(channel$, nick$)");
    vm.fn("USERPREFIX$", [userIn](qbx11::Ctx& x) {
        const User* u = userIn(x);
        return qbx11::Value(u ? u->prefixes : std::string());
    }, 2, 2, "USERPREFIX$(channel$, nick$): \"@\", \"+\", \"@+\" or \"\"");
    vm.fn("TOPIC$", [&c, self](qbx11::Ctx& x) {
        Server* s = self->contextServer();
        Buffer* b = s ? c.find(s->cfg.name, x.str(0)) : 0;
        return qbx11::Value(b ? b->topic : std::string());
    }, 1, 1, "TOPIC$(channel$)");
    vm.fn("CONNECTED", [&c, self](qbx11::Ctx& x) {
        Server* s = x.has(0) ? c.server(x.str(0)) : self->contextServer();
        return qbx11::Value(s && s->connected());
    }, 0, 1, "CONNECTED([server$])");
    vm.fn("SETTING$", [&c](qbx11::Ctx& x) {
        const SettingDef* d = Settings::def(x.str(0));
        if (d && d->kind == SettingDef::Secret) x.fail("secret settings cannot be read by scripts");
        return qbx11::Value(c.settings().get(x.str(0)));
    }, 1, 1, "SETTING$(key$): a setting's value (not secrets)");
    vm.fn("STRIP$", [](qbx11::Ctx& x) { return qbx11::Value(stripMirc(x.str(0))); }, 1, 1, "STRIP$(text$): without colour and format codes");
    vm.fn("COLOR$", [](qbx11::Ctx& x) {
        std::string s = "\x03" + std::to_string(static_cast<int>(x.num(0)));
        if (x.has(1)) s += "," + std::to_string(static_cast<int>(x.num(1)));
        return qbx11::Value(s);
    }, 1, 2, "COLOR$(fg[, bg]): the mIRC colour code (0-98)");
}

void ScriptHost::registerCommands() {
    ScriptHost* self = this;
    Client& c = client_;
    c.addCommand("script", "/script load FILE | unload NAME | reload NAME | list | natives", "manage QBX scripts (script.dir holds them)",
                 [self, &c](Buffer& w, const std::string& args) {
        const std::vector<std::string> a = words(args, 2);
        std::string e;
        auto fail = [](const std::string& m) {
            Client::CommandError ce;
            ce.message = m;
            throw ce;
        };
        if (a.empty() || a[0] == "list") {
            const std::vector<std::string> n = self->names();
            if (n.empty()) c.echo(w, LineKind::Info, "no scripts loaded (/script load FILE)");
            for (std::size_t i = 0; i < n.size(); ++i) c.echo(w, LineKind::Info, n[i] + "  " + self->pathOf(n[i]));
            return;
        }
        if (a[0] == "natives") {
            const std::vector<qbx11::Vm::NativeInfo> nat = self->natives();
            std::string out;
            for (std::size_t i = 0; i < nat.size(); ++i) out += nat[i].name + (nat[i].function ? "()" : "") + "  " + nat[i].doc + "\n";
            c.echo(w, LineKind::Info, out);
            return;
        }
        if (a.size() < 2) fail("/script " + a[0] + " NAME");
        const int keep = self->ctxWindow_;
        self->ctxWindow_ = w.id;
        if (a[0] == "load") {
            const bool ok = self->load(a[1], e);
            self->ctxWindow_ = keep;
            if (!ok) fail(e);
            c.echo(w, LineKind::Info, "script " + baseName(a[1]) + " loaded");
        } else if (a[0] == "reload") {
            const bool ok = self->reload(a[1], e);
            self->ctxWindow_ = keep;
            if (!ok) fail(e);
            c.echo(w, LineKind::Info, "script " + a[1] + " reloaded");
        } else if (a[0] == "unload") {
            self->ctxWindow_ = keep;
            if (!self->unload(a[1])) fail("no script " + a[1]);
            c.echo(w, LineKind::Info, "script " + a[1] + " unloaded");
        } else {
            self->ctxWindow_ = keep;
            fail("/script load|unload|reload|list|natives");
        }
    }, "Scripts");
    c.addCommand("eval", "/eval CODE", "run QBX code in the console (variables are kept): /eval PRINT ME$", [self, &c](Buffer& w, const std::string& args) {
        std::string out, e;
        const int keep = self->ctxWindow_;
        const std::string keepServer = self->ctxServer_;
        self->ctxWindow_ = w.id;
        self->ctxServer_ = w.server;
        const bool ok = self->eval(args, out, e);
        self->ctxWindow_ = keep;
        self->ctxServer_ = keepServer;
        if (!out.empty()) c.echo(w, LineKind::Info, out);
        if (!ok) {
            Client::CommandError ce;
            ce.message = e;
            throw ce;
        }
    }, "Scripts");
}

}  // namespace ircx
