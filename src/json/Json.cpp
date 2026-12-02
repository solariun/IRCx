// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   src/json/Json.cpp
//  Layer:  Data (JSON)
//
//  What this file does
//  -------------------
//  Json.h: a recursive-descent parser over the text and a writer.
// ============================================================================
#include "json/Json.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace ircx {

namespace {

const Json& nullJson() {
    static const Json n;
    return n;
}

void appendUtf8(std::string& out, unsigned cp) {
    if (cp < 0x80) out += static_cast<char>(cp);
    else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

class Parser {
public:
    Parser(const std::string& t) : t_(t), i_(0) {}
    bool run(Json& out, std::string& error) {
        try {
            ws();
            out = value(0);
            ws();
            if (i_ != t_.size()) fail("unexpected text after the value");
            return true;
        } catch (const std::string& e) {
            error = e;
            return false;
        }
    }

private:
    void fail(const std::string& m) { throw "JSON: " + m + " at offset " + std::to_string(i_); }
    void ws() {
        while (i_ < t_.size() && (t_[i_] == ' ' || t_[i_] == '\t' || t_[i_] == '\n' || t_[i_] == '\r')) ++i_;
    }
    bool lit(const char* s) {
        std::size_t n = 0;
        while (s[n]) ++n;
        if (t_.compare(i_, n, s) == 0) {
            i_ += n;
            return true;
        }
        return false;
    }
    Json value(int depth) {
        if (depth > 128) fail("nested too deeply");
        if (i_ >= t_.size()) fail("unexpected end");
        const char c = t_[i_];
        if (c == '{') return object(depth);
        if (c == '[') return array(depth);
        if (c == '"') return Json(string());
        if (lit("true")) return Json(true);
        if (lit("false")) return Json(false);
        if (lit("null")) return Json();
        if (c == '-' || (c >= '0' && c <= '9')) return number();
        fail(std::string("unexpected character '") + c + "'");
        return Json();
    }
    Json number() {
        const std::size_t start = i_;
        if (t_[i_] == '-') ++i_;
        if (i_ >= t_.size() || !std::isdigit(static_cast<unsigned char>(t_[i_]))) fail("bad number");
        if (t_[i_] == '0') ++i_;
        else
            while (i_ < t_.size() && std::isdigit(static_cast<unsigned char>(t_[i_]))) ++i_;
        if (i_ < t_.size() && t_[i_] == '.') {
            ++i_;
            if (i_ >= t_.size() || !std::isdigit(static_cast<unsigned char>(t_[i_]))) fail("bad number");
            while (i_ < t_.size() && std::isdigit(static_cast<unsigned char>(t_[i_]))) ++i_;
        }
        if (i_ < t_.size() && (t_[i_] == 'e' || t_[i_] == 'E')) {
            ++i_;
            if (i_ < t_.size() && (t_[i_] == '+' || t_[i_] == '-')) ++i_;
            if (i_ >= t_.size() || !std::isdigit(static_cast<unsigned char>(t_[i_]))) fail("bad number");
            while (i_ < t_.size() && std::isdigit(static_cast<unsigned char>(t_[i_]))) ++i_;
        }
        return Json(std::strtod(t_.substr(start, i_ - start).c_str(), 0));
    }
    unsigned hex4() {
        if (i_ + 4 > t_.size()) fail("bad \\u escape");
        unsigned v = 0;
        for (int k = 0; k < 4; ++k) {
            const char c = t_[i_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<unsigned>(c - 'A' + 10);
            else fail("bad \\u escape");
        }
        return v;
    }
    std::string string() {
        ++i_;  // "
        std::string out;
        for (;;) {
            if (i_ >= t_.size()) fail("unterminated string");
            const char c = t_[i_++];
            if (c == '"') break;
            if (static_cast<unsigned char>(c) < 0x20) fail("control character in a string");
            if (c != '\\') {
                out += c;
                continue;
            }
            if (i_ >= t_.size()) fail("unterminated string");
            const char e = t_[i_++];
            switch (e) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                unsigned cp = hex4();
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    if (i_ + 6 <= t_.size() && t_[i_] == '\\' && t_[i_ + 1] == 'u') {
                        i_ += 2;
                        const unsigned lo = hex4();
                        if (lo >= 0xDC00 && lo <= 0xDFFF) cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        else cp = 0xFFFD;
                    } else cp = 0xFFFD;
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) cp = 0xFFFD;
                appendUtf8(out, cp);
                break;
            }
            default:
                fail("bad escape");
            }
        }
        return out;
    }
    Json array(int depth) {
        ++i_;
        Json a = Json::array();
        ws();
        if (i_ < t_.size() && t_[i_] == ']') {
            ++i_;
            return a;
        }
        for (;;) {
            ws();
            a.push(value(depth + 1));
            ws();
            if (i_ < t_.size() && t_[i_] == ',') {
                ++i_;
                continue;
            }
            if (i_ < t_.size() && t_[i_] == ']') {
                ++i_;
                return a;
            }
            fail("expected ',' or ']'");
        }
    }
    Json object(int depth) {
        ++i_;
        Json o = Json::object();
        ws();
        if (i_ < t_.size() && t_[i_] == '}') {
            ++i_;
            return o;
        }
        for (;;) {
            ws();
            if (i_ >= t_.size() || t_[i_] != '"') fail("expected a key");
            const std::string k = string();
            ws();
            if (i_ >= t_.size() || t_[i_] != ':') fail("expected ':'");
            ++i_;
            ws();
            o.set(k, value(depth + 1));
            ws();
            if (i_ < t_.size() && t_[i_] == ',') {
                ++i_;
                continue;
            }
            if (i_ < t_.size() && t_[i_] == '}') {
                ++i_;
                return o;
            }
            fail("expected ',' or '}'");
        }
    }
    const std::string& t_;
    std::size_t i_;
};

}  // namespace

