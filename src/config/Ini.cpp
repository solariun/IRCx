// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/config/Ini.cpp
//  Layer:  Configuration
//
//  What this file does
//  -------------------
//  Ini.h: one Line per line of text; edits touch only the lines they change.
// ============================================================================
#include "config/Ini.h"

#include "util/Strings.h"

namespace ircx {

namespace {

std::string quoteIfNeeded(const std::string& v) {
    if (v.empty()) return v;
    if (v[0] == ' ' || v[v.size() - 1] == ' ' || v[0] == '"' || v.find(';') == 0 || v.find('#') == 0) return "\"" + v + "\"";
    return v;
}

}  // namespace

void Ini::parse(const std::string& text) {
    lines_.clear();
    std::string section;
    std::vector<std::string> rows = split(text, '\n', true);
    if (!rows.empty() && rows.back().empty()) rows.pop_back();
    for (std::size_t i = 0; i < rows.size(); ++i) {
        std::string raw = rows[i];
        if (!raw.empty() && raw[raw.size() - 1] == '\r') raw.erase(raw.size() - 1);
        Line l;
        l.kind = Line::Other;
        l.raw = raw;
        const std::string t = trim(raw);
        if (t.size() >= 2 && t[0] == '[' && t[t.size() - 1] == ']') {
            l.kind = Line::Section;
            section = trim(t.substr(1, t.size() - 2));
        } else if (!t.empty() && t[0] != ';' && t[0] != '#' && t.find('=') != std::string::npos) {
            l.kind = Line::Key;
            const std::size_t eq = t.find('=');
            l.key = trim(t.substr(0, eq));
            std::string v = trim(t.substr(eq + 1));
            if (v.size() >= 2 && v[0] == '"' && v[v.size() - 1] == '"') v = v.substr(1, v.size() - 2);
            l.value = v;
        }
        l.section = section;
        lines_.push_back(l);
    }
}

std::string Ini::str() const {
    std::string out;
    for (std::size_t i = 0; i < lines_.size(); ++i) out += lines_[i].raw + "\n";
    return out;
}

bool Ini::load(const std::string& path, std::string& error) {
    std::string text;
    if (!readFile(path, text)) {
        error = "cannot read " + path;
        return false;
    }
    parse(text);
    return true;
}

bool Ini::save(const std::string& path, std::string& error) const {
    if (!writeFile(path, str())) {
        error = "cannot write " + path;
        return false;
    }
    return true;
}

int Ini::find(const std::string& section, const std::string& key) const {
    for (std::size_t i = 0; i < lines_.size(); ++i)
        if (lines_[i].kind == Line::Key && iequals(lines_[i].section, section) && iequals(lines_[i].key, key)) return static_cast<int>(i);
    return -1;
}

bool Ini::has(const std::string& section, const std::string& key) const { return find(section, key) >= 0; }

std::string Ini::get(const std::string& section, const std::string& key, const std::string& fallback) const {
    const int i = find(section, key);
    return i < 0 ? fallback : lines_[static_cast<std::size_t>(i)].value;
}

void Ini::set(const std::string& section, const std::string& key, const std::string& value) {
    const int i = find(section, key);
    if (i >= 0) {
        Line& l = lines_[static_cast<std::size_t>(i)];
        l.value = value;
        l.raw = l.key + " = " + quoteIfNeeded(value);
        return;
    }
    Line l;
    l.kind = Line::Key;
    l.section = section;
    l.key = key;
    l.value = value;
    l.raw = key + " = " + quoteIfNeeded(value);
    // after the last key line of the section (or its header)
    int at = -1;
    for (std::size_t k = 0; k < lines_.size(); ++k) {
        if (lines_[k].kind == Line::Section && iequals(lines_[k].section, section)) at = static_cast<int>(k);
        if (lines_[k].kind == Line::Key && iequals(lines_[k].section, section)) at = static_cast<int>(k);
    }
    if (at < 0) {
        if (!section.empty()) {
            if (!lines_.empty() && !trim(lines_.back().raw).empty()) {
                Line blank;
                blank.kind = Line::Other;
                blank.section = lines_.back().section;
                lines_.push_back(blank);
            }
            Line h;
            h.kind = Line::Section;
            h.section = section;
            h.raw = "[" + section + "]";
            lines_.push_back(h);
            lines_.push_back(l);
        } else lines_.insert(lines_.begin(), l);
        return;
    }
    lines_.insert(lines_.begin() + at + 1, l);
}

bool Ini::remove(const std::string& section, const std::string& key) {
    const int i = find(section, key);
    if (i < 0) return false;
    lines_.erase(lines_.begin() + i);
    return true;
}

void Ini::removeSection(const std::string& section) {
    std::vector<Line> keep;
    for (std::size_t i = 0; i < lines_.size(); ++i)
        if (!iequals(lines_[i].section, section) || (lines_[i].kind == Line::Other && false)) keep.push_back(lines_[i]);
    lines_.swap(keep);
}

std::vector<std::string> Ini::sections() const {
    std::vector<std::string> out;
    for (std::size_t i = 0; i < lines_.size(); ++i)
        if (lines_[i].kind == Line::Section) {
            bool seen = false;
            for (std::size_t k = 0; k < out.size(); ++k) seen = seen || iequals(out[k], lines_[i].section);
            if (!seen) out.push_back(lines_[i].section);
        }
    return out;
}

std::vector<std::string> Ini::keys(const std::string& section) const {
    std::vector<std::string> out;
    for (std::size_t i = 0; i < lines_.size(); ++i)
        if (lines_[i].kind == Line::Key && iequals(lines_[i].section, section)) out.push_back(lines_[i].key);
    return out;
}

}  // namespace ircx
