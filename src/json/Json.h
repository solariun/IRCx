// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/json/Json.h
//  Layer:  Data (JSON)
//
//  What this file does
//  -------------------
//  A small JSON value, parser and writer for JSON-RPC (MCP) and the OpenAI
//  API: null, booleans, numbers (double), strings (UTF-8, \u escapes with
//  surrogate pairs), arrays, and objects that keep their keys' order.
//  The parser is strict (RFC 8259), bounded in depth (128) and reports the
//  byte offset of an error; the writer escapes control characters and emits
//  compact text.
//
//      Json j = Json::parse("{\"a\":[1,true]}", error);
//      j["a"][0].number();           // 1
//      Json o = Json::object();  o.set("x", "y");  o.dump();   // {"x":"y"}
// ============================================================================
#ifndef IRCX_JSON_JSON_H
#define IRCX_JSON_JSON_H

#include <string>
#include <utility>
#include <vector>

namespace ircx {

class Json {
public:
    enum Type { Null, Bool, Number, String, Array, Object };
    Json() : type_(Null), b_(false), n_(0) {}
    Json(bool b) : type_(Bool), b_(b), n_(0) {}
    Json(int n) : type_(Number), b_(false), n_(n) {}
    Json(long n) : type_(Number), b_(false), n_(static_cast<double>(n)) {}
    Json(long long n) : type_(Number), b_(false), n_(static_cast<double>(n)) {}
    Json(unsigned n) : type_(Number), b_(false), n_(n) {}
    Json(unsigned long n) : type_(Number), b_(false), n_(static_cast<double>(n)) {}
    Json(double n) : type_(Number), b_(false), n_(n) {}
    Json(const std::string& s) : type_(String), b_(false), n_(0), s_(s) {}
    Json(const char* s) : type_(String), b_(false), n_(0), s_(s) {}
    static Json array() {
        Json j;
        j.type_ = Array;
        return j;
    }
    static Json object() {
        Json j;
        j.type_ = Object;
        return j;
    }
    static Json parse(const std::string& text, std::string& error);

    Type type() const { return type_; }
    bool isNull() const { return type_ == Null; }
    bool isBool() const { return type_ == Bool; }
    bool isNumber() const { return type_ == Number; }
    bool isString() const { return type_ == String; }
    bool isArray() const { return type_ == Array; }
    bool isObject() const { return type_ == Object; }

    // Values with a fallback when the type differs.
    bool boolean(bool d = false) const { return type_ == Bool ? b_ : d; }
    double number(double d = 0) const { return type_ == Number ? n_ : d; }
    const std::string& str() const;  // "" unless a string
    std::string str(const std::string& d) const { return type_ == String ? s_ : d; }

    // Arrays
    std::size_t size() const;  // elements or members
    const Json& operator[](std::size_t i) const;  // null when out of range
    const Json& operator[](int i) const { return (*this)[static_cast<std::size_t>(i < 0 ? size() : static_cast<std::size_t>(i))]; }
    Json& push(const Json& v);
    const std::vector<Json>& items() const { return arr_; }

    // Objects
    bool has(const std::string& key) const;
    const Json& operator[](const std::string& key) const;  // null when absent
    const Json& operator[](const char* key) const { return (*this)[std::string(key)]; }
    Json& set(const std::string& key, const Json& v);  // replaces or appends; returns *this
    Json* find(const std::string& key);
    bool remove(const std::string& key);
    const std::vector<std::pair<std::string, Json> >& members() const { return obj_; }

    std::string dump() const;
    // Pretty text, indented by `indent` spaces.
    std::string pretty(int indent = 2) const;

    static std::string quote(const std::string& s);  // a JSON string literal

private:
    void write(std::string& out, int indent, int level) const;
    Type type_;
    bool b_;
    double n_;
    std::string s_;
    std::vector<Json> arr_;
    std::vector<std::pair<std::string, Json> > obj_;
};

}  // namespace ircx

#endif
