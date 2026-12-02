// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   tests/test_client.cpp
//  Layer:  Tests
//
//  What this file does
//  -------------------
//  Two (then three) real Clients against FakeIrcd over TCP on 127.0.0.1:
//  registration with CAP and SASL PLAIN, autojoin, names and prefixes,
//  channel and private messages, highlights, actions, CTCP VERSION and its
//  reply, nick changes, topics, modes, part, a nick collision, flood
//  control, ignore, search, logs, DCC CHAT between the two clients, and a
//  dropped connection that reconnects and rejoins.
// ============================================================================
#include <cstdlib>

#include <unistd.h>

#include "Check.h"
#include "FakeIrcd.h"
#include "irc/Client.h"
#include "util/Strings.h"

using namespace ircx;

namespace {

void configure(Settings& st, const std::string& nick, int port, const std::string& logDir) {
    std::string e;
    st.set("ircx.nick", nick, e);
    st.set("ircx.log_dir", logDir, e);
    st.set("ircx.flood_delay", "0.05", e);
    st.set("server.fake.host", "127.0.0.1", e);
    st.set("server.fake.port", std::to_string(port), e);
    st.set("server.fake.autojoin", "#test", e);
}

int countLines(Buffer* b, const std::string& text) {
    if (!b) return 0;
    int n = 0;
    for (std::size_t i = 0; i < b->lines.size(); ++i)
        if (b->lines[i].text.find(text) != std::string::npos) ++n;
    return n;
}

}  // namespace

