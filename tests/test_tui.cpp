// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   tests/test_tui.cpp
//  Layer:  Tests
//
//  What this file does
//  -------------------
//  The terminal interface offscreen (Graphicx TestScreen, 120 x 36) with a
//  client on FakeIrcd: the window list, chat, topic bar, nick list and
//  status bar; typing and sending; commands; history; Tab completion;
//  switching windows by key; mIRC formatting shown without control codes;
//  a highlight notice; the help and settings pages, and Apply saving.
// ============================================================================
#include <unistd.h>

#include "Check.h"
#include "FakeIrcd.h"
#include "app/Tui.h"
#include "util/Strings.h"

using namespace ircx;
using namespace gfx::ui;

int main() {
    FakeIrcd ircd;
    CHECK(ircd.start(), "fake IRC");
    char dir[] = "/tmp/ircx-tui-XXXXXX";
    CHECK(mkdtemp(dir) != 0, "temp dir");
    const std::string cfg = std::string(dir) + "/ircx.ini";
    writeFile(cfg, "[ircx]\nnick = viewer\nlog = no\nflood_delay = 0\n[script]\nautoload = no\n[server.fake]\nhost = 127.0.0.1\nport = " + std::to_string(ircd.port) + "\nautojoin = #tui\n");
    Ircx x;
    std::string e;
    CHECK(x.open(cfg, e), "open: " + e);
    App app;
    Tui tui(app, x);
    TestScreen screen(app, 120, 36);
    auto step = [&]() {
        tui.tick();
        x.runOnce(5);
        screen.frame();
    };
    step();
    CHECK(screen.contains("Windows") && screen.contains("Servers") && screen.contains("Settings") && screen.contains("1 ircx"), "first screen:\n" + screen.text());
    CHECK(screen.contains("[viewer]") && screen.contains("F1 help"), "input label and status bar");

    // a command typed and sent
    screen.type("/echo hello from the input line");
    screen.key(gfx::terminal::KeyEnter);

    step();
    CHECK(screen.contains("hello from the input line"), "echo shown:\n" + screen.text());
    screen.type("/nosuchcommand");
    screen.key(gfx::terminal::KeyEnter);
    step();
    CHECK(screen.contains("unknown command /nosuchcommand"), "errors shown");
    screen.key(gfx::terminal::KeyUp);
    step();
    CHECK(x.client && screen.contains("/nosuchcommand") && screen.row(35 - 1).find("/nosuchcommand") != std::string::npos, "Up recalls the last line");
    screen.key('u', false, true);  // Ctrl+U clears the field
    step();

    // connect, join, another user talks
    x.client->connect("fake", e);
    CHECK(testing::waitFor([&]() { return x.client->find("fake", "#tui") && x.client->find("fake", "#tui")->joined; }, step), "joined #tui");
    Settings ps;
    ps.set("ircx.nick", "hugo", e);
    ps.set("ircx.log", "no", e);
    ps.set("server.fake.host", "127.0.0.1", e);
    ps.set("server.fake.port", std::to_string(ircd.port), e);
    ps.set("server.fake.autojoin", "#tui", e);
    Client other(ps);
    other.loadServers();
    x.loop.add(&other);
    other.connect("fake", e);
    CHECK(testing::waitFor([&]() { return x.client->find("fake", "#tui")->users.size() == 2; }, step), "hugo joined");
    step();
    CHECK(screen.contains("#tui") && screen.contains("@viewer") && screen.contains(" hugo") && screen.contains("2 users"), "window list and nick list:\n" + screen.text());
    Buffer* oc = 0;
    CHECK(testing::waitFor([&]() { return (oc = other.find("fake", "#tui")) != 0 && oc->joined; }, step), "hugo's window");
    other.execute("/topic #tui The %Bbold%B topic", *oc);
    other.execute("%C4red%O and %Uunderlined%U text", *oc);
    CHECK(testing::waitFor([&]() { return screen.contains("red and underlined text"); }, step), "mIRC codes shown as formatting, not characters:\n" + screen.text());
    CHECK(screen.contains("The bold topic"), "topic bar");
    int tx = 0, ty = 0;
    CHECK(screen.find("red and", tx, ty) && screen.at(tx, ty).fg.r == 255 && screen.at(tx, ty).fg.g == 0, "red is red");

    // typing to the channel
    screen.type("hello hugo");
    screen.key(gfx::terminal::KeyEnter);
    CHECK(testing::waitFor([&]() {
        for (std::size_t i = 0; i < oc->lines.size(); ++i)
            if (oc->lines[i].text == "hello hugo") return true;
        return false;
    }, step), "a line typed reached the other client");
    // Tab completion of a nick at the start of the line
    screen.type("hu");
    screen.key(gfx::terminal::KeyTab);
    step();
    CHECK(screen.contains("[viewer] hugo:"), "Tab completed the nick:\n" + screen.row(34));
    screen.key('u', false, true);
    screen.type("/jo");
    screen.key(gfx::terminal::KeyTab);
    step();
    CHECK(screen.contains("[viewer] /join"), "Tab completed a command");
    screen.key('u', false, true);

    // a highlight while looking at another window
    screen.key('1', false, false, true);  // Alt+1: the ircx window
    step();
    CHECK(x.client->current().kind == BufferKind::System, "Alt+1 went to window 1");
    other.execute("viewer: are you there?", *oc);
    CHECK(testing::waitFor([&]() { return screen.contains("highlight in #tui from hugo"); }, step), "highlight notice:\n" + screen.text());
    CHECK(testing::waitFor([&]() { return screen.contains("1!"); }, step), "highlight count in the window list");
    screen.key('n', false, true);  // Ctrl+N
    step();
    CHECK(x.client->current().kind == BufferKind::Status, "Ctrl+N: the next window");
    screen.key('n', false, true);
    step();
    CHECK(x.client->current().name == "#tui" && screen.contains("are you there?"), "and the channel, its highlight read");

    // help and settings pages
    screen.key(gfx::terminal::KeyF1);
    step();
    CHECK(tui.page() == 2 && screen.contains("Keys") && screen.contains("complete a nick"), "F1 help:\n" + screen.text());
    screen.key(gfx::terminal::KeyEscape);
    step();
    CHECK(tui.page() == 0, "Esc back");
    screen.key(gfx::terminal::KeyF2);
    step();
    CHECK(tui.page() == 1 && screen.contains("Identity") && screen.contains("Server fake") && screen.contains("127.0.0.1"), "F2 settings with the server:\n" + screen.text());
    x.settings.set("ircx.away_message", "brb", e);
    tui.applySettings();
    step();
    std::string saved;
    CHECK(readFile(cfg, saved) && saved.find("away_message = away") != std::string::npos && saved.find("[server.fake]") != std::string::npos, "the form's values saved:\n" + saved);
    screen.key(gfx::terminal::KeyEscape);
    step();
    // the theme follows the setting
    x.client->execute("/set ircx.theme lime", x.client->current());
    step();
    CHECK(app.theme().name == "lime", "theme changed live");
    // search window
    x.client->execute("/search are you there", x.client->current());
    step();
    CHECK(x.client->current().name == "search" && screen.contains("[fake/#tui]"), "search results window");

    x.client->quitAll("bye");
    other.quitAll("bye");
    ircd.stop();
    std::system((std::string("rm -rf ") + dir).c_str());
    return testing::summary();
}
