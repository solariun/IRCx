// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/irc/Client.h
//  Layer:  IRC client engine (no interface)
//
//  What this file does
//  -------------------
//  The whole IRC client without a screen: the TUI, the headless daemon, the
//  MCP server, the scripts and the AI assistant all drive this one object.
//
//    Server   one connection: registration (PASS, CAP LS 302, NICK, USER),
//             IRCv3 (multi-prefix, server-time, away-notify, cap-notify,
//             SASL PLAIN), nick collisions, PING / lag, reconnect with
//             back-off, a send queue with flood control, ISUPPORT.
//    Buffer   a window: the "ircx" system window, one status window per
//             server, channels (users with prefixes, topic, modes), queries
//             and DCC chats ("=nick"); lines with time, kind, sender,
//             highlight; unread and highlight counts; scrollback limit.
//    Client   servers and buffers; every IRC message handled (Protocol.cpp);
//             the command line: "/cmd args" or text for the window
//             (Commands.cpp, every command has usage and help); CTCP
//             (VERSION, PING, TIME, CLIENTINFO, ACTION); DCC CHAT (Dcc.cpp);
//             ignore masks, highlights, away, logs (one file per window),
//             search of the scrollback; events for scripts and the AI.
//
//  The client is a net::Pollable: the main loop polls its sockets and calls
//  process(), which reads, writes, runs timers and reconnects.  Nothing
//  blocks except name resolution when a connection starts.
// ============================================================================
#ifndef IRCX_IRC_CLIENT_H
#define IRCX_IRC_CLIENT_H

#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "config/Settings.h"
#include "irc/Message.h"
#include "net/Socket.h"

namespace ircx {

enum class LineKind { Message, Action, Notice, Join, Part, Quit, Kick, Nick, Mode, Topic, Info, Error, Ctcp, Ai };
const char* lineKindName(LineKind k);

struct Line {
    double time;      // seconds since 1970 (server-time when the server sent it)
    LineKind kind;
    std::string nick;  // who said it (empty for server text)
    std::string prefix;  // their channel prefix ("@") when the line was added
    std::string text;  // with mIRC codes
    bool self;         // we said it
    bool highlight;    // our nick or a highlight word
    Line() : time(0), kind(LineKind::Info), self(false), highlight(false) {}
};

enum class BufferKind { System, Status, Channel, Query, Dcc, Special };
const char* bufferKindName(BufferKind k);

struct User {
    std::string nick, prefixes, user, host;
    bool away;
    User() : away(false) {}
    char prefix() const { return prefixes.empty() ? 0 : prefixes[0]; }
};

class Buffer {
public:
    Buffer() : id(0), kind(BufferKind::Status), topicTime(0), joined(false), unread(0), highlights(0), version(0), added(0) {}
    int id;
    BufferKind kind;
    std::string server;  // "" for the system and special windows
    std::string name;    // "#chan", "nick", "=nick" (DCC), the server name (status)
    std::deque<Line> lines;
    std::string topic, topicBy, modes;
    double topicTime;
    std::map<std::string, User> users;  // by case-folded nick
    bool joined;
    int unread, highlights;  // since the window was last shown
    unsigned long version;   // changes with every change (lines, users, topic)
    unsigned long added;     // lines ever added (lines.size() + dropped ones)
    // Users sorted by prefix rank, then nick.
    std::vector<User> sortedUsers(const ISupport& is) const;
    const User* user(const std::string& nick, const std::string& casemap) const;
    std::string title() const;  // "#chan", "nick", "libera" ...
};

struct ServerConfig {
    std::string name, host, nick, altnick, user, realname, password, saslUser, saslPassword, perform;
    std::vector<std::string> autojoin;  // "#chan" or "#chan key"
    int port;
    bool autoconnect;
    ServerConfig() : port(6667), autoconnect(false) {}
};

enum class ServerState { Disconnected, Connecting, Registering, Connected };
const char* serverStateName(ServerState s);

class Server {
public:
    Server() : state(ServerState::Disconnected), nickTries(0), capDone(false), saslActive(false), away(false), lastRecv(0), pingSentAt(0), lag(-1),
               reconnectAt(0), reconnectDelay(10), wantConnected(false), tokens(5), lastRefill(0), connectedAt(0) {}
    ServerConfig cfg;
    ServerState state;
    net::LineConn conn;
    std::string nick;  // our nick on this server
    ISupport isupport;
    std::set<std::string> capsAvailable, capsEnabled;
    int nickTries;
    bool capDone, saslActive;
    bool away;
    std::string awayMessage;
    double lastRecv, pingSentAt, lag;
    double reconnectAt, reconnectDelay;
    bool wantConnected;  // reconnect when dropped
    std::deque<std::string> queue;  // lines waiting for flood control
    double tokens, lastRefill;
    double connectedAt;
    std::string lastError;
    std::string casemap() const { return isupport.caseMapping; }
    std::string fold(const std::string& s) const { return casefold(s, isupport.caseMapping); }
    bool connected() const { return state == ServerState::Connected; }
};

struct ClientEvent {
    enum Type { Text, Query, Action, Notice, Join, Part, Quit, Kick, Nick, Topic, Mode, Invite, Ctcp, CtcpReply, Connect, Disconnect, Own, Numeric, DccChat };
    Type type;
    std::string server, target, nick, userhost, text, extra;
    bool self;
    int bufferId;
    ClientEvent() : type(Text), self(false), bufferId(0) {}
};
const char* eventTypeName(ClientEvent::Type t);

struct Dcc {
    enum State { Offering, Offered, Connecting, Open, Closed };
    int id;
    std::string server, nick, ip;
    int port, listenFd;
    State state;
    net::LineConn conn;
    double created;
    int bufferId;
    Dcc() : id(0), port(0), listenFd(-1), state(Closed), created(0), bufferId(0) {}
};

class Client : public net::Pollable {
public:
    explicit Client(Settings& settings);
    ~Client();
    Settings& settings() { return settings_; }

