# IRCx — specification (spec-driven development)

What this repository is, what was decided, what is proven and what is open. Updated
with every change.

### Changelog

| Date | Change |
|---|---|
| 2026-12-04 | **TUI colors: `-t` / `--truecolor` (default) and `--256`** — the terminal interface draws in 24-bit color, or with `--256` in the xterm 256-color palette (older terminals, slow links), as TUIRadio does; `runTui(..., trueColor)` sets the Graphicx App's ColorMode. Checked in a pseudo-terminal: only 38;2 colors by default, only 38;5 with `--256`. |
| 2026-12-02 | **I1: IRCx, the first version** (Gustavo: "the most complete and rich IRC app … client with our Graphicx in a TUI, also use the VBx on my GH to implement a full language and a mcp service so it can connect to a IA to admin, to test connect to ai-pro.local via OpenIA"). The IRC engine (`src/irc`: servers, windows, IRCv3, SASL PLAIN, CTCP, DCC CHAT, logs, search, ignore, away, flood control, reconnect), the Graphicx TUI (`src/app`, `make check-no-render`), QBX scripting through the qbx submodule's new Core11 engine (`src/script`, six examples in `scripts/`), the shared tool registry (`src/tools`), the MCP server over stdio and Streamable HTTP (`src/mcp`), the OpenAI-compatible assistant and channel bot (`src/ai`), our own JSON, INI, HTTP and sockets; tests E1-E8, live AI E9. "VBx" does not exist on the owner's GitHub; qbx ("QBX — an embeddable QBASIC engine") is the one meant (D3). |

## 0. Decisions

| # | Decision |
|---|---|
| D1 | **Strict C++11, the standard library and POSIX only; MIT**; Linux and macOS. JSON, INI, HTTP/1.1, base64, the poll loop are our own. |
| D2 | **No TLS and no home-made crypto**: plain TCP to IRC servers and AI servers; TLS through a local tunnel (stunnel, socat), documented in the README. `https://` URLs are refused with that pointer. |
| D3 | **Scripts are QBX (github.com/solariun/qbx), not a new language.** The published qbx is C++17, links OpenSSL and ncursesw, and its engine sources were never committed (its `.gitignore` entries `lib/` and `core` also matched `src/lib` and `src/core`). So qbx gained **Core11** (`include/qbx/core11.h`, `src/core11/core11.cpp`): the QBX dialect as a C++11 engine with no dependencies, with the full engine's extension API names (`fn`, `sub`, `call`, `emit`, `pump`); and `ON NAME CALL h` as short for `ON EVENT "NAME" CALL h`. Committed in ~/develop/qbx (3bc5845, e737a39); the submodule points at e737a39. Not in Core11: TYPE records, GOTO/GOSUB, ON ERROR, the modules (files, network, crypto). |
| D4 | **One engine, many faces**: `Client` has no interface; the TUI, `--headless`, `ircx mcp`, scripts, MCP and the assistant all drive the same object through one poll loop (`net::Loop`), on one thread. Only the AI's HTTP requests run on worker threads (std::async); their results and every tool call come back to the main thread. |
| D5 | **One tool registry** (`src/tools`) for MCP and the built-in assistant: the same names, descriptions and JSON Schemas; read-only, acting and admin tiers (admin: `run_command`, `send_raw`, behind `mcp.allow_raw`). The channel bot gives strangers the read-only tier. |
| D6 | **The TUI draws nothing** (Graphicx widgets and layouts only: `make check-no-render`, as in SpeedX). mIRC backgrounds are shown as reversed text because RichText markup has no background; black text without a background is dim. |
| D7 | **MCP over stdio and Streamable HTTP**, answers as `application/json` (no server-sent stream: GET is 405); sessions issued at initialize and checked when sent; non-localhost `Origin` refused; optional bearer token; bound to 127.0.0.1 by default. |
| D8 | **Settings in one INI file that keeps the user's comments and order**; every key has a default, a kind and a help line in one table (`Settings::defs`), from which `/set`, the settings page, `get_settings` and the README (`ircx --doc`) are made. Secrets are masked and hidden from scripts. |
| D9 | **Script safety**: one interpreter per script, a statement budget per event (`script.budget`), a call depth limit, events caused by a handler not fed back more than 4 deep, no file or process access from Core11. |
| D10 | **DCC CHAT only**: DCC SEND offers are shown and refused (the brief made SEND optional). |
| D11 | **Unknown /commands go to the server raw** (`/motd`, `/stats`), as most clients do; known ones validate their arguments. |
| D12 | The AI's default endpoint is `http://ai-pro.local:11434/v1` in the sample; the live server answered on **port 80** (`http://ai-pro.local/v1`, an "easyai" OpenAI-compatible server) — set in `ai.base_url`. |

