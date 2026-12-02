// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/config/Ini.h
//  Layer:  Configuration
//
//  What this file does
//  -------------------
//  An INI document that survives a round trip: comments (; and #), blank
//  lines, the order of sections and keys and the text of untouched lines are
//  kept; set() changes a value in place or appends it to its section
//  (creating the section at the end).  Section and key names compare without
//  regard to ASCII case.  Values are the text after '=' with blanks trimmed;
//  a value in double quotes keeps its blanks.
// ============================================================================
#ifndef IRCX_CONFIG_INI_H
#define IRCX_CONFIG_INI_H

#include <string>
#include <vector>

namespace ircx {

class Ini {
public:
    void parse(const std::string& text);
    std::string str() const;
    bool load(const std::string& path, std::string& error);
    bool save(const std::string& path, std::string& error) const;

    bool has(const std::string& section, const std::string& key) const;
    std::string get(const std::string& section, const std::string& key, const std::string& fallback = std::string()) const;
    void set(const std::string& section, const std::string& key, const std::string& value);
    bool remove(const std::string& section, const std::string& key);
    void removeSection(const std::string& section);
    std::vector<std::string> sections() const;
    std::vector<std::string> keys(const std::string& section) const;

private:
    struct Line {
        enum Kind { Other, Section, Key } kind;
        std::string raw;      // the text as read (Other, Section) or written
        std::string section;  // the section it belongs to
        std::string key, value;
    };
    int find(const std::string& section, const std::string& key) const;
    std::vector<Line> lines_;
};

}  // namespace ircx

#endif
