// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/config/Settings.h
//  Layer:  Configuration
//
//  What this file does
//  -------------------
//  The client's settings: an INI file (default ~/.config/ircx/ircx.ini)
//  read through dotted names, "section.key" ("ai.model",
//  "server.libera.host"), with a table of every known key, its default, its
//  kind and a help line (the /set command, the settings form, the MCP
//  tools and the README all use it).  Unknown keys in [ircx], [ai], [mcp],
//  [script] and [dcc] are refused; any key may go in a [server.NAME]
//  section, which defines a server.
// ============================================================================
#ifndef IRCX_CONFIG_SETTINGS_H
#define IRCX_CONFIG_SETTINGS_H

#include <string>
#include <vector>

#include "config/Ini.h"

namespace ircx {

struct SettingDef {
    const char* key;  // "ircx.nick"; "server.*.host" for per-server keys
    const char* def;
    enum Kind { Text, Number, Bool, Secret } kind;
    const char* help;
};

class Settings {
public:
    Settings();
    // The default path: $IRCX_CONFIG, else ~/.config/ircx/ircx.ini.
    static std::string defaultPath();
    // Loads `path`; a missing file is created with the defaults and a sample server.
    bool load(const std::string& path, std::string& error);
    bool save(std::string& error) const;
    const std::string& path() const { return path_; }

    std::string get(const std::string& dotted) const;  // the value or the default
    int getInt(const std::string& dotted) const;
    double getNum(const std::string& dotted) const;
    bool getBool(const std::string& dotted) const;
    // Validates (known key, number, yes/no) and stores; does not save.
    bool set(const std::string& dotted, const std::string& value, std::string& error);
    bool unset(const std::string& dotted);
    bool isSet(const std::string& dotted) const;

    static const std::vector<SettingDef>& defs();
    static const SettingDef* def(const std::string& dotted);  // also matches server.NAME.key
    // Every key that has a value or a default, "section.key" = value (secrets masked unless asked).
    std::vector<std::pair<std::string, std::string> > all(bool showSecrets = false) const;

    std::vector<std::string> serverNames() const;  // the [server.NAME] sections
    void removeServer(const std::string& name);

    Ini& ini() { return ini_; }
    const Ini& ini() const { return ini_; }

private:
    Ini ini_;
    std::string path_;
};

bool parseBool(const std::string& v, bool fallback = false);

}  // namespace ircx

#endif
