// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   tests/test_script.cpp
//  Layer:  Tests
//
//  What this file does
//  -------------------
//  The QBX bindings against FakeIrcd: a script's ON TEXT / ON JOIN handlers
//  answering in a channel, natives (SAY, NICK$, USERS, ISOP, TOPIC$ ...),
//  aliases, EVERY timers, the console (/eval), errors and the statement
//  budget, the guard against handlers feeding themselves, unloading, and
//  every example script in scripts/ loading and working.
// ============================================================================
#include <cstdlib>

#include <unistd.h>

#include "Check.h"
#include "FakeIrcd.h"
#include "irc/Client.h"
#include "script/ScriptHost.h"
#include "util/Strings.h"

using namespace ircx;

namespace {

void configure(Settings& st, const std::string& nick, int port) {
    std::string e;
    st.set("ircx.nick", nick, e);
    st.set("ircx.log", "no", e);
    st.set("ircx.flood_delay", "0", e);
    st.set("server.fake.host", "127.0.0.1", e);
    st.set("server.fake.port", std::to_string(port), e);
    st.set("server.fake.autojoin", "#bots", e);
    st.set("script.autoload", "no", e);
}

int count(Buffer* b, const std::string& text) {
    int n = 0;
    if (b)
        for (std::size_t i = 0; i < b->lines.size(); ++i)
            if (b->lines[i].text.find(text) != std::string::npos) ++n;
    return n;
}

}  // namespace

