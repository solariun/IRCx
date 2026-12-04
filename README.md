# IRCx

A complete IRC client for the terminal: many servers and channels in one
window, mIRC colours, scrollback with search, nick completion, logs, DCC
CHAT, IRCv3 and SASL — with **scripts in QBX BASIC**, an **MCP server** so
an AI agent can run the client, and a built-in **AI assistant** on any
OpenAI-compatible server that uses the same tools. Strict C++11, no
third-party libraries, Linux and macOS, MIT licence.

```
 Servers ▾   Windows ▾   AI ▾   Search...   Settings   Help   Quit
#ircx (+nt)  Welcome to #ircx — scripts, MCP and AI in a terminal IRC client
╭─ Windows ────────────╮╭─ libera / #ircx ───────────────────────────────╮╭─ 3 users ──────────╮
│ 1 ircx               ││ 10:02 --> bob (bob@host) has joined #ircx      ││ @gustavo           │
│ 2 libera             ││ 10:02 <bob> morning! !roll 2d6                 ││ +bob               │
│ 3   #ircx            ││ 10:02 <@gustavo> bob rolls 2d6: 4 + 5 = 9      ││  amy               │
│ 4   bob            2 ││ 10:03 you> summarize #ircx                     ││                    │
│                      ││ 10:03 -- ai -> read_messages {"window":"#ircx"}││                    │
│                      ││ 10:03 ai> bob joined and rolled dice; quiet.   ││                    │
╰──────────────────────╯╰────────────────────────────────────────────────╯╰────────────────────╯
[gustavo] type a message, or /help
 libera  gustavo  lag 41 ms  #ircx 3 users                              10:03  F1 help  F2 settings
```

