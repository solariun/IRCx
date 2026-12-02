// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/ai/Assistant.cpp
//  Layer:  Services (the AI assistant inside the client)
//
//  What this file does
//  -------------------
//  Assistant.h: jobs, the tool loop, the bot, the /ai command.
// ============================================================================
#include "ai/Assistant.h"

#include <algorithm>
#include <chrono>

#include "irc/Mirc.h"
#include "util/Strings.h"

namespace ircx {

namespace {

Json msg(const std::string& role, const std::string& content) {
    Json m = Json::object();
    m.set("role", role).set("content", content);
    return m;
}

// Arguments arrive as a JSON string (OpenAI) or an object (some local servers).
Json toolArgs(const Json& fn) {
    const Json& a = fn["arguments"];
    if (a.isObject()) return a;
    std::string e;
    const Json j = Json::parse(a.str().empty() ? std::string("{}") : a.str(), e);
    return e.empty() ? j : Json::object();
}

std::string clip(const std::string& s, std::size_t n) { return s.size() <= n ? s : s.substr(0, n) + "..."; }

}  // namespace

Assistant::Assistant(Client& client, Tools& tools) : client_(client), tools_(tools), nextJob_(1), listenId_(0) {
    listenId_ = client_.listen([this](const ClientEvent& e) { onEvent(e); });
    registerCommands();
}

Assistant::~Assistant() {
    client_.unlisten(listenId_);
    for (std::size_t i = 0; i < jobs_.size(); ++i)
        if (jobs_[i]->pending.valid()) jobs_[i]->pending.wait();
}

AiConfig Assistant::config() const {
    const Settings& s = client_.settings();
    AiConfig c;
    c.baseUrl = s.get("ai.base_url");
    c.apiKey = s.get("ai.api_key");
    c.model = s.get("ai.model").empty() ? autoModel_ : s.get("ai.model");
    c.temperature = s.get("ai.temperature");
    c.timeout = std::max(5.0, s.getNum("ai.timeout"));
    return c;
}

std::string Assistant::modelInUse() const { return config().model; }

Json Assistant::systemMessage(const Request& r) const {
    Buffer* b = client_.buffer(r.bufferId);
    std::string where = b ? (b->server.empty() ? b->name : b->name + " on " + b->server) : std::string("the ircx window");
    Server* s = b ? const_cast<Client&>(client_).serverFor(*b) : 0;
    std::string text =
        "You are the assistant built into IRCx, a terminal IRC client. You can act on the client with the tools you are given: "
        "read windows (read_messages, search_messages), see servers, channels and users, send messages, join and part channels, "
        "run QBX BASIC scripts and change settings. Read before you summarise; never invent what people said. "
        "Answer briefly in plain text (no Markdown), a few short lines that fit IRC.";
    text += " Now: " + formatTime(wallClock(), "%Y-%m-%d %H:%M %Z") + ". The user is looking at " + where + ".";
    if (s) text += " On " + s->cfg.name + " the user's nick is " + s->nick + ".";
    if (!r.replyTarget.empty())
        text += " You are answering " + r.asker + " in the channel " + r.replyTarget + " as a bot: your answer is posted there" +
                (r.readOnly ? " and you may only read." : ".");
    const std::string extra = client_.settings().get("ai.system_prompt");
    if (!extra.empty()) text += " " + extra;
    return msg("system", text);
}

bool Assistant::allowed(const std::string& tool) const {
    const std::vector<std::string> only = split(client_.settings().get("ai.tool_list"), ',');
    if (only.empty()) return true;
    for (std::size_t i = 0; i < only.size(); ++i)
        if (trim(only[i]) == tool) return true;
    return false;
}

Json Assistant::toolSpecs(bool readOnly) const {
    Json out = Json::array();
    if (!client_.settings().getBool("ai.tools")) return out;
    const std::vector<const ToolDef*> ts = tools_.list(readOnly);
    for (std::size_t i = 0; i < ts.size(); ++i) {
        if (!allowed(ts[i]->name)) continue;
        Json fn = Json::object(), t = Json::object();
        fn.set("name", ts[i]->name).set("description", ts[i]->description).set("parameters", ts[i]->inputSchema);
        t.set("type", "function").set("function", fn);
        out.push(t);
    }
    return out;
}

void Assistant::show(int bufferId, LineKind kind, const std::string& text) {
    Buffer* b = client_.buffer(bufferId);
    client_.echo(b ? *b : client_.system(), kind, text, kind == LineKind::Ai ? "ai" : std::string());
}

int Assistant::ask(const Request& r, std::string* error) {
    if (trim(r.prompt).empty()) {
        if (error) *error = "ask something: /ai QUESTION";
        return 0;
    }
    if (jobs_.size() >= 4) {
        if (error) *error = "the assistant is busy (4 questions waiting)";
        return 0;
    }
    std::unique_ptr<Job> j(new Job);
    j->id = nextJob_++;
    j->req = r;
    j->steps = 0;
    j->toolsOff = false;
    j->messages = Json::array();
    j->messages.push(systemMessage(r));
    const Json& past = history_[r.bufferId];
    for (std::size_t i = 0; i < past.size(); ++i) j->messages.push(past[i]);
    j->messages.push(msg("user", r.prompt));
    Job& ref = *j;
    jobs_.push_back(std::move(j));
    start(ref);
    return ref.id;
}

void Assistant::start(Job& j) {
    const AiConfig cfg = config();
    const Json messages = j.messages;
    const Json tools = j.toolsOff ? Json::array() : toolSpecs(j.req.readOnly);
    j.pending = std::async(std::launch::async, [cfg, messages, tools]() {
        Result r;
        AiConfig c = cfg;
        if (c.model.empty()) {
            std::vector<std::string> ms;
            if (!aiListModels(c, ms, r.error)) {
                r.ok = false;
                r.error = "no model set (ai.model) and none listed: " + r.error;
                return r;
            }
            c.model = ms[0];
        }
        r.model = c.model;
        r.ok = aiChat(c, messages, tools, r.message, r.error);
        return r;
    });
}

void Assistant::finish(Job& j, const std::string& text, bool ok) {
    if (ok) {
        // remember the exchange (without tool traffic) for follow-ups
        Json& h = history_[j.req.bufferId];
        if (!h.isArray()) h = Json::array();
        h.push(msg("user", j.req.prompt));
        h.push(msg("assistant", text));
        while (h.size() > 12) {
            Json rest = Json::array();
            for (std::size_t i = 2; i < h.size(); ++i) rest.push(h[i]);
            h = rest;
        }
    }
    if (!j.req.replyTarget.empty()) {
        std::string e;
        const std::vector<std::string> rows = split(ok ? text : "sorry, " + text, '\n');
        const int maxLines = std::max(1, client_.settings().getInt("ai.bot_max_lines"));
        int sent = 0;
        for (std::size_t i = 0; i < rows.size() && sent < maxLines; ++i) {
            if (trim(rows[i]).empty()) continue;
            client_.say(j.req.server, j.req.replyTarget, (sent == 0 && !j.req.asker.empty() ? j.req.asker + ": " : std::string()) + rows[i], e);
            ++sent;
        }
    } else show(j.req.bufferId, ok ? LineKind::Ai : LineKind::Error, ok ? text : "ai: " + text);
    if (onDone) onDone(j.id, text, ok);
}

bool Assistant::step(Job& j, const Result& r) {
    if (!r.ok) {
        const std::string l = lower(r.error);
        if (!j.toolsOff && j.steps == 0 && (l.find("tool") != std::string::npos || l.find("function") != std::string::npos)) {
            j.toolsOff = true;  // a model without function calling: ask again without tools
            show(j.req.bufferId, LineKind::Info, "ai: the model does not take tools (" + clip(r.error, 120) + "), asking without them");
            start(j);
            return true;
        }
        finish(j, r.error, false);
        return false;
    }
    if (!r.model.empty() && client_.settings().get("ai.model").empty()) autoModel_ = r.model;
    const Json& calls = r.message["tool_calls"];
    if (!calls.isArray() || !calls.size()) {
        std::string text = trim(r.message["content"].str());
        if (text.empty()) text = "(no answer)";
        finish(j, text, true);
        return false;
    }
    if (++j.steps > std::max(1, client_.settings().getInt("ai.max_steps"))) {
        finish(j, "stopped after " + std::to_string(j.steps - 1) + " tool rounds (ai.max_steps)", false);
        return false;
    }
    Json assistant = Json::object();
    assistant.set("role", "assistant").set("content", r.message["content"].isString() ? r.message["content"] : Json("")).set("tool_calls", calls);
    j.messages.push(assistant);
    for (std::size_t i = 0; i < calls.size(); ++i) {
        const Json& fn = calls[i]["function"];
        const std::string name = fn["name"].str();
        const Json args = toolArgs(fn);
        if (j.req.replyTarget.empty()) show(j.req.bufferId, LineKind::Info, "ai -> " + name + " " + clip(args.dump(), 160));
        ToolResult res;
        if (allowed(name)) res = tools_.call(name, args, j.req.readOnly);
        else {
            res.isError = true;
            res.text = name + " is not offered (ai.tool_list)";
        }
        Json t = Json::object();
        t.set("role", "tool").set("tool_call_id", calls[i]["id"].str("call_" + std::to_string(i))).set("name", name);
        t.set("content", res.isError ? "error: " + res.text : clip(res.text, 24000));
        j.messages.push(t);
    }
    start(j);
    return true;
}

void Assistant::process(double) {
    for (std::size_t i = 0; i < jobs_.size();) {
        Job& j = *jobs_[i];
        if (j.pending.valid() && j.pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            const Result r = j.pending.get();
            if (!step(j, r)) {
                jobs_.erase(jobs_.begin() + static_cast<long>(i));
                continue;
            }
        }
        ++i;
    }
}

bool Assistant::models(std::vector<std::string>& out, std::string& error) { return aiListModels(config(), out, error); }

bool Assistant::askNow(const std::string& prompt, std::string& answer, std::string& error, std::vector<std::string>* trace) {
    Request r;
    r.prompt = prompt;
    r.bufferId = client_.system().id;
    AiConfig cfg = config();
    if (cfg.model.empty()) {
        std::vector<std::string> ms;
        if (!aiListModels(cfg, ms, error)) return false;
        cfg.model = autoModel_ = ms[0];
    }
    Json messages = Json::array();
    messages.push(systemMessage(r));
    messages.push(msg("user", prompt));
    bool toolsOff = false;
    for (int steps = 0;; ++steps) {
        Json m;
        if (!aiChat(cfg, messages, toolsOff ? Json::array() : toolSpecs(false), m, error)) {
            const std::string l = lower(error);
            if (!toolsOff && steps == 0 && (l.find("tool") != std::string::npos || l.find("function") != std::string::npos)) {
                toolsOff = true;
                if (trace) trace->push_back("(the model refused tools: " + clip(error, 120) + "; asking without them)");
                --steps;
                continue;
            }
            return false;
        }
        const Json& calls = m["tool_calls"];
        if (!calls.isArray() || !calls.size()) {
            answer = trim(m["content"].str());
            return true;
        }
        if (steps >= std::max(1, client_.settings().getInt("ai.max_steps"))) {
            error = "stopped after " + std::to_string(steps) + " tool rounds";
            return false;
        }
        Json a = Json::object();
        a.set("role", "assistant").set("content", m["content"].isString() ? m["content"] : Json("")).set("tool_calls", calls);
        messages.push(a);
        for (std::size_t i = 0; i < calls.size(); ++i) {
            const Json& fn = calls[i]["function"];
            const Json args = toolArgs(fn);
            ToolResult res;
            if (allowed(fn["name"].str())) res = tools_.call(fn["name"].str(), args);
            else {
                res.isError = true;
                res.text = fn["name"].str() + " is not offered (ai.tool_list)";
            }
            if (trace) trace->push_back(fn["name"].str() + " " + args.dump() + " -> " + clip(res.text, 200) + (res.isError ? " (error)" : ""));
            Json t = Json::object();
            t.set("role", "tool").set("tool_call_id", calls[i]["id"].str("call_" + std::to_string(i))).set("name", fn["name"].str());
            t.set("content", res.isError ? "error: " + res.text : clip(res.text, 24000));
            messages.push(t);
        }
    }
}

void Assistant::onEvent(const ClientEvent& e) {
    if (e.type != ClientEvent::Text || e.self || !client_.settings().getBool("ai.bot")) return;
    const std::string trigger = client_.settings().get("ai.bot_trigger");
    const std::string text = stripMirc(e.text);
    if (trigger.empty() || !startsWith(lower(text), lower(trigger))) return;
    const std::string question = trim(text.substr(trigger.size()));
    if (question.empty() || (text.size() > trigger.size() && text[trigger.size()] != ' ' && text[trigger.size()] != ':' && text[trigger.size()] != ',')) return;
    for (std::size_t i = 0; i < jobs_.size(); ++i)
        if (iequals(jobs_[i]->req.replyTarget, e.target) && iequals(jobs_[i]->req.server, e.server)) {
            std::string err;
            client_.say(e.server, e.target, e.nick + ": busy with the last question, a moment", err);
            return;
        }
    bool admin = false;
    const std::vector<std::string> masks = split(client_.settings().get("ai.bot_admins"), ',');
    for (std::size_t i = 0; i < masks.size(); ++i) {
        std::string m = trim(masks[i]);
        if (m.empty()) continue;
        if (m.find('!') == std::string::npos && m.find('@') == std::string::npos) m += "!*@*";
        admin = admin || wildMatch(e.nick + "!" + e.userhost, m);
    }
    Request r;
    r.prompt = question;
    r.bufferId = e.bufferId;
    r.readOnly = !admin;
    r.replyTarget = e.target;
    r.server = e.server;
    r.asker = e.nick;
    std::string err;
    if (!ask(r, &err)) client_.say(e.server, e.target, e.nick + ": " + err, err);
}

void Assistant::registerCommands() {
    Assistant* self = this;
    Client& c = client_;
    c.addCommand("ai", "/ai QUESTION | models | model [NAME] | clear | status | bot on|off",
                 "ask the AI assistant (it can use the client's tools: /ai summarize #channel)", [self, &c](Buffer& w, const std::string& args) {
        auto fail = [](const std::string& m) {
            Client::CommandError ce;
            ce.message = m;
            throw ce;
        };
        const std::vector<std::string> a = words(args, 2);
        const std::string sub = a.empty() ? std::string() : lower(a[0]);
        std::string e;
        if (sub == "models") {
            const int id = w.id;
            const AiConfig cfg = self->config();
            // a short blocking call: listing models answers at once or fails fast
            std::vector<std::string> ms;
            if (!aiListModels(cfg, ms, e)) fail("ai: " + e + " (" + cfg.baseUrl + ")");
            Buffer* b = c.buffer(id);
            c.echo(b ? *b : c.system(), LineKind::Info, "models at " + cfg.baseUrl + ": " + ircx::join(ms, ", "));
            return;
        }
        if (sub == "model") {
            if (a.size() < 2) {
                c.echo(w, LineKind::Info, "model: " + (self->modelInUse().empty() ? std::string("(the first the server lists)") : self->modelInUse()));
                return;
            }
            if (!c.settings().set("ai.model", a[1], e) || !c.settings().save(e)) fail(e);
            c.echo(w, LineKind::Info, "ai.model = " + a[1]);
            return;
        }
        if (sub == "clear") {
            self->clear(w.id);
            c.echo(w, LineKind::Info, "ai: this window's conversation forgotten");
            return;
        }
        if (sub == "status") {
            c.echo(w, LineKind::Info, "ai: " + c.settings().get("ai.base_url") + ", model " + (self->modelInUse().empty() ? std::string("(auto)") : self->modelInUse()) +
                                          ", tools " + (c.settings().getBool("ai.tools") ? "on" : "off") + ", bot " + (c.settings().getBool("ai.bot") ? "on (" + c.settings().get("ai.bot_trigger") + ")" : std::string("off")) +
                                          (self->busy() ? ", thinking" : ""));
            return;
        }
        if (sub == "bot" && a.size() > 1 && (lower(a[1]) == "on" || lower(a[1]) == "off")) {
            if (!c.settings().set("ai.bot", lower(a[1]) == "on" ? "yes" : "no", e) || !c.settings().save(e)) fail(e);
            c.echo(w, LineKind::Info, "ai bot " + lower(a[1]) + " (trigger \"" + c.settings().get("ai.bot_trigger") + "\", admins: " +
                                          (c.settings().get("ai.bot_admins").empty() ? std::string("none") : c.settings().get("ai.bot_admins")) + ")");
            return;
        }
        if (trim(args).empty()) fail("/ai QUESTION | models | model NAME | clear | status | bot on|off");
        Request r;
        r.prompt = trim(args);
        r.bufferId = w.id;
        c.echo(w, LineKind::Ai, r.prompt, "you");
        if (!self->ask(r, &e)) fail(e);
    }, "AI");
}

}  // namespace ircx
