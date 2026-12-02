// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/script/ScriptHost.h
//  Layer:  Scripting (QBX, through the qbx submodule's Core11 engine)
//
//  What this file does
//  -------------------
//  IRC scripts in QBX BASIC.  Each script file gets its own qbx11::Vm with
//  the IRC natives (README, "Scripting reference"):
//
//    statements  SAY MSG ACTION NOTICE CTCP JOIN PART TOPIC KICK MODE NICK
//                RAW COMMAND ECHO USE ALIAS UNALIAS SETTING.SET
//    functions   NICK$ SERVER$ WINDOW$ SERVERS CHANNELS USERS ISON ISOP
//                ISVOICE USERPREFIX$ TOPIC$ CONNECTED SETTING$ STRIP$ COLOR$
//    constants   BOLD$ ITALIC$ UNDERLINE$ REVERSE$ RESET$ VERSION$
//
//  Client events become QBX events: a script writes
//      ON TEXT CALL OnText          ' SUB OnText(server$, channel$, nick$, text$)
//      EVERY 60000 CALL Hourly      ' timers, from the engine
//      ALIAS "hello", "SayHello"    ' /hello ARGS -> SUB SayHello(args$, window$)
//  Handlers run on the client's thread as each event arrives, with the
//  event's server as the default for commands (USE changes it).  Every call
//  runs under a statement budget (script.budget); errors and PRINT go to the
//  window the event came from (else the ircx window).  A script's own
//  messages raise OWN, not TEXT, and events raised by a handler's own
//  actions are not fed back more than 4 deep.
//
//  Commands added to the client: /script (load, unload, reload, list,
//  natives), /eval CODE (a console Vm that keeps its variables; MCP's
//  run_script uses it too).
// ============================================================================
#ifndef IRCX_SCRIPT_SCRIPTHOST_H
#define IRCX_SCRIPT_SCRIPTHOST_H

#include <memory>
#include <string>
#include <vector>

#include "irc/Client.h"
#include "net/Socket.h"
#include "qbx/core11.h"

namespace ircx {

class ScriptHost : public net::Pollable {
public:
    explicit ScriptHost(Client& client);
    ~ScriptHost();

    // Loads a file (a path, or a name in script.dir; ".bas" may be left out),
    // runs its top level, then SETUP when it has one.  Loading a name again
    // replaces the old one.
    bool load(const std::string& file, std::string& error);
    bool loadSource(const std::string& name, const std::string& source, std::string& error);
    bool unload(const std::string& name);
    bool reload(const std::string& name, std::string& error);
    std::vector<std::string> names() const;
    std::string pathOf(const std::string& name) const;
    // Every *.bas in script.dir (when script.autoload); returns how many loaded.
    int autoload();
    // Runs code in the console Vm; *output gets what it PRINTed.
    bool eval(const std::string& code, std::string& output, std::string& error);
    // Natives with their help (for /script natives, the README, MCP).
    std::vector<qbx11::Vm::NativeInfo> natives() const;

    void pollFds(std::vector<pollfd>&) {}
    void process(double now);

private:
    struct Script {
        std::string name, path;
        std::unique_ptr<qbx11::Vm> vm;
        std::vector<std::string> aliases;
        std::string* capture;  // eval: PRINT goes here
        Script() : capture(0) {}
    };
    void install(Script& s);
    void onEvent(const ClientEvent& e);
    void report(Script& s, const std::string& error);
    Server* contextServer();
    Buffer& contextWindow();
    void registerCommands();
    Script* find(const std::string& name);

    Client& client_;
    std::vector<std::unique_ptr<Script> > scripts_;
    std::unique_ptr<Script> console_;
    int listenId_;
    int depth_;
    std::string ctxServer_;
    int ctxWindow_;
};

}  // namespace ircx

#endif
