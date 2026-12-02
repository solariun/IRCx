// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/irc/Mirc.cpp
//  Layer:  IRC protocol (text formatting)
//
//  What this file does
//  -------------------
//  Mirc.h, with the 99-colour table of modern.ircdocs.horse/formatting.
// ============================================================================
#include "irc/Mirc.h"

#include <cctype>
#include <cstdlib>

namespace ircx {

namespace {

const char* kColors[99] = {
    "ffffff", "000000", "00007f", "009300", "ff0000", "7f0000", "9c009c", "fc7f00", "ffff00", "00fc00", "009393", "00ffff", "0000fc", "ff00ff", "7f7f7f", "d2d2d2",
    "470000", "472100", "474700", "324700", "004700", "00472c", "004747", "002747", "000047", "2e0047", "470047", "47002a",
    "740000", "743a00", "747400", "517400", "007400", "007449", "007474", "004074", "000074", "4b0074", "740074", "740045",
    "b50000", "b56300", "b5b500", "7db500", "00b500", "00b571", "00b5b5", "0063b5", "0000b5", "7500b5", "b500b5", "b5006b",
    "ff0000", "ff8c00", "ffff00", "b2ff00", "00ff00", "00ffa0", "00ffff", "008cff", "0000ff", "a500ff", "ff00ff", "ff0098",
    "ff5959", "ffb459", "ffff71", "cfff60", "6fff6f", "65ffc9", "6dffff", "59b4ff", "5959ff", "c459ff", "ff66ff", "ff59bc",
    "ff9c9c", "ffd39c", "ffff9c", "e2ff9c", "9cff9c", "9cffdb", "9cffff", "9cd3ff", "9c9cff", "dc9cff", "ff9cff", "ff94d3",
    "000000", "131313", "282828", "363636", "4d4d4d", "656565", "818181", "9f9f9f", "bcbcbc", "e2e2e2", "ffffff"};

bool isHex(char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; }

// "[" -> "[[" so text is never read as a tag.
std::string escape(const std::string& s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        out += s[i];
        if (s[i] == '[') out += '[';
    }
    return out;
}

bool darkHex(const std::string& hex) {
    if (hex.size() != 6) return false;
    const long v = std::strtol(hex.c_str(), 0, 16);
    const int r = static_cast<int>((v >> 16) & 255), g = static_cast<int>((v >> 8) & 255), b = static_cast<int>(v & 255);
    return r * 299 + g * 587 + b * 114 < 40000;
}

}  // namespace

std::string mircColorHex(int index) { return index >= 0 && index < 99 ? kColors[index] : ""; }

std::vector<MircRun> parseMirc(const std::string& text) {
    std::vector<MircRun> runs;
    MircStyle st;
    std::string cur;
    auto flush = [&]() {
        if (cur.empty()) return;
        MircRun r;
        r.text = cur;
        r.style = st;
        runs.push_back(r);
        cur.clear();
    };
    const std::size_t n = text.size();
    std::size_t i = 0;
    while (i < n) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        switch (c) {
        case 0x02: flush(); st.bold = !st.bold; ++i; continue;
        case 0x1D: flush(); st.italic = !st.italic; ++i; continue;
        case 0x1F: flush(); st.underline = !st.underline; ++i; continue;
        case 0x1E: flush(); st.strike = !st.strike; ++i; continue;
        case 0x16: flush(); st.reverse = !st.reverse; ++i; continue;
        case 0x11: ++i; continue;
        case 0x0F: flush(); st = MircStyle(); ++i; continue;
        case 0x03: {
            flush();
            ++i;
            std::string a;
            while (i < n && a.size() < 2 && std::isdigit(static_cast<unsigned char>(text[i]))) a += text[i++];
            if (a.empty()) {
                st.fg = st.bg = -1;
                st.fgHex.clear();
                st.bgHex.clear();
                continue;
            }
            st.fg = std::atoi(a.c_str());
            st.fgHex.clear();
            if (st.fg > 98) st.fg = -1;
            if (i + 1 < n && text[i] == ',' && std::isdigit(static_cast<unsigned char>(text[i + 1]))) {
                ++i;
                std::string b;
                while (i < n && b.size() < 2 && std::isdigit(static_cast<unsigned char>(text[i]))) b += text[i++];
                st.bg = std::atoi(b.c_str());
                st.bgHex.clear();
                if (st.bg > 98) st.bg = -1;
            }
            continue;
        }
        case 0x04: {
            flush();
            ++i;
            if (i + 6 <= n && isHex(text[i]) && isHex(text[i + 1]) && isHex(text[i + 2]) && isHex(text[i + 3]) && isHex(text[i + 4]) && isHex(text[i + 5])) {
                st.fgHex = text.substr(i, 6);
                st.fg = -1;
                i += 6;
                if (i + 7 <= n && text[i] == ',' && isHex(text[i + 1])) {
                    st.bgHex = text.substr(i + 1, 6);
                    st.bg = -1;
                    i += 7;
                }
            } else {
                st.fgHex.clear();
                st.bgHex.clear();
            }
            continue;
        }
        default:
            if (c == '\t') cur += ' ';
            else if (c >= 0x20 || c >= 0x80) cur += static_cast<char>(c);
            ++i;
        }
    }
    flush();
    return runs;
}