    // ---- servers
    // Creates a Server for every [server.NAME] section (not connected).
    void loadServers();
    ServerConfig configFor(const std::string& name) const;
    Server* server(const std::string& name);
    std::vector<Server*> servers();
    Server& addServer(const ServerConfig& cfg);  // replaces one of the same name (disconnecting it)
    bool connect(const std::string& name, std::string& error);
    void disconnect(const std::string& name, const std::string& reason);
    void connectAutomatic();
    void quitAll(const std::string& reason);
    // The server a window belongs to; for the system window the only
    // connected server, if there is exactly one.
    Server* serverFor(const Buffer& b);

    // ---- windows
    std::vector<Buffer*> buffers();  // in display order: system, then each server's status, channels, queries
    Buffer* buffer(int id);
    Buffer* find(const std::string& server, const std::string& name);
    Buffer& system() { return *buffers_[0]; }
    Buffer& status(const std::string& server);
    Buffer& open(const std::string& server, const std::string& name, BufferKind kind);
    Buffer& current();
    void setCurrent(int id);
    bool close(int id);  // not the system window; parts a channel
    std::function<void(int id)> onCurrentChanged;
    // Every line added to any window (the headless mode prints them).
    std::function<void(const Buffer&, const Line&)> onLine;
    // Lines into a window (logged; scripts and the TUI see them).
    void addLine(Buffer& b, const Line& l);
    void echo(Buffer& b, LineKind kind, const std::string& text, const std::string& nick = std::string());
    void info(const std::string& text) { echo(current(), LineKind::Info, text); }
    void error(const std::string& text) { echo(current(), LineKind::Error, text); }
    // Replies to commands go to the current window when it is on that server, else its status window.
    Buffer& replyBuffer(Server& s);

    // ---- sending
    void sendRaw(Server& s, const std::string& line, bool now = false);
    bool say(const std::string& server, const std::string& target, const std::string& text, std::string& error);
    bool action(const std::string& server, const std::string& target, const std::string& text, std::string& error);
    bool notice(const std::string& server, const std::string& target, const std::string& text, std::string& error);
    bool join(const std::string& server, const std::string& channel, const std::string& key, std::string& error);
    bool part(const std::string& server, const std::string& channel, const std::string& reason, std::string& error);
    bool ctcp(const std::string& server, const std::string& target, const std::string& command, const std::string& args, std::string& error);

