// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/irc/Protocol.cpp
//  Layer:  IRC client engine (no interface)
//
//  What this file does
//  -------------------
//  What the client does with each message a server sends: registration and
//  capability negotiation (CAP, SASL PLAIN), PING, JOIN / PART / QUIT /
//  KICK / NICK / TOPIC / MODE / INVITE / AWAY, PRIVMSG and NOTICE (with CTCP
//  and ignore), names, topics, whois and every other numeric (shown in the
//  status window or the window the command was typed in), ERROR.
// ============================================================================
#include <algorithm>
#include <cstdlib>
#include <ctime>

#include "irc/Client.h"
#include "irc/Mirc.h"
#include "util/Strings.h"

namespace ircx {

namespace {

std::string restFrom(const Message& m, std::size_t from) {
    std::string out;
    for (std::size_t i = from; i < m.params.size(); ++i) out += (i > from ? " " : "") + m.params[i];
    return out;
}

}  // namespace

void Client::tryNextNick(Server& s) {
    ++s.nickTries;
    if (s.nickTries == 1 && !s.cfg.altnick.empty()) s.nick = s.cfg.altnick;
    else s.nick = s.cfg.nick + std::string(static_cast<std::size_t>(std::min(s.nickTries, 6)), '_');
    if (s.nickTries > 8) s.nick = s.cfg.nick.substr(0, 6) + std::to_string(std::rand() % 10000);
    sendRaw(s, "NICK " + s.nick, true);
}

void Client::registered(Server& s) {
    s.state = ServerState::Connected;
    s.connectedAt = now();
    s.reconnectDelay = 10;
    s.wantConnected = true;
    if (!s.capDone) {
        s.capDone = true;  // a server without CAP: nothing to end
    }
    Buffer& st = status(s.cfg.name);
    echo(st, LineKind::Info, "connected to " + s.cfg.name + " as " + s.nick);
    ClientEvent e;
    e.type = ClientEvent::Connect;
    e.server = s.cfg.name;
    e.nick = s.nick;
    emit(e);
    const std::vector<std::string> perform = split(s.cfg.perform, ';');
    for (std::size_t i = 0; i < perform.size(); ++i) {
        const std::string cmd = trim(perform[i]);
        if (!cmd.empty()) execute(cmd[0] == '/' ? cmd : "/" + cmd, st);
    }
    for (std::size_t i = 0; i < s.cfg.autojoin.size(); ++i) sendRaw(s, "JOIN " + s.cfg.autojoin[i]);
    // channels we were in before a reconnect
    const std::vector<Buffer*> all = buffers();
    for (std::size_t i = 0; i < all.size(); ++i) {
        Buffer& b = *all[i];
        if (!iequals(b.server, s.cfg.name) || b.kind != BufferKind::Channel) continue;
        bool listed = false;
        for (std::size_t k = 0; k < s.cfg.autojoin.size(); ++k) listed = listed || iequals(words(s.cfg.autojoin[k])[0], b.name);
        if (!listed) sendRaw(s, "JOIN " + b.name);
    }
    if (s.away) sendRaw(s, "AWAY :" + s.awayMessage);
}

void Client::handleCap(Server& s, const Message& m) {
    const std::string sub = upperAscii(m.param(1));
    if (sub == "LS" || sub == "NEW") {
        const bool more = m.count() >= 4 && m.param(2) == "*";
        const std::vector<std::string> caps = words(m.params.back());
        for (std::size_t i = 0; i < caps.size(); ++i) {
            const std::size_t eq = caps[i].find('=');
            s.capsAvailable.insert(eq == std::string::npos ? caps[i] : caps[i].substr(0, eq));
        }
        if (more) return;
        const char* wanted[] = {"multi-prefix", "server-time", "away-notify", "cap-notify", "message-tags", 0};
        std::vector<std::string> req;
        for (int i = 0; wanted[i]; ++i)
            if (s.capsAvailable.count(wanted[i]) && !s.capsEnabled.count(wanted[i])) req.push_back(wanted[i]);
        if (!s.cfg.saslUser.empty() && s.capsAvailable.count("sasl") && !s.capsEnabled.count("sasl") && sub == "LS") req.push_back("sasl");
        if (!s.cfg.saslUser.empty() && !s.capsAvailable.count("sasl") && sub == "LS")
            echo(status(s.cfg.name), LineKind::Error, "the server does not offer SASL: logging in without it");
        if (!req.empty()) sendRaw(s, "CAP REQ :" + ircx::join(req, " "), true);
        else if (sub == "LS" && !s.capDone) {
            s.capDone = true;
            sendRaw(s, "CAP END", true);
        }
    } else if (sub == "ACK") {
        const std::vector<std::string> caps = words(m.params.back());
        bool sasl = false;
        for (std::size_t i = 0; i < caps.size(); ++i) {
            if (!caps[i].empty() && caps[i][0] == '-') {
                s.capsEnabled.erase(caps[i].substr(1));
                continue;
            }
            s.capsEnabled.insert(caps[i]);
            if (caps[i] == "sasl") sasl = true;
        }
        echo(status(s.cfg.name), LineKind::Info, "capabilities: " + m.params.back());
        if (sasl && s.state != ServerState::Connected) {
            s.saslActive = true;
            sendRaw(s, "AUTHENTICATE PLAIN", true);
        } else if (!s.capDone) {
            s.capDone = true;
            sendRaw(s, "CAP END", true);
        }
    } else if (sub == "NAK") {
        if (!s.capDone) {
            s.capDone = true;
            sendRaw(s, "CAP END", true);
        }
    } else if (sub == "DEL") {
        const std::vector<std::string> caps = words(m.params.back());
        for (std::size_t i = 0; i < caps.size(); ++i) s.capsEnabled.erase(caps[i]);
    }
}

Buffer& Client::targetBuffer(Server& s, const std::string& target, const std::string& from) {
    std::string t = target;
    while (!t.empty() && s.isupport.prefixChars.find(t[0]) != std::string::npos && t.size() > 1 && s.isupport.isChannel(t.substr(1))) t = t.substr(1);
    if (s.isupport.isChannel(t)) return open(s.cfg.name, t, BufferKind::Channel);
    return open(s.cfg.name, from, BufferKind::Query);
}

void Client::removeUserEverywhere(Server& s, const std::string& nick, std::vector<int>* touched) {
    const std::string key = s.fold(nick);
    for (std::size_t i = 0; i < buffers_.size(); ++i) {
        Buffer& b = *buffers_[i];
        if (!iequals(b.server, s.cfg.name)) continue;
        if (b.users.erase(key)) {
            ++b.version;
            if (touched) touched->push_back(b.id);
        } else if (b.kind == BufferKind::Query && s.fold(b.name) == key && touched) touched->push_back(b.id);
    }
}

void Client::handleMessage(Server& s, const Message& m) {
    const std::string& cmd = m.command;
    const double t = lineTime(m);
    const bool fromMe = !m.nick.empty() && s.fold(m.nick) == s.fold(s.nick);
    const bool showJoins = settings_.getBool("ircx.show_joins");
    auto line = [&](Buffer& b, LineKind kind, const std::string& text, const std::string& nick) {
        Line l;
        l.time = t;
        l.kind = kind;
        l.nick = nick;
        l.text = text;
        l.self = fromMe;
        addLine(b, l);
    };

    if (cmd == "PING") {
        sendRaw(s, "PONG :" + m.param(0), true);
        return;
    }
    if (cmd == "PONG") {
        const std::string p = m.params.empty() ? std::string() : m.params.back();
        if (startsWith(p, "ircx-lag-")) {
            const double sent = std::atof(p.c_str() + 9) / 1000.0;
            s.lag = now() - sent;
            s.pingSentAt = 0;
        }
        return;
    }
    if (cmd == "CAP") {
        handleCap(s, m);
        return;
    }
    if (cmd == "AUTHENTICATE") {
        if (m.param(0) == "+" && s.saslActive) {
            const std::string blob = base64Encode(s.cfg.saslUser + std::string(1, '\0') + s.cfg.saslUser + std::string(1, '\0') + s.cfg.saslPassword);
            std::size_t at = 0;
            while (at < blob.size()) {
                sendRaw(s, "AUTHENTICATE " + blob.substr(at, 400), true);
                at += 400;
            }
            if (blob.size() % 400 == 0) sendRaw(s, "AUTHENTICATE +", true);
        }
        return;
    }
    if (cmd == "ERROR") {
        echo(status(s.cfg.name), LineKind::Error, "server error: " + m.param(0));
        connectionLost(s, m.param(0));
        return;
    }
    if (m.isNumeric()) {
        handleNumeric(s, m);
        return;
    }
    if (cmd == "JOIN") {
        const std::string chan = m.param(0);
        Buffer& b = open(s.cfg.name, chan, BufferKind::Channel);
        User u;
        u.nick = m.nick;
        u.user = m.user;
        u.host = m.host;
        if (fromMe) {
            b.joined = true;
            b.users.clear();
            b.topic.clear();
            setCurrent(b.id);
            sendRaw(s, "MODE " + chan);
        }
        b.users[s.fold(m.nick)] = u;
        ++b.version;
        if (showJoins || fromMe) line(b, LineKind::Join, m.nick + " (" + m.user + "@" + m.host + ") has joined " + chan, m.nick);
        ClientEvent e;
        e.type = ClientEvent::Join;
        e.server = s.cfg.name;
        e.target = chan;
        e.nick = m.nick;
        e.userhost = m.user + "@" + m.host;
        e.self = fromMe;
        e.bufferId = b.id;
        emit(e);
        return;
    }
    if (cmd == "PART") {
        const std::string chan = m.param(0);
        Buffer& b = open(s.cfg.name, chan, BufferKind::Channel);
        b.users.erase(s.fold(m.nick));
        if (fromMe) {
            b.joined = false;
            b.users.clear();
        }
        ++b.version;
        if (showJoins || fromMe) line(b, LineKind::Part, m.nick + " has left " + chan + (m.param(1).empty() ? std::string() : " (" + m.param(1) + ")"), m.nick);
        ClientEvent e;
        e.type = ClientEvent::Part;
        e.server = s.cfg.name;
        e.target = chan;
        e.nick = m.nick;
        e.userhost = m.user + "@" + m.host;
        e.text = m.param(1);
        e.self = fromMe;
        e.bufferId = b.id;
        emit(e);
        return;
    }
    if (cmd == "QUIT") {
        std::vector<int> touched;
        removeUserEverywhere(s, m.nick, &touched);
        for (std::size_t i = 0; i < touched.size(); ++i) {
            Buffer* b = buffer(touched[i]);
            if (b && (showJoins || b->kind == BufferKind::Query)) line(*b, LineKind::Quit, m.nick + " has quit (" + m.param(0) + ")", m.nick);
        }
        ClientEvent e;
        e.type = ClientEvent::Quit;
        e.server = s.cfg.name;
        e.nick = m.nick;
        e.userhost = m.user + "@" + m.host;
        e.text = m.param(0);
        emit(e);
        return;
    }
    if (cmd == "KICK") {
        const std::string chan = m.param(0), victim = m.param(1), reason = m.param(2);
        Buffer& b = open(s.cfg.name, chan, BufferKind::Channel);
        b.users.erase(s.fold(victim));
        const bool me = s.fold(victim) == s.fold(s.nick);
        if (me) {
            b.joined = false;
            b.users.clear();
        }
        ++b.version;
        line(b, LineKind::Kick, m.nick + " has kicked " + victim + " from " + chan + (reason.empty() ? std::string() : " (" + reason + ")"), m.nick);
        ClientEvent e;
        e.type = ClientEvent::Kick;
        e.server = s.cfg.name;
        e.target = chan;
        e.nick = m.nick;
        e.extra = victim;
        e.text = reason;
        e.self = me;
        e.bufferId = b.id;
        emit(e);
        return;
    }
    if (cmd == "NICK") {
        const std::string newNick = m.param(0);
        const std::string oldKey = s.fold(m.nick);
        if (fromMe) {
            s.nick = newNick;
            echo(status(s.cfg.name), LineKind::Nick, "you are now known as " + newNick);
        }
        for (std::size_t i = 0; i < buffers_.size(); ++i) {
            Buffer& b = *buffers_[i];
            if (!iequals(b.server, s.cfg.name)) continue;
            std::map<std::string, User>::iterator it = b.users.find(oldKey);
            bool show = false;
            if (it != b.users.end()) {
                User u = it->second;
                u.nick = newNick;
                b.users.erase(it);
                b.users[s.fold(newNick)] = u;
                ++b.version;
                show = true;
            }
            if (b.kind == BufferKind::Query && s.fold(b.name) == oldKey && !find(s.cfg.name, newNick)) {
                b.name = newNick;
                ++b.version;
                show = true;
            }
            if (show) line(b, LineKind::Nick, m.nick + " is now known as " + newNick, m.nick);
        }
        ClientEvent e;
        e.type = ClientEvent::Nick;
        e.server = s.cfg.name;
        e.nick = m.nick;
        e.extra = newNick;
        e.self = fromMe;
        emit(e);
        return;
    }
    if (cmd == "TOPIC") {
        Buffer& b = open(s.cfg.name, m.param(0), BufferKind::Channel);
        b.topic = m.param(1);
        b.topicBy = m.nick;
        b.topicTime = t;
        ++b.version;
        line(b, LineKind::Topic, m.nick + " changed the topic to: " + m.param(1), m.nick);
        ClientEvent e;
        e.type = ClientEvent::Topic;
        e.server = s.cfg.name;
        e.target = m.param(0);
        e.nick = m.nick;
        e.text = m.param(1);
        e.bufferId = b.id;
        emit(e);
        return;
    }
    if (cmd == "MODE") {
        handleMode(s, m);
        return;
    }
    if (cmd == "INVITE") {
        echo(replyBuffer(s), LineKind::Info, m.nick + " invites you to " + m.param(1) + " (/join " + m.param(1) + ")");
        ClientEvent e;
        e.type = ClientEvent::Invite;
        e.server = s.cfg.name;
        e.target = m.param(1);
        e.nick = m.nick;
        emit(e);
        return;
    }
    if (cmd == "AWAY") {  // away-notify
        const std::string key = s.fold(m.nick);
        for (std::size_t i = 0; i < buffers_.size(); ++i) {
            Buffer& b = *buffers_[i];
            if (!iequals(b.server, s.cfg.name)) continue;
            std::map<std::string, User>::iterator it = b.users.find(key);
            if (it != b.users.end()) {
                it->second.away = !m.params.empty();
                ++b.version;
            }
        }
        return;
    }
    if (cmd == "PRIVMSG" || cmd == "NOTICE") {
        handlePrivmsg(s, m, cmd == "NOTICE");
        return;
    }
    if (cmd == "CHGHOST" || cmd == "ACCOUNT" || cmd == "BATCH" || cmd == "TAGMSG") return;
    echo(status(s.cfg.name), LineKind::Info, m.str());
}

void Client::handleMode(Server& s, const Message& m) {
    const std::string target = m.param(0);
    const std::string text = restFrom(m, 1);
    if (!s.isupport.isChannel(target)) {
        echo(status(s.cfg.name), LineKind::Mode, (m.nick.empty() ? m.source : m.nick) + " sets mode " + text + " on " + target);
        return;
    }
    Buffer& b = open(s.cfg.name, target, BufferKind::Channel);
    const std::string modes = m.param(1);
    std::size_t argi = 2;
    bool adding = true;
    for (std::size_t i = 0; i < modes.size(); ++i) {
        const char c = modes[i];
        if (c == '+' || c == '-') {
            adding = c == '+';
            continue;
        }
        std::string arg;
        if (s.isupport.modeTakesParam(c, adding)) arg = m.param(argi++);
        const char prefix = s.isupport.prefixFor(c);
        if (prefix && !arg.empty()) {
            std::map<std::string, User>::iterator it = b.users.find(s.fold(arg));
            if (it != b.users.end()) {
                std::string& p = it->second.prefixes;
                if (adding && p.find(prefix) == std::string::npos) {
                    p += prefix;
                    std::sort(p.begin(), p.end(), [&s](char x, char y) { return s.isupport.rank(x) < s.isupport.rank(y); });
                } else if (!adding) {
                    const std::size_t at = p.find(prefix);
                    if (at != std::string::npos) p.erase(at, 1);
                }
            }
        }
    }
    ++b.version;
    Line l;
    l.time = lineTime(m);
    l.kind = LineKind::Mode;
    l.nick = m.nick.empty() ? m.source : m.nick;
    l.text = l.nick + " sets mode " + text;
    addLine(b, l);
    ClientEvent e;
    e.type = ClientEvent::Mode;
    e.server = s.cfg.name;
    e.target = target;
    e.nick = l.nick;
    e.text = text;
    e.bufferId = b.id;
    emit(e);
}

void Client::handlePrivmsg(Server& s, const Message& m, bool isNotice) {
    const std::string target = m.param(0);
    const std::string text = m.param(1);
    const double t = lineTime(m);
    // server notices (no nick, or before registration)
    if (m.nick.empty() || m.nick.find('.') != std::string::npos || s.state != ServerState::Connected) {
        if (m.user.empty()) {
            Line l;
            l.time = t;
            l.kind = LineKind::Notice;
            l.nick = m.nick.empty() ? s.cfg.name : m.nick;
            l.text = text;
            addLine(status(s.cfg.name), l);
            return;
        }
    }
    if (ignored(m.source)) return;
    std::string ccmd, cargs;
    if (parseCtcp(text, ccmd, cargs) && ccmd != "ACTION") {
        handleCtcp(s, m, target, ccmd, cargs, isNotice);
        return;
    }
    const bool action = ccmd == "ACTION";
    const std::string body = action ? cargs : text;
    const bool toChannel = s.isupport.isChannel(target) || (target.size() > 1 && s.isupport.prefixChars.find(target[0]) != std::string::npos && s.isupport.isChannel(target.substr(1)));
    Buffer* bp;
    if (isNotice && !toChannel) {
        Buffer* q = find(s.cfg.name, m.nick);
        bp = q ? q : &replyBuffer(s);
    } else bp = &targetBuffer(s, target, m.nick);
    Buffer& b = *bp;
    Line l;
    l.time = t;
    l.kind = isNotice ? LineKind::Notice : action ? LineKind::Action : LineKind::Message;
    l.nick = m.nick;
    l.text = body;
    l.self = s.fold(m.nick) == s.fold(s.nick);
    const User* u = b.user(m.nick, s.casemap());
    if (u && u->prefix()) l.prefix = std::string(1, u->prefix());
    l.highlight = !l.self && isHighlight(s, body);
    addLine(b, l);
    ClientEvent e;
    e.type = isNotice ? ClientEvent::Notice : action ? ClientEvent::Action : toChannel ? ClientEvent::Text : ClientEvent::Query;
    e.server = s.cfg.name;
    e.target = toChannel ? b.name : m.nick;
    e.nick = m.nick;
    e.userhost = m.user + "@" + m.host;
    e.text = body;
    e.self = l.self;
    e.bufferId = b.id;
    emit(e);
}

void Client::handleCtcp(Server& s, const Message& m, const std::string& target, const std::string& cmd, const std::string& args, bool reply) {
    if (reply) {
        std::string shown = args;
        if (cmd == "PING") {
            const double sent = std::atof(args.c_str());
            if (sent > 0) shown = toString(std::floor((wallClock() - sent) * 1000)) + " ms";
        }
        echo(replyBuffer(s), LineKind::Ctcp, "CTCP " + cmd + " reply from " + m.nick + ": " + shown, m.nick);
        ClientEvent e;
        e.type = ClientEvent::CtcpReply;
        e.server = s.cfg.name;
        e.nick = m.nick;
        e.extra = cmd;
        e.text = args;
        emit(e);
        return;
    }
    if (cmd == "DCC") {
        dccOffer(s, m, args);
        return;
    }
    std::string answer;
    if (cmd == "VERSION") answer = settings_.get("ircx.ctcp_version");
    else if (cmd == "PING") answer = args;
    else if (cmd == "TIME") answer = formatTime(wallClock(), "%a %b %d %H:%M:%S %Y");
    else if (cmd == "CLIENTINFO") answer = "ACTION CLIENTINFO DCC PING TIME VERSION";
    else if (cmd == "SOURCE") answer = "https://github.com/solariun/IRCx";
    const bool known = cmd == "VERSION" || cmd == "PING" || cmd == "TIME" || cmd == "CLIENTINFO" || cmd == "SOURCE";
    if (known) sendRaw(s, "NOTICE " + m.nick + " :" + makeCtcp(cmd, answer));
    echo(replyBuffer(s), LineKind::Ctcp, "CTCP " + cmd + (args.empty() ? std::string() : " " + args) + " from " + m.nick + (s.isupport.isChannel(target) ? " to " + target : std::string()) + (known ? std::string() : " (not answered)"), m.nick);
    ClientEvent e;
    e.type = ClientEvent::Ctcp;
    e.server = s.cfg.name;
    e.target = target;
    e.nick = m.nick;
    e.userhost = m.user + "@" + m.host;
    e.extra = cmd;
    e.text = args;
    emit(e);
}

void Client::handleNumeric(Server& s, const Message& m) {
    const int n = std::atoi(m.command.c_str());
    const std::string text = restFrom(m, 1);
    Buffer& st = status(s.cfg.name);
    switch (n) {
    case 1:
        s.nick = m.param(0);
        echo(st, LineKind::Info, m.param(1));
        registered(s);
        break;
    case 5: {
        std::vector<std::string> tokens(m.params.begin() + 1, m.params.end() - (m.params.size() > 2 ? 1 : 0));
        s.isupport.parse(tokens);
        break;
    }
    case 2: case 3: case 4: case 251: case 252: case 253: case 254: case 255: case 265: case 266: case 250: case 375: case 372: case 376: case 422:
        echo(st, LineKind::Info, n == 4 ? text : m.params.back());
        break;
    case 432: case 433: case 436: case 437:
        if (s.state != ServerState::Connected) {
            echo(st, LineKind::Error, m.param(1) + ": " + m.params.back() + " - trying another nick");
            tryNextNick(s);
        } else echo(replyBuffer(s), LineKind::Error, m.param(1) + ": " + m.params.back());
        break;
    case 900: echo(st, LineKind::Info, m.params.back()); break;
    case 903:
        echo(st, LineKind::Info, "SASL: " + m.params.back());
        s.saslActive = false;
        if (!s.capDone) {
            s.capDone = true;
            sendRaw(s, "CAP END", true);
        }
        break;
    case 902: case 904: case 905: case 906: case 907: case 908:
        if (n == 908) break;
        echo(st, LineKind::Error, "SASL failed: " + m.params.back());
        s.saslActive = false;
        if (!s.capDone) {
            s.capDone = true;
            sendRaw(s, "CAP END", true);
        }
        break;
    case 331: {
        Buffer& b = open(s.cfg.name, m.param(1), BufferKind::Channel);
        b.topic.clear();
        ++b.version;
        break;
    }
    case 332: {
        Buffer& b = open(s.cfg.name, m.param(1), BufferKind::Channel);
        b.topic = m.param(2);
        ++b.version;
        echo(b, LineKind::Topic, "topic: " + m.param(2));
        break;
    }
    case 333: {
        Buffer& b = open(s.cfg.name, m.param(1), BufferKind::Channel);
        std::string by, u, h;
        splitSource(m.param(2), by, u, h);
        b.topicBy = by;
        b.topicTime = std::atof(m.param(3).c_str());
        ++b.version;
        echo(b, LineKind::Topic, "set by " + by + (b.topicTime > 0 ? " on " + formatTime(b.topicTime, "%Y-%m-%d %H:%M") : std::string()));
        break;
    }
    case 353: {  // = #chan :@nick +nick nick
        const std::string chan = m.param(2);
        Buffer* b = find(s.cfg.name, chan);
        if (!b) {
            echo(replyBuffer(s), LineKind::Info, "names " + chan + ": " + m.params.back());
            break;
        }
        const std::vector<std::string> names = words(m.params.back());
        for (std::size_t i = 0; i < names.size(); ++i) {
            std::string nm = names[i];
            std::string prefixes;
            while (!nm.empty() && s.isupport.prefixChars.find(nm[0]) != std::string::npos) {
                prefixes += nm[0];
                nm.erase(0, 1);
            }
            User u;
            std::string nn, uu, hh;
            splitSource(nm, nn, uu, hh);  // userhost-in-names
            u.nick = nn;
            u.user = uu;
            u.host = hh;
            u.prefixes = prefixes;
            std::map<std::string, User>::iterator it = b->users.find(s.fold(nn));
            if (it != b->users.end()) u.away = it->second.away;
            b->users[s.fold(nn)] = u;
        }
        ++b->version;
        break;
    }
    case 366: {
        Buffer* b = find(s.cfg.name, m.param(1));
        if (b) {
            int ops = 0, voices = 0;
            for (std::map<std::string, User>::const_iterator it = b->users.begin(); it != b->users.end(); ++it) {
                if (it->second.prefix() && s.isupport.rank(it->second.prefix()) < s.isupport.rank('+')) ++ops;
                else if (it->second.prefix() == '+') ++voices;
            }
            echo(*b, LineKind::Info, std::to_string(b->users.size()) + " users (" + std::to_string(ops) + " ops, " + std::to_string(voices) + " voiced)");
        }
        break;
    }
    case 324: {
        Buffer& b = open(s.cfg.name, m.param(1), BufferKind::Channel);
        b.modes = restFrom(m, 2);
        ++b.version;
        break;
    }
    case 329: break;  // channel creation time
    case 301: {
        Buffer* q = find(s.cfg.name, m.param(1));
        echo(q ? *q : replyBuffer(s), LineKind::Info, m.param(1) + " is away: " + m.param(2));
        break;
    }
    case 305: s.away = false; echo(replyBuffer(s), LineKind::Info, m.params.back()); break;
    case 306: s.away = true; echo(replyBuffer(s), LineKind::Info, m.params.back()); break;
    case 311: echo(replyBuffer(s), LineKind::Info, m.param(1) + " is " + m.param(2) + "@" + m.param(3) + " (" + m.params.back() + ")"); break;
    case 312: echo(replyBuffer(s), LineKind::Info, m.param(1) + " is on " + m.param(2) + " (" + m.params.back() + ")"); break;
    case 317: {
        const long idle = std::atol(m.param(2).c_str());
        const std::time_t since = static_cast<std::time_t>(std::atol(m.param(3).c_str()));
        echo(replyBuffer(s), LineKind::Info, m.param(1) + " idle " + std::to_string(idle / 60) + " min" + (since ? ", signed on " + formatTime(static_cast<double>(since), "%Y-%m-%d %H:%M") : std::string()));
        break;
    }
    case 319: echo(replyBuffer(s), LineKind::Info, m.param(1) + " is on " + m.params.back()); break;
    case 330: echo(replyBuffer(s), LineKind::Info, m.param(1) + " is logged in as " + m.param(2)); break;
    case 318: case 369: case 315: break;  // end of whois / whowas / who
    case 352: echo(replyBuffer(s), LineKind::Info, m.param(1) + " " + m.param(5) + " (" + m.param(2) + "@" + m.param(3) + ") " + m.param(6) + " " + m.params.back()); break;
    case 321: echo(replyBuffer(s), LineKind::Info, "channel list:"); break;
    case 322: echo(replyBuffer(s), LineKind::Info, m.param(1) + "  " + m.param(2) + " users  " + m.params.back()); break;
    case 323: echo(replyBuffer(s), LineKind::Info, "end of the channel list"); break;
    default:
        if (n >= 400 && n < 600) echo(replyBuffer(s), LineKind::Error, text);
        else if (n >= 200 && n < 400) echo(replyBuffer(s), LineKind::Info, text);
        else echo(st, LineKind::Info, text);
    }
    ClientEvent e;
    e.type = ClientEvent::Numeric;
    e.server = s.cfg.name;
    e.extra = m.command;
    e.text = text;
    emit(e);
}

}  // namespace ircx
