// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   tests/FakeIrcd.h
//  Layer:  Tests
//
//  What this file does
//  -------------------
//  A small IRC server on 127.0.0.1 in its own thread, for the tests:
//  registration (NICK, USER, PASS, CAP LS / REQ / END with multi-prefix,
//  server-time, away-notify and sasl; AUTHENTICATE PLAIN checked against
//  saslUser / saslPass), 001 and 005, PING / PONG, JOIN (with NAMES and the
//  first user as operator), PART, QUIT, NICK, TOPIC, MODE (+o/+v/-o/-v and
//  others relayed), PRIVMSG / NOTICE to channels and nicks, AWAY, WHOIS.
//  Every line a client sends is kept (received()) for the tests to inspect;
//  sendAll() pushes a raw line to every client.
// ============================================================================
#ifndef IRCX_TESTS_FAKEIRCD_H
#define IRCX_TESTS_FAKEIRCD_H

#include <atomic>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <poll.h>

#include "irc/Message.h"
#include "net/Socket.h"
#include "util/Strings.h"

class FakeIrcd {
public:
    FakeIrcd() : port(0), running_(false), listen_(-1) {}
    ~FakeIrcd() { stop(); }
    int port;
    std::string saslUser, saslPass;
    bool start() {
        std::string e;
        listen_ = ircx::net::listenTcp("127.0.0.1", 0, e, &port);
        if (listen_ < 0) return false;
        running_ = true;
        thread_ = std::thread([this]() { run(); });
        return true;
    }
    void stop() {
        if (!running_) return;
        running_ = false;
        thread_.join();
        ircx::net::closeFd(listen_);
        for (std::size_t i = 0; i < conns_.size(); ++i) delete conns_[i];
        conns_.clear();
    }
    std::vector<std::string> received() {
        std::lock_guard<std::mutex> l(mu_);
        return log_;
    }
    bool receivedLine(const std::string& prefix) {
        std::lock_guard<std::mutex> l(mu_);
        for (std::size_t i = 0; i < log_.size(); ++i)
            if (ircx::startsWith(log_[i], prefix)) return true;
        return false;
    }
    void sendAll(const std::string& line) {
        std::lock_guard<std::mutex> l(mu_);
        pending_.push_back(line);
    }
    int clients() {
        std::lock_guard<std::mutex> l(mu_);
        return static_cast<int>(conns_.size());
    }
    // Drops every connection (the clients see the server go away).
    void dropAll() {
        std::lock_guard<std::mutex> l(mu_);
        dropAll_ = true;
    }

private:
    struct Conn {
        ircx::net::LineConn c;
        std::string nick, user;
        bool registered, capPending;
        std::set<std::string> caps;
        bool saslOk;
        Conn() : registered(false), capPending(false), saslOk(false) {}
    };
    std::string host(const Conn* c) const { return c->nick + "!" + (c->user.empty() ? std::string("u") : c->user) + "@127.0.0.1"; }
    void send(Conn* c, const std::string& line) {
        std::string l = line;
        if (c->caps.count("server-time")) l = "@time=2026-12-02T10:00:00.000Z " + l;
        c->c.sendLine(l);
    }
    Conn* byNick(const std::string& n) {
        for (std::size_t i = 0; i < conns_.size(); ++i)
            if (ircx::casefold(conns_[i]->nick) == ircx::casefold(n)) return conns_[i];
        return 0;
    }
    void toChannel(const std::string& chan, const std::string& line, Conn* except) {
        std::map<std::string, std::map<Conn*, std::string> >::iterator it = chans_.find(ircx::casefold(chan));
        if (it == chans_.end()) return;
        for (std::map<Conn*, std::string>::iterator m = it->second.begin(); m != it->second.end(); ++m)
            if (m->first != except) send(m->first, line);
    }
    void welcome(Conn* c) {
        if (c->registered || c->nick.empty() || c->user.empty() || c->capPending) return;
        c->registered = true;
        send(c, ":fake.irc 001 " + c->nick + " :Welcome to FakeNet " + c->nick);
        send(c, ":fake.irc 005 " + c->nick + " PREFIX=(ov)@+ CHANTYPES=# CASEMAPPING=rfc1459 NETWORK=FakeNet :are supported");
        send(c, ":fake.irc 376 " + c->nick + " :End of MOTD");
    }
    void handle(Conn* c, const std::string& raw) {
        ircx::Message m;
        if (!ircx::Message::parse(raw, m)) return;
        {
            std::lock_guard<std::mutex> l(mu_);
            log_.push_back(raw);
        }
        const std::string& cmd = m.command;
        const std::string me = c->nick.empty() ? std::string("*") : c->nick;
        if (cmd == "CAP") {
            const std::string sub = m.param(0);
            if (sub == "LS") {
                c->capPending = true;
                send(c, ":fake.irc CAP * LS :multi-prefix server-time away-notify sasl=PLAIN");
            } else if (sub == "REQ") {
                const std::vector<std::string> w = ircx::words(m.param(1));
                for (std::size_t i = 0; i < w.size(); ++i) c->caps.insert(w[i]);
                send(c, ":fake.irc CAP " + me + " ACK :" + m.param(1));
            } else if (sub == "END") {
                c->capPending = false;
                welcome(c);
            }
        } else if (cmd == "AUTHENTICATE") {
            if (m.param(0) == "PLAIN") send(c, "AUTHENTICATE +");
            else {
                const std::string want = ircx::base64Encode(saslUser + std::string(1, '\0') + saslUser + std::string(1, '\0') + saslPass);
                if (m.param(0) == want) {
                    c->saslOk = true;
                    send(c, ":fake.irc 900 " + me + " " + me + "!u@h " + saslUser + " :You are now logged in as " + saslUser);
                    send(c, ":fake.irc 903 " + me + " :SASL authentication successful");
                } else send(c, ":fake.irc 904 " + me + " :SASL authentication failed");
            }
        } else if (cmd == "NICK") {
            const std::string n = m.param(0);
            if (byNick(n) && byNick(n) != c) {
                send(c, ":fake.irc 433 " + me + " " + n + " :Nickname is already in use");
                return;
            }
            if (c->registered) {
                const std::string line = ":" + host(c) + " NICK " + n;
                send(c, line);
                for (std::map<std::string, std::map<Conn*, std::string> >::iterator it = chans_.begin(); it != chans_.end(); ++it)
                    if (it->second.count(c)) toChannel(it->first, line, c);
            }
            c->nick = n;
            welcome(c);
        } else if (cmd == "USER") {
            c->user = m.param(0);
            welcome(c);
        } else if (cmd == "PING") {
            send(c, ":fake.irc PONG fake.irc :" + m.param(0));
        } else if (cmd == "JOIN") {
            const std::vector<std::string> list = ircx::split(m.param(0), ',');
            for (std::size_t k = 0; k < list.size(); ++k) {
                const std::string chan = list[k];
                std::map<Conn*, std::string>& members = chans_[ircx::casefold(chan)];
                members[c] = members.empty() ? "@" : "";
                const std::string line = ":" + host(c) + " JOIN " + chan;
                toChannel(chan, line, 0);
                if (topics_.count(ircx::casefold(chan))) send(c, ":fake.irc 332 " + me + " " + chan + " :" + topics_[ircx::casefold(chan)]);
                std::string names;
                for (std::map<Conn*, std::string>::iterator it = members.begin(); it != members.end(); ++it) names += (names.empty() ? "" : " ") + it->second + it->first->nick;
                send(c, ":fake.irc 353 " + me + " = " + chan + " :" + names);
                send(c, ":fake.irc 366 " + me + " " + chan + " :End of /NAMES list.");
            }
        } else if (cmd == "PART") {
            const std::string chan = m.param(0);
            toChannel(chan, ":" + host(c) + " PART " + chan + (m.count() > 1 ? " :" + m.param(1) : std::string()), 0);
            chans_[ircx::casefold(chan)].erase(c);
        } else if (cmd == "TOPIC" && m.count() > 1) {
            topics_[ircx::casefold(m.param(0))] = m.param(1);
            toChannel(m.param(0), ":" + host(c) + " TOPIC " + m.param(0) + " :" + m.param(1), 0);
        } else if (cmd == "MODE" && m.count() > 1 && m.param(0)[0] == '#') {
            toChannel(m.param(0), ":" + host(c) + " " + raw.substr(raw.find("MODE")), 0);
        } else if (cmd == "MODE" && m.count() == 1 && m.param(0)[0] == '#') {
            send(c, ":fake.irc 324 " + me + " " + m.param(0) + " +nt");
        } else if (cmd == "PRIVMSG" || cmd == "NOTICE") {
            const std::string t = m.param(0);
            const std::string line = ":" + host(c) + " " + cmd + " " + t + " :" + m.param(1);
            if (!t.empty() && t[0] == '#') toChannel(t, line, c);
            else if (Conn* o = byNick(t)) send(o, line);
            else send(c, ":fake.irc 401 " + me + " " + t + " :No such nick/channel");
        } else if (cmd == "AWAY") {
            send(c, m.count() ? ":fake.irc 306 " + me + " :You have been marked as being away" : ":fake.irc 305 " + me + " :You are no longer marked as being away");
        } else if (cmd == "WHOIS") {
            Conn* o = byNick(m.param(0));
            if (o) {
                send(c, ":fake.irc 311 " + me + " " + o->nick + " " + o->user + " 127.0.0.1 * :Fake User");
                send(c, ":fake.irc 318 " + me + " " + o->nick + " :End of /WHOIS list.");
            } else send(c, ":fake.irc 401 " + me + " " + m.param(0) + " :No such nick/channel");
        } else if (cmd == "QUIT") {
            const std::string line = ":" + host(c) + " QUIT :Quit: " + m.param(0);
            for (std::map<std::string, std::map<Conn*, std::string> >::iterator it = chans_.begin(); it != chans_.end(); ++it)
                if (it->second.erase(c)) toChannel(it->first, line, c);
            send(c, "ERROR :Closing Link");
            c->c.process(ignore_, err_);
            c->c.close();
        }
    }
    void run() {
        while (running_) {
            std::vector<pollfd> fds;
            pollfd p;
            p.fd = listen_;
            p.events = POLLIN;
            p.revents = 0;
            fds.push_back(p);
            for (std::size_t i = 0; i < conns_.size(); ++i) {
                p.fd = conns_[i]->c.fd();
                p.events = static_cast<short>(POLLIN | (conns_[i]->c.wantsWrite() ? POLLOUT : 0));
                fds.push_back(p);
            }
            ::poll(&fds[0], fds.size(), 10);
            for (;;) {
                const int fd = ircx::net::acceptTcp(listen_);
                if (fd < 0) break;
                Conn* c = new Conn;
                c->c.attach(fd, false);
                std::lock_guard<std::mutex> l(mu_);
                conns_.push_back(c);
            }
            std::vector<std::string> pend;
            bool drop = false;
            {
                std::lock_guard<std::mutex> l(mu_);
                pend.swap(pending_);
                drop = dropAll_;
                dropAll_ = false;
            }
            for (std::size_t i = 0; i < conns_.size(); ++i) {
                for (std::size_t k = 0; k < pend.size(); ++k) conns_[i]->c.sendLine(pend[k]);
                if (drop) conns_[i]->c.close();
                std::string e;
                for (int round = 0; round < 2 && conns_[i]->c.open(); ++round) {  // the second round sends the answers
                    std::vector<std::string> lines;
                    conns_[i]->c.process(lines, e);
                    for (std::size_t k = 0; k < lines.size(); ++k) handle(conns_[i], lines[k]);
                }
            }
            std::lock_guard<std::mutex> l(mu_);
            for (std::size_t i = conns_.size(); i-- > 0;)
                if (!conns_[i]->c.open()) {
                    for (std::map<std::string, std::map<Conn*, std::string> >::iterator it = chans_.begin(); it != chans_.end(); ++it) it->second.erase(conns_[i]);
                    delete conns_[i];
                    conns_.erase(conns_.begin() + static_cast<long>(i));
                }
        }
    }
    std::atomic<bool> running_;
    int listen_;
    std::thread thread_;
    std::mutex mu_;
    std::vector<Conn*> conns_;
    std::vector<std::string> log_, pending_;
    bool dropAll_ = false;
    std::map<std::string, std::map<Conn*, std::string> > chans_;
    std::map<std::string, std::string> topics_;
    std::vector<std::string> ignore_;
    std::string err_;
};

#endif