    // ---- the command line
    // "/command args", "//text" (sends "/text"), or text for the window.
    // Errors are shown in the window and returned in *error.
    bool execute(const std::string& input, Buffer& where, std::string* error = 0);
    typedef std::function<void(Buffer& where, const std::string& args)> CommandFn;
    struct Command {
        std::string name, usage, help, group;
        CommandFn run;
    };
    // Adds (or replaces) a command; group: "IRC", "Windows", "Scripts", "AI" ...
    void addCommand(const std::string& name, const std::string& usage, const std::string& help, CommandFn run, const std::string& group = "IRC");
    void removeCommand(const std::string& name);
    const Command* command(const std::string& name) const;
    const std::vector<Command>& commands() const { return commands_; }
    // Throws CommandError from a CommandFn to report misuse.
    struct CommandError {
        std::string message;
    };
    std::string helpText() const;  // every command, grouped

    // ---- events (scripts, the AI bot)
    int listen(std::function<void(const ClientEvent&)> fn);
    void unlisten(int id);
    // ---- everything else
    bool ignored(const std::string& source) const;  // nick!user@host against ircx.ignore
    bool isHighlight(const Server& s, const std::string& text) const;
    struct Hit {
        int bufferId;
        Line line;
    };
    // Lines containing `text` (case-insensitive, codes stripped), oldest first.
    std::vector<Hit> search(const std::string& text, int onlyBuffer = 0, std::size_t limit = 500) const;
    std::string logPath(const Buffer& b) const;
    // Formats a line as plain text "[hh:mm] <nick> text" (logs, MCP, the AI).
    std::string plainLine(const Line& l, bool withDate = false) const;

    // ---- DCC CHAT
    bool dccChat(const std::string& server, const std::string& nick, std::string& error);
    bool dccAccept(const std::string& nick, std::string& error);
    bool dccClose(const std::string& nick);
    std::vector<const Dcc*> dccs() const;

    // ---- the main loop
    void pollFds(std::vector<pollfd>& fds);
    void process(double now);
    // Monotonic time used for timers (tests may move it).
    std::function<double()> clock;
    double now() const;
    bool quitRequested() const { return quitRequested_; }
    void requestQuit() { quitRequested_ = true; }
    std::function<void()> onQuit;  // /quit was typed (the program stops its loop)

    // Handles one line from a server as if it had arrived (tests, replays).
    void handleLine(Server& s, const std::string& line);

private:
    Client(const Client&);
    Client& operator=(const Client&);
    void emit(const ClientEvent& e);
    void registerCommands();
    void handleMessage(Server& s, const Message& m);
    void handleCap(Server& s, const Message& m);
    void handlePrivmsg(Server& s, const Message& m, bool notice);
    void handleCtcp(Server& s, const Message& m, const std::string& target, const std::string& cmd, const std::string& args, bool reply);
    void handleMode(Server& s, const Message& m);
    void handleNumeric(Server& s, const Message& m);
    void registered(Server& s);
    void connectionLost(Server& s, const std::string& why);
    void startRegistration(Server& s);
    void tryNextNick(Server& s);
    void flushQueue(Server& s, double now);
    void serverTimers(Server& s, double now);
    void sendText(Server& s, const std::string& command, const std::string& target, const std::string& text);
    double lineTime(const Message& m) const;
    Buffer& targetBuffer(Server& s, const std::string& target, const std::string& from);
    void removeUserEverywhere(Server& s, const std::string& nick, std::vector<int>* touched);
    void dccOffer(Server& s, const Message& m, const std::string& args);
    void dccProcess(double now);
    Buffer& dccBuffer(Dcc& d);
    Dcc* dccFor(const std::string& nick);
    void writeLog(const Buffer& b, const Line& l);

    Settings& settings_;
    std::vector<std::unique_ptr<Server> > servers_;
    std::vector<std::unique_ptr<Buffer> > buffers_;
    std::vector<std::unique_ptr<Dcc> > dccs_;
    std::vector<Command> commands_;
    std::vector<std::pair<int, std::function<void(const ClientEvent&)> > > listeners_;
    int nextBuffer_, nextListener_, nextDcc_, current_;
    bool quitRequested_;
    std::map<std::string, std::FILE*> logs_;
};

}  // namespace ircx

#endif