## 1. Files and build

| Path | Contents |
|---|---|
| `src/util`, `src/json`, `src/config`, `src/net` | strings and time; JSON; INI and settings; sockets, poll loop, HTTP client and server |
| `src/irc` | Message (RFC 1459 + IRCv3 tags), Mirc (formatting), Client / Protocol / Commands / Dcc |
| `src/script` | ScriptHost: QBX bindings, events, aliases, timers, console |
| `src/tools`, `src/mcp`, `src/ai` | tool registry and resources; MCP server and transports; OpenAI client and assistant |
| `src/runtime` | Ircx: the parts wired together |
| `src/app` | Tui (Graphicx widgets only) and main |
| `scripts/` | greeter, dice, seen, autoop, away, clock |
| `tests/` | test_irc, test_config, test_client, test_script, test_mcp, test_ai, test_tui; FakeIrcd.h; Check.h |
| `external/Graphicx`, `external/qbx` | submodules (TUI widgets; QBX Core11) |

`make`, `make test` (tests and check-no-render), `make install`, `make clean`; `ircx --doc` prints the README's reference tables.

## 2. Requirements

| # | Requirement | Status |
|---|---|---|
| R1 | Multiple servers and channels, window list, nick list, topic bar | done (E3, E8) |
| R2 | Scrollback with search, mIRC colours and formatting, input history, Tab completion | done (E1, E3, E8) |
| R3 | Highlights, query windows, logging, away, ignore | done (E3) |
| R4 | DCC CHAT (SEND optional) | CHAT done (E3); SEND refused (D10) |
| R5 | CTCP VERSION, PING, ACTION (+ TIME, CLIENTINFO) | done (E3) |
| R6 | SASL PLAIN; IRCv3 CAP LS/REQ, server-time, multi-prefix, away-notify | done (E3) |
| R7 | TLS | not built in (D2); stunnel / socat documented |
| R8 | Config in an INI file, editable from the TUI | done (E2, E8) |
| R9 | Scripting in the owner's QBX: events (TEXT, JOIN, PART, NOTICE, CONNECT, timers), commands, variables, aliases, examples | done (E4) |
| R10 | MCP server: stdio and Streamable HTTP; list servers / channels / users, read, send, join / part, run a script, change settings; log resources | done (E5) |
| R11 | AI assistant on an OpenAI-compatible API with function calling over the same tools; /ai and an admin bot | done (E6, E9) |
| R12 | Tests for parsing, colours, a fake IRC server, scripts, MCP over stdio and HTTP, the OpenAI client, INI | done (E1-E8) |

## 3. Evidence

| # | What | Result |
|---|---|---|
| E1 | `test_irc` 46/46 | parsing with tags / escapes / sources / trailing, formatting back, CTCP, ISUPPORT (PREFIX, CHANMODES, CASEMAPPING), case folding, UTF-8-safe splitting, mIRC runs / strip / markup / %-codes, base64 (the IRCv3 SASL example), server-time |
| E2 | `test_config` 46/46 | INI text returned byte for byte, edits in place, new keys after the section's last key, new sections; settings defaults, validation, servers, masked secrets, first-run file; JSON: 11 malformed inputs refused, depth limit, surrogates, shortest numbers |
| E3 | `test_client` 67/67 | three real clients on FakeIrcd over TCP: CAP + SASL PLAIN blob, autojoin, prefixes (multi-prefix order), highlights, server-time, actions, queries, CTCP VERSION / PING, nick, topic, +o/+v/-o, whois, away, 433 → altnick, flood control (12 lines held, delivered in order), ignore, part, quit, search window, log files, DCC CHAT both ways with actions and close, server drop → reconnect and rejoin, PING. 30 runs in a row clean |
| E4 | `test_script` 43/43; qbx `test_core11` 75/75 | handlers answer in the channel, natives, aliases, EVERY 50 ms ≥ 4 times in 0.4 s, errors with line numbers, budget stops `DO : LOOP`, self-feeding bounded, console keeps variables, secrets hidden, unload removes aliases; all six example scripts load and work |
| E5 | `test_mcp` 63/63 | JSON-RPC errors (-32700, -32600, -32601, -32602, -32002), version negotiation, 17 tools (15 without admin), tools reaching a second client, resources, batches; stdio over pipes; HTTP: session, 202, 404, 405, 403 (Origin), 401 / 200 (token), DELETE; the real `ircx mcp` process joined IRC and spoke on request, exited 0 on EOF |
| E6 | `test_ai` 38/38 | fake OpenAI server: models, tool call → read_messages → answer from the tool's result, history, send_message reaching the channel, chunked bodies, model without tools → asked again without, HTTP 500 text, unreachable, https refused, max_steps, askNow, bot: strangers read-only, admins everything |
| E7 | `make check-no-render` | src/app has no drawing code |
| E8 | `test_tui` 29/29 | TestScreen 120×36: window and nick lists, topic, typing, an error, history, Tab (nick and command), Alt+1, Ctrl+N, mIRC red shown red, highlight notice and count, F1 / F2 / Esc, Apply saving the INI, theme switch, search window |
| E9 | live, ai-pro.local (this Mac, 2026-12-02) | see below |