int main() {
    FakeIrcd ircd;
    ircd.saslUser = "alice";
    ircd.saslPass = "s3cret";
    CHECK(ircd.start(), "fake server listening");
    char dir[] = "/tmp/ircx-client-XXXXXX";
    CHECK(mkdtemp(dir) != 0, "temp dir");
    const std::string logDir = std::string(dir) + "/logs";

    Settings sa, sb;
    configure(sa, "alice", ircd.port, logDir);
    configure(sb, "bob", ircd.port, logDir + "-b");
    std::string e;
    sa.set("server.fake.sasl_user", "alice", e);
    sa.set("server.fake.sasl_password", "s3cret", e);
    sa.set("ircx.highlight", "pizza", e);
    Client a(sa), b(sb);
    a.loadServers();
    b.loadServers();
    std::vector<ClientEvent> eventsA, eventsB;
    a.listen([&eventsA](const ClientEvent& ev) { eventsA.push_back(ev); });
    b.listen([&eventsB](const ClientEvent& ev) { eventsB.push_back(ev); });
    net::Loop loop;
    loop.add(&a);
    loop.add(&b);
    auto step = [&loop]() { loop.runOnce(10); };

    // ---- registration with SASL, autojoin
    CHECK(a.connect("fake", e), "alice connects: " + e);
    Server* sva = a.server("fake");
    CHECK(testing::waitFor([&]() { return sva->connected() && a.find("fake", "#test") && a.find("fake", "#test")->joined; }, step), "alice registered and joined");
    CHECK(ircd.receivedLine("CAP LS 302") && ircd.receivedLine("CAP REQ :multi-prefix server-time away-notify sasl"), "CAP negotiated");
    CHECK(ircd.receivedLine("AUTHENTICATE " + base64Encode(std::string("alice\0alice\0s3cret", 18))), "SASL PLAIN blob sent");
    CHECK(sva->capsEnabled.count("sasl") && sva->capsEnabled.count("server-time") && sva->isupport.network == "FakeNet", "caps and ISUPPORT");
    Buffer* chanA = a.find("fake", "#test");
    CHECK(chanA && chanA->users.size() == 1 && chanA->user("alice", "rfc1459") && chanA->user("alice", "rfc1459")->prefixes == "@", "alice is op in #test");
    CHECK(a.current().id == chanA->id, "joining makes the channel current");
    bool connectEvent = false;
    for (std::size_t i = 0; i < eventsA.size(); ++i) connectEvent = connectEvent || eventsA[i].type == ClientEvent::Connect;
    CHECK(connectEvent, "CONNECT event");

    CHECK(b.connect("fake", e), "bob connects");
    CHECK(testing::waitFor([&]() { return chanA->users.size() == 2 && b.find("fake", "#test") && b.find("fake", "#test")->joined; }, step), "bob joined, alice sees him");
    Buffer* chanB = b.find("fake", "#test");
    CHECK(chanB->users.size() == 2, "bob sees two users");

    // ---- messages
    CHECK(b.execute("I want pizza, alice", *chanB), "bob talks");
    CHECK(testing::waitFor([&]() { return countLines(chanA, "I want pizza") == 1; }, step), "alice hears it");
    CHECK(chanA->lines.back().highlight && chanA->lines.back().nick == "bob" && !chanA->lines.back().self, "highlighted (nick and word)");
    CHECK(chanA->lines.back().time == parseIsoTime("2026-12-02T10:00:00.000Z"), "server-time used for the line");
    CHECK(countLines(chanB, "I want pizza") == 1 && chanB->lines.back().self, "bob's own line shown once");
    bool textEvent = false;
    for (std::size_t i = 0; i < eventsA.size(); ++i)
        textEvent = textEvent || (eventsA[i].type == ClientEvent::Text && eventsA[i].nick == "bob" && eventsA[i].target == "#test");
    CHECK(textEvent, "TEXT event");
    a.execute("/me waves", *chanA);
    CHECK(testing::waitFor([&]() { return countLines(chanB, "waves") == 1; }, step) && chanB->lines.back().kind == LineKind::Action, "action");
    b.execute("/msg alice psst", *chanB);
    CHECK(testing::waitFor([&]() { return a.find("fake", "bob") != 0; }, step), "query window opened");
    CHECK(countLines(a.find("fake", "bob"), "psst") == 1 && a.find("fake", "bob")->kind == BufferKind::Query, "private message in the query");
    CHECK(b.execute("a\x01" "b", *chanB) && b.execute("%Bbold%B text", *chanB), "codes typed");
    CHECK(testing::waitFor([&]() { return countLines(chanA, "\x02" "bold\x02 text") == 1; }, step), "%B became bold");

    // ---- CTCP
    b.execute("/version alice", *chanB);
    CHECK(testing::waitFor([&]() {
        for (std::size_t i = 0; i < eventsB.size(); ++i)
            if (eventsB[i].type == ClientEvent::CtcpReply && eventsB[i].extra == "VERSION") return true;
        return false;
    }, step), "CTCP VERSION answered");
    CHECK(ircd.receivedLine("NOTICE bob :\x01VERSION IRCx"), "version reply text");
    b.execute("/ping alice", *chanB);
    CHECK(testing::waitFor([&]() { return countLines(chanB, "CTCP PING reply from alice") == 1; }, step), "CTCP PING round trip");

    // ---- nick, topic, modes
    a.execute("/nick alice2", *chanA);
    CHECK(testing::waitFor([&]() { return chanB->user("alice2", "rfc1459") != 0; }, step), "bob sees the new nick");
    CHECK(sva->nick == "alice2" && chanA->user("alice2", "rfc1459") && chanA->user("alice2", "rfc1459")->prefixes == "@", "alice's own nick and prefix follow");
    a.execute("/topic Welcome to #test", *chanA);
    CHECK(testing::waitFor([&]() { return chanB->topic == "Welcome to #test"; }, step) && chanB->topicBy == "alice2", "topic");
    a.execute("/op bob", *chanA);
    CHECK(testing::waitFor([&]() { return chanA->user("bob", "rfc1459")->prefixes == "@" && chanB->user("bob", "rfc1459")->prefixes == "@"; }, step), "+o tracked");
    a.execute("/voice bob", *chanA);
    CHECK(testing::waitFor([&]() { return chanA->user("bob", "rfc1459")->prefixes == "@+"; }, step), "multi-prefix order kept");
    a.execute("/deop bob", *chanA);
    CHECK(testing::waitFor([&]() { return chanA->user("bob", "rfc1459")->prefixes == "+"; }, step), "-o tracked");
    const std::vector<User> sorted = chanA->sortedUsers(sva->isupport);
    CHECK(sorted.size() == 2 && sorted[0].nick == "alice2" && sorted[1].nick == "bob", "users sorted by rank");
    a.execute("/whois bob", *chanA);
    CHECK(testing::waitFor([&]() { return countLines(chanA, "bob is ircx@127.0.0.1 (Fake User)") == 1; }, step), "whois shown in the current window");
    a.execute("/away lunch", *chanA);
    CHECK(testing::waitFor([&]() { return sva->away; }, step), "away (306)");
    a.execute("/back", *chanA);
    CHECK(testing::waitFor([&]() { return !sva->away; }, step), "back (305)");

    // ---- errors and unknown commands
    std::string err;
    CHECK(!a.execute("/kick", *chanA, &err) && err.find("/kick") != std::string::npos, "misuse reported: " + err);
    CHECK(!a.execute("hello", a.system(), &err) && err.find("not a channel") != std::string::npos, "text in the system window refused");
    a.execute("/motd", *chanA);
    CHECK(testing::waitFor([&]() { return ircd.receivedLine("MOTD"); }, step), "unknown command sent raw");

    // ---- nick collision
    Settings sc;
    configure(sc, "bob", ircd.port, logDir + "-c");
    sc.set("ircx.altnick", "bobby", e);
    Client c(sc);
    c.loadServers();
    loop.add(&c);
    c.connect("fake", e);
    CHECK(testing::waitFor([&]() { return c.server("fake")->connected(); }, step) && c.server("fake")->nick == "bobby", "433 -> altnick: " + c.server("fake")->nick);
    if (c.server("fake")->nick != "bobby") {
        const std::vector<std::string> r = ircd.received();
        for (std::size_t i = r.size() > 40 ? r.size() - 40 : 0; i < r.size(); ++i) std::printf("  ircd got: %s\n", r[i].c_str());
        std::printf("  bob state %s nick %s\n", serverStateName(b.server("fake")->state), b.server("fake")->nick.c_str());
    }
    CHECK(testing::waitFor([&]() { return chanA->users.size() == 3; }, step), "third user joined");

    // ---- flood control: everything arrives, in order
    for (int i = 0; i < 12; ++i) c.execute("line " + std::to_string(i), *c.find("fake", "#test"));
    CHECK(c.server("fake")->queue.size() >= 6, "lines held back by flood control");
    CHECK(testing::waitFor([&]() { return countLines(chanA, "line 11") == 1; }, step), "all lines delivered");
    bool ordered = true;
    int next = 0;
    for (std::size_t i = 0; i < chanA->lines.size(); ++i)
        if (startsWith(chanA->lines[i].text, "line ")) ordered = ordered && chanA->lines[i].text == "line " + std::to_string(next++);
    CHECK(ordered && next == 12, "in order");

    // ---- ignore
    a.execute("/ignore bobby", *chanA);
    c.execute("you cannot see this", *c.find("fake", "#test"));
    b.execute("but this you can", *chanB);
    CHECK(testing::waitFor([&]() { return countLines(chanA, "but this you can") == 1; }, step) && countLines(chanA, "cannot see") == 0, "ignored nick hidden");
    a.execute("/unignore bobby", *chanA);

    // ---- part and quit
    c.execute("/part #test bye", *c.find("fake", "#test"));
    CHECK(testing::waitFor([&]() { return chanA->users.size() == 2; }, step), "part removes the user");
    CHECK(countLines(chanA, "has left #test (bye)") == 1, "part shown with reason");
    c.execute("/quit see you", c.system());
    CHECK(c.quitRequested() && c.server("fake")->state == ServerState::Disconnected, "quit");
    loop.remove(&c);

    // ---- search and logs
    a.execute("/search pizza", *chanA);
    Buffer* results = a.find(std::string(), "search");
    CHECK(results && a.current().id == results->id && countLines(results, "I want pizza") == 1, "search window");
    std::string log;
    CHECK(readFile(logDir + "/fake/#test.log", log) && log.find("<bob> I want pizza, alice") != std::string::npos, "channel logged");
    CHECK(readFile(logDir + "/fake/bob.log", log) && log.find("psst") != std::string::npos, "query logged");

    // ---- DCC CHAT, alice2 -> bob, directly
    CHECK(a.dccChat("fake", "bob", e), "DCC offered: " + e);
    CHECK(testing::waitFor([&]() {
        for (std::size_t i = 0; i < eventsB.size(); ++i)
            if (eventsB[i].type == ClientEvent::DccChat) return true;
        return false;
    }, step), "bob got the offer");
    CHECK(b.dccAccept("alice2", e), "bob accepts: " + e);
    CHECK(testing::waitFor([&]() { return b.dccs().size() == 1 && b.dccs()[0]->state == Dcc::Open && a.dccs()[0]->state == Dcc::Open; }, step), "DCC open both ways");
    CHECK(a.say(std::string(), "=bob", "direct hello", e), "say over DCC");
    CHECK(testing::waitFor([&]() { return countLines(b.find("fake", "=alice2"), "direct hello") == 1; }, step), "bob reads it in =alice2");
    b.execute("/me nods", *b.find("fake", "=alice2"));
    CHECK(testing::waitFor([&]() { return countLines(a.find("fake", "=bob"), "nods") == 1; }, step), "action over DCC");
    a.dccClose("bob");
    CHECK(testing::waitFor([&]() { return b.dccs()[0]->state == Dcc::Closed; }, step), "close seen by the other side");

    // ---- the server drops: reconnect and rejoin
    sva->reconnectDelay = 0.2;
    b.server("fake")->reconnectDelay = 0.2;
    ircd.dropAll();
    CHECK(testing::waitFor([&]() { return sva->state == ServerState::Disconnected; }, step), "drop noticed");
    CHECK(!chanA->joined && chanA->users.empty(), "channel marked parted");
    CHECK(testing::waitFor([&]() { return sva->connected() && chanA->joined; }, step, 8), "reconnected and rejoined");
    if (!chanA->joined) {
        std::printf("  alice state %s error %s\n", serverStateName(sva->state), sva->lastError.c_str());
        Buffer& st = a.status("fake");
        for (std::size_t i = st.lines.size() > 15 ? st.lines.size() - 15 : 0; i < st.lines.size(); ++i) std::printf("  status: %s\n", st.lines[i].text.c_str());
        const std::vector<std::string> r = ircd.received();
        for (std::size_t i = r.size() > 15 ? r.size() - 15 : 0; i < r.size(); ++i) std::printf("  ircd got: %s\n", r[i].c_str());
    }
    CHECK(testing::waitFor([&]() { return b.server("fake")->connected() && chanB->joined; }, step, 8), "bob too");

    // ---- PING from the server
    ircd.sendAll("PING :are-you-there");
    CHECK(testing::waitFor([&]() { return ircd.receivedLine("PONG :are-you-there"); }, step), "PONG");

    // ---- close and help
    CHECK(a.helpText().find("/join #CHANNEL") != std::string::npos && a.helpText().find("Windows:") != std::string::npos, "help text");
    const int id = a.find("fake", "bob")->id;
    a.execute("/close", *a.find("fake", "bob"));
    CHECK(!a.buffer(id), "query closed");
    a.quitAll("bye");
    b.quitAll("bye");
    ircd.stop();
    std::system((std::string("rm -rf ") + dir).c_str());
    return testing::summary();
}
