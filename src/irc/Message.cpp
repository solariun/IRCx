// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/irc/Message.cpp
//  Layer:  IRC protocol
//
//  What this file does
//  -------------------
//  Message.h.
// ============================================================================
#include "irc/Message.h"

#include <cstdlib>

#include "util/Strings.h"

namespace ircx {

bool Message::parse(const std::string& lineIn, Message& out) {
    out = Message();
    std::string line = lineIn;
    while (!line.empty() && (line[line.size() - 1] == '\r' || line[line.size() - 1] == '\n')) line.erase(line.size() - 1);
    std::size_t i = 0;
    const std::size_t n = line.size();
    auto skipSpaces = [&]() {
        while (i < n && line[i] == ' ') ++i;
    };
    skipSpaces();
    if (i < n && line[i] == '@') {
        const std::size_t end = line.find(' ', i);
        if (end == std::string::npos) return false;
        const std::vector<std::string> tags = split(line.substr(i + 1, end - i - 1), ';');
        for (std::size_t k = 0; k < tags.size(); ++k) {
            const std::size_t eq = tags[k].find('=');
            if (eq == std::string::npos) out.tags.push_back(std::make_pair(tags[k], std::string()));
            else out.tags.push_back(std::make_pair(tags[k].substr(0, eq), unescapeTagValue(tags[k].substr(eq + 1))));
        }
        i = end;
        skipSpaces();
    }
    if (i < n && line[i] == ':') {
        const std::size_t end = line.find(' ', i);
        if (end == std::string::npos) return false;
        out.source = line.substr(i + 1, end - i - 1);
        splitSource(out.source, out.nick, out.user, out.host);
        i = end;
        skipSpaces();
    }
    std::size_t end = line.find(' ', i);
    if (end == std::string::npos) end = n;
    out.command = upperAscii(line.substr(i, end - i));
    if (out.command.empty()) return false;
    i = end;
    for (;;) {
        skipSpaces();
        if (i >= n) break;
        if (line[i] == ':') {
            out.params.push_back(line.substr(i + 1));
            break;
        }
        end = line.find(' ', i);
        if (end == std::string::npos) end = n;
        out.params.push_back(line.substr(i, end - i));
        i = end;
    }
    return true;
}

std::string Message::str() const {
    std::string out;
    if (!tags.empty()) {
        out += "@";
        for (std::size_t i = 0; i < tags.size(); ++i) {
            out += (i ? ";" : "") + tags[i].first;
            if (!tags[i].second.empty()) out += "=" + escapeTagValue(tags[i].second);
        }
        out += " ";
    }
    if (!source.empty()) out += ":" + source + " ";
    out += command;
    for (std::size_t i = 0; i < params.size(); ++i) {
        const std::string& p = params[i];
        const bool last = i + 1 == params.size();
        if (last && (p.empty() || p[0] == ':' || p.find(' ') != std::string::npos)) out += " :" + p;
        else out += " " + p;
    }
    return out;
}

std::string Message::tag(const std::string& name) const {
    for (std::size_t i = 0; i < tags.size(); ++i)
        if (tags[i].first == name) return tags[i].second;
    return std::string();
}

bool Message::hasTag(const std::string& name) const {
    for (std::size_t i = 0; i < tags.size(); ++i)
        if (tags[i].first == name) return true;
    return false;
}

const std::string& Message::param(std::size_t i) const {
    static const std::string empty;
    return i < params.size() ? params[i] : empty;
}

Message Message::make(const std::string& command, const std::vector<std::string>& params) {
    Message m;
    m.command = command;
    m.params = params;
    return m;
}

std::string escapeTagValue(const std::string& v) {
    std::string out;
    for (std::size_t i = 0; i < v.size(); ++i) {
        switch (v[i]) {
        case ';': out += "\\:"; break;
        case ' ': out += "\\s"; break;
        case '\\': out += "\\\\"; break;
        case '\r': out += "\\r"; break;
        case '\n': out += "\\n"; break;
        default: out += v[i];
        }
    }
    return out;
}

std::string unescapeTagValue(const std::string& v) {
    std::string out;
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (v[i] != '\\') {
            out += v[i];
            continue;
        }
        if (i + 1 >= v.size()) break;  // a lone trailing backslash is dropped
        const char c = v[++i];
        out += c == ':' ? ';' : c == 's' ? ' ' : c == 'r' ? '\r' : c == 'n' ? '\n' : c;
    }
    return out;
}

bool isCtcp(const std::string& text) { return text.size() >= 2 && text[0] == '\x01'; }

bool parseCtcp(const std::string& text, std::string& command, std::string& args) {
    if (!isCtcp(text)) return false;
    std::string body = text.substr(1);
    if (!body.empty() && body[body.size() - 1] == '\x01') body.erase(body.size() - 1);
    const std::size_t sp = body.find(' ');
    command = upperAscii(sp == std::string::npos ? body : body.substr(0, sp));
    args = sp == std::string::npos ? std::string() : body.substr(sp + 1);
    return !command.empty();
}