Json Json::parse(const std::string& text, std::string& error) {
    Json out;
    Parser p(text);
    if (!p.run(out, error)) return Json();
    error.clear();
    return out;
}

const std::string& Json::str() const {
    static const std::string empty;
    return type_ == String ? s_ : empty;
}

std::size_t Json::size() const { return type_ == Array ? arr_.size() : type_ == Object ? obj_.size() : 0; }

const Json& Json::operator[](std::size_t i) const { return type_ == Array && i < arr_.size() ? arr_[i] : nullJson(); }

Json& Json::push(const Json& v) {
    if (type_ != Array) {
        *this = array();
    }
    arr_.push_back(v);
    return *this;
}

bool Json::has(const std::string& key) const {
    for (std::size_t i = 0; i < obj_.size(); ++i)
        if (obj_[i].first == key) return true;
    return false;
}

const Json& Json::operator[](const std::string& key) const {
    if (type_ == Object)
        for (std::size_t i = 0; i < obj_.size(); ++i)
            if (obj_[i].first == key) return obj_[i].second;
    return nullJson();
}

Json& Json::set(const std::string& key, const Json& v) {
    if (type_ != Object) *this = object();
    for (std::size_t i = 0; i < obj_.size(); ++i)
        if (obj_[i].first == key) {
            obj_[i].second = v;
            return *this;
        }
    obj_.push_back(std::make_pair(key, v));
    return *this;
}

Json* Json::find(const std::string& key) {
    for (std::size_t i = 0; i < obj_.size(); ++i)
        if (obj_[i].first == key) return &obj_[i].second;
    return 0;
}

bool Json::remove(const std::string& key) {
    for (std::size_t i = 0; i < obj_.size(); ++i)
        if (obj_[i].first == key) {
            obj_.erase(obj_.begin() + static_cast<long>(i));
            return true;
        }
    return false;
}

std::string Json::quote(const std::string& s) {
    std::string out = "\"";
    for (std::size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        default:
            if (c < 0x20 || c == 0x7F) {
                char b[8];
                std::snprintf(b, sizeof b, "\\u%04x", c);
                out += b;
            } else out += static_cast<char>(c);
        }
    }
    return out + "\"";
}

void Json::write(std::string& out, int indent, int level) const {
    const std::string nl = indent ? "\n" : "";
    const std::string pad = indent ? std::string(static_cast<std::size_t>(indent * (level + 1)), ' ') : "";
    const std::string padEnd = indent ? std::string(static_cast<std::size_t>(indent * level), ' ') : "";
    switch (type_) {
    case Null: out += "null"; break;
    case Bool: out += b_ ? "true" : "false"; break;
    case Number: {
        if (!std::isfinite(n_)) {
            out += "null";
            break;
        }
        char b[32];
        if (n_ == std::floor(n_) && std::fabs(n_) < 1e15) std::snprintf(b, sizeof b, "%lld", static_cast<long long>(n_));
        else {
            std::snprintf(b, sizeof b, "%.15g", n_);  // the shortest text that reads back the same
            if (std::strtod(b, 0) != n_) std::snprintf(b, sizeof b, "%.17g", n_);
        }
        out += b;
        break;
    }
    case String: out += quote(s_); break;
    case Array:
        if (arr_.empty()) {
            out += "[]";
            break;
        }
        out += "[" + nl;
        for (std::size_t i = 0; i < arr_.size(); ++i) {
            out += pad;
            arr_[i].write(out, indent, level + 1);
            out += (i + 1 < arr_.size() ? "," : "") + nl;
        }
        out += padEnd + "]";
        break;
    case Object:
        if (obj_.empty()) {
            out += "{}";
            break;
        }
        out += "{" + nl;
        for (std::size_t i = 0; i < obj_.size(); ++i) {
            out += pad + quote(obj_[i].first) + (indent ? ": " : ":");
            obj_[i].second.write(out, indent, level + 1);
            out += (i + 1 < obj_.size() ? "," : "") + nl;
        }
        out += padEnd + "}";
        break;
    }
}

std::string Json::dump() const {
    std::string out;
    write(out, 0, 0);
    return out;
}

std::string Json::pretty(int indent) const {
    std::string out;
    write(out, indent, 0);
    return out;
}

}  // namespace ircx