int main() {
    FakeIrcd ircd;
    CHECK(ircd.start(), "fake server");
    Settings sb, sh;
    configure(sb, "botty", ircd.port);
    configure(sh, "human", ircd.port);
    Client bot(sb), human(sh);
    bot.loadServers();
    human.loadServers();
    ScriptHost scripts(bot);
    net::Loop loop;
    loop.add(&bot);
    loop.add(&human);
    loop.add(&scripts);
    auto step = [&loop]() { loop.runOnce(10); };
    std::string e;
    bot.connect("fake", e);
    CHECK(testing::waitFor([&]() { return bot.find("fake", "#bots") && bot.find("fake", "#bots")->joined; }, step), "bot joined");

    // ---- a script with handlers, natives, an alias and a timer
    const char* src =
        "DIM SHARED ticks, joins\n"
        "SUB OnText(server$, channel$, nick$, text$)\n"
        "  IF text$ = \"!hi\" THEN SAY channel$, \"hi \" + nick$ + \" from \" + ME$ + \"@\" + server$\n"
        "  IF text$ = \"!users\" THEN SAY channel$, JOIN$(USERS(channel$), \",\") + \" op=\" + STR$(ISOP(channel$, ME$))\n"
        "  IF text$ = \"!topic\" THEN TOPIC channel$, \"set by a script\"\n"
        "  IF text$ = \"!boom\" THEN x = 1 / 0\n"
        "  IF text$ = \"!loop\" THEN DO : LOOP\n"
        "END SUB\n"
        "SUB OnJoin(server$, channel$, nick$, userhost$)\n"
        "  joins = joins + 1\n"
        "  IF nick$ <> ME$ THEN SAY channel$, \"welcome \" + nick$ + \" (\" + userhost$ + \")\"\n"
        "END SUB\n"
        "SUB OnQuery(server$, nick$, text$)\n"
        "  MSG nick$, \"you said: \" + text$\n"
        "END SUB\n"
        "SUB OnOwn(server$, target$, text$)\n"
        "  IF text$ = \"echo\" THEN SAY target$, \"echo\"\n"
        "END SUB\n"
        "SUB Tick\n"
        "  ticks = ticks + 1\n"
        "END SUB\n"
        "SUB ShowTicks(args$, window$)\n"
        "  ECHO \"ticks=\" + STR$(ticks)\n"
        "END SUB\n"
        "SUB Shout(args$, window$)\n"
        "  SAY window$, UCASE$(args$)\n"
        "END SUB\n"
        "ON TEXT CALL OnText\n"
        "ON JOIN CALL OnJoin\n"
        "ON QUERY CALL OnQuery\n"
        "ON OWN CALL OnOwn\n"
        "EVERY 50 CALL Tick AS \"tick\"\n"
        "ALIAS \"shout\", \"Shout\"\n"
        "ALIAS \"ticks\", \"ShowTicks\"\n"
        "PRINT \"loaded as \"; NICK$\n";
    CHECK(scripts.loadSource("bot", src, e), "script loads: " + e);
    CHECK(count(&bot.system(), "[bot] loaded as botty") == 1, "PRINT at load goes to the ircx window");
    CHECK(scripts.names().size() == 1 && bot.command("shout") != 0, "alias registered");

    human.connect("fake", e);
    Buffer* hc = 0;
    CHECK(testing::waitFor([&]() { return (hc = human.find("fake", "#bots")) != 0 && hc->joined && count(hc, "welcome human (ircx@127.0.0.1)") == 1; }, step),
          "ON JOIN welcomed the human");
    human.execute("!hi", *hc);
    CHECK(testing::waitFor([&]() { return count(hc, "hi human from botty@fake") == 1; }, step), "ON TEXT answered with NICK$ and server$");
    human.execute("!users", *hc);
    CHECK(testing::waitFor([&]() { return count(hc, "botty,human op=-1") == 1; }, step), "USERS (ops first) and ISOP");
    human.execute("!topic", *hc);
    CHECK(testing::waitFor([&]() { return hc->topic == "set by a script"; }, step), "TOPIC");
    human.execute("/msg botty ping?", *hc);
    CHECK(testing::waitFor([&]() { return count(human.find("fake", "botty"), "you said: ping?") == 1; }, step), "ON QUERY and MSG");
    // the alias, typed in the bot's channel window
    Buffer* bc = bot.find("fake", "#bots");
    CHECK(bot.execute("/shout make some noise", *bc), "alias runs");
    CHECK(testing::waitFor([&]() { return count(hc, "MAKE SOME NOISE") == 1; }, step), "alias said it in its window");
    // a script error and a runaway handler are reported, not fatal
    human.execute("!boom", *hc);
    CHECK(testing::waitFor([&]() { return count(bc, "[bot] bot.bas:6: division by zero") == 1; }, step), "error reported in the event's window");
    sb.set("script.budget", "20000", e);
    human.execute("!loop", *hc);
    CHECK(testing::waitFor([&]() { return count(bc, "statement budget exceeded") == 1; }, step), "budget stops a runaway handler");
    // OWN feeding itself stops at depth 4
    bot.execute("echo", *bc);
    for (int i = 0; i < 30; ++i) step();
    CHECK(count(bc, "echo") >= 2 && count(bc, "echo") <= 6, "self-feeding handlers bounded: " + std::to_string(count(bc, "echo")));
    // timers: EVERY 50 ms, pumped by the main loop
    const double t0 = monotonicClock();
    while (monotonicClock() - t0 < 0.4) step();
    bot.execute("/ticks", *bc);
    int ticks = 0;
    for (std::size_t i = 0; i < bc->lines.size(); ++i)
        if (startsWith(bc->lines[i].text, "ticks=")) ticks = std::atoi(bc->lines[i].text.c_str() + 6);
    CHECK(ticks >= 4, "EVERY 50 ms fired " + std::to_string(ticks) + " times in 0.4 s");
    std::string out;
    // the console is a separate Vm: read the bot's globals through an alias instead
    CHECK(scripts.loadSource("probe", "SUB P(a$, w$)\n ECHO \"probe\"\nEND SUB\nALIAS \"probe\", \"P\"\n", e), "second script");
    CHECK(scripts.names().size() == 2, "two scripts");

    // ---- the console
    CHECK(scripts.eval("PRINT 6 * 7", out, e) && out == "42", "eval output: " + out);
    CHECK(scripts.eval("n = 5", out, e) && scripts.eval("PRINT n + 1", out, e) && out == "6", "console keeps variables");
    CHECK(!scripts.eval("PRINT 1 +", out, e) && e.find("syntax error") != std::string::npos, "eval syntax error: " + e);
    CHECK(scripts.eval("USE \"fake\" : PRINT NICK$; \" \"; CONNECTED; \" \"; ARRAY.SIZE(CHANNELS)", out, e) && out == "botty -1 1", "USE, CONNECTED, CHANNELS: " + out + e);
    CHECK(!scripts.eval("PRINT SETTING$(\"ai.api_key\")", out, e) && e.find("secret") != std::string::npos, "secrets hidden from scripts");
    CHECK(scripts.eval("PRINT STRIP$(BOLD$ + \"x\" + RESET$) + COLOR$(4, 1)", out, e) && out == "x\x03" "4,1", "STRIP$, COLOR$, constants");
    CHECK(bot.execute("/eval PRINT \"from eval\"", *bc) && count(bc, "from eval") == 1, "/eval command");
    CHECK(!bot.execute("/eval NOSUCH 1", *bc, &e) && e.find("unknown statement") != std::string::npos, "/eval error: " + e);

    // ---- unload: handlers and aliases go away
    CHECK(scripts.unload("bot") && !bot.command("shout"), "unload removes the alias");
    human.execute("!hi", *hc);
    for (int i = 0; i < 30; ++i) step();
    CHECK(count(hc, "hi human from") == 1, "no answer after unload");

    // ---- the example scripts
    const char* examples[] = {"greeter", "dice", "seen", "autoop", "away", "clock", 0};
    std::string dir = "scripts";
    if (access("scripts/greeter.bas", R_OK) != 0) dir = "../scripts";
    sb.set("script.dir", dir, e);
    for (int i = 0; examples[i]; ++i) CHECK(scripts.load(examples[i], e), std::string("example ") + examples[i] + " loads: " + e);
    human.execute("!roll 3d6", *hc);
    CHECK(testing::waitFor([&]() { return count(hc, "human rolls 3d6: ") == 1; }, step), "dice.bas");
    human.execute("!roll 99x", *hc);
    CHECK(testing::waitFor([&]() { return count(hc, "human: write NdM") == 1; }, step), "dice.bas error path");
    human.execute("!hello", *hc);
    CHECK(testing::waitFor([&]() { return count(hc, "hello human, I am botty on fake") == 1; }, step), "greeter.bas");
    human.execute("!seen human", *hc);
    CHECK(testing::waitFor([&]() { return count(hc, "human was last seen") == 1; }, step), "seen.bas");
    CHECK(bot.execute("/autoop add *!*@127.0.0.1", *bc) && count(bc, "autoop: added *!*@127.0.0.1") == 1, "autoop.bas alias");
    CHECK(bot.execute("/uptime", *bc) && count(bc, "clock.bas has been running for 0 h 0 min") == 1, "clock.bas alias");
    bot.execute("/away testing", *bc);
    CHECK(testing::waitFor([&]() { return bot.server("fake")->away; }, step), "away");
    human.execute("/msg botty are you there?", *hc);
    for (int i = 0; i < 30; ++i) step();
    bot.execute("/missed", *bc);
    CHECK(count(bc, "<human> are you there?") == 1, "away.bas kept the message");
    CHECK(bot.helpText().find("/missed") != std::string::npos && bot.helpText().find("Aliases:") != std::string::npos, "aliases in /help");

    bot.quitAll("bye");
    human.quitAll("bye");
    ircd.stop();
    return testing::summary();
}
