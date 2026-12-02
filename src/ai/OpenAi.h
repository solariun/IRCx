// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/ai/OpenAi.h
//  Layer:  Services (OpenAI-compatible API client)
//
//  What this file does
//  -------------------
//  The two calls the assistant needs from any OpenAI-compatible server
//  (Ollama, llama.cpp, LM Studio, vLLM, LocalAI, OpenAI behind a TLS
//  tunnel), over our own HTTP/1.1 client:
//    GET  BASE/models             -> the model ids;
//    POST BASE/chat/completions   -> choices[0].message, with "tools" in
//                                    the OpenAI function-calling format.
//  BASE is ai.base_url (e.g. http://ai-pro.local:11434/v1).  Both block (the
//  assistant runs them on a worker thread) and fail with a readable error
//  (the server's own error.message when it sends one).
// ============================================================================
#ifndef IRCX_AI_OPENAI_H
#define IRCX_AI_OPENAI_H

#include <string>
#include <vector>

#include "json/Json.h"

namespace ircx {

struct AiConfig {
    std::string baseUrl, apiKey, model, temperature;
    double timeout;
    AiConfig() : timeout(180) {}
};

bool aiListModels(const AiConfig& cfg, std::vector<std::string>& models, std::string& error);
// messages: the OpenAI "messages" array; tools: the "tools" array (or null for none).
// On success *message is choices[0].message (content and / or tool_calls).
bool aiChat(const AiConfig& cfg, const Json& messages, const Json& tools, Json& message, std::string& error, Json* usage = 0);

}  // namespace ircx

#endif