std::string stripMirc(const std::string& text) {
    const std::vector<MircRun> runs = parseMirc(text);
    std::string out;
    for (std::size_t i = 0; i < runs.size(); ++i) out += runs[i].text;
    return out;
}

std::string mircToMarkup(const std::string& text) {
    const std::vector<MircRun> runs = parseMirc(text);
    std::string out;
    for (std::size_t i = 0; i < runs.size(); ++i) {
        const MircStyle& s = runs[i].style;
        if (s.plain()) {
            out += escape(runs[i].text);
            continue;
        }
        std::vector<std::string> open;
        if (s.bold) open.push_back("b");
        if (s.italic) open.push_back("i");
        if (s.underline) open.push_back("u");
        if (s.strike) open.push_back("s");
        const std::string fg = s.fg >= 0 ? mircColorHex(s.fg) : s.fgHex;
        const std::string bg = s.bg >= 0 ? mircColorHex(s.bg) : s.bgHex;
        bool reverse = s.reverse;
        std::string color = fg;
        if (!bg.empty()) {  // no background in the markup: show the background colour reversed
            color = bg;
            reverse = !reverse;
        } else if (!fg.empty() && darkHex(fg)) color = "dim";
        if (reverse) open.push_back("r");
        if (color == "dim") open.push_back("dim");
        else if (!color.empty()) open.push_back("#" + color);
        for (std::size_t k = 0; k < open.size(); ++k) out += "[" + open[k] + "]";
        out += escape(runs[i].text);
        for (std::size_t k = 0; k < open.size(); ++k) out += "[/]";
    }
    return out;
}

std::string encodeInput(const std::string& typed) {
    std::string out;
    const std::size_t n = typed.size();
    for (std::size_t i = 0; i < n; ++i) {
        if (typed[i] != '%' || i + 1 >= n) {
            out += typed[i];
            continue;
        }
        const char c = typed[i + 1];
        switch (c) {
        case '%': out += '%'; ++i; break;
        case 'B': out += '\x02'; ++i; break;
        case 'I': out += '\x1D'; ++i; break;
        case 'U': out += '\x1F'; ++i; break;
        case 'S': out += '\x1E'; ++i; break;
        case 'R': out += '\x16'; ++i; break;
        case 'O': out += '\x0F'; ++i; break;
        case 'C': {
            out += '\x03';
            ++i;
            std::size_t k = i + 1, d = 0;
            while (k < n && d < 2 && std::isdigit(static_cast<unsigned char>(typed[k]))) ++k, ++d;
            if (d && k + 1 < n && typed[k] == ',' && std::isdigit(static_cast<unsigned char>(typed[k + 1]))) {
                ++k;
                std::size_t e = 0;
                while (k < n && e < 2 && std::isdigit(static_cast<unsigned char>(typed[k]))) ++k, ++e;
            }
            out += typed.substr(i + 1, k - i - 1);
            i = k - 1;
            break;
        }
        default: out += '%';
        }
    }
    return out;
}

}  // namespace ircx
