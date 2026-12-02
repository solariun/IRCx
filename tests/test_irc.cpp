// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   tests/test_irc.cpp
//  Layer:  Tests
//
//  What this file does
//  -------------------
//  The IRC protocol layer: message parsing and formatting (tags, escapes,
//  sources, trailing parameters), CTCP, ISUPPORT, case mapping, splitting
//  long text; mIRC formatting (runs, strip, markup, typed codes); base64
//  and server-time.
// ============================================================================
#include "Check.h"
#include "irc/Message.h"
#include "irc/Mirc.h"
#include "util/Strings.h"

using namespace ircx;

int main() {
    // ---- parsing
    Message m;
    CHECK(Message::parse("@time=2026-12-02T10:11:12.500Z;msgid=a\\sb\\:c :nick!user@host.example PRIVMSG #chan :hello there :)\r\n", m), "parse full line");
    CHECK(m.tag("time") == "2026-12-02T10:11:12.500Z" && m.tag("msgid") == "a b;c", "tags unescaped: " + m.tag("msgid"));
    CHECK(m.source == "nick!user@host.example" && m.nick == "nick" && m.user == "user" && m.host == "host.example", "source split");
    CHECK(m.command == "PRIVMSG" && m.count() == 2 && m.param(0) == "#chan" && m.param(1) == "hello there :)", "params with trailing");
    CHECK(Message::parse(":irc.example 001 me :Welcome", m) && m.nick == "irc.example" && m.isNumeric() && m.param(1) == "Welcome", "numeric");
    CHECK(Message::parse("PING :12345", m) && m.source.empty() && m.command == "PING" && m.param(0) == "12345", "no source");
    CHECK(Message::parse("ping x", m) && m.command == "PING", "command upper-cased");
    CHECK(Message::parse(":a!b@c MODE #c +ov  alice   bob", m) && m.count() == 4 && m.param(3) == "bob", "multiple spaces between params");
    CHECK(Message::parse(":s 005 me PREFIX=(qaohv)~&@%+ CHANTYPES=#& :are supported", m) && m.count() == 4, "005 params");
    CHECK(!Message::parse("", m) && !Message::parse("   ", m) && !Message::parse("@a=b", m), "empty lines rejected");
    CHECK(Message::parse(":x PRIVMSG #c :", m) && m.count() == 2 && m.param(1).empty(), "empty trailing kept");
    // ---- formatting
    CHECK(Message::make("PRIVMSG", {"#c", "hi there"}).str() == "PRIVMSG #c :hi there", "str with space");
    CHECK(Message::make("NICK", {"bob"}).str() == "NICK bob", "str simple");
    CHECK(Message::make("TOPIC", {"#c", ""}).str() == "TOPIC #c :", "str empty last");
    CHECK(Message::make("PRIVMSG", {"#c", ":)"}).str() == "PRIVMSG #c ::)", "str leading colon");
    {
        Message t;
        t.tags.push_back(std::make_pair(std::string("+draft/reply"), std::string("x y;z")));
        t.command = "TAGMSG";
        t.params.push_back("#c");
        Message back;
        CHECK(Message::parse(t.str(), back) && back.tag("+draft/reply") == "x y;z", "tag round trip: " + t.str());
    }
    // ---- CTCP
    std::string cc, ca;
    CHECK(parseCtcp("\x01VERSION\x01", cc, ca) && cc == "VERSION" && ca.empty(), "ctcp no args");
    CHECK(parseCtcp("\x01" "ACTION waves hello\x01", cc, ca) && cc == "ACTION" && ca == "waves hello", "ctcp action");
    CHECK(parseCtcp("\x01ping 123", cc, ca) && cc == "PING" && ca == "123", "ctcp without closing \\x01");
    CHECK(makeCtcp("version") == "\x01VERSION\x01" && makeCtcp("PING", "5") == "\x01PING 5\x01", "makeCtcp");
    CHECK(!isCtcp("hello") && isCtcp("\x01X\x01"), "isCtcp");
    // ---- ISUPPORT
    ISupport is;
    std::vector<std::string> tok;
    tok.push_back("PREFIX=(qaohv)~&@%+");
    tok.push_back("CHANTYPES=#&!");
    tok.push_back("CASEMAPPING=ascii");
    tok.push_back("NETWORK=Libera\\x20Chat");
    tok.push_back("CHANMODES=beI,k,l,imnpst");
    is.parse(tok);
    CHECK(is.prefixModes == "qaohv" && is.prefixChars == "~&@%+", "PREFIX");
    CHECK(is.prefixFor('h') == '%' && is.prefixFor('x') == 0 && is.rank('~') < is.rank('+'), "prefixFor and rank");
    CHECK(is.isChannel("!abc") && !is.isChannel("nick") && is.caseMapping == "ascii", "chantypes, casemapping");
    CHECK(is.modeTakesParam('o', false) && is.modeTakesParam('l', true) && !is.modeTakesParam('l', false) && !is.modeTakesParam('n', true), "mode params");
    // ---- case mapping, splitting
    CHECK(casefold("Nick[]\\~") == "nick{}|^" && casefold("A[", "ascii") == "a[", "casefold");
    {
        const std::string longText = std::string(300, 'a') + " " + std::string(300, 'b');
        const std::vector<std::string> parts = splitText(longText, 400);
        CHECK(parts.size() == 2 && parts[0] == std::string(300, 'a') && parts[1] == std::string(300, 'b'), "split at the space");
        std::string utf;
        for (int i = 0; i < 300; ++i) utf += "\xc3\xa9";  // é
        const std::vector<std::string> u = splitText(utf, 101);
        bool clean = true;
        for (std::size_t i = 0; i < u.size(); ++i) clean = clean && u[i].size() <= 101 && cleanUtf8(u[i]) == u[i];
        CHECK(clean && u.size() == 6, "split never inside a UTF-8 character");
    }
    // ---- mIRC
    CHECK(stripMirc("\x02" "bold\x02 \x03" "4,1red\x03 \x1Fu\x0F plain\x04" "ff8800hex") == "bold red u plainhex", "strip: " + stripMirc("\x02" "bold\x02 \x03" "4,1red\x03"));
    std::vector<MircRun> runs = parseMirc("a\x02" "b\x03" "12c\x0F" "d");
    CHECK(runs.size() == 4 && runs[1].style.bold && runs[2].style.bold && runs[2].style.fg == 12 && runs[3].style.plain(), "runs");
    CHECK(parseMirc("\x03" "99x").size() == 1 && parseMirc("\x03" "99x")[0].style.fg == -1, "colour 99 is default");
    CHECK(parseMirc("\x03" "5,").size() == 1 && parseMirc("\x03" "5,")[0].text == "," && parseMirc("\x03" "5,")[0].style.fg == 5, "comma without bg is text");
    CHECK(mircToMarkup("[x] \x02hi\x02") == "[[x] [b]hi[/]", "markup escapes and bold: " + mircToMarkup("[x] \x02hi\x02"));
    CHECK(mircToMarkup("\x03" "4red") == "[#ff0000]red[/]", "markup colour: " + mircToMarkup("\x03" "4red"));
    CHECK(mircToMarkup("\x03" "1,8warn") == "[r][#ffff00]warn[/][/]", "background shown reversed: " + mircToMarkup("\x03" "1,8warn"));
    CHECK(mircToMarkup("\x03" "1black") == "[dim]black[/]", "black text dim: " + mircToMarkup("\x03" "1black"));
    CHECK(mircColorHex(52) == "ff0000" && mircColorHex(98) == "ffffff" && mircColorHex(99).empty(), "colour table");
    CHECK(encodeInput("%Bbold%B %C4,1x%O 100%% %Z") == "\x02" "bold\x02 \x03" "4,1x\x0F 100% %Z", "typed codes");
    // ---- utilities
    CHECK(base64Encode(std::string("jilles\0jilles\0sesame", 20)) == "amlsbGVzAGppbGxlcwBzZXNhbWU=", "base64 (IRCv3 SASL example)");
    CHECK(base64Decode("amlsbGVzAGppbGxlcwBzZXNhbWU=") == std::string("jilles\0jilles\0sesame", 20), "base64 decode");
    CHECK(base64Encode("") == "" && base64Encode("a") == "YQ==" && base64Encode("ab") == "YWI=", "base64 padding");
    CHECK(parseIsoTime("1970-01-02T00:00:01.5Z") == 86401.5 && parseIsoTime("2026-12-02T10:00:00.000Z") == 1796205600.0 && parseIsoTime("junk") == 0, "server-time");
    CHECK(isoTime(86401.5) == "1970-01-02T00:00:01.500Z", "isoTime");
    CHECK(wildMatch("Nick!User@Host.example", "nick!*@*.EXAMPLE") && !wildMatch("nick!u@h", "other!*@*") && wildMatch("abc", "a?c"), "wildcards");
    CHECK(words("  a  b   c d", 3).size() == 3 && words("  a  b   c d", 3)[2] == "c d", "words with a limit");
    CHECK(cleanUtf8(std::string("caf\xe9", 4)) == "caf\xc3\xa9" && cleanUtf8("ok\xc3\xa9") == "ok\xc3\xa9", "Latin-1 fallback");
    return testing::summary();
}
