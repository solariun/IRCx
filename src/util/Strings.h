// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/util/Strings.h
//  Layer:  Utilities
//
//  What this file does
//  -------------------
//  Small text helpers every layer uses: split / join / trim, ASCII case,
//  IRC wildcards, base64 (SASL PLAIN), times (wall clock, monotonic,
//  ISO 8601 from IRCv3 server-time, log stamps), and a UTF-8 cleaner for
//  text that came off the wire.
// ============================================================================
#ifndef IRCX_UTIL_STRINGS_H
#define IRCX_UTIL_STRINGS_H

#include <string>
#include <vector>

namespace ircx {

std::vector<std::string> split(const std::string& s, char sep, bool keepEmpty = false);
// Splits on runs of blanks; at most `max` parts (the last keeps the rest; 0 = no limit).
std::vector<std::string> words(const std::string& s, std::size_t max = 0);
std::string join(const std::vector<std::string>& parts, const std::string& sep);
std::string trim(const std::string& s);
std::string lower(const std::string& s);
std::string upperAscii(const std::string& s);
bool startsWith(const std::string& s, const std::string& prefix);
bool endsWith(const std::string& s, const std::string& suffix);
bool iequals(const std::string& a, const std::string& b);
// IRC wildcards (* and ?), ASCII case-insensitive.
bool wildMatch(const std::string& text, const std::string& pattern);
std::string base64Encode(const std::string& data);
std::string base64Decode(const std::string& text);
// Replaces invalid UTF-8 with U+FFFD and drops NUL.
std::string cleanUtf8(const std::string& s);
// "a b" -> "a b"; quotes for logs and JSON-free display.
std::string replaceAll(std::string s, const std::string& from, const std::string& to);

double wallClock();       // seconds since 1970, with fractions
double monotonicClock();  // seconds, monotonic
// IRCv3 server-time "2026-12-02T10:11:12.345Z" -> seconds since 1970 (0 when malformed).
double parseIsoTime(const std::string& s);
std::string isoTime(double t);  // UTC, millisecond precision
// strftime in local time.
std::string formatTime(double t, const std::string& format);
std::string toString(double v);  // "3", "2.5"
// Expands a leading "~/" with $HOME.
std::string expandHome(const std::string& path);
bool makeDirs(const std::string& path);  // like mkdir -p
bool readFile(const std::string& path, std::string& out);
bool writeFile(const std::string& path, const std::string& data);

}  // namespace ircx

#endif