std::string makeCtcp(const std::string& command, const std::string& args) {
    return "\x01" + upperAscii(command) + (args.empty() ? std::string() : " " + args) + "\x01";
}

ISupport::ISupport() : prefixModes("ov"), prefixChars("@+"), chanTypes("#&"), caseMapping("rfc1459"), chanModesA("beI"), chanModesB("k"), chanModesC("l"),
                       chanModesD("imnpst"), nickLen(30), topicLen(390) {}

void ISupport::parse(const std::vector<std::string>& tokens) {
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        const std::string& t = tokens[i];
        if (t.empty()) continue;
        const std::size_t eq = t.find('=');
        const std::string key = upperAscii(eq == std::string::npos ? t : t.substr(0, eq));
        const std::string val = eq == std::string::npos ? std::string() : unescapeTagValue(t.substr(eq + 1));
        if (key[0] == '-') {
            raw.erase(key.substr(1));
            continue;
        }
        raw[key] = val;
        if (key == "PREFIX") {
            // (qaohv)~&@%+
            const std::size_t close = val.find(')');
            if (!val.empty() && val[0] == '(' && close != std::string::npos) {
                prefixModes = val.substr(1, close - 1);
                prefixChars = val.substr(close + 1);
                if (prefixChars.size() != prefixModes.size()) {
                    prefixModes = "ov";
                    prefixChars = "@+";
                }
            } else if (val.empty()) {
                prefixModes.clear();
                prefixChars.clear();
            }
        } else if (key == "CHANTYPES") chanTypes = val;
        else if (key == "CASEMAPPING") caseMapping = lower(val);
        else if (key == "NETWORK") network = val;
        else if (key == "NICKLEN") nickLen = std::atoi(val.c_str());
        else if (key == "TOPICLEN") topicLen = std::atoi(val.c_str());
        else if (key == "CHANMODES") {
            const std::vector<std::string> g = split(val, ',', true);
            if (g.size() >= 4) {
                chanModesA = g[0];
                chanModesB = g[1];
                chanModesC = g[2];
                chanModesD = g[3];
            }
        }
    }
}

char ISupport::prefixFor(char mode) const {
    const std::size_t at = prefixModes.find(mode);
    return at == std::string::npos || at >= prefixChars.size() ? 0 : prefixChars[at];
}

int ISupport::rank(char prefix) const {
    const std::size_t at = prefixChars.find(prefix);
    return at == std::string::npos ? 1000 : static_cast<int>(at);
}

bool ISupport::isChannel(const std::string& name) const { return !name.empty() && chanTypes.find(name[0]) != std::string::npos; }

bool ISupport::modeTakesParam(char m, bool adding) const {
    if (prefixModes.find(m) != std::string::npos) return true;
    if (chanModesA.find(m) != std::string::npos || chanModesB.find(m) != std::string::npos) return true;
    if (chanModesC.find(m) != std::string::npos) return adding;
    return false;
}

std::string casefold(const std::string& name, const std::string& mapping) {
    std::string r = lower(name);
    if (mapping == "ascii") return r;
    for (std::size_t i = 0; i < r.size(); ++i) {
        if (r[i] == '[') r[i] = '{';
        else if (r[i] == ']') r[i] = '}';
        else if (r[i] == '\\') r[i] = '|';
        else if (r[i] == '~' && mapping != "strict-rfc1459") r[i] = '^';
    }
    return r;
}

std::vector<std::string> splitText(const std::string& text, std::size_t maxBytes) {
    std::vector<std::string> out;
    if (maxBytes < 8) maxBytes = 8;
    std::size_t at = 0;
    while (at < text.size()) {
        if (text.size() - at <= maxBytes) {
            out.push_back(text.substr(at));
            break;
        }
        std::size_t cut = at + maxBytes;
        while (cut > at && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) --cut;  // not inside a character
        const std::size_t space = text.rfind(' ', cut);
        if (space != std::string::npos && space > at + maxBytes / 2) cut = space;
        out.push_back(text.substr(at, cut - at));
        at = cut;
        if (at < text.size() && text[at] == ' ') ++at;
    }
    return out;
}

void splitSource(const std::string& source, std::string& nick, std::string& user, std::string& host) {
    const std::size_t bang = source.find('!'), at = source.find('@');
    if (bang == std::string::npos && at == std::string::npos) {
        nick = source;
        user.clear();
        host.clear();
        return;
    }
    nick = source.substr(0, bang != std::string::npos ? bang : at);
    if (bang != std::string::npos) user = source.substr(bang + 1, at == std::string::npos ? std::string::npos : at - bang - 1);
    if (at != std::string::npos) host = source.substr(at + 1);
}

}  // namespace ircx
