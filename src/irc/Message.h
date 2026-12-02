// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/irc/Message.h
//  Layer:  IRC protocol
//
//  What this file does
//  -------------------
//  IRC messages (RFC 1459 / 2812 framing with IRCv3 message tags):
//      @time=2026-12-02T10:00:00.000Z :nick!user@host PRIVMSG #chan :hello
//  parse() splits a line into tags, source, command and parameters
//  (unescaping tag values); str() writes one back (the last parameter gets
//  a ':' when it needs one).  Also CTCP (\x01VERSION\x01), RPL_ISUPPORT
//  (PREFIX, CHANTYPES, CASEMAPPING, NETWORK ...), case mapping for
//  nick and channel comparison, and splitting long text into messages that
//  fit the 512-byte line without cutting UTF-8 characters.
// ============================================================================
#ifndef IRCX_IRC_MESSAGE_H
#define IRCX_IRC_MESSAGE_H

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace ircx {

struct Message {
    std::vector<std::pair<std::string, std::string> > tags;
    std::string source;  // "nick!user@host" or "server.name" (empty: none)
    std::string nick, user, host;
    std::string command;  // upper case; numerics as three digits
    std::vector<std::string> params;

    // False for an empty line or one with no command.
    static bool parse(const std::string& line, Message& out);
    std::string str() const;
    std::string tag(const std::string& name) const;
    bool hasTag(const std::string& name) const;
    const std::string& param(std::size_t i) const;  // "" when absent
    std::size_t count() const { return params.size(); }
    bool isNumeric() const { return command.size() == 3 && command[0] >= '0' && command[0] <= '9'; }
    // Builds a message: Message::make("PRIVMSG", {"#c", "hi there"}).
    static Message make(const std::string& command, const std::vector<std::string>& params);
};

std::string escapeTagValue(const std::string& v);
std::string unescapeTagValue(const std::string& v);

// ---- CTCP: "\x01COMMAND args\x01"
bool isCtcp(const std::string& text);
// Splits a CTCP message; the closing \x01 is optional (some clients drop it).
bool parseCtcp(const std::string& text, std::string& command, std::string& args);
std::string makeCtcp(const std::string& command, const std::string& args = std::string());

// ---- RPL_ISUPPORT (005)
struct ISupport {
    ISupport();
    std::string prefixModes;  // "ov" (mode letters, highest first)
    std::string prefixChars;  // "@+"
    std::string chanTypes;    // "#&"
    std::string caseMapping;  // "rfc1459" (default), "ascii", "strict-rfc1459"
    std::string network;
    std::string chanModesA, chanModesB, chanModesC, chanModesD;  // CHANMODES=A,B,C,D
    int nickLen, topicLen;
    std::map<std::string, std::string> raw;
    // One 005 line's parameters (between the nick and the trailing text).
    void parse(const std::vector<std::string>& tokens);
    // The prefix character of a mode letter ('o' -> '@'), 0 if none.
    char prefixFor(char mode) const;
    // Rank of a prefix character (0 = highest), large when none.
    int rank(char prefix) const;
    bool isChannel(const std::string& name) const;
    // Whether channel mode `m` takes a parameter when set (+) or unset (-).
    bool modeTakesParam(char m, bool adding) const;
};

// Case-folds a nick or channel name by the server's CASEMAPPING.
std::string casefold(const std::string& name, const std::string& mapping = "rfc1459");

// Splits text into pieces of at most maxBytes bytes, at spaces when it can,
// never inside a UTF-8 character.
std::vector<std::string> splitText(const std::string& text, std::size_t maxBytes);

// "nick!user@host" -> nick, user, host.
void splitSource(const std::string& source, std::string& nick, std::string& user, std::string& host);

}  // namespace ircx

#endif
