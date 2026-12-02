// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/ai/Assistant.h
//  Layer:  Services (the AI assistant inside the client)
//
//  What this file does
//  -------------------
//  An assistant on an OpenAI-compatible server that can use the client's
//  tools (the same ones MCP offers) by function calling:
//
//    /ai summarize #channel      ask; it reads the channel with read_messages,
//    /ai say hi to bob           acts with send_message, ... and answers in
//                                the window ("ai" lines)
//    /ai models | model NAME | clear | status | bot on|off
//    admin bot (ai.bot = yes)    "!ai QUESTION" in a channel is answered in
//                                the channel; people matching ai.bot_admins
//                                get every tool, others read-only ones
//
//  Each question is a job: the HTTP request runs on a worker thread
//  (std::async) so the interface never waits; process() (main loop)
//  collects the answer, runs the tool calls on the client's thread, sends
//  the next request, up to ai.max_steps rounds.  Each window keeps the last
//  exchanges so follow-up questions work (/ai clear forgets).  A server
//  that refuses tools is asked again without them.
// ============================================================================
#ifndef IRCX_AI_ASSISTANT_H
#define IRCX_AI_ASSISTANT_H

#include <future>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "ai/OpenAi.h"
#include "irc/Client.h"
#include "net/Socket.h"
#include "tools/Tools.h"

namespace ircx {

class Assistant : public net::Pollable {
public:
    Assistant(Client& client, Tools& tools);
    ~Assistant();

    struct Request {
        std::string prompt;
        int bufferId;            // where the answer goes (and whose history)
        bool readOnly;           // read-only tools only
        std::string replyTarget; // bot: the channel the answer is sent to
        std::string server;
        std::string asker;       // bot: who asked
        Request() : bufferId(0), readOnly(false) {}
    };
    // Starts a job; returns its id (0 when refused, the reason in *error).
    int ask(const Request& r, std::string* error = 0);
    bool busy() const { return !jobs_.empty(); }
    AiConfig config() const;
    std::string modelInUse() const;
    void clear(int bufferId) { history_.erase(bufferId); }

    // Blocking, for the command line (ircx ai ...): the whole tool loop on
    // this thread.  *trace gets one line per tool call.
    bool askNow(const std::string& prompt, std::string& answer, std::string& error, std::vector<std::string>* trace = 0);
    bool models(std::vector<std::string>& out, std::string& error);

    void pollFds(std::vector<pollfd>&) {}
    void process(double now);
    // Called when a job finishes (tests, the TUI).
    std::function<void(int job, const std::string& answer, bool ok)> onDone;

private:
    struct Result {
        bool ok;
        Json message;
        std::string error, model;
    };
    struct Job {
        int id;
        Request req;
        Json messages;
        int steps;
        bool toolsOff;
        std::future<Result> pending;
    };
    Json systemMessage(const Request& r) const;
    Json toolSpecs(bool readOnly) const;
    bool allowed(const std::string& tool) const;  // ai.tool_list
    void start(Job& j);
    bool step(Job& j, const Result& r);  // false when the job is over
    void finish(Job& j, const std::string& text, bool ok);
    void onEvent(const ClientEvent& e);
    void registerCommands();
    void show(int bufferId, LineKind kind, const std::string& text);

    Client& client_;
    Tools& tools_;
    std::vector<std::unique_ptr<Job> > jobs_;
    std::map<int, Json> history_;  // per window: earlier user / assistant messages
    std::string autoModel_;
    int nextJob_, listenId_;
};

}  // namespace ircx

#endif
