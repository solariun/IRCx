// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/irc/Client.cpp
//  Layer:  IRC client engine (no interface)
//
//  What this file does
//  -------------------
//  Client.h: servers, windows, sending with flood control, timers
//  (keep-alive, lag, reconnect), logs, search, the main-loop hooks.  The
//  handling of what servers send is in Protocol.cpp, the commands in
//  Commands.cpp, DCC in Dcc.cpp.
// ============================================================================
#include "irc/Client.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstring>

#include <poll.h>

#include "irc/Mirc.h"
#include "util/Strings.h"

namespace ircx {

const char* lineKindName(LineKind k) {
    switch (k) {
    case LineKind::Message: return "message";
    case LineKind::Action: return "action";
    case LineKind::Notice: return "notice";
    case LineKind::Join: return "join";
    case LineKind::Part: return "part";
    case LineKind::Quit: return "quit";
    case LineKind::Kick: return "kick";
    case LineKind::Nick: return "nick";
    case LineKind::Mode: return "mode";
    case LineKind::Topic: return "topic";
    case LineKind::Info: return "info";
    case LineKind::Error: return "error";
    case LineKind::Ctcp: return "ctcp";
    case LineKind::Ai: return "ai";
    }
    return "info";
}

const char* bufferKindName(BufferKind k) {
    switch (k) {
    case BufferKind::System: return "system";
    case BufferKind::Status: return "status";
    case BufferKind::Channel: return "channel";
    case BufferKind::Query: return "query";
    case BufferKind::Dcc: return "dcc";
    case BufferKind::Special: return "special";
    }
    return "status";
}

const char* serverStateName(ServerState s) {
    switch (s) {
    case ServerState::Disconnected: return "disconnected";
    case ServerState::Connecting: return "connecting";
    case ServerState::Registering: return "registering";
    case ServerState::Connected: return "connected";
    }
    return "disconnected";
}

const char* eventTypeName(ClientEvent::Type t) {
    static const char* names[] = {"TEXT", "QUERY", "ACTION", "NOTICE", "JOIN", "PART", "QUIT", "KICK", "NICK", "TOPIC", "MODE", "INVITE",
                                  "CTCP", "CTCPREPLY", "CONNECT", "DISCONNECT", "OWN", "NUMERIC", "DCCCHAT"};
    return names[static_cast<int>(t)];
}

// ------------------------------------------------------------------- Buffer --

std::vector<User> Buffer::sortedUsers(const ISupport& is) const {
    std::vector<User> out;
    for (std::map<std::string, User>::const_iterator it = users.begin(); it != users.end(); ++it) out.push_back(it->second);
    std::sort(out.begin(), out.end(), [&is](const User& a, const User& b) {
        const int ra = is.rank(a.prefix()), rb = is.rank(b.prefix());
        if (ra != rb) return ra < rb;
        return lower(a.nick) < lower(b.nick);
    });
    return out;
}

const User* Buffer::user(const std::string& nick, const std::string& casemap) const {
    std::map<std::string, User>::const_iterator it = users.find(casefold(nick, casemap));
    return it == users.end() ? 0 : &it->second;
}

std::string Buffer::title() const { return name; }

// ------------------------------------------------------------------- Client --

Client::Client(Settings& settings) : settings_(settings), nextBuffer_(1), nextListener_(1), nextDcc_(1), current_(1), quitRequested_(false) {
    std::unique_ptr<Buffer> sys(new Buffer);
    sys->id = nextBuffer_++;
    sys->kind = BufferKind::System;
    sys->name = "ircx";
    buffers_.push_back(std::move(sys));
    registerCommands();
}

Client::~Client() {
    for (std::map<std::string, std::FILE*>::iterator it = logs_.begin(); it != logs_.end(); ++it) std::fclose(it->second);
    for (std::size_t i = 0; i < dccs_.size(); ++i) net::closeFd(dccs_[i]->listenFd);
}

double Client::now() const { return clock ? clock() : monotonicClock(); }

ServerConfig Client::configFor(const std::string& name) const {
    ServerConfig c;
    const std::string p = "server." + name + ".";
    c.name = name;
    c.host = settings_.get(p + "host");
    c.port = settings_.getInt(p + "port");
    if (c.port <= 0) c.port = 6667;
    c.nick = settings_.isSet(p + "nick") ? settings_.get(p + "nick") : settings_.get("ircx.nick");
    c.altnick = settings_.get("ircx.altnick");
    c.user = settings_.get("ircx.user");
    c.realname = settings_.get("ircx.realname");
    c.password = settings_.get(p + "password");
    c.saslUser = settings_.get(p + "sasl_user");
    c.saslPassword = settings_.get(p + "sasl_password");
    c.perform = settings_.get(p + "perform");
    c.autoconnect = settings_.getBool(p + "autoconnect");
    const std::vector<std::string> chans = split(settings_.get(p + "autojoin"), ',');
    for (std::size_t i = 0; i < chans.size(); ++i)
        if (!trim(chans[i]).empty()) c.autojoin.push_back(trim(chans[i]));
    return c;
}

void Client::loadServers() {
    const std::vector<std::string> names = settings_.serverNames();
    for (std::size_t i = 0; i < names.size(); ++i)
        if (!server(names[i])) addServer(configFor(names[i]));
}

Server* Client::server(const std::string& name) {
    for (std::size_t i = 0; i < servers_.size(); ++i)
        if (iequals(servers_[i]->cfg.name, name)) return servers_[i].get();
    return 0;
}

std::vector<Server*> Client::servers() {
    std::vector<Server*> out;
    for (std::size_t i = 0; i < servers_.size(); ++i) out.push_back(servers_[i].get());
    return out;
}

Server& Client::addServer(const ServerConfig& cfg) {
    Server* s = server(cfg.name);
    if (s) {
        if (s->state != ServerState::Disconnected) disconnect(cfg.name, "reconfigured");
        s->cfg = cfg;
        return *s;
    }
    std::unique_ptr<Server> n(new Server);
    n->cfg = cfg;
    n->nick = cfg.nick;
    servers_.push_back(std::move(n));
    status(cfg.name);
    return *servers_.back();
}

Server* Client::serverFor(const Buffer& b) {
    if (!b.server.empty()) return server(b.server);
    Server* only = 0;
    int n = 0;
    for (std::size_t i = 0; i < servers_.size(); ++i)
        if (servers_[i]->state != ServerState::Disconnected) {
            only = servers_[i].get();
            ++n;
        }
    if (n == 1) return only;
    if (servers_.size() == 1) return servers_[0].get();
    return 0;
}

bool Client::connect(const std::string& name, std::string& error) {
    Server* s = server(name);
    if (!s) {
        const std::vector<std::string> known = settings_.serverNames();
        bool configured = false;
        for (std::size_t i = 0; i < known.size(); ++i) configured = configured || iequals(known[i], name);
        if (configured) s = &addServer(configFor(name));
        else {
            error = "no server named " + name + " (/server NAME HOST [PORT] adds one)";
            return false;
        }
    }
    if (s->cfg.host.empty()) {
        error = "server " + name + " has no host (server." + name + ".host)";
        return false;
    }
    if (s->state != ServerState::Disconnected) s->conn.close();
    Buffer& st = status(s->cfg.name);
    echo(st, LineKind::Info, "connecting to " + s->cfg.host + ":" + std::to_string(s->cfg.port) + " (plain TCP) ...");
    const int fd = net::connectTcp(s->cfg.host, s->cfg.port, error);
    s->wantConnected = true;
    if (fd < 0) {
        echo(st, LineKind::Error, error);
        s->state = ServerState::Disconnected;
        s->lastError = error;
        if (settings_.getBool("ircx.autoreconnect")) {
            s->reconnectAt = now() + s->reconnectDelay;
            echo(st, LineKind::Info, "retrying in " + toString(s->reconnectDelay) + " s");
            s->reconnectDelay = std::min(300.0, s->reconnectDelay * 2);
        }
        return false;
    }
    s->conn.attach(fd, true);
    s->state = ServerState::Connecting;
    s->reconnectAt = 0;
    s->lastRecv = now();
    s->pingSentAt = 0;
    s->lag = -1;
    s->capsAvailable.clear();
    s->capsEnabled.clear();
    s->capDone = false;
    s->saslActive = false;
    s->nickTries = 0;
    s->nick = s->cfg.nick;
    s->isupport = ISupport();
    s->queue.clear();
    s->tokens = settings_.getNum("ircx.flood_lines");
    s->lastRefill = now();
    startRegistration(*s);
    return true;
}

void Client::startRegistration(Server& s) {
    if (!s.cfg.password.empty()) sendRaw(s, "PASS " + s.cfg.password, true);
    sendRaw(s, "CAP LS 302", true);
    sendRaw(s, "NICK " + s.nick, true);
    sendRaw(s, "USER " + (s.cfg.user.empty() ? std::string("ircx") : s.cfg.user) + " 0 * :" + (s.cfg.realname.empty() ? std::string("IRCx user") : s.cfg.realname), true);
}

void Client::disconnect(const std::string& name, const std::string& reason) {
    Server* s = server(name);
    if (!s) return;
    s->wantConnected = false;
    s->reconnectAt = 0;
    if (s->state == ServerState::Disconnected) return;
    if (s->conn.open()) {
        s->conn.sendLine("QUIT :" + (reason.empty() ? settings_.get("ircx.quit_message") : reason));
        std::vector<std::string> ignore;
        std::string e;
        s->conn.process(ignore, e);  // best effort: send the QUIT now
    }
    connectionLost(*s, "disconnected");
}

void Client::connectionLost(Server& s, const std::string& why) {
    const bool was = s.state != ServerState::Disconnected;
    s.conn.close();
    s.state = ServerState::Disconnected;
    s.queue.clear();
    s.lastError = why;
    for (std::size_t i = 0; i < buffers_.size(); ++i) {
        Buffer& b = *buffers_[i];
        if (!iequals(b.server, s.cfg.name)) continue;
        if (b.kind == BufferKind::Channel) {
            b.joined = false;
            b.users.clear();
            ++b.version;
        }
    }
    if (!was) return;
    echo(status(s.cfg.name), why == "disconnected" ? LineKind::Info : LineKind::Error, "disconnected from " + s.cfg.name + (why.empty() ? std::string() : ": " + why));
    ClientEvent e;
    e.type = ClientEvent::Disconnect;
    e.server = s.cfg.name;
    e.text = why;
    emit(e);
    if (s.wantConnected && settings_.getBool("ircx.autoreconnect")) {
        s.reconnectAt = now() + s.reconnectDelay;
        echo(status(s.cfg.name), LineKind::Info, "reconnecting in " + toString(s.reconnectDelay) + " s");
        s.reconnectDelay = std::min(300.0, s.reconnectDelay * 2);
    }
}

void Client::connectAutomatic() {
    for (std::size_t i = 0; i < servers_.size(); ++i)
        if (servers_[i]->cfg.autoconnect && servers_[i]->state == ServerState::Disconnected) {
            std::string e;
            connect(servers_[i]->cfg.name, e);
        }
}

void Client::quitAll(const std::string& reason) {
    for (std::size_t i = 0; i < servers_.size(); ++i) disconnect(servers_[i]->cfg.name, reason);
}

// ------------------------------------------------------------------ windows --

std::vector<Buffer*> Client::buffers() {
    std::vector<Buffer*> out;
    out.push_back(buffers_[0].get());
    for (std::size_t i = 1; i < buffers_.size(); ++i)
        if (buffers_[i]->server.empty()) out.push_back(buffers_[i].get());
    for (std::size_t s = 0; s < servers_.size(); ++s) {
        const std::string& name = servers_[s]->cfg.name;
        for (int pass = 0; pass < 4; ++pass)
            for (std::size_t i = 1; i < buffers_.size(); ++i) {
                Buffer& b = *buffers_[i];
                if (!iequals(b.server, name)) continue;
                const int want = b.kind == BufferKind::Status ? 0 : b.kind == BufferKind::Channel ? 1 : b.kind == BufferKind::Query ? 2 : 3;
                if (want == pass) out.push_back(&b);
            }
    }
    // windows of servers that were removed
    for (std::size_t i = 1; i < buffers_.size(); ++i)
        if (std::find(out.begin(), out.end(), buffers_[i].get()) == out.end()) out.push_back(buffers_[i].get());
    return out;
}

Buffer* Client::buffer(int id) {
    for (std::size_t i = 0; i < buffers_.size(); ++i)
        if (buffers_[i]->id == id) return buffers_[i].get();
    return 0;
}

Buffer* Client::find(const std::string& srv, const std::string& name) {
    Server* s = srv.empty() ? 0 : server(srv);
    const std::string cm = s ? s->casemap() : std::string("rfc1459");
    const std::string want = casefold(name, cm);
    for (std::size_t i = 0; i < buffers_.size(); ++i) {
        Buffer& b = *buffers_[i];
        if (!iequals(b.server, srv)) continue;
        if (casefold(b.name, cm) == want) return &b;
    }
    return 0;
}

Buffer& Client::status(const std::string& srv) {
    for (std::size_t i = 0; i < buffers_.size(); ++i)
        if (buffers_[i]->kind == BufferKind::Status && iequals(buffers_[i]->server, srv)) return *buffers_[i];
    std::unique_ptr<Buffer> b(new Buffer);
    b->id = nextBuffer_++;
    b->kind = BufferKind::Status;
    b->server = srv;
    b->name = srv;
    buffers_.push_back(std::move(b));
    return *buffers_.back();
}

Buffer& Client::open(const std::string& srv, const std::string& name, BufferKind kind) {
    if (kind == BufferKind::Status) return status(srv);
    Buffer* b = find(srv, name);
    if (b) {
        if (b->kind == BufferKind::Query && kind == BufferKind::Channel) b->kind = kind;
        return *b;
    }
    std::unique_ptr<Buffer> n(new Buffer);
    n->id = nextBuffer_++;
    n->kind = kind;
    n->server = srv;
    n->name = name;
    buffers_.push_back(std::move(n));
    return *buffers_.back();
}

Buffer& Client::current() {
    Buffer* b = buffer(current_);
    return b ? *b : *buffers_[0];
}

void Client::setCurrent(int id) {
    Buffer* b = buffer(id);
    if (!b) return;
    current_ = id;
    b->unread = 0;
    b->highlights = 0;
    ++b->version;
    if (onCurrentChanged) onCurrentChanged(id);
}

bool Client::close(int id) {
    if (id == buffers_[0]->id) return false;
    for (std::size_t i = 0; i < buffers_.size(); ++i) {
        if (buffers_[i]->id != id) continue;
        Buffer& b = *buffers_[i];
        Server* s = server(b.server);
        if (b.kind == BufferKind::Channel && b.joined && s && s->connected()) sendRaw(*s, "PART " + b.name + " :" + settings_.get("ircx.part_message"));
        if (b.kind == BufferKind::Status && s) {
            disconnect(b.server, std::string());
            // the server stays configured; its status window comes back when it connects
        }
        if (b.kind == BufferKind::Dcc) dccClose(b.name.substr(1));
        const std::string key = logPath(b);
        std::map<std::string, std::FILE*>::iterator lf = logs_.find(key);
        if (lf != logs_.end()) {
            std::fclose(lf->second);
            logs_.erase(lf);
        }
        const std::vector<Buffer*> order = buffers();
        int next = buffers_[0]->id;
        for (std::size_t k = 0; k < order.size(); ++k)
            if (order[k]->id == id && k > 0) next = order[k - 1]->id;
        buffers_.erase(buffers_.begin() + static_cast<long>(i));
        if (current_ == id) setCurrent(next);
        return true;
    }
    return false;
}

void Client::addLine(Buffer& b, const Line& l) {
    b.lines.push_back(l);
    ++b.added;
    const std::size_t keep = static_cast<std::size_t>(std::max(100, settings_.getInt("ircx.scrollback")));
    while (b.lines.size() > keep) b.lines.pop_front();
    ++b.version;
    if (b.id != current_) {
        if (l.kind == LineKind::Message || l.kind == LineKind::Action || l.kind == LineKind::Notice || l.kind == LineKind::Ai) ++b.unread;
        if (l.highlight || (b.kind == BufferKind::Query && !l.self && l.kind == LineKind::Message)) ++b.highlights;
    }
    writeLog(b, l);
    if (onLine) onLine(b, l);
}

void Client::echo(Buffer& b, LineKind kind, const std::string& text, const std::string& nick) {
    const std::vector<std::string> rows = split(text, '\n');
    for (std::size_t i = 0; i < rows.size() || i == 0; ++i) {
        Line l;
        l.time = wallClock();
        l.kind = kind;
        l.nick = nick;
        l.text = rows.empty() ? std::string() : rows[i];
        addLine(b, l);
        if (rows.empty()) break;
    }
}

Buffer& Client::replyBuffer(Server& s) {
    Buffer& c = current();
    if (iequals(c.server, s.cfg.name)) return c;
    return status(s.cfg.name);
}

// ------------------------------------------------------------------- logging --

std::string Client::logPath(const Buffer& b) const {
    std::string dir = expandHome(settings_.get("ircx.log_dir"));
    std::string name = b.kind == BufferKind::Status || b.kind == BufferKind::System ? std::string("_status") : lower(b.name);
    for (std::size_t i = 0; i < name.size(); ++i)
        if (name[i] == '/' || name[i] == '\\' || name[i] == ':' || static_cast<unsigned char>(name[i]) < 32) name[i] = '_';
    if (name == "." || name == "..") name = "_" + name;
    std::string srv = b.server.empty() ? std::string("_ircx") : lower(b.server);
    for (std::size_t i = 0; i < srv.size(); ++i)
        if (srv[i] == '/' || srv[i] == '\\') srv[i] = '_';
    return dir + "/" + srv + "/" + name + ".log";
}

std::string Client::plainLine(const Line& l, bool withDate) const {
    std::string t = formatTime(l.time, withDate ? "%Y-%m-%d %H:%M:%S" : "%H:%M");
    const std::string text = stripMirc(l.text);
    switch (l.kind) {
    case LineKind::Message: return t + " <" + l.prefix + l.nick + "> " + text;
    case LineKind::Action: return t + " * " + l.nick + " " + text;
    case LineKind::Notice: return t + " -" + l.nick + "- " + text;
    case LineKind::Ai: return t + " [ai] " + text;
    default: return t + " -- " + (l.nick.empty() ? std::string() : l.nick + " ") + text;
    }
}

void Client::writeLog(const Buffer& b, const Line& l) {
    if (!settings_.getBool("ircx.log") || b.kind == BufferKind::Special) return;
    const std::string path = logPath(b);
    std::FILE*& f = logs_[path];
    if (!f) {
        const std::size_t slash = path.rfind('/');
        makeDirs(path.substr(0, slash));
        f = std::fopen(path.c_str(), "a");
        if (!f) {
            logs_.erase(path);
            return;
        }
    }
    const std::string text = plainLine(l, true) + "\n";
    std::fwrite(text.data(), 1, text.size(), f);
    std::fflush(f);
}

// ------------------------------------------------------------------- sending --

void Client::sendRaw(Server& s, const std::string& lineIn, bool immediately) {
    std::string line = lineIn;
    line.erase(std::remove(line.begin(), line.end(), '\r'), line.end());
    line.erase(std::remove(line.begin(), line.end(), '\n'), line.end());
    if (line.empty() || !s.conn.open()) return;
    if (line.size() > 510) line.resize(510);
    if (immediately) s.conn.sendLine(line);
    else s.queue.push_back(line);
}

void Client::flushQueue(Server& s, double t) {
    const double maxTokens = std::max(1.0, settings_.getNum("ircx.flood_lines"));
    const double delay = std::max(0.0, settings_.getNum("ircx.flood_delay"));
    if (delay <= 0) s.tokens = maxTokens;
    else {
        s.tokens = std::min(maxTokens, s.tokens + (t - s.lastRefill) / delay);
    }
    s.lastRefill = t;
    while (!s.queue.empty() && s.tokens >= 1) {
        s.conn.sendLine(s.queue.front());
        s.queue.pop_front();
        s.tokens -= 1;
    }
}

void Client::sendText(Server& s, const std::string& command, const std::string& target, const std::string& text) {
    const std::size_t room = 400 > target.size() + s.nick.size() ? 400 - target.size() - s.nick.size() : 64;
    const std::vector<std::string> rows = split(text, '\n');
    for (std::size_t r = 0; r < rows.size(); ++r) {
        const std::vector<std::string> parts = splitText(rows[r], room);
        for (std::size_t i = 0; i < parts.size(); ++i) sendRaw(s, command + " " + target + " :" + parts[i]);
    }
}

bool Client::say(const std::string& srv, const std::string& target, const std::string& text, std::string& error) {
    if (!target.empty() && target[0] == '=') {  // a DCC chat
        Dcc* d = dccFor(target.substr(1));
        if (!d || d->state != Dcc::Open) {
            error = "no open DCC chat with " + target.substr(1);
            return false;
        }
        const std::vector<std::string> rows = split(text, '\n');
        for (std::size_t i = 0; i < rows.size(); ++i) d->conn.sendLine(rows[i]);
        Line l;
        l.time = wallClock();
        l.kind = LineKind::Message;
        l.nick = server(d->server) ? server(d->server)->nick : std::string("me");
        l.text = text;
        l.self = true;
        addLine(dccBuffer(*d), l);
        return true;
    }
    Server* s = server(srv);
    if (!s || !s->connected()) {
        error = "not connected to " + (srv.empty() ? std::string("a server") : srv);
        return false;
    }
    if (target.empty() || text.empty()) {
        error = "nothing to send";
        return false;
    }
    sendText(*s, "PRIVMSG", target, text);
    const bool chan = s->isupport.isChannel(target);
    Buffer& b = open(s->cfg.name, target, chan ? BufferKind::Channel : BufferKind::Query);
    const std::vector<std::string> rows = split(text, '\n');
    for (std::size_t i = 0; i < rows.size(); ++i) {
        Line l;
        l.time = wallClock();
        l.kind = LineKind::Message;
        l.nick = s->nick;
        const User* u = b.user(s->nick, s->casemap());
        if (u && u->prefix()) l.prefix = std::string(1, u->prefix());
        l.text = rows[i];
        l.self = true;
        addLine(b, l);
    }
    ClientEvent e;
    e.type = ClientEvent::Own;
    e.server = s->cfg.name;
    e.target = target;
    e.nick = s->nick;
    e.text = text;
    e.self = true;
    e.bufferId = b.id;
    emit(e);
    return true;
}

bool Client::action(const std::string& srv, const std::string& target, const std::string& text, std::string& error) {
    if (!target.empty() && target[0] == '=') {
        Dcc* d = dccFor(target.substr(1));
        if (!d || d->state != Dcc::Open) {
            error = "no open DCC chat with " + target.substr(1);
            return false;
        }
        d->conn.sendLine(makeCtcp("ACTION", text));
        Line l;
        l.time = wallClock();
        l.kind = LineKind::Action;
        l.nick = server(d->server) ? server(d->server)->nick : std::string("me");
        l.text = text;
        l.self = true;
        addLine(dccBuffer(*d), l);
        return true;
    }
    Server* s = server(srv);
    if (!s || !s->connected()) {
        error = "not connected";
        return false;
    }
    sendRaw(*s, "PRIVMSG " + target + " :" + makeCtcp("ACTION", text));
    Buffer& b = open(s->cfg.name, target, s->isupport.isChannel(target) ? BufferKind::Channel : BufferKind::Query);
    Line l;
    l.time = wallClock();
    l.kind = LineKind::Action;
    l.nick = s->nick;
    l.text = text;
    l.self = true;
    addLine(b, l);
    return true;
}

bool Client::notice(const std::string& srv, const std::string& target, const std::string& text, std::string& error) {
    Server* s = server(srv);
    if (!s || !s->connected()) {
        error = "not connected";
        return false;
    }
    sendText(*s, "NOTICE", target, text);
    Buffer* b = find(s->cfg.name, target);
    Line l;
    l.time = wallClock();
    l.kind = LineKind::Notice;
    l.nick = s->nick;
    l.text = "-> " + target + ": " + text;
    l.self = true;
    addLine(b ? *b : replyBuffer(*s), l);
    return true;
}

bool Client::join(const std::string& srv, const std::string& channel, const std::string& key, std::string& error) {
    Server* s = server(srv);
    if (!s || !s->connected()) {
        error = "not connected";
        return false;
    }
    std::string chan = channel;
    if (!s->isupport.isChannel(chan)) chan = "#" + chan;
    sendRaw(*s, "JOIN " + chan + (key.empty() ? std::string() : " " + key));
    return true;
}

bool Client::part(const std::string& srv, const std::string& channel, const std::string& reason, std::string& error) {
    Server* s = server(srv);
    if (!s || !s->connected()) {
        error = "not connected";
        return false;
    }
    const std::string r = reason.empty() ? settings_.get("ircx.part_message") : reason;
    sendRaw(*s, "PART " + channel + (r.empty() ? std::string() : " :" + r));
    return true;
}

bool Client::ctcp(const std::string& srv, const std::string& target, const std::string& command, const std::string& args, std::string& error) {
    Server* s = server(srv);
    if (!s || !s->connected()) {
        error = "not connected";
        return false;
    }
    sendRaw(*s, "PRIVMSG " + target + " :" + makeCtcp(command, args));
    echo(replyBuffer(*s), LineKind::Ctcp, "CTCP " + upperAscii(command) + (args.empty() ? std::string() : " " + args) + " sent to " + target);
    return true;
}

// -------------------------------------------------------------------- events --

int Client::listen(std::function<void(const ClientEvent&)> fn) {
    listeners_.push_back(std::make_pair(nextListener_, fn));
    return nextListener_++;
}

void Client::unlisten(int id) {
    for (std::size_t i = 0; i < listeners_.size(); ++i)
        if (listeners_[i].first == id) {
            listeners_.erase(listeners_.begin() + static_cast<long>(i));
            return;
        }
}

void Client::emit(const ClientEvent& e) {
    const std::vector<std::pair<int, std::function<void(const ClientEvent&)> > > ls = listeners_;
    for (std::size_t i = 0; i < ls.size(); ++i) ls[i].second(e);
}

bool Client::ignored(const std::string& source) const {
    const std::vector<std::string> masks = split(settings_.get("ircx.ignore"), ',');
    for (std::size_t i = 0; i < masks.size(); ++i) {
        std::string m = trim(masks[i]);
        if (m.empty()) continue;
        if (m.find('!') == std::string::npos && m.find('@') == std::string::npos) m += "!*@*";
        if (wildMatch(source, m)) return true;
    }
    return false;
}

bool Client::isHighlight(const Server& s, const std::string& textIn) const {
    const std::string text = lower(stripMirc(textIn));
    std::vector<std::string> words = split(settings_.get("ircx.highlight"), ',');
    words.push_back(s.nick);
    for (std::size_t i = 0; i < words.size(); ++i) {
        const std::string w = lower(trim(words[i]));
        if (w.empty()) continue;
        std::size_t at = 0;
        while ((at = text.find(w, at)) != std::string::npos) {
            const bool startOk = at == 0 || !std::isalnum(static_cast<unsigned char>(text[at - 1]));
            const std::size_t end = at + w.size();
            const bool endOk = end >= text.size() || !std::isalnum(static_cast<unsigned char>(text[end]));
            if (startOk && endOk) return true;
            at = end;
        }
    }
    return false;
}

std::vector<Client::Hit> Client::search(const std::string& textIn, int onlyBuffer, std::size_t limit) const {
    std::vector<Hit> out;
    const std::string want = lower(textIn);
    for (std::size_t i = 0; i < buffers_.size(); ++i) {
        const Buffer& b = *buffers_[i];
        if (onlyBuffer && b.id != onlyBuffer) continue;
        if (b.kind == BufferKind::Special) continue;
        for (std::size_t k = 0; k < b.lines.size(); ++k) {
            const Line& l = b.lines[k];
            if (lower(stripMirc(l.text)).find(want) != std::string::npos || lower(l.nick) == want) {
                Hit h;
                h.bufferId = b.id;
                h.line = l;
                out.push_back(h);
            }
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const Hit& a, const Hit& b) { return a.line.time < b.line.time; });
    if (out.size() > limit) out.erase(out.begin(), out.end() - static_cast<long>(limit));
    return out;
}

// ----------------------------------------------------------------- main loop --

void Client::pollFds(std::vector<pollfd>& fds) {
    pollfd p;
    p.revents = 0;
    for (std::size_t i = 0; i < servers_.size(); ++i) {
        Server& s = *servers_[i];
        if (!s.conn.open()) continue;
        p.fd = s.conn.fd();
        p.events = static_cast<short>(POLLIN | (s.conn.wantsWrite() ? POLLOUT : 0));
        fds.push_back(p);
    }
    for (std::size_t i = 0; i < dccs_.size(); ++i) {
        Dcc& d = *dccs_[i];
        if (d.listenFd >= 0) {
            p.fd = d.listenFd;
            p.events = POLLIN;
            fds.push_back(p);
        }
        if (d.conn.open()) {
            p.fd = d.conn.fd();
            p.events = static_cast<short>(POLLIN | (d.conn.wantsWrite() ? POLLOUT : 0));
            fds.push_back(p);
        }
    }
}

void Client::process(double) {
    const double t = now();
    for (std::size_t i = 0; i < servers_.size(); ++i) {
        Server& s = *servers_[i];
        if (s.conn.open()) {
            flushQueue(s, t);
            std::vector<std::string> lines;
            std::string err;
            const bool alive = s.conn.process(lines, err);
            if (s.state == ServerState::Connecting && !s.conn.connecting() && alive) s.state = ServerState::Registering;
            if (!lines.empty()) s.lastRecv = t;
            for (std::size_t k = 0; k < lines.size(); ++k) {
                handleLine(s, lines[k]);
                if (!s.conn.open()) break;
            }
            if (!alive && s.state != ServerState::Disconnected) connectionLost(s, err.empty() ? std::string("connection closed by the server") : err);
        }
        serverTimers(s, t);
    }
    dccProcess(t);
}

void Client::serverTimers(Server& s, double t) {
    if (s.state == ServerState::Disconnected) {
        if (s.wantConnected && s.reconnectAt > 0 && t >= s.reconnectAt) {
            s.reconnectAt = 0;
            std::string e;
            connect(s.cfg.name, e);
        }
        return;
    }
    if (s.state == ServerState::Connecting && t - s.lastRecv > 30) {
        connectionLost(s, "connect timed out");
        return;
    }
    if (s.state == ServerState::Registering && t - s.lastRecv > 90) {
        connectionLost(s, "registration timed out");
        return;
    }
    if (s.state != ServerState::Connected) return;
    if (t - s.lastRecv > 240) {
        connectionLost(s, "no data for 240 s (ping timeout)");
        return;
    }
    if ((s.pingSentAt == 0 && t - s.lastRecv > 60) || (s.pingSentAt > 0 && t - s.pingSentAt > 120)) {
        s.pingSentAt = t;
        sendRaw(s, "PING :ircx-lag-" + toString(std::floor(t * 1000)), true);
    }
}

void Client::handleLine(Server& s, const std::string& raw) {
    Message m;
    if (!Message::parse(cleanUtf8(raw), m)) return;
    handleMessage(s, m);
}

double Client::lineTime(const Message& m) const {
    const std::string t = m.tag("time");
    if (!t.empty()) {
        const double v = parseIsoTime(t);
        if (v > 0) return v;
    }
    return wallClock();
}

}  // namespace ircx
