// INIx - a small JSON value: parse, build, print. SPDX-License-Identifier: MIT
#pragma once
#include <string>
#include <utility>
#include <vector>

namespace inix {

class Json {
public:
    enum Type { Null, Bool, Number, String, Array, Object };
    typedef std::pair<std::string, Json> Member;

    Json() : type_(Null), bool_(false), num_(0) {}
    Json(bool b) : type_(Bool), bool_(b), num_(0) {}
    Json(int n) : type_(Number), bool_(false), num_(n) {}
    Json(long n) : type_(Number), bool_(false), num_((double)n) {}
    Json(long long n) : type_(Number), bool_(false), num_((double)n) {}
    Json(size_t n) : type_(Number), bool_(false), num_((double)n) {}
    Json(double n) : type_(Number), bool_(false), num_(n) {}
    Json(const char* s) : type_(String), bool_(false), num_(0), str_(s) {}
    Json(const std::string& s) : type_(String), bool_(false), num_(0), str_(s) {}
    static Json array() { Json j; j.type_ = Array; return j; }
    static Json object() { Json j; j.type_ = Object; return j; }

    Type type() const { return type_; }
    bool isObject() const { return type_ == Object; }
    bool isArray() const { return type_ == Array; }
    bool isString() const { return type_ == String; }
    bool asBool(bool d = false) const { return type_ == Bool ? bool_ : d; }
    double asNumber(double d = 0) const { return type_ == Number ? num_ : d; }
    std::string asString(const std::string& d = "") const { return type_ == String ? str_ : d; }
    // A string, number or boolean as text (settings arrive as any of them).
    std::string asText() const;

    size_t size() const { return type_ == Array ? arr_.size() : obj_.size(); }
    const Json& at(size_t i) const;                 // null when out of range
    const Json& get(const std::string& key) const;  // null when missing
    bool has(const std::string& key) const;
    const std::vector<Member>& members() const { return obj_; }

    Json& set(const std::string& key, const Json& v);
    Json& push(const Json& v) { type_ = Array; arr_.push_back(v); return *this; }

    std::string dump() const { std::string s; write(s); return s; }
    static bool parse(const std::string& text, Json& out);

private:
    void write(std::string& s) const;
    Type type_;
    bool bool_;
    double num_;
    std::string str_;
    std::vector<Json> arr_;
    std::vector<Member> obj_;
};

}  // namespace inix