E9 in detail (the owner's LAN AI server):

- Port scan at the start: `ai-pro.local` (192.168.1.66 / .242) answered "No route to host" on 80, 8080, 11434, 1234, 8000 — the machine was off line; about an hour later port 80 answered `GET /v1/models` (`owned_by: easyai`), model `Qwen3.8-Flash-Next-GSQ-RCO-Coder-Uncen-IQ1_M-00001-of-00002`. 8080, 11434, 1234, 8000: nothing.
- `ircx ai models`: the model id, 2.3 s.
- `ircx ai "Call the get_settings tool with key ai.base_url, then reply with just the value."` with `ai.tool_list = get_settings`: the model called `get_settings {"key":"ai.base_url"}`, IRCx ran it, the model answered `http://ai-pro.local/v1` — 17.6 s.
- The same with all 17 tools offered (`list_servers` asked): the model called `list_servers {}`, got `[]`, answered "No IRC servers are currently configured" — 40.3 s.
- The first attempt with all tools (before the server went off line again) ended after 4 min 7 s with "the server closed the connection without answering"; a plain 60-token completion by curl took 44 s. The server is slow with long prompts: `ai.tool_list` (D5, README) keeps prompts short.
- E9b, end to end through the asynchronous `/ai` job and the bot (a client on FakeIrcd with `ai.base_url = http://ai-pro.local/v1`, `ai.tool_list = read_messages,list_users,send_message`; amy said three lines about the 40 m band in #radio): `/ai summarize what amy said in #radio on lan` → the model called `read_messages {"server":"lan","window":"#radio","contains":"amy"}`, then `read_messages {... "limit":100}`, then answered "amy said the 40m band was open to Japan tonight, that she worked JA1XYZ on FT8 at 21:30, and that her antenna is the new end-fed half wave." — 62.5 s, correct. Bot: amy typed `!ai who is in this channel?` (not an admin: read-only tools) → posted in #radio "amy: Two people are in #radio on lan: gustavo (you, the one who joined) and amy." — 26.0 s.

## 4. Open problems

| # | Problem | Next step |
|---|---|---|
| P1 | No TLS (D2): users need stunnel / socat. | Optional: a build flag for a system TLS library, kept out of the default build. |
| P2 | Name resolution (getaddrinfo) blocks the loop for a moment when a connection starts. | Resolve on a worker thread like the AI requests. |
| P3 | DCC SEND, DCC RESUME and IPv6 DCC are not supported. | DCC SEND with resume, in its own window. |
| P4 | The MCP HTTP transport answers with JSON only (no SSE stream), so there are no server-initiated notifications (e.g. new messages) to an agent. | SSE on GET /mcp for resource-update notifications. |
| P5 | Core11 lacks TYPE records, GOTO/GOSUB and the modules; the full qbx engine's sources are missing from its repository (D3). | Commit qbx's src/core and src/lib from the machine that has them; then decide whether IRCx can use the full engine (it is C++17). |
| P6 | mIRC background colours are approximated (reversed) — Graphicx RichText has no background tag. | A background tag in Graphicx's RichText. |
| P7 | The settings page edits the current window's server only; servers are added with /server add or F2 with a new name. | A server list page. |
| P8 | The small model on ai-pro.local takes 17-45 s per answer and dropped one long request. | Measure with ai.tool_list presets; stream answers (stream: true) to show progress. |

## 5. Plan

I1 done → I2 resolution off the main thread, DCC SEND, an SSE stream for MCP notifications
→ I3 a server list page and per-channel settings (logging, highlights) → I4 more QBX
(records and modules when the full engine's sources are published).
