// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/irc/Dcc.cpp
//  Layer:  IRC client engine (no interface)
//
//  What this file does
//  -------------------
//  DCC CHAT, a direct TCP line connection between two clients:
//    - /dcc chat NICK: listen on a free port and offer it with
//      PRIVMSG NICK :\x01DCC CHAT chat <IPv4 as a number> <port>\x01;
//      the first connection to arrive opens the "=NICK" window (offers
//      expire after 120 s);
//    - an offer received is shown with "/dcc accept NICK" (or accepted at
//      once with dcc.auto_accept); accepting connects to the address given.
//  Lines are plain text; "\x01ACTION ...\x01" is an action.  The address
//  offered is dcc.ip or the local address of the server connection
//  (IPv4 only: DCC numbers cannot carry IPv6).  DCC SEND is refused with a
//  message (not supported).
// ============================================================================
#include <cstdlib>

#include <poll.h>

#include "irc/Client.h"
#include "util/Strings.h"

namespace ircx {

std::vector<const Dcc*> Client::dccs() const {
    std::vector<const Dcc*> out;
    for (std::size_t i = 0; i < dccs_.size(); ++i) out.push_back(dccs_[i].get());
    return out;
}

Dcc* Client::dccFor(const std::string& nick) {
    for (std::size_t i = dccs_.size(); i-- > 0;)
        if (iequals(dccs_[i]->nick, nick) && dccs_[i]->state != Dcc::Closed) return dccs_[i].get();
    return 0;
}

Buffer& Client::dccBuffer(Dcc& d) {
    Buffer* b = d.bufferId ? buffer(d.bufferId) : 0;
    if (!b) {
        b = &open(d.server, "=" + d.nick, BufferKind::Dcc);
        d.bufferId = b->id;
    }
    return *b;
}

bool Client::dccChat(const std::string& srv, const std::string& nick, std::string& error) {
    Server* s = server(srv);
    if (!s || !s->connected()) {
        error = "not connected";
        return false;
    }
    std::string ip = settings_.get("dcc.ip");
    if (ip.empty()) ip = net::localAddress(s->conn.fd());
    const std::uint32_t num = net::ipv4ToNumber(ip);
    if (!num) {
        error = "DCC needs an IPv4 address: set dcc.ip (the server connection uses " + ip + ")";
        return false;
    }
    std::unique_ptr<Dcc> d(new Dcc);
    d->id = nextDcc_++;
    d->server = s->cfg.name;
    d->nick = nick;
    d->ip = ip;
    d->listenFd = net::listenTcp(std::string(), 0, error, &d->port);
    if (d->listenFd < 0) return false;
    d->state = Dcc::Offering;
    d->created = now();
    sendRaw(*s, "PRIVMSG " + nick + " :" + makeCtcp("DCC", "CHAT chat " + std::to_string(num) + " " + std::to_string(d->port)));
    Dcc& ref = *d;
    dccs_.push_back(std::move(d));
    Buffer& b = dccBuffer(ref);
    echo(b, LineKind::Info, "DCC CHAT offered to " + nick + " on " + ip + ":" + std::to_string(ref.port) + ", waiting ...");
    setCurrent(b.id);
    return true;
}

void Client::dccOffer(Server& s, const Message& m, const std::string& args) {
    const std::vector<std::string> a = words(args);
    if (a.empty()) return;
    const std::string kind = upperAscii(a[0]);
    if (kind == "SEND" || kind == "RESUME" || kind == "ACCEPT") {
        echo(replyBuffer(s), LineKind::Info, m.nick + " offers a file by DCC SEND (" + (a.size() > 1 ? a[1] : std::string("?")) + "): not supported by IRCx");
        return;
    }
    if (kind != "CHAT" || a.size() < 4) {
        echo(replyBuffer(s), LineKind::Info, "DCC " + args + " from " + m.nick + " (not understood)");
        return;
    }
    std::unique_ptr<Dcc> d(new Dcc);
    d->id = nextDcc_++;
    d->server = s.cfg.name;
    d->nick = m.nick;
    const std::string addr = a[2];
    d->ip = addr.find('.') != std::string::npos || addr.find(':') != std::string::npos ? addr : net::numberToIpv4(static_cast<std::uint32_t>(std::strtoul(addr.c_str(), 0, 10)));
    d->port = std::atoi(a[3].c_str());
    d->state = Dcc::Offered;
    d->created = now();
    if (d->port <= 0 || d->port > 65535) {
        echo(replyBuffer(s), LineKind::Error, "DCC CHAT from " + m.nick + " with a bad port");
        return;
    }
    const std::string nick = d->nick;
    echo(replyBuffer(s), LineKind::Info, m.nick + " (" + m.user + "@" + m.host + ") offers a DCC CHAT from " + d->ip + ":" + std::to_string(d->port) + ": /dcc accept " + m.nick);
    dccs_.push_back(std::move(d));
    ClientEvent e;
    e.type = ClientEvent::DccChat;
    e.server = s.cfg.name;
    e.nick = m.nick;
    e.userhost = m.user + "@" + m.host;
    emit(e);
    if (settings_.getBool("dcc.auto_accept")) {
        std::string err;
        dccAccept(nick, err);
    }
}

bool Client::dccAccept(const std::string& nick, std::string& error) {
    Dcc* d = 0;
    for (std::size_t i = dccs_.size(); i-- > 0;)
        if (iequals(dccs_[i]->nick, nick) && dccs_[i]->state == Dcc::Offered) {
            d = dccs_[i].get();
            break;
        }
    if (!d) {
        error = "no DCC CHAT offer from " + nick;
        return false;
    }
    const int fd = net::connectTcp(d->ip, d->port, error);
    if (fd < 0) {
        d->state = Dcc::Closed;
        return false;
    }
    d->conn.attach(fd, true);
    d->state = Dcc::Connecting;
    Buffer& b = dccBuffer(*d);
    echo(b, LineKind::Info, "connecting to " + d->ip + ":" + std::to_string(d->port) + " ...");
    setCurrent(b.id);
    return true;
}

bool Client::dccClose(const std::string& nick) {
    Dcc* d = dccFor(nick);
    if (!d) return false;
    d->conn.close();
    net::closeFd(d->listenFd);
    d->state = Dcc::Closed;
    Buffer* b = d->bufferId ? buffer(d->bufferId) : 0;
    if (b) echo(*b, LineKind::Info, "DCC CHAT closed");
    return true;
}

void Client::dccProcess(double t) {
    for (std::size_t i = 0; i < dccs_.size(); ++i) {
        Dcc& d = *dccs_[i];
        if (d.state == Dcc::Offering) {
            std::string peer;
            const int fd = net::acceptTcp(d.listenFd, &peer);
            if (fd >= 0) {
                net::closeFd(d.listenFd);
                d.conn.attach(fd, false);
                d.state = Dcc::Open;
                echo(dccBuffer(d), LineKind::Info, "DCC CHAT with " + d.nick + " open (" + peer + ")");
            } else if (t - d.created > 120) {
                net::closeFd(d.listenFd);
                d.state = Dcc::Closed;
                echo(dccBuffer(d), LineKind::Error, "DCC CHAT offer to " + d.nick + " expired");
            }
            continue;
        }
        if (d.state == Dcc::Offered && t - d.created > 600) {
            d.state = Dcc::Closed;
            continue;
        }
        if (d.state != Dcc::Connecting && d.state != Dcc::Open) continue;
        std::vector<std::string> lines;
        std::string err;
        const bool wasConnecting = d.conn.connecting();
        const bool alive = d.conn.process(lines, err);
        if (alive && wasConnecting && !d.conn.connecting()) {
            d.state = Dcc::Open;
            echo(dccBuffer(d), LineKind::Info, "DCC CHAT with " + d.nick + " open");
        }
        for (std::size_t k = 0; k < lines.size(); ++k) {
            Line l;
            l.time = wallClock();
            l.nick = d.nick;
            std::string cmd, args;
            if (parseCtcp(lines[k], cmd, args) && cmd == "ACTION") {
                l.kind = LineKind::Action;
                l.text = args;
            } else {
                l.kind = LineKind::Message;
                l.text = cleanUtf8(lines[k]);
            }
            Buffer& b = dccBuffer(d);
            addLine(b, l);
            ClientEvent e;
            e.type = l.kind == LineKind::Action ? ClientEvent::Action : ClientEvent::Query;
            e.server = d.server;
            e.target = "=" + d.nick;
            e.nick = d.nick;
            e.text = l.text;
            e.bufferId = b.id;
            emit(e);
        }
        if (!alive) {
            d.state = Dcc::Closed;
            echo(dccBuffer(d), LineKind::Info, "DCC CHAT with " + d.nick + " closed" + (err.empty() ? std::string() : ": " + err));
        }
    }
}

}  // namespace ircx
