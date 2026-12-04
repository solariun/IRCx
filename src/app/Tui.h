// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/app/Tui.h
//  Layer:  Program (the terminal interface)
//
//  What this file does
//  -------------------
//  ircx's terminal interface, made of Graphicx widgets only (the program
//  draws nothing itself: make check-no-render):
//    - a toolbar (Servers, Windows, AI, Settings, Help, Quit menus);
//    - the topic bar (mIRC colours shown), the window list (activity and
//      highlights coloured, numbers for Alt+1..9), the chat (time stamps,
//      nick colours, mIRC colours and formatting, highlights, scroll back
//      with PgUp / PgDn and the wheel), the nick list of a channel;
//    - the input line: history (Up / Down), Tab completion of nicks,
//      channels, commands and settings, %B %C %U ... for formatting;
//    - the status bar: server, nick, lag, away, the window's modes, notices;
//    - pages: settings (F2, a form bound to the settings: Apply saves) and
//      help (F1: every command and key).
//  Tui is built on an App so the tests can drive it in a TestScreen;
//  runTui() runs it full screen.
// ============================================================================
#ifndef IRCX_APP_TUI_H
#define IRCX_APP_TUI_H

#include <memory>
#include <string>

#include <graphicx/tui.h>

#include "runtime/Ircx.h"

namespace ircx {

class Tui {
public:
    Tui(gfx::ui::App& app, Ircx& ircx);
    ~Tui();
    // Network, scripts, AI, then the widgets from the client's state.
    void tick();
    // The page shown: 0 chat, 1 settings, 2 help.
    int page() const;
    void showPage(int p);
    // The settings page's Apply button: its fields to the settings, saved.
    void applySettings();
    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

// Runs the interface full screen until /quit, Ctrl+Q or Ctrl+C.
int runTui(Ircx& ircx, bool trueColor = true);

}  // namespace ircx

#endif
