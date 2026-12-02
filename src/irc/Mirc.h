// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/irc/Mirc.h
//  Layer:  IRC protocol (text formatting)
//
//  What this file does
//  -------------------
//  mIRC formatting codes, the de-facto standard on IRC:
//      ^B bold (0x02)  ^] italic (0x1D)  ^_ underline (0x1F)  ^^ strike (0x1E)
//      ^V reverse (0x16)  ^O reset (0x0F)  ^Q monospace (0x11, ignored)
//      ^C fg[,bg] colours 0-98 (0x03)   ^D RRGGBB[,RRGGBB] hex colours (0x04)
//  parseMirc() turns them into styled runs; mircToMarkup() into Graphicx
//  RichText markup (text escaped, so nothing a sender writes is read as a
//  tag); stripMirc() into plain text (logs, the AI, search).  A background
//  colour is shown by reversing the run (the markup has no background);
//  black text with no background is shown dim so it stays readable on dark
//  themes.  encodeInput() turns what a user types (%B %C4,1 %I %U %R %S %O,
//  %% for a %) into the codes.
// ============================================================================
#ifndef IRCX_IRC_MIRC_H
#define IRCX_IRC_MIRC_H

#include <string>
#include <vector>

namespace ircx {

struct MircStyle {
    bool bold, italic, underline, strike, reverse;
    int fg, bg;                // 0-98, -1 none
    std::string fgHex, bgHex;  // "rrggbb" from ^D (used when fg / bg is -1)
    MircStyle() : bold(false), italic(false), underline(false), strike(false), reverse(false), fg(-1), bg(-1) {}
    bool plain() const { return !bold && !italic && !underline && !strike && !reverse && fg < 0 && bg < 0 && fgHex.empty() && bgHex.empty(); }
};

struct MircRun {
    std::string text;
    MircStyle style;
};

std::vector<MircRun> parseMirc(const std::string& text);
std::string stripMirc(const std::string& text);
std::string mircToMarkup(const std::string& text);
// "rrggbb" of mIRC colour 0-98 ("" when out of range).
std::string mircColorHex(int index);
std::string encodeInput(const std::string& typed);

}  // namespace ircx

#endif
