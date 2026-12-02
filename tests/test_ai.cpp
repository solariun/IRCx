// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   tests/test_ai.cpp
//  Layer:  Tests
//
//  What this file does
//  -------------------
//  The OpenAI-compatible client and the assistant against a fake API
//  server (our own HttpServer on a thread): /v1/models, chat completions
//  with a tool call that the assistant runs (read_messages on a real
//  channel of FakeIrcd) and the final answer, arguments given as a string
//  or an object, chunked answers, a model without tools (asked again
//  without), HTTP errors, an unreachable server, the tool-round limit, the
//  blocking askNow, and the channel bot (read-only tools for strangers,
//  every tool for admins, the answer posted in the channel).
// ============================================================================
#include <atomic>
#include <mutex>
#include <thread>

#include <poll.h>

#include "Check.h"
#include "FakeIrcd.h"
#include "ai/OpenAi.h"
#include "json/Json.h"
#include "net/Http.h"
#include "runtime/Ircx.h"
#include "util/Strings.h"

using namespace ircx;

namespace {

// A fake OpenAI-compatible server.
class FakeApi {
public:
    FakeApi() : chunked(false), running_(false) {}
    ~FakeApi() { stop(); }
    bool chunked;
    bool start() {
        std::string e;
        srv_.handler = [this](const net::HttpRequest& r) { return handle(r); };
        if (!srv_.start("127.0.0.1", 0, e)) return false;
        running_ = true;
        t_ = std::thread([this]() {
            while (running_) {
                std::vector<pollfd> fds;
                srv_.pollFds(fds);
                ::poll(&fds[0], fds.size(), 10);
                srv_.process(monotonicClock());
            }
        });
        return true;
    }
    void stop() {
        if (!running_) return;
        running_ = false;
        t_.join();
        srv_.stop();
    }
    int port() const { return srv_.port(); }
    std::vector<Json> requests() {
        std::lock_guard<std::mutex> l(mu_);
        return requests_;
    }
    void clear() {
        std::lock_guard<std::mutex> l(mu_);
        requests_.clear();
    }

private:
    net::HttpResponse json(int status, const Json& j) {
        net::HttpResponse r;
        r.status = status;
        r.headers.push_back(std::make_pair(std::string("Content-Type"), std::string("application/json")));
        r.body = j.dump();
        if (chunked && status == 200) {  // send it chunked, in 7-byte pieces
            std::string body;
            for (std::size_t i = 0; i < r.body.size(); i += 7) {
                const std::string piece = r.body.substr(i, 7);
                char hex[16];
                std::snprintf(hex, sizeof hex, "%zx", piece.size());
                body += std::string(hex) + "\r\n" + piece + "\r\n";
            }
            body += "0\r\n\r\n";
            r.body = body;
            r.headers.push_back(std::make_pair(std::string("Transfer-Encoding"), std::string("chunked")));
            r.headers.push_back(std::make_pair(std::string("Content-Length"), std::string()));  // placeholder, removed below
            r.headers.pop_back();
            r.headers.push_back(std::make_pair(std::string("X-Chunked"), std::string("yes")));
        }
        return r;
    }
    net::HttpResponse handle(const net::HttpRequest& r) {
        if (r.method == "GET" && r.path == "/v1/models") {
            Json data = Json::array(), a = Json::object(), b = Json::object(), out = Json::object();
            a.set("id", "fake-model").set("object", "model");
            b.set("id", "other").set("object", "model");
            data.push(a).push(b);
            out.set("object", "list").set("data", data);
            return json(200, out);
        }
        if (r.method != "POST" || r.path != "/v1/chat/completions") return json(404, Json::object().set("error", "no route"));
        std::string e;
        const Json req = Json::parse(r.body, e);
        {
            std::lock_guard<std::mutex> l(mu_);
            requests_.push_back(req);
        }
        const std::string model = req["model"].str();
        const Json& msgs = req["messages"];
        const Json& last = msgs[msgs.size() - 1];
        Json message = Json::object();
        message.set("role", "assistant");
        if (model == "broken") {
            Json err = Json::object();
            err.set("message", "the model fell over");
            return json(500, Json::object().set("error", err));
        }
        if (model == "notools" && req.has("tools")) {
            Json err = Json::object();
            err.set("message", "notools does not support tools");
            return json(400, Json::object().set("error", err));
        }
        const bool wantsTool = req.has("tools") && last["role"].str() == "user";
        if (model == "looper" || (wantsTool && last["content"].str().find("summarize") != std::string::npos)) {
            Json calls = Json::array(), call = Json::object(), fn = Json::object();
            fn.set("name", "read_messages");
            if (model == "looper") fn.set("arguments", Json::object().set("window", "#c"));  // an object, as some servers send
            else fn.set("arguments", "{\"server\":\"fake\",\"window\":\"#c\",\"limit\":200}");
            call.set("id", "call_1").set("type", "function").set("function", fn);
            calls.push(call);
            message.set("content", Json()).set("tool_calls", calls);
        } else if (wantsTool && last["content"].str().find("tell the channel") != std::string::npos) {
            Json calls = Json::array(), call = Json::object(), fn = Json::object();
            fn.set("name", "send_message").set("arguments", "{\"server\":\"fake\",\"target\":\"#c\",\"text\":\"the AI was here\"}");
            call.set("id", "call_9").set("type", "function").set("function", fn);
            calls.push(call);
            message.set("content", "").set("tool_calls", calls);
        } else if (last["role"].str() == "tool") {
            std::string pe;
            const Json res = Json::parse(last["content"].str(), pe);
            std::string said;
            for (std::size_t i = 0; i < res["lines"].size(); ++i)
                if (res["lines"][i]["kind"].str() == "message") said += res["lines"][i]["nick"].str() + ": " + res["lines"][i]["text"].str() + "; ";
            message.set("content", last["content"].str().find("error:") == 0 ? "the tool failed: " + last["content"].str() : "Summary: " + said);
        } else {
            message.set("content", "plain answer to: " + last["content"].str());
        }
        Json choice = Json::object(), choices = Json::array(), out = Json::object();
        choice.set("index", 0).set("message", message).set("finish_reason", message.has("tool_calls") ? "tool_calls" : "stop");
        choices.push(choice);
        out.set("id", "x").set("object", "chat.completion").set("model", model).set("choices", choices);
        return json(200, out);
    }
    net::HttpServer srv_;
    std::atomic<bool> running_;
    std::thread t_;
    std::mutex mu_;
    std::vector<Json> requests_;
};

int exact(Buffer* b, const std::string& text) {
    int n = 0;
    if (b)
        for (std::size_t i = 0; i < b->lines.size(); ++i)
            if (b->lines[i].text == text) ++n;
    return n;
}

int count(Buffer* b, const std::string& text) {
    int n = 0;
    if (b)
        for (std::size_t i = 0; i < b->lines.size(); ++i)
            if (b->lines[i].text.find(text) != std::string::npos) ++n;
    return n;
}

bool hasTool(const Json& req, const std::string& name) {
    for (std::size_t i = 0; i < req["tools"].size(); ++i)
        if (req["tools"][i]["function"]["name"].str() == name) return true;
    return false;
}

}  // namespace

