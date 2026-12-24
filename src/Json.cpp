// SPDX-License-Identifier: MIT
#include "inix/Json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace inix {

namespace {
const Json kNull;

void quote(const std::string& in, std::string& s) {
    s += '"';
    for (size_t i = 0; i < in.size(); ++i) {
        const unsigned char c = (unsigned char)in[i];
        if (c == '"') s += "\\\"";
        else if (c == '\\') s += "\\\\";
        else if (c == '\n') s += "\\n";
        else if (c == '\r') s += "\\r";
        else if (c == '\t') s += "\\t";
        else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); s += b; }
        else s += (char)c;
    }
    s += '"';
}

struct Parser {
    const char* p;
    const char* end;
    int depth;

    void ws() { while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) ++p; }
    bool lit(const char* w) {
        const size_t n = std::strlen(w);
        if ((size_t)(end - p) < n || std::memcmp(p, w, n) != 0) return false;
        p += n;
        return true;
    }
    static void utf8(unsigned c, std::string& s) {
        if (c < 0x80) s += (char)c;
        else if (c < 0x800) { s += (char)(0xC0 | (c >> 6)); s += (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) {
            s += (char)(0xE0 | (c >> 12)); s += (char)(0x80 | ((c >> 6) & 63)); s += (char)(0x80 | (c & 63));
        } else {
            s += (char)(0xF0 | (c >> 18)); s += (char)(0x80 | ((c >> 12) & 63));
            s += (char)(0x80 | ((c >> 6) & 63)); s += (char)(0x80 | (c & 63));
        }
    }
    bool hex4(unsigned& v) {
        if (end - p < 4) return false;
        v = 0;
        for (int i = 0; i < 4; ++i, ++p) {
            v <<= 4;
            if (*p >= '0' && *p <= '9') v |= (unsigned)(*p - '0');
            else if (*p >= 'a' && *p <= 'f') v |= (unsigned)(*p - 'a' + 10);
            else if (*p >= 'A' && *p <= 'F') v |= (unsigned)(*p - 'A' + 10);
            else return false;
        }
        return true;
    }
    bool str(std::string& s) {
        ++p;
        while (p < end && *p != '"') {
            if (*p != '\\') { s += *p++; continue; }
            if (++p >= end) return false;
            const char c = *p++;
            switch (c) {
                case 'n': s += '\n'; break;
                case 't': s += '\t'; break;
                case 'r': s += '\r'; break;
                case 'b': s += '\b'; break;
                case 'f': s += '\f'; break;
                case 'u': {
                    unsigned u;
                    if (!hex4(u)) return false;
                    if (u >= 0xD800 && u < 0xDC00 && end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                        p += 2;
                        unsigned lo;
                        if (!hex4(lo) || lo < 0xDC00 || lo > 0xDFFF) return false;
                        u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    if (u >= 0xD800 && u <= 0xDFFF) u = 0xFFFD;
                    utf8(u, s);
                    break;
                }
                case '"': case '\\': case '/': s += c; break;
                default: return false;
            }
        }
        if (p >= end) return false;
        ++p;
        return true;
    }
    bool value(Json& out) {
        if (++depth > 64) return false;
        ws();
        if (p >= end) return false;
        bool ok = false;
        if (*p == '{') {
            out = Json::object();
            ++p; ws();
            if (p < end && *p == '}') { ++p; ok = true; }
            else for (;;) {
                ws();
                if (p >= end || *p != '"') break;
                std::string k;
                if (!str(k)) break;
                ws();
                if (p >= end || *p++ != ':') break;
                Json v;
                if (!value(v)) break;
                out.set(k, v);
                ws();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == '}') { ++p; ok = true; }
                break;
            }
        } else if (*p == '[') {
            out = Json::array();
            ++p; ws();
            if (p < end && *p == ']') { ++p; ok = true; }
            else for (;;) {
                Json v;
                if (!value(v)) break;
                out.push(v);
                ws();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == ']') { ++p; ok = true; }
                break;
            }
        } else if (*p == '"') {
            std::string s;
            ok = str(s);
            out = Json(s);
        } else if (lit("true")) { out = Json(true); ok = true; }
        else if (lit("false")) { out = Json(false); ok = true; }
        else if (lit("null")) { out = Json(); ok = true; }
        else if (*p == '-' || (*p >= '0' && *p <= '9')) {
            std::string n;
            while (p < end && n.size() < 64 && std::strchr("+-.0123456789eE", *p) && *p) n += *p++;
            char* e = NULL;
            const double d = std::strtod(n.c_str(), &e);
            ok = e && *e == 0 && std::isfinite(d);
            out = Json(d);
        }
        --depth;
        return ok;
    }
};
}  // namespace

std::string Json::asText() const {
    if (type_ == String) return str_;
    if (type_ == Null || type_ == Array || type_ == Object) return "";
    return type_ == Bool ? (bool_ ? "on" : "off") : dump();
}

const Json& Json::at(size_t i) const { return i < arr_.size() ? arr_[i] : kNull; }

const Json& Json::get(const std::string& key) const {
    for (size_t i = 0; i < obj_.size(); ++i) if (obj_[i].first == key) return obj_[i].second;
    return kNull;
}

bool Json::has(const std::string& key) const {
    for (size_t i = 0; i < obj_.size(); ++i) if (obj_[i].first == key) return true;
    return false;
}

Json& Json::set(const std::string& key, const Json& v) {
    type_ = Object;
    for (size_t i = 0; i < obj_.size(); ++i)
        if (obj_[i].first == key) { obj_[i].second = v; return *this; }
    obj_.push_back(Member(key, v));
    return *this;
}

void Json::write(std::string& s) const {
    switch (type_) {
        case Null: s += "null"; break;
        case Bool: s += bool_ ? "true" : "false"; break;
        case Number: {
            char b[40];
            if (!std::isfinite(num_)) { s += "null"; break; }
            if (num_ == std::floor(num_) && std::fabs(num_) < 1e15) std::snprintf(b, sizeof b, "%.0f", num_);
            else std::snprintf(b, sizeof b, "%.10g", num_);
            s += b;
            break;
        }
        case String: quote(str_, s); break;
        case Array:
            s += '[';
            for (size_t i = 0; i < arr_.size(); ++i) { if (i) s += ','; arr_[i].write(s); }
            s += ']';
            break;
        case Object:
            s += '{';
            for (size_t i = 0; i < obj_.size(); ++i) {
                if (i) s += ',';
                quote(obj_[i].first, s);
                s += ':';
                obj_[i].second.write(s);
            }
            s += '}';
            break;
    }
}

bool Json::parse(const std::string& text, Json& out) {
    Parser q = { text.data(), text.data() + text.size(), 0 };
    if (!q.value(out)) return false;
    q.ws();
    return q.p == q.end;
}

}  // namespace inix
