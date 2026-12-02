// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   tests/test_config.cpp
//  Layer:  Tests
//
//  What this file does
//  -------------------
//  The INI file (round trip keeping comments and order, edits in place,
//  new sections), the settings (defaults, validation, servers, secrets,
//  first-run file) and the JSON parser and writer (RFC 8259 cases, escapes,
//  surrogate pairs, errors, depth limit).
// ============================================================================
#include <cstdio>
#include <cstdlib>

#include <unistd.h>

#include "Check.h"
#include "config/Ini.h"
#include "config/Settings.h"
#include "json/Json.h"
#include "util/Strings.h"

using namespace ircx;

int main() {
    // ---- INI round trip
    const std::string text =
        "; top comment\n"
        "[ircx]\n"
        "nick = alice   ; not a comment: part of the value\n"
        "# another comment\n"
        "realname = \"  spaced  \"\n"
        "\n"
        "[server.libera]\n"
        "host=irc.libera.chat\n"
        "port = 6667\n";
    Ini ini;
    ini.parse(text);
    CHECK(ini.str() == text, "untouched text comes back byte for byte:\n" + ini.str());
    CHECK(ini.get("IRCX", "Nick") == "alice   ; not a comment: part of the value", "case-insensitive names: " + ini.get("ircx", "nick"));
    CHECK(ini.get("ircx", "realname") == "  spaced  ", "quoted value keeps blanks");
    CHECK(ini.get("server.libera", "host") == "irc.libera.chat" && ini.get("x", "y", "fb") == "fb", "values and fallback");
    ini.set("ircx", "nick", "bob");
    ini.set("ircx", "away_message", "gone");
    ini.set("ai", "model", "llama");
    const std::string edited = ini.str();
    CHECK(edited.find("; top comment\n[ircx]\nnick = bob\n# another comment\nrealname = \"  spaced  \"\naway_message = gone\n") == 0, "edit in place, new key after the section's last key:\n" + edited);
    CHECK(edited.find("\n[ai]\nmodel = llama\n") != std::string::npos, "new section appended");
    Ini again;
    again.parse(edited);
    CHECK(again.str() == edited && again.get("ai", "model") == "llama", "second round trip");
    CHECK(again.remove("ircx", "away_message") && !again.has("ircx", "away_message"), "remove");
    CHECK(again.sections().size() == 3 && again.keys("server.libera").size() == 2, "sections and keys");
    again.removeSection("server.libera");
    CHECK(again.sections().size() == 2 && again.get("server.libera", "host").empty(), "removeSection");
    Ini crlf;
    crlf.parse("[a]\r\nk = v\r\n");
    CHECK(crlf.get("a", "k") == "v", "CRLF files");

    // ---- settings
    char dir[] = "/tmp/ircx-test-XXXXXX";
    CHECK(mkdtemp(dir) != 0, "temp dir");
    const std::string path = std::string(dir) + "/sub/ircx.ini";
    Settings st;
    std::string err;
    CHECK(st.load(path, err), "first run creates the file: " + err);
    std::string saved;
    CHECK(readFile(path, saved) && saved.find("[server.libera]") != std::string::npos, "sample server written");
    CHECK(st.get("ircx.scrollback") == "3000" && st.getInt("mcp.port") == 6677 && st.getBool("ircx.log"), "defaults");
    CHECK(!st.set("ircx.bogus", "1", err) && err.find("unknown") != std::string::npos, "unknown key refused");
    CHECK(!st.set("ircx.scrollback", "lots", err), "number checked");
    CHECK(!st.set("ircx.log", "maybe", err) && st.set("ircx.log", "OFF", err) && st.get("ircx.log") == "no", "bool normalised");
    CHECK(st.set("server.test.host", "127.0.0.1", err) && st.set("server.test.port", "6697", err) && st.set("server.test.whatever", "x", err), "any key in a server section");
    CHECK(st.serverNames().size() == 2 && st.serverNames()[1] == "test", "servers listed");
    CHECK(st.set("ai.api_key", "sk-secret", err), "secret set");
    bool masked = false;
    const std::vector<std::pair<std::string, std::string> > all = st.all();
    for (std::size_t i = 0; i < all.size(); ++i)
        if (all[i].first == "ai.api_key") masked = all[i].second == "********";
    CHECK(masked, "secrets masked in listings");
    CHECK(st.save(err), "save");
    Settings back;
    CHECK(back.load(path, err) && back.get("server.test.port") == "6697" && back.get("ai.api_key") == "sk-secret" && back.get("ircx.log") == "no", "reload");
    CHECK(Settings::def("server.anything.sasl_password") && Settings::def("server.anything.sasl_password")->kind == SettingDef::Secret, "per-server defs");
    std::remove(path.c_str());

    // ---- JSON
    Json j = Json::parse(" {\"a\": [1, -2.5e2, true, false, null, \"x\\n\\u00e9\\ud83d\\ude00\"], \"b\": {\"c\": \"d\"}, \"e\": 0} ", err);
    CHECK(err.empty() && j.isObject() && j.size() == 3, "object parsed: " + err);
    CHECK(j["a"].size() == 6 && j["a"][0].number() == 1 && j["a"][1].number() == -250 && j["a"][2].boolean() && !j["a"][3].boolean(true) && j["a"][4].isNull(), "array values");
    CHECK(j["a"][5].str() == "x\n\xc3\xa9\xf0\x9f\x98\x80", "escapes and surrogate pair");
    CHECK(j["b"]["c"].str() == "d" && j["missing"]["deeper"].isNull() && j["a"][99].isNull(), "nested access, absent is null");
    CHECK(j.dump() == "{\"a\":[1,-250,true,false,null,\"x\\n\xc3\xa9\xf0\x9f\x98\x80\"],\"b\":{\"c\":\"d\"},\"e\":0}", "dump: " + j.dump());
    Json o = Json::object();
    o.set("z", 1).set("a", "q\"\\\x01");
    o.set("z", 2);
    CHECK(o.dump() == "{\"z\":2,\"a\":\"q\\\"\\\\\\u0001\"}", "order kept, replace in place, control escaped: " + o.dump());
    CHECK(Json::parse(o.pretty(), err).dump() == o.dump(), "pretty parses back");
    const char* bad[] = {"", "{", "[1,]", "{\"a\" 1}", "01", "1.", "\"\\x\"", "tru", "[1] 2", "\"a\nb\"", "{\"a\":}", 0};
    for (int i = 0; bad[i]; ++i) {
        Json::parse(bad[i], err);
        CHECK(!err.empty(), std::string("rejected: ") + bad[i]);
    }
    std::string deep(200, '[');
    Json::parse(deep + std::string(200, ']'), err);
    CHECK(err.find("deeply") != std::string::npos, "depth limit");
    CHECK(Json::parse("3.25", err).number() == 3.25 && Json::parse("\"s\"", err).str() == "s" && Json::parse("[]", err).isArray(), "scalars at the top");
    CHECK(Json(1e308 * 10).dump() == "null" && Json(0.1).dump() == "0.1" && Json(1.0 / 3).dump() == "0.33333333333333331", "non-finite and precision");
    return testing::summary();
}
