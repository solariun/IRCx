// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/ai/OpenAi.cpp
//  Layer:  Services (OpenAI-compatible API client)
//
//  What this file does
//  -------------------
//  OpenAi.h.
// ============================================================================
#include "ai/OpenAi.h"

#include <cstdlib>

#include "net/Http.h"
#include "util/Strings.h"

namespace ircx {

namespace {

std::string base(const AiConfig& cfg) {
    std::string b = trim(cfg.baseUrl);
    while (!b.empty() && b[b.size() - 1] == '/') b.erase(b.size() - 1);
    return b;
}

net::Headers headers(const AiConfig& cfg) {
    net::Headers h;
    h.push_back(std::make_pair(std::string("Accept"), std::string("application/json")));
    if (!cfg.apiKey.empty()) h.push_back(std::make_pair(std::string("Authorization"), "Bearer " + cfg.apiKey));
    return h;
}

std::string httpError(const net::HttpResponse& r) {
    std::string e;
    const Json j = Json::parse(r.body, e);
    std::string msg;
    if (e.empty()) msg = j["error"].isObject() ? j["error"]["message"].str() : j["error"].str(j["message"].str());
    if (msg.empty()) msg = r.body.substr(0, 300);
    return "HTTP " + std::to_string(r.status) + ": " + trim(msg);
}

}  // namespace

bool aiListModels(const AiConfig& cfg, std::vector<std::string>& models, std::string& error) {
    net::HttpResponse r;
    if (!net::httpRequest("GET", base(cfg) + "/models", headers(cfg), std::string(), std::min(cfg.timeout, 20.0), r, error)) return false;
    if (r.status != 200) {
        error = httpError(r);
        return false;
    }
    std::string e;
    const Json j = Json::parse(r.body, e);
    if (!e.empty()) {
        error = "not JSON from /models: " + e;
        return false;
    }
    models.clear();
    const Json& data = j["data"].isArray() ? j["data"] : j["models"];  // OpenAI, or Ollama's /api/tags shape
    for (std::size_t i = 0; i < data.size(); ++i) {
        const std::string id = data[i]["id"].str(data[i]["name"].str());
        if (!id.empty()) models.push_back(id);
    }
    if (models.empty()) {
        error = "the server lists no models";
        return false;
    }
    return true;
}

bool aiChat(const AiConfig& cfg, const Json& messages, const Json& tools, Json& message, std::string& error, Json* usage) {
    Json body = Json::object();
    body.set("model", cfg.model).set("messages", messages).set("stream", false);
    if (!trim(cfg.temperature).empty()) body.set("temperature", std::atof(cfg.temperature.c_str()));
    if (tools.isArray() && tools.size()) body.set("tools", tools).set("tool_choice", "auto");
    net::HttpResponse r;
    if (!net::httpRequest("POST", base(cfg) + "/chat/completions", headers(cfg), body.dump(), cfg.timeout, r, error)) return false;
    if (r.status != 200) {
        error = httpError(r);
        return false;
    }
    std::string e;
    const Json j = Json::parse(r.body, e);
    if (!e.empty()) {
        error = "not JSON from /chat/completions: " + e;
        return false;
    }
    if (j["error"].isObject()) {
        error = j["error"]["message"].str();
        return false;
    }
    if (!j["choices"].size()) {
        error = "no choices in the answer";
        return false;
    }
    message = j["choices"][0]["message"];
    if (usage) *usage = j["usage"];
    return true;
}

}  // namespace ircx