| Part | What it gives you |
|---|---|
| **IRC** | many servers at once, channels, queries, a window list, nick list with prefixes, topic bar; IRCv3 `CAP LS 302` with `multi-prefix`, `server-time`, `away-notify`, `cap-notify`, `message-tags`; SASL PLAIN; CTCP VERSION / PING / TIME / CLIENTINFO / ACTION; DCC CHAT; away; ignore masks; highlights (your nick and words); flood control; reconnect with back-off; logs (one file per window) |
| **Interface** | a [Graphicx](https://github.com/solariun/Graphicx) TUI (mouse and keyboard): mIRC colours and formatting, input history, Tab completion of nicks / channels / commands / settings, scrollback with PgUp / PgDn and `/search`, `Alt+1..9` windows, a settings page bound to the INI file, a help page. IRCx draws nothing itself (`make check-no-render`) |
| **Scripts** | [QBX](https://github.com/solariun/qbx) BASIC: `ON TEXT`, `ON JOIN`, `ON PART`, `ON NOTICE`, `ON CONNECT` ... handlers, `EVERY` timers, `ALIAS` commands, IRC natives (`SAY`, `JOIN`, `USERS`, `ISOP` ...), a console (`/eval`); six example scripts |
| **MCP** | a Model Context Protocol server (JSON-RPC 2.0 over stdio and Streamable HTTP): 17 tools to read and act on the client, window logs as resources |
| **AI** | an assistant on any OpenAI-compatible API (Ollama, llama.cpp, LM Studio, vLLM ...): `/ai summarize #channel`, function calling with the same tools, a channel bot (`!ai ...`) with admin and read-only tiers |

No TLS library is used, so IRCx speaks **plain TCP**; for TLS servers run a
local tunnel (stunnel) — see [TLS through stunnel](#tls-through-stunnel).

## Build

```bash
git clone --recursive https://github.com/solariun/IRCx.git
```

```bash
cd IRCx && make
```

```bash
make test
```

```bash
sudo make install
```

`make` builds the libraries (`build/lib`) and `bin/ircx`; `make test` runs
every test (`tests/test_*.cpp`) and `make check-no-render`; `make install`
copies `ircx` to `/usr/local/bin` (`PREFIX=...` to change). It needs a C++11
compiler and make — nothing else. The submodules are
[Graphicx](https://github.com/solariun/Graphicx) (`external/Graphicx`, the
TUI widgets) and [qbx](https://github.com/solariun/qbx) (`external/qbx`, the
QBX language, its dependency-free C++11 engine *Core11*). Forgot
`--recursive`? `git submodule update --init`.

## Quick start

```bash
ircx
```

The first run writes `~/.config/ircx/ircx.ini` (or `$IRCX_CONFIG`) with your
login name as nick and a sample server. Then, in the input line:

```
/server add libera irc.libera.chat 6667
/connect libera
/join #ircx
```

`/help` lists every command, F1 shows the keys, F2 opens the settings page.

## Running

| Command | What it does |
|---|---|
| `ircx [--config FILE]` | the terminal interface (24-bit color; `--256`: the xterm 256-color palette, for older terminals and slow links) |
| `ircx --headless [--config FILE]` | no interface: every line printed to stdout; scripts, timers, the MCP HTTP server and the AI bot run (a bot, a bridge, a logger) |
| `ircx mcp [--no-connect]` | an MCP server on stdin / stdout for an AI client (logs go to stderr); servers with `autoconnect` connect unless `--no-connect` |
| `ircx ai models` | the models at `ai.base_url` |
| `ircx ai "QUESTION"` | one question to the assistant; tool calls are printed to stderr, the answer to stdout |
| `ircx --doc` | the reference tables of this README (commands, settings, natives, tools) from the program itself |

## The interface

The window list (left) shows the `ircx` window, each server's status window
and, under it, its channels, queries and DCC chats (`=nick`), numbered for
`Alt+1..9`. Unread lines show a count, highlights a count with `!` in the
warning colour, parted channels and disconnected servers are dim. The topic
bar shows the channel's modes and topic in its mIRC colours; the nick list
(channels only, `ircx.nicklist`) shows operators, voiced users and away users
in their own colours. The status bar shows the server, your nick, lag, away,
the channel's user count, whether the AI is thinking and the MCP port.

Lines: `<nick>` messages (nick colours by name, yours bold, highlights bold
in the warning colour), `* nick` actions, `-nick-` notices, `-->` joins,
`<--` parts / quits / kicks, `--` information, `!!` errors, `you>` / `ai>`
the assistant.

| Key | What it does |
|---|---|
| Enter | send the line: text goes to the window, `/command` runs, `//text` sends text starting with `/` |
| Up / Down | input history |
| Tab | complete a nick (most recent speakers first; `nick: ` at the start of the line), a `#channel`, a `/command`, or a setting name after `/set`; Tab again for the next |
| PgUp / PgDn, mouse wheel | scroll the chat; sending a line (or End in the chat) follows the newest line again |
| Ctrl+N / Ctrl+P, Alt+Right / Alt+Left | next / previous window |
| Alt+1 .. Alt+9, Alt+0 | window 1-9, 10 |
| Ctrl+F | search every window's scrollback (results in the `search` window) |
| F1, F2, Esc | help page, settings page, back to the chat |
| Ctrl+U | clear the input line |
| Ctrl+Q (or Ctrl+C) | quit (QUIT is sent to every server) |

Formatting what you type: `%B` bold, `%I` italic, `%U` underline, `%S`
strike, `%R` reverse, `%C4` / `%C4,1` colour (mIRC numbers 0-98), `%O` reset,
`%%` a percent sign. A background colour received is shown as reversed text
in that colour (the widgets have no per-cell background in rich text); black
text without a background is shown dim so it stays readable.

The settings page (F2) holds every setting in sections (the current
window's server first: host, port, autojoin, SASL, perform ...); **Apply and
save** writes the INI file (comments and order kept) and applies them:
the theme, logs, the MCP server and the server's next connection.

## Commands

`/help` and `/help COMMAND` show these in the client. A command IRCx does not know is sent to the server as it is (`/motd`, `/stats u`, `/admin`).

| Command | What it does |
|---|---|
| **Servers** | |
| `/server [NAME \| add NAME HOST [PORT] \| remove NAME]` | list servers, connect to one, or add / remove one (saved in the settings) |
| `/connect [NAME]` | connect to a configured server (default: this window's) |
| `/disconnect [NAME] [REASON]` | leave a server (no reconnect) |
| `/reconnect [NAME]` | drop and connect again |
| `/quit [MESSAGE]` | leave every server and exit |
| `/raw LINE` | send a line to the server as it is (also /quote) |
| `/quote LINE` | the same as /raw |
| **IRC** | |
| `/join #CHANNEL[,#CHANNEL] [KEY]` | join channels |
| `/part [#CHANNEL] [REASON]` | leave a channel (default: this one) |
| `/cycle [#CHANNEL]` | part and join again |
| `/msg TARGET TEXT` | send a message to a nick or channel |
| `/query NICK [TEXT]` | open a private window (and send TEXT) |
| `/me ACTION` | an action in this window (* nick waves) |
| `/notice TARGET TEXT` | send a notice |
| `/nick NEWNICK` | change your nick |
| `/topic [#CHANNEL] [TEXT]` | show or set the topic |
| `/kick [#CHANNEL] NICK [REASON]` | remove someone from a channel |
| `/ban [#CHANNEL] NICK\|MASK` | ban (a nick becomes *!*@host when known) |
| `/unban [#CHANNEL] MASK` | remove a ban |
| `/mode [TARGET] MODES [ARGS]` | set or show modes (default target: this channel) |
| `/op NICK...` | give channel operator |
| `/deop NICK...` | take channel operator |
| `/voice NICK...` | give voice |
| `/devoice NICK...` | take voice |
| `/invite NICK [#CHANNEL]` | invite someone |
| `/whois NICK` | who someone is |
| `/who MASK` | list users matching a mask or in a channel |
| `/names [#CHANNEL]` | list a channel's users |
| `/list [ARGS]` | list the server's channels |
| `/away [MESSAGE]` | mark yourself away on every server |
| `/back` | no longer away |
| `/ctcp NICK COMMAND [ARGS]` | send a CTCP request |
| `/ping NICK` | CTCP PING: the round trip to someone |
| `/version NICK` | CTCP VERSION: someone's client |
| `/dcc chat NICK \| accept NICK \| close NICK \| list` | DCC CHAT: a direct connection to someone |
| **Windows** | |
| `/close` | close this window (parts a channel, disconnects a server) |
| `/clear` | clear this window's lines |
| `/window N\|NAME` | go to a window by number (as listed) or name (also /w, /buffer) |
| `/w N\|NAME` | the same as /window |
| `/buffer N\|NAME` | the same as /window |
| `/next` | the next window (Ctrl+N, Alt+Right) |
| `/prev` | the previous window (Ctrl+P, Alt+Left) |
| `/search [-here] TEXT` | search the scrollback of every window (or this one); results in the search window |
| `/lastlog TEXT` | search this window only |
| `/echo TEXT` | show text in this window |
| `/help [COMMAND]` | every command, or one |
| **Settings** | |
| `/set [KEY [VALUE]]` | show or change settings (saved at once); /set lists them all |
| `/unset KEY` | back to the default |
| `/ignore [MASK]` | hide messages from nick or nick!user@host (wildcards); no mask: the list |
| `/unignore MASK` | stop ignoring |
| **Scripts** | |
| `/script load FILE \| unload NAME \| reload NAME \| list \| natives` | manage QBX scripts (script.dir holds them) |
| `/eval CODE` | run QBX code in the console (variables are kept): /eval PRINT ME$ |
| **AI** | |
| `/ai QUESTION \| models \| model [NAME] \| clear \| status \| bot on\|off` | ask the AI assistant (it can use the client's tools: /ai summarize #channel) |
| `/mcp [status \| start \| stop]` | the MCP server for AI agents (Streamable HTTP on mcp.bind:mcp.port; ircx mcp for stdio) |

## Settings

Everything lives in one INI file, `~/.config/ircx/ircx.ini` (or
`$IRCX_CONFIG`, or `--config FILE`). Change it with `/set KEY VALUE` (saved
at once), on the settings page (F2), through the MCP tool `set_setting`, from
a script (`SETTING.SET`), or with an editor — IRCx keeps your comments, blank
lines and order when it writes the file. `/set` lists every value, `/set KEY`
shows one with its help, `/unset KEY` goes back to the default.

```ini
[ircx]
nick = gustavo
highlight = ircx, qbx
ignore = spammer!*@*

[server.libera]
host = irc.libera.chat
port = 6667
autojoin = #ircx, #qbx
autoconnect = yes
sasl_user = gustavo
sasl_password = secret
perform = /msg NickServ IDENTIFY secret; /mode gustavo +x

[ai]
base_url = http://ai-pro.local/v1
model =

[mcp]
http = yes
port = 6677
```

A `[server.NAME]` section defines a server (any number of them). Secrets
(`*.password`, `ai.api_key`, `mcp.token`) are masked in `/set`, in
`get_settings` and are not readable by scripts.

Every key (`ircx --doc` prints these tables from the program):

| Key | Default | What it does |
|---|---|---|
| `ircx.nick` |  | your nickname (default: the login name) |
| `ircx.altnick` |  | tried when the nickname is taken (then nick_, nick__ ...) |
| `ircx.user` | `ircx` | the user name sent at registration |
| `ircx.realname` | `IRCx user` | the real name (gecos) |
| `ircx.quit_message` | `IRCx - a terminal IRC client` | sent with /quit and on exit |
| `ircx.away_message` | `away` | /away with no text |
| `ircx.part_message` |  | sent with /part when none is given |
| `ircx.theme` | `amber` | Graphicx theme: amber orange lime green cyan vfd blue violet rose mono light |
| `ircx.timestamp` | `%H:%M` | strftime format of the time before each line (empty: none) |
| `ircx.scrollback` | `3000` | lines kept per window |
| `ircx.highlight` |  | words that highlight a line besides your nick (comma separated) |
| `ircx.ignore` |  | masks whose messages are hidden: nick!user@host wildcards, comma separated |
| `ircx.log` | `yes` | log every window to a file |
| `ircx.log_dir` | `~/.local/share/ircx/logs` | where logs go: LOG_DIR/SERVER/WINDOW.log |
| `ircx.autoreconnect` | `yes` | reconnect after a dropped connection (10 s, doubling to 5 min) |
| `ircx.show_joins` | `yes` | show joins, parts and quits |
| `ircx.nicklist` | `yes` | show the nick list beside channels |
| `ircx.flood_lines` | `5` | lines sent at once before throttling |
| `ircx.flood_delay` | `0.7` | seconds between lines once throttled |
| `ircx.ctcp_version` | `IRCx 0.1 (C++11, Graphicx TUI, QBX scripts, MCP)` | the CTCP VERSION reply |
| `dcc.ip` |  | address offered in DCC CHAT (empty: the address of the server connection) |
| `dcc.auto_accept` | `no` | accept DCC CHAT offers without /dcc accept |
| `script.dir` | `~/.config/ircx/scripts` | where scripts are looked up and autoloaded from |
| `script.autoload` | `yes` | load every *.bas in script.dir at start |
| `script.budget` | `2000000` | statements a script may run per event before it is stopped |
| `mcp.http` | `no` | serve MCP (Streamable HTTP) while the client runs |
| `mcp.bind` | `127.0.0.1` | address the MCP HTTP server listens on |
| `mcp.port` | `6677` | port of the MCP HTTP server (POST /mcp) |
| `mcp.token` |  | if set, clients must send Authorization: Bearer TOKEN |
| `mcp.allow_raw` | `yes` | offer the send_raw and run_command tools |
| `ai.base_url` | `http://ai-pro.local:11434/v1` | OpenAI-compatible API base (http only; https through a local TLS tunnel) |
| `ai.model` |  | model name (empty: the first one /v1/models lists) |
| `ai.api_key` |  | sent as Authorization: Bearer KEY (empty: none) |
| `ai.timeout` | `180` | seconds to wait for an answer |
| `ai.max_steps` | `6` | tool-call rounds per question |
| `ai.temperature` | `0.3` | sampling temperature (empty: the server's default) |
| `ai.tools` | `yes` | let the assistant call the client's tools |
| `ai.tool_list` |  | only these tools (comma separated; empty: all): fewer tools, shorter prompts for small local models |
| `ai.system_prompt` |  | extra instructions added to the built-in system prompt |
| `ai.bot` | `no` | answer channel messages that start with ai.bot_trigger |
| `ai.bot_trigger` | `!ai` | prefix that addresses the bot |
| `ai.bot_admins` |  | masks (nick!user@host) whose requests may use every tool; others get read-only tools |
| `ai.bot_max_lines` | `4` | most lines the bot sends per answer |
| `server.*.host` |  | server address |
| `server.*.port` | `6667` | plain TCP port (TLS: README, "TLS through stunnel") |
| `server.*.nick` |  | nickname on this server (default ircx.nick) |
| `server.*.password` |  | server password (PASS) |
| `server.*.sasl_user` |  | SASL PLAIN account (empty: no SASL) |
| `server.*.sasl_password` |  | SASL PLAIN password |
| `server.*.autojoin` |  | channels joined after connecting (comma separated; #chan key) |
| `server.*.autoconnect` | `no` | connect at start |
| `server.*.perform` |  | commands run after connecting, separated by ';' (/msg NickServ ...) |

## TLS through stunnel

IRCx has no TLS code (no third-party libraries, and no home-made crypto). For
a server that needs TLS (port 6697), let [stunnel](https://www.stunnel.org/)
open the TLS connection and point IRCx at the local end:

```ini
; /usr/local/etc/stunnel/ircx.conf   (macOS: brew install stunnel; Linux: apt install stunnel4)
[libera-tls]
client = yes
accept = 127.0.0.1:6697
connect = irc.libera.chat:6697
verifyChain = yes
CAfile = /etc/ssl/cert.pem
checkHost = irc.libera.chat
```

```bash
stunnel /usr/local/etc/stunnel/ircx.conf
```

```
/server add libera-tls 127.0.0.1 6697
/connect libera-tls
```

The same works for an AI server that only speaks https: tunnel it to
`127.0.0.1:PORT` and set `ai.base_url = http://127.0.0.1:PORT/v1`.
`socat TCP-LISTEN:6697,bind=127.0.0.1,fork OPENSSL:irc.libera.chat:6697` does
the same in one line.

## Scripting

Scripts are [QBX](https://github.com/solariun/qbx) BASIC (a QBASIC dialect
with SUB / FUNCTION, arrays, SELECT CASE, TRY / CATCH, events and timers),
run by QBX's dependency-free C++11 engine, *Core11*
([docs/CORE11.md](https://github.com/solariun/qbx/blob/main/docs/CORE11.md)
in the qbx repository). Each script file gets its own interpreter; `*.bas`
files in `script.dir` (`~/.config/ircx/scripts`) load at start.

```basic
' hello.bas
SUB OnText(server$, channel$, nick$, text$)
    IF text$ = "!hello" THEN SAY channel$, "hello " + nick$ + ", I am " + ME$
END SUB

SUB Greet(args$, window$)            ' /greet NAME
    SAY window$, "welcome, " + args$ + "!"
END SUB

ON TEXT CALL OnText
ALIAS "greet", "Greet", "/greet NAME: welcome someone"
EVERY 600000 CALL Hourly             ' every 10 minutes (SUB Hourly elsewhere)
```

| Command | What it does |
|---|---|
| `/script load FILE` | load (or reload) a file: a path, or a name in `script.dir`; runs its top level, then `SUB SETUP` if any |
| `/script unload NAME`, `/script reload NAME` | `SUB SHUTDOWN` runs first; its aliases go away |
| `/script list`, `/script natives` | what is loaded; every native with its help |
| `/eval CODE` | a console interpreter that keeps its variables: `/eval PRINT JOIN$(USERS("#ircx"), ", ")` |

### Events

Write `ON NAME CALL Handler` (short for `ON EVENT "NAME" CALL Handler`).
The handler is a SUB; it gets these arguments (all strings) and may declare
fewer. Commands in a handler go to the event's server; `PRINT`, `ECHO` and
errors go to the event's window.

| Event | Handler arguments | When |
|---|---|---|
| `TEXT` | `server$, channel$, nick$, text$` | a message in a channel |
| `QUERY` | `server$, nick$, text$` | a private message (also a DCC CHAT line) |
| `ACTION` | `server$, target$, nick$, text$` | `/me` |
| `NOTICE` | `server$, target$, nick$, text$` | a notice from a user |
| `JOIN` | `server$, channel$, nick$, userhost$` | someone (or you) joins |
| `PART` | `server$, channel$, nick$, reason$` | someone leaves |
| `QUIT` | `server$, nick$, reason$` | someone quits |
| `KICK` | `server$, channel$, nick$, victim$, reason$` | a kick |
| `NICK` | `server$, old$, new$` | a nick change |
| `TOPIC` | `server$, channel$, nick$, topic$` | a topic change |
| `MODE` | `server$, target$, nick$, modes$` | a mode change |
| `INVITE` | `server$, channel$, nick$` | an invitation |
| `CTCP`, `CTCPREPLY` | `server$, nick$, command$, args$` | a CTCP request / reply |
| `CONNECT`, `DISCONNECT` | `server$` (+ `reason$`) | registered on a server / lost it |
| `OWN` | `server$, target$, text$` | a message you (or a script) sent |
| `NUMERIC` | `server$, code$, text$` | any numeric reply (`"306"`: now away ...) |
| `DCCCHAT` | `server$, nick$` | a DCC CHAT offer |

Names ignore case in BASIC, so a parameter called `nick$` hides the native
`NICK$`: use **`ME$`** for your own nick. Every call runs under
`script.budget` statements (a runaway loop is stopped and reported), events a
handler causes are not fed back more than 4 deep, and scripts cannot read
secret settings.

### Natives

| Native | What it does |
|---|---|
| `ACTION` | ACTION target$, text$: /me |
| `ALIAS` | ALIAS name$, handler$[, help$]: /name ARGS calls SUB handler(args$, window$) |
| `CHANNELS(...)` | CHANNELS([server$]): the channels joined (an array) |
| `COLOR$(...)` | COLOR$(fg[, bg]): the mIRC colour code (0-98) |
| `COMMAND` | COMMAND line$: a client command ("/whois bob") in the event's window |
| `CONNECTED(...)` | CONNECTED([server$]) |
| `CTCP` | CTCP nick$, command$[, args$] |
| `ECHO` | ECHO text$: show text in the event's window (no one else sees it) |
| `ISON(...)` | ISON(channel$, nick$): true when nick is in the channel |
| `ISOP(...)` | ISOP(channel$, nick$): true for an operator (or higher) |
| `ISVOICE(...)` | ISVOICE(channel$, nick$) |
| `JOIN` | JOIN channel$[, key$] |
| `KICK` | KICK channel$, nick$[, reason$] |
| `ME$` | your nick on the current server |
| `MODE` | MODE target$, modes$ ("+o bob") |
| `MSG` | MSG target$, text$: the same as SAY |
| `NICK` | NICK newnick$: change your nick |
| `NICK$` | the same as ME$ (but a parameter named nick$ hides it: names ignore case) |
| `NOTICE` | NOTICE target$, text$ |
| `PART` | PART channel$[, reason$] |
| `RAW` | RAW line$: a line to the server as it is |
| `SAY` | SAY target$, text$: a message to a channel, a nick or =nick (DCC) |
| `SERVER$` | the current server's name |
| `SERVERS` | every configured server (an array) |
| `SETTING$(...)` | SETTING$(key$): a setting's value (not secrets) |
| `SETTING.SET` | SETTING.SET key$, value$: change a setting (saved) |
| `STRIP$(...)` | STRIP$(text$): without colour and format codes |
| `TOPIC` | TOPIC channel$, text$ |
| `TOPIC$(...)` | TOPIC$(channel$) |
| `UNALIAS` | UNALIAS name$ |
| `USE` | USE server$: the server the following commands go to |
| `USERPREFIX$(...)` | USERPREFIX$(channel$, nick$): "@", "+", "@+" or "" |
| `USERS(...)` | USERS(channel$): the nicks in a channel, operators first (an array) |
| `WINDOW$` | the name of the event's window |

Language built-ins (QBX Core11): `ABS ARRAY.NEW ARRAY.PUSH ARRAY.SIZE ASC ASSERT ATN CDBL CHR$ CINT CLNG COS DATE$ EMIT ENDSWITH ERL ERR ERR$ ERR.CLEAR EXP FIX HEX$ INSTR INT JOIN$ LBOUND LCASE$ LEFT$ LEN LOG LTRIM$ MAX MID$ MIN NOW OCT$ RANDOMIZE REPLACE$ RIGHT$ RND RTRIM$ SGN SIN SPACE$ SPLIT SQR STARTSWITH STR$ STRING$ TAN TIME$ TIMER TRIGGER.AFTER TRIGGER.CANCEL TRIGGER.EVERY TRIM$ TYPENAME$ UBOUND UCASE$ VAL WILDMATCH`.

`BOLD$`, `ITALIC$`, `UNDERLINE$`, `REVERSE$`, `RESET$` (mIRC codes) and
`VERSION$` are constants. Not in Core11: `TYPE` records, `GOTO` / `GOSUB`,
`ON ERROR` (use `TRY` / `CATCH`), files and network modules.

The examples in [scripts/](scripts) (each is tested by `tests/test_script.cpp`):

| Script | What it shows |
|---|---|
| `greeter.bas` | `ON JOIN` welcome, `!hello` / `!help` with `SELECT CASE` |
| `dice.bas` | `!roll 2d6`: `SPLIT`, `RND`, a FUNCTION, `TRY` / `CATCH` for bad input |
| `seen.bas` | `!seen NICK`: arrays that grow (`ARRAY.PUSH`), searching them |
| `autoop.bas` | +o for trusted masks on join (`ISOP`, `WILDMATCH`, `MODE`); `/autoop add MASK` |
| `away.bas` | keeps what was said to you while away (`ON QUERY`, `ON NUMERIC` 305/306); `/missed` |
| `clock.bas` | `EVERY` timer and `/uptime` |

## MCP server

[MCP](https://modelcontextprotocol.io) lets an AI client (Claude Desktop,
Claude Code, an IDE, any agent) use IRCx as a tool: read channels, talk,
join, run scripts, change settings. JSON-RPC 2.0, protocol versions
`2025-06-18`, `2025-03-26`, `2024-11-05`; methods `initialize`, `ping`,
`tools/list`, `tools/call`, `resources/list`, `resources/templates/list`,
`resources/read`, `prompts/list` (empty), `logging/setLevel`; batches.

**stdio** — the AI client starts IRCx itself:

```json
{
  "mcpServers": {
    "ircx": { "command": "/usr/local/bin/ircx", "args": ["mcp"] }
  }
}
```

**Streamable HTTP** — while the TUI (or `--headless`) runs: `/mcp start` or
`mcp.http = yes`, then `POST http://127.0.0.1:6677/mcp` (one message or a
batch; answers are `application/json`, notifications get 202). The session id
comes back in `Mcp-Session-Id` from `initialize`; `DELETE /mcp` ends it;
`GET` is 405 (no server-sent stream). Requests with an `Origin` other than
localhost are refused (DNS rebinding); set `mcp.token` to require
`Authorization: Bearer TOKEN`. It listens on `mcp.bind` (127.0.0.1) only.

```bash
curl -s localhost:6677/mcp -H 'Content-Type: application/json' \
  -d '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"read_messages","arguments":{"server":"libera","window":"#ircx","limit":20}}}'
```

Every MCP request is noted in the `ircx` window (`mcp: tools/call ...`).
`run_command` and `send_raw` are offered only while `mcp.allow_raw` is yes.

### Tools

| Tool | Arguments | What it does |
|---|---|---|
| `list_servers` (read-only) |  | List the configured IRC servers with their connection state, our nick, network name and lag. |
| `list_channels` (read-only) | `server`? | List the open windows: channels (joined or not, topic, user count), private queries, DCC chats, with unread and highlight counts. |
| `list_users` (read-only) | `server`, `channel` | List the users of a channel with their prefixes (@ operator, + voice) and away state. |
| `read_messages` (read-only) | `server`?, `window`?, `limit`?, `contains`? | Read the most recent lines of a window (channel, query, =nick for DCC, "status" for a server's window); times are UTC ISO 8601, colours stripped. Without server and window: the window shown in the client. |
| `search_messages` (read-only) | `text`, `server`?, `window`?, `limit`? | Search every window's scrollback (or one window) for a text; oldest first. |
| `send_message` | `server`, `target`, `text`, `kind`? | Send a message (or an action, or a notice) to a channel or a nick; =nick sends over a DCC chat. Newlines send several lines. |
| `join_channel` | `server`, `channel`, `key`? | Join a channel. |
| `part_channel` | `server`, `channel`, `reason`? | Leave a channel. |
| `connect_server` | `name`, `host`?, `port`?, `nick`? | Connect to a configured server, or add one (give host, and port if not 6667) and connect. Plain TCP only. |
| `disconnect_server` | `name`, `reason`? | Disconnect from a server (it will not reconnect by itself). |
| `set_away` | `message`? | Mark yourself away on every server with a message, or back when the message is empty. |
| `run_script` | `code`?, `file`?, `server`? | Run QBX BASIC code in the client's script console (variables persist between calls; IRC natives such as SAY, USERS, ME$ are available) and return what it PRINTs. With file: load a script file from script.dir instead. |
| `list_scripts` (read-only) |  | List the loaded scripts and the script natives. |
| `get_settings` (read-only) | `key`? | Read settings (all, or one key such as ai.model or server.libera.host); secrets are masked. |
| `set_setting` | `key`, `value` | Change a setting and save it (README lists every key; e.g. ircx.away_message, server.NAME.autojoin, ai.bot). |
| `run_command` (admin) | `command`, `server`?, `window`? | Run a client command line exactly as typed (e.g. "/whois bob", "/mode #c +m", "/topic #c text") in a window; returns the lines it produced. |
| `send_raw` (admin) | `server`, `line` | Send a raw IRC protocol line to a server (e.g. "PRIVMSG ChanServ :OP #c"). |

Arguments marked `?` are optional; numbers and booleans may come as strings
(models do that). Resources: every window's log as
`ircx://log/SERVER/WINDOW` (`#` written `%23`, `SERVER` `_` for the `ircx`
window), `text/plain` — the end of the log file when logging is on, else the
scrollback; the template is `ircx://log/{server}/{window}`.

## AI assistant

Any OpenAI-compatible server works: Ollama (`http://host:11434/v1`),
llama.cpp's server, LM Studio (`:1234/v1`), vLLM (`:8000/v1`), LocalAI, or a
hosted API through a TLS tunnel. Set `ai.base_url` (with `/v1`), and
`ai.model` (empty: the first model `/v1/models` lists), `ai.api_key` if the
server wants one.

```
/ai summarize #ircx
/ai who is op in #ircx, and say hi to bob for me
/ai models            /ai model llama3.1:8b
/ai status            /ai clear            /ai bot on
```

The assistant gets a system prompt (where you are, your nick, the time), the
window's earlier exchanges (`/ai clear` forgets) and the tools; when the
model calls tools IRCx runs them (shown as `ai -> tool {...}` lines) and
sends the results back, up to `ai.max_steps` rounds, then shows the answer as
`ai>` lines. Requests run on a worker thread: the interface never waits. A
model that refuses function calling is asked again without tools.

**Channel bot**: with `ai.bot = yes`, a message starting with
`ai.bot_trigger` (`!ai what did I miss?`) in any channel is answered there,
addressed to the asker, in at most `ai.bot_max_lines` lines. People matching
`ai.bot_admins` (`nick!user@host` masks) get every tool (the bot can join,
op, change topics ...); everyone else gets read-only tools.

**Small local models**: every tool's description and schema go into the
prompt; `ai.tool_list = read_messages,list_users` offers only those (shorter
prompts, faster answers, fewer wrong calls).

Measured on the owner's LAN server `ai-pro.local` (port 80, an "easyai"
OpenAI-compatible server, model
`Qwen3.8-Flash-Next-GSQ-RCO-Coder-Uncen-IQ1_M-00001-of-00002`): see
[spec.md](spec.md), E9.

## DCC CHAT

`/dcc chat NICK` listens on a free port and offers it (CTCP
`DCC CHAT chat IP PORT`); the `=NICK` window opens when they connect (offers
expire after 2 minutes). An offer to you is shown with `/dcc accept NICK`
(`dcc.auto_accept` to take them all). Type in the `=NICK` window, or
`/msg =NICK text`; `/me` works; `/dcc close NICK`, `/dcc list`. The address
offered is `dcc.ip`, else the local address of the server connection (IPv4).
DCC SEND (files) is not supported: offers are shown and refused.

## Logs

With `ircx.log = yes` (default) every window is appended to
`LOG_DIR/SERVER/WINDOW.log` (`~/.local/share/ircx/logs/libera/#ircx.log`),
one line per event, colours stripped:
`2026-12-02 10:02:11 <bob> morning!`. MCP serves them as resources.

## Source

| Path | Contents |
|---|---|
| `src/util/` | strings, time, base64, UTF-8 cleaning, files |
| `src/json/` | JSON value, parser and writer (MCP, the OpenAI API) |
| `src/config/` | INI (round trip) and the settings with their table |
| `src/net/` | TCP sockets, the poll loop, HTTP/1.1 client and server |
| `src/irc/` | messages, mIRC formatting, the client engine (`Client`, `Protocol`, `Commands`, `Dcc`) |
| `src/script/` | the QBX bindings (`ScriptHost`) |
| `src/tools/` | the tool registry shared by MCP and the assistant |
| `src/mcp/` | the MCP server, stdio and HTTP transports |
| `src/ai/` | the OpenAI-compatible client and the assistant |
| `src/runtime/` | `Ircx`: every part wired together |
| `src/app/` | the TUI (`Tui`) and `main` — Graphicx widgets only |
| `scripts/` | example QBX scripts |
| `tests/` | the tests, `FakeIrcd.h` (an IRC server for tests), `Check.h` |
| `external/Graphicx`, `external/qbx` | submodules |

## Tests

`make test` runs them all (about 330 checks) and `check-no-render`.

| Test | Checks |
|---|---|
| `test_irc` | message parsing and formatting (tags, escapes, sources), CTCP, ISUPPORT, case mapping, text splitting, mIRC runs / strip / markup / typed codes, base64, server-time |
| `test_config` | INI round trip (comments, order, edits, new sections), settings (defaults, validation, servers, secrets, first run), JSON (RFC 8259 cases, escapes, surrogates, errors, depth) |
| `test_client` | two and three real clients on FakeIrcd: CAP + SASL, autojoin, names, messages, highlights, actions, CTCP, nick / topic / modes, whois, away, nick collision, flood control, ignore, part / quit, search, logs, DCC CHAT, reconnect and rejoin, PING |
| `test_script` | handlers, natives, aliases, timers, errors, budget, recursion guard, console, unload, every example script |
| `test_mcp` | JSON-RPC rules, initialize, tools/list and calls against a live client, resources, batches, stdio over pipes, Streamable HTTP (sessions, 202, 405, Origin, token), the real `ircx mcp` process |
| `test_ai` | the OpenAI client and the assistant on a fake API: models, tool call and answer, chunked bodies, a model without tools, errors, round limit, `askNow`, the channel bot's two tiers |
| `test_tui` | the interface offscreen (TestScreen): lists, chat, topic, typing, history, Tab completion, keys, colours, highlight notice, help and settings pages, theme |

## Licence

MIT — Copyright (c) 2026 Gustavo Campos. See [LICENSE](LICENSE).