int main() {
    FakeApi api;
    CHECK(api.start(), "fake API");
    FakeIrcd ircd;
    CHECK(ircd.start(), "fake IRC");
    const std::string base = "http://127.0.0.1:" + std::to_string(api.port()) + "/v1";

    // ---- the plain client
    AiConfig cfg;
    cfg.baseUrl = base + "/";
    cfg.timeout = 5;
    std::vector<std::string> models;
    std::string e;
    CHECK(aiListModels(cfg, models, e) && models.size() == 2 && models[0] == "fake-model", "list models: " + e);
    cfg.model = "fake-model";
    Json messages = Json::array(), m = Json::object(), reply;
    m.set("role", "user").set("content", "hi");
    messages.push(m);
    CHECK(aiChat(cfg, messages, Json(), reply, e) && reply["content"].str() == "plain answer to: hi", "chat: " + e);
    api.chunked = true;
    CHECK(aiChat(cfg, messages, Json(), reply, e) && reply["content"].str() == "plain answer to: hi", "chunked answer: " + e);
    api.chunked = false;
    cfg.model = "broken";
    CHECK(!aiChat(cfg, messages, Json(), reply, e) && e == "HTTP 500: the model fell over", "HTTP error text: " + e);
    AiConfig down = cfg;
    down.baseUrl = "http://127.0.0.1:1/v1";
    CHECK(!aiListModels(down, models, e) && e.find("cannot connect") != std::string::npos, "unreachable: " + e);
    down.baseUrl = "https://example.com/v1";
    CHECK(!aiListModels(down, models, e) && e.find("TLS tunnel") != std::string::npos, "https refused with the tunnel hint");

    // ---- the assistant in a client on FakeIrcd
    Ircx x;
    CHECK(x.open(std::string(), e), "open");
    Settings& st = x.settings;
    st.set("ircx.nick", "helper", e);
    st.set("ircx.log", "no", e);
    st.set("ircx.flood_delay", "0", e);
    st.set("server.fake.host", "127.0.0.1", e);
    st.set("server.fake.port", std::to_string(ircd.port), e);
    st.set("server.fake.autojoin", "#c", e);
    st.set("ai.base_url", base, e);
    st.set("ai.timeout", "10", e);
    x.client->addServer(x.client->configFor("fake"));
    Settings ps;
    ps.set("ircx.nick", "human", e);
    ps.set("ircx.log", "no", e);
    ps.set("ircx.flood_delay", "0", e);
    ps.set("server.fake.host", "127.0.0.1", e);
    ps.set("server.fake.port", std::to_string(ircd.port), e);
    ps.set("server.fake.autojoin", "#c", e);
    Client human(ps);
    human.loadServers();
    x.loop.add(&human);
    auto step = [&x]() { x.runOnce(10); };
    x.client->connect("fake", e);
    human.connect("fake", e);
    CHECK(testing::waitFor([&]() { return x.client->find("fake", "#c") && x.client->find("fake", "#c")->users.size() == 2 && human.find("fake", "#c") && human.find("fake", "#c")->joined; }, step), "both joined");
    Buffer* hc = human.find("fake", "#c");
    Buffer* c = x.client->find("fake", "#c");
    human.execute("the build is green", *hc);
    human.execute("release on friday", *hc);
    CHECK(testing::waitFor([&]() { return count(c, "release on friday") == 1; }, step), "lines to summarise");

    int doneJob = 0;
    std::string doneText;
    bool doneOk = false;
    x.ai->onDone = [&](int id, const std::string& t, bool ok) {
        doneJob = id;
        doneText = t;
        doneOk = ok;
    };
    api.clear();
    CHECK(x.client->execute("/ai summarize #c", *c), "/ai");
    CHECK(x.ai->busy(), "a job is running (the interface does not wait)");
    CHECK(testing::waitFor([&]() { return doneJob != 0; }, step, 10), "job done");
    CHECK(doneOk && doneText == "Summary: human: the build is green; human: release on friday;", "answer built from the tool's result: " + doneText);
    CHECK(count(c, "ai -> read_messages") == 1 && count(c, "Summary: human: the build is green") == 1 && c->lines.back().kind == LineKind::Ai, "tool call and answer shown in the window");
    std::vector<Json> reqs = api.requests();
    CHECK(reqs.size() == 2 && reqs[0]["model"].str() == "fake-model", "model picked from /models (ai.model empty)");
    CHECK(reqs[0]["messages"][0]["role"].str() == "system" && reqs[0]["messages"][0]["content"].str().find("helper") != std::string::npos, "system prompt knows our nick");
    CHECK(hasTool(reqs[0], "send_message") && hasTool(reqs[0], "read_messages") && reqs[0]["tool_choice"].str() == "auto", "every tool offered");
    const Json& msgs1 = reqs[1]["messages"];
    CHECK(msgs1[msgs1.size() - 2]["tool_calls"][0]["id"].str() == "call_1" && msgs1[msgs1.size() - 1]["role"].str() == "tool" &&
              msgs1[msgs1.size() - 1]["tool_call_id"].str() == "call_1",
          "the tool result goes back with its call id");
    CHECK(x.ai->modelInUse() == "fake-model", "model remembered");
    // a follow-up carries the history
    api.clear();
    doneJob = 0;
    x.client->execute("/ai and in one word?", *c);
    CHECK(testing::waitFor([&]() { return doneJob != 0; }, step, 10), "follow-up done");
    reqs = api.requests();
    CHECK(reqs.size() == 1 && reqs[0]["messages"].size() == 4 && reqs[0]["messages"][2]["content"].str().find("Summary:") == 0, "history sent: system, user, assistant, user");
    x.client->execute("/ai clear", *c);
    // acting: send_message through a tool
    doneJob = 0;
    x.client->execute("/ai tell the channel we are here", *c);
    CHECK(testing::waitFor([&]() { return exact(hc, "the AI was here") == 1; }, step, 10), "send_message tool reached the channel");
    CHECK(testing::waitFor([&]() { return doneJob != 0; }, step, 10), "and the job finished");
    // a model without tools: asked again without them
    st.set("ai.model", "notools", e);
    doneJob = 0;
    api.clear();
    x.client->execute("/ai hello there", *c);
    CHECK(testing::waitFor([&]() { return doneJob != 0; }, step, 10) && doneOk && doneText == "plain answer to: hello there", "retried without tools: " + doneText);
    reqs = api.requests();
    CHECK(reqs.size() == 2 && reqs[0].has("tools") && !reqs[1].has("tools"), "two requests, the second without tools");
    // errors are shown, not fatal
    st.set("ai.model", "broken", e);
    doneJob = 0;
    x.client->execute("/ai anything", *c);
    CHECK(testing::waitFor([&]() { return doneJob != 0; }, step, 10) && !doneOk && count(c, "ai: HTTP 500: the model fell over") == 1, "error shown");
    // the tool-round limit
    st.set("ai.model", "looper", e);
    st.set("ai.max_steps", "3", e);
    doneJob = 0;
    x.client->execute("/ai loop forever", *c);
    CHECK(testing::waitFor([&]() { return doneJob != 0; }, step, 10) && !doneOk && doneText.find("stopped after 3 tool rounds") != std::string::npos, "max_steps: " + doneText);
    // blocking askNow (the command line's ircx ai)
    st.set("ai.model", "fake-model", e);
    std::string answer;
    std::vector<std::string> trace;
    CHECK(x.ai->askNow("please summarize #c", answer, e, &trace) && answer.find("human: the build is green") != std::string::npos, "askNow: " + answer + e);
    CHECK(trace.size() == 1 && trace[0].find("read_messages") == 0, "askNow trace");
    CHECK(x.client->execute("/ai status", *c) && count(c, "model fake-model") == 1, "/ai status");
    CHECK(x.client->execute("/ai models", *c) && count(c, "fake-model, other") == 1, "/ai models");

    // ---- the channel bot
    st.set("ai.bot", "yes", e);
    st.set("ai.bot_admins", "", e);
    api.clear();
    human.execute("!ai summarize this channel", *hc);
    CHECK(testing::waitFor([&]() { return count(hc, "human: Summary:") == 1; }, step, 10), "bot answered in the channel, addressed to the asker");
    reqs = api.requests();
    CHECK(!reqs.empty() && hasTool(reqs[0], "read_messages") && !hasTool(reqs[0], "send_message") && !hasTool(reqs[0], "run_command"), "strangers get read-only tools");
    st.set("ai.bot_admins", "human!*@127.0.0.1", e);
    api.clear();
    human.execute("!ai tell the channel hello", *hc);
    CHECK(testing::waitFor([&]() { return exact(hc, "the AI was here") == 2; }, step, 10), "an admin may make it act");
    testing::waitFor([&]() { return !x.ai->busy(); }, step, 10);
    reqs = api.requests();
    CHECK(!reqs.empty() && hasTool(reqs[0], "send_message"), "admins get every tool");
    human.execute("!aiwithout space", *hc);
    human.execute("!ai", *hc);
    for (int i = 0; i < 30; ++i) step();
    CHECK(testing::waitFor([&]() { return !x.ai->busy(); }, step, 10) && api.requests().size() == reqs.size(), "no request for non-questions");
    st.set("ai.bot", "no", e);

    x.client->quitAll("bye");
    human.quitAll("bye");
    ircd.stop();
    api.stop();
    return testing::summary();
}
