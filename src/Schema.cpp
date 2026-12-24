// SPDX-License-Identifier: MIT
#include "inix/Schema.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <regex>
#include <set>
#include <sys/stat.h>

#include "Text.h"

namespace inix {

namespace {
const char* const kTypes[] = {"text", "secret", "integer", "real", "switch", "choice", "path", "color",
                              "host", "url", "email", "date", "time", "duration", "size"};
const size_t kTypeCount = sizeof kTypes / sizeof kTypes[0];
// std::regex recurses once per character on some libraries: a long value could exhaust the stack.
const size_t kRegexLimit = 1024;

bool number(const std::string& s, double& v) {
    if (s.empty() || s.find_first_of("xXpPnN") != std::string::npos) return false;   // no hex, nan, inf
    char* e = NULL;
    v = std::strtod(s.c_str(), &e);
    return *e == 0 && std::isfinite(v);
}
bool digits(const std::string& s, size_t a, size_t n, int& v) {
    v = 0;
    if (a + n > s.size()) return false;
    for (size_t i = a; i < a + n; ++i) { if (s[i] < '0' || s[i] > '9') return false; v = v * 10 + s[i] - '0'; }
    return true;
}
bool isDate(const std::string& s) {
    int y, m, d;
    if (s.size() != 10 || s[4] != '-' || s[7] != '-' || !digits(s, 0, 4, y) || !digits(s, 5, 2, m) || !digits(s, 8, 2, d)) return false;
    static const int len[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m < 1 || m > 12 || d < 1) return false;
    return d <= len[m - 1] + (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0) ? 1 : 0);
}
bool isTime(const std::string& s) {
    int h, m, c = 0;
    if ((s.size() != 5 && s.size() != 8) || s[2] != ':' || !digits(s, 0, 2, h) || !digits(s, 3, 2, m)) return false;
    if (s.size() == 8 && (s[5] != ':' || !digits(s, 6, 2, c))) return false;
    return h < 24 && m < 60 && c < 60;
}
bool isIp4(const std::string& s) {
    int parts = 0;
    size_t a = 0;
    for (;;) {
        size_t b = s.find('.', a);
        if (b == std::string::npos) b = s.size();
        int v;
        if (b == a || b - a > 3 || !digits(s, a, b - a, v) || v > 255) return false;
        ++parts;
        if (b == s.size()) return parts == 4;
        a = b + 1;
    }
}
bool isHost(const std::string& in) {
    std::string s = in;
    if (s.find(':') != std::string::npos) {   // IPv6: groups of up to four hex digits, one "::" at most
        if (s[0] == '[' && s[s.size() - 1] == ']') s = s.substr(1, s.size() - 2);
        const size_t gap = s.find("::");
        if (gap != std::string::npos && s.find("::", gap + 1) != std::string::npos) return false;
        if (s.size() < 2 || (s[0] == ':' && gap != 0) || (s[s.size() - 1] == ':' && gap != s.size() - 2)) return false;
        int groups = 0, run = 0;
        for (size_t i = 0; i <= s.size(); ++i) {
            if (i == s.size() || s[i] == ':') { if (run) ++groups; run = 0; }
            else if (!std::isxdigit((unsigned char)s[i]) || ++run > 4) return false;
        }
        return gap == std::string::npos ? groups == 8 : groups < 8;
    }
    if (s.find_first_not_of("0123456789.") == std::string::npos) return isIp4(s);
    if (s.empty() || s.size() > 253) return false;
    size_t run = 0;
    for (size_t i = 0; i <= s.size(); ++i) {
        if (i == s.size() || s[i] == '.') {
            if (run == 0 || run > 63 || s[i - 1] == '-' || s[i - run] == '-') return false;
            run = 0;
        } else if (std::isalnum((unsigned char)s[i]) || s[i] == '-' || s[i] == '_') ++run;
        else return false;
    }
    return true;
}
bool isUrl(const std::string& s) {
    const size_t c = s.find("://");
    if (c == std::string::npos || c == 0 || c + 3 >= s.size()) return false;
    for (size_t i = 0; i < c; ++i) if (!std::isalnum((unsigned char)s[i]) && !std::strchr("+-.", s[i])) return false;
    for (size_t i = 0; i < s.size(); ++i) if ((unsigned char)s[i] <= 0x20) return false;
    if (s.compare(0, c, "file") == 0) return true;
    std::string h = s.substr(c + 3, s.find_first_of("/?#", c + 3) - (c + 3));
    if (h.rfind('@') != std::string::npos) h = h.substr(h.rfind('@') + 1);
    if (!h.empty() && h[0] == '[') return h.find(']') != std::string::npos && isHost(h.substr(0, h.find(']') + 1));
    return isHost(h.substr(0, h.find(':')));
}
bool isEmail(const std::string& s) {
    const size_t a = s.rfind('@');
    if (a == std::string::npos || a == 0 || a > 64 || s.find_first_of(" \t,;<>()") != std::string::npos) return false;
    return s.find('.', a) != std::string::npos && isHost(s.substr(a + 1));
}

// "1h30m": numbers with units, largest first is not demanded.
bool units(const std::string& in, const char* const* names, const double* factors, size_t n, double& out) {
    const std::string s = lower(trim(in));
    out = 0;
    size_t i = 0;
    if (s.empty()) return false;
    while (i < s.size()) {
        size_t a = i;
        while (i < s.size() && ((s[i] >= '0' && s[i] <= '9') || s[i] == '.')) ++i;
        double v;
        if (i == a || !number(s.substr(a, i - a), v)) return false;
        while (i < s.size() && s[i] == ' ') ++i;
        a = i;
        while (i < s.size() && std::isalpha((unsigned char)s[i])) ++i;
        const std::string u = s.substr(a, i - a);
        while (i < s.size() && s[i] == ' ') ++i;
        size_t k = 0;
        while (k < n && u != names[k]) ++k;
        if (k == n) return false;
        out += v * factors[k];
    }
    return true;
}

std::string choicesText(const std::vector<Param::Option>& o) {
    std::string s;
    for (size_t i = 0; i < o.size(); ++i) s += (i ? ", " : "") + o[i].value;
    return s;
}
std::vector<std::string> split(const std::string& s, char c) {
    std::vector<std::string> v;
    size_t a = 0;
    for (;;) {
        const size_t b = s.find(c, a);
        v.push_back(s.substr(a, b == std::string::npos ? b : b - a));
        if (b == std::string::npos) return v;
        a = b + 1;
    }
}
Json strings(const std::vector<std::string>& v) { Json a = Json::array(); for (size_t i = 0; i < v.size(); ++i) a.push(v[i]); return a; }
Json strings(const std::vector<Condition>& v) { Json a = Json::array(); for (size_t i = 0; i < v.size(); ++i) a.push(v[i].text()); return a; }
}  // namespace

bool parseDuration(const std::string& s, double& v) {
    static const char* const n[] = {"", "ms", "s", "sec", "m", "min", "h", "d", "w"};
    static const double f[] = {1, 0.001, 1, 1, 60, 60, 3600, 86400, 604800};
    return units(s, n, f, 9, v);
}
bool parseSize(const std::string& s, double& v) {
    static const char* const n[] = {"", "b", "k", "kb", "kib", "m", "mb", "mib", "g", "gb", "gib", "t", "tb", "tib"};
    static const double K = 1024, f[] = {1, 1, K, K, K, K*K, K*K, K*K, K*K*K, K*K*K, K*K*K, K*K*K*K, K*K*K*K, K*K*K*K};
    return units(s, n, f, 14, v);
}

std::vector<std::string> splitList(const std::string& s) {
    std::vector<std::string> v;
    std::string item;
    bool quoted = false, was = false;
    for (size_t i = 0; i <= s.size(); ++i) {
        if (i == s.size() || (s[i] == ',' && !quoted)) {
            const std::string t = was ? item : trim(item);
            if (was || !t.empty()) v.push_back(t);
            item.clear();
            was = false;
        } else if (s[i] == '"' && (quoted || trim(item).empty())) {
            if (!quoted) item.clear();
            quoted = !quoted;
            was = true;
        } else if (s[i] == '\\' && quoted && i + 1 < s.size()) item += s[++i];
        else if (!was || quoted) item += s[i];
    }
    return v;
}
std::string joinList(const std::vector<std::string>& v) {
    std::string s;
    for (size_t i = 0; i < v.size(); ++i) {
        if (i) s += ", ";
        if (!v[i].empty() && v[i].find_first_of(",\"") == std::string::npos && trim(v[i]) == v[i]) { s += v[i]; continue; }
        s += '"';
        for (size_t k = 0; k < v[i].size(); ++k) { if (v[i][k] == '"' || v[i][k] == '\\') s += '\\'; s += v[i][k]; }
        s += '"';
    }
    return s;
}

double numberOf(const Param& p, const std::string& s) {
    double v = 0;
    if (p.type() == Duration) parseDuration(s, v);
    else if (p.type() == Size) parseSize(s, v);
    else number(s, v);
    return v;
}

bool Condition::parse(const std::string& t, Condition& c) {
    const size_t i = t.find_first_of("=!<>");
    if (i == std::string::npos || i == 0) return false;
    c.key = trim(t.substr(0, i));
    c.op = t[i];
    size_t v = i + 1;
    if (c.op == '!') { if (v >= t.size() || t[v] != '=') return false; ++v; }
    c.value = trim(t.substr(v));
    return true;
}
std::string Condition::text() const { return key + (op == '!' ? "!=" : std::string(1, op)) + value; }

Param::Param(const std::string& key, Type t, const std::string& def, bool list)
    : key_(key), def_(def), label_(Document::nameOf(key)), type_(t), list_(list), ranged_(false), strictStep_(false),
      unique_(false), required_(false), restart_(false), advanced_(false), readOnly_(false), min_(0), max_(0), step_(0),
      minLen_(0), maxLen_(4096), minItems_(0), maxItems_(1000), pathRule_(AnyPath) {
    std::replace(label_.begin(), label_.end(), '_', ' ');
    if (!label_.empty()) label_[0] = (char)std::toupper((unsigned char)label_[0]);
}

Param& Param::regex(const std::string& pattern, const std::string& says) {
    pattern_ = pattern;
    patternSays_ = says;
    try {
        const std::shared_ptr<std::regex> r(new std::regex(pattern, std::regex::ECMAScript | std::regex::optimize));
        match_ = [r](const std::string& s) {
            try { return s.size() <= kRegexLimit && std::regex_match(s, *r); }
            catch (const std::regex_error&) { return false; }   // too complex for this value
        };
    } catch (const std::regex_error&) { match_ = std::function<bool(const std::string&)>(); }
    return *this;
}
Param& Param::option(const std::string& v, const std::string& l, const std::string& h, const std::string& icon) {
    const Option o = {v, l.empty() ? v : l, h, icon};
    options_.push_back(o);
    return *this;
}
Param& Param::when(const std::string& t) {
    Condition c;
    if (!Condition::parse(t, c)) { c.key = t; c.op = '='; }   // selfCheck names it
    when_.push_back(c);
    return *this;
}
Param& Param::requiredWhen(const std::string& t) {
    Condition c;
    if (!Condition::parse(t, c)) { c.key = t; c.op = '='; }
    requiredWhen_.push_back(c);
    return *this;
}
bool Param::hasTag(const std::string& t) const { return std::find(tags_.begin(), tags_.end(), t) != tags_.end(); }

bool Param::checkOne(const std::string& in, std::string& out, std::string& why) const {
    out = in;
    double v = 0;
    switch (type_) {
        case Integer:
        case Real:
            if (!number(in, v)) { why = "must be a number"; return false; }
            if (type_ == Integer && (v != std::floor(v) || std::fabs(v) > 9007199254740992.0)) { why = "must be a whole number"; return false; }
            out = type_ == Integer ? [&]() { char b[32]; std::snprintf(b, sizeof b, "%.0f", v == 0 ? 0.0 : v); return std::string(b); }() : num(v);
            break;
        case Duration: if (!parseDuration(in, v)) { why = "must be a length of time like 90s, 5m or 1h30m"; return false; } break;
        case Size: if (!parseSize(in, v)) { why = "must be a size like 512KB, 25MB or 2GB"; return false; } break;
        case Switch: {
            const std::string s = lower(in);
            if (s == "on" || s == "true" || s == "yes" || s == "1") out = "on";
            else if (s == "off" || s == "false" || s == "no" || s == "0") out = "off";
            else { why = "must be on or off"; return false; }
            break;
        }
        case Color: {
            bool ok = (in.size() == 7 || in.size() == 9) && in[0] == '#';
            for (size_t i = 1; ok && i < in.size(); ++i) ok = std::isxdigit((unsigned char)in[i]) != 0;
            if (!ok) { why = "must be a color like #3a7bd5"; return false; }
            out = lower(in);
            break;
        }
        case Host: if (!isHost(in)) { why = "must be a host name or an IP address"; return false; } out = lower(in); break;
        case Url: if (!isUrl(in)) { why = "must be an address like https://example.org/path"; return false; } break;
        case Email: if (!isEmail(in)) { why = "must be an e-mail address"; return false; } break;
        case Date: if (!isDate(in)) { why = "must be a date like 2026-12-31"; return false; } break;
        case Time: if (!isTime(in)) { why = "must be a time like 18:30"; return false; } break;
        case Path: {
            if (pathRule_ == AnyPath) break;
            struct stat s;
            std::string p = in;
            if (pathRule_ == ParentExists) { const size_t d = p.rfind('/'); p = d == std::string::npos ? "." : d == 0 ? "/" : p.substr(0, d); }
            const bool there = stat(p.c_str(), &s) == 0;
            if (pathRule_ == FileExists && !(there && S_ISREG(s.st_mode))) { why = "must be a file that exists"; return false; }
            if (pathRule_ != FileExists && !(there && S_ISDIR(s.st_mode))) { why = pathRule_ == FolderExists ? "must be a folder that exists" : "must be inside a folder that exists"; return false; }
            break;
        }
        case Text: case Secret: case Choice: break;
    }
    if (ranged_ && (type_ == Integer || type_ == Real || type_ == Duration || type_ == Size)) {
        if (v < min_ || v > max_) {
            const std::string u = type_ == Duration ? " seconds" : type_ == Size ? " bytes" : unit_.empty() ? "" : " " + unit_;
            why = "must be from " + num(min_) + " to " + num(max_) + u;
            return false;
        }
    }
    if (strictStep_ && step_ > 0) {
        const double k = (v - (ranged_ ? min_ : 0)) / step_;
        if (std::fabs(k - std::floor(k + 0.5)) > 1e-6) { why = "must go in steps of " + num(step_) + (ranged_ ? " from " + num(min_) : ""); return false; }
    }
    if (!options_.empty()) {
        bool ok = false;
        for (size_t i = 0; i < options_.size() && !ok; ++i)
            if (out == options_[i].value) ok = true;
        for (size_t i = 0; i < options_.size() && !ok; ++i)
            if (lower(out) == lower(options_[i].value)) { out = options_[i].value; ok = true; }
        if (!ok) { why = "must be one of: " + choicesText(options_); return false; }
    }
    if (std::find(forbid_.begin(), forbid_.end(), out) != forbid_.end()) { why = "must not be " + out; return false; }
    const size_t n = inix::length(out);
    if (n < minLen_) { why = "must have at least " + num((double)minLen_) + " characters"; return false; }
    if (n > maxLen_) { why = "must have at most " + num((double)maxLen_) + " characters"; return false; }
    if (!pattern_.empty() && (!match_ || !match_(out))) { why = "must be " + (patternSays_.empty() ? "of the form " + pattern_ : patternSays_); return false; }
    if (check_) {
        why = check_(out);
        if (!why.empty()) return false;
    }
    return true;
}

bool Param::check(const std::string& raw, std::string& out, std::string& error) const {
    const std::string in = type_ == Secret || type_ == Text ? raw : trim(raw);
    std::string why;
    bool ok = true;
    if (raw.size() > 65536) { ok = false; why = "is too long"; }
    else if (raw.find('\0') != std::string::npos) { ok = false; why = "must be text"; }
    else if (widget_ != "multiline" && raw.find_first_of("\r\n") != std::string::npos) { ok = false; why = "must be one line"; }
    else if (list_) {
        const std::vector<std::string> v = splitList(in);
        std::vector<std::string> done;
        std::set<std::string> seen;
        for (size_t i = 0; ok && i < v.size(); ++i) {
            std::string one;
            if (!checkOne(v[i], one, why)) { ok = false; why = "entry " + num((double)i + 1) + " (" + v[i] + ") " + why; }
            else if (unique_ && !seen.insert(one).second) { ok = false; why = "lists " + one + " twice"; }
            done.push_back(one);
        }
        if (ok && !v.empty() && v.size() < minItems_) { ok = false; why = "needs at least " + num((double)minItems_) + " entries"; }
        if (ok && v.size() > maxItems_) { ok = false; why = "takes at most " + num((double)maxItems_) + " entries"; }
        if (ok) out = joinList(done);
    } else if (in.empty()) {
        // Empty means "not set". Whether that is allowed depends on other values: checkTogether.
        if (type_ == Integer || type_ == Real || type_ == Switch || type_ == Choice || type_ == Duration || type_ == Size) {
            ok = def_.empty() && !required_;
            if (!ok) why = "must have a value";
        }
        out = "";
    } else ok = checkOne(in, out, why);
    if (!ok) error = label_ + " " + why + (why.empty() || why[why.size() - 1] != '.' ? "." : "");
    return ok;
}

std::string Param::summary() const {
    std::string s = label_ + ".";
    if (!help_.empty()) s += " " + help_;
    std::string r;
    if (type_ == Switch) r = "on, off";
    else if (!options_.empty()) r = choicesText(options_);
    else if (ranged_) r = num(min_) + " to " + num(max_) + (type_ == Duration ? " seconds" : type_ == Size ? " bytes" : unit_.empty() ? "" : " " + unit_);
    else if (!patternSays_.empty()) r = patternSays_;
    if (list_) r = "comma separated" + (r.empty() ? "" : "; " + r);
    if (!r.empty()) s += " [" + r + "]";
    if (restart_) s += " Needs a restart.";
    for (size_t i = 0; i < s.size(); ++i) if (s[i] == '\n') s[i] = ' ';
    return s;
}

Json Param::json() const {
    Json j = Json::object();
    j.set("key", key_).set("type", kTypes[type_]);
    if (list_) j.set("list", true);
    if (!isSecret()) j.set("default", def_);
    j.set("label", label_);
    if (!help_.empty()) j.set("help", help_);
    if (!unit_.empty()) j.set("unit", unit_);
    if (!placeholder_.empty()) j.set("placeholder", placeholder_);
    if (!group_.empty()) j.set("group", group_);
    if (!widget_.empty()) j.set("widget", widget_);
    if (!lower_.empty()) j.set("lower", lower_);
    if (!higher_.empty()) j.set("higher", higher_);
    if (ranged_) j.set("min", min_).set("max", max_);
    if (step_ > 0) j.set("step", step_);
    if (strictStep_) j.set("strict_step", true);
    if (minLen_) j.set("min_length", minLen_);
    if (maxLen_ != 4096) j.set("max_length", maxLen_);
    if (!pattern_.empty()) j.set("regex", pattern_).set("regex_says", patternSays_);
    if (!options_.empty()) {
        Json a = Json::array();
        for (size_t i = 0; i < options_.size(); ++i) {
            Json o = Json::object();
            o.set("value", options_[i].value).set("label", options_[i].label);
            if (!options_[i].help.empty()) o.set("help", options_[i].help);
            if (!options_[i].icon.empty()) o.set("icon", options_[i].icon);
            a.push(o);
        }
        j.set("options", a);
    }
    if (!suggest_.empty()) j.set("suggest", strings(suggest_));
    if (!forbid_.empty()) j.set("forbid", strings(forbid_));
    if (minItems_) j.set("min_items", minItems_);
    if (maxItems_ != 1000) j.set("max_items", maxItems_);
    if (unique_) j.set("unique", true);
    if (required_) j.set("required", true);
    if (!requiredWhen_.empty()) j.set("required_when", strings(requiredWhen_));
    if (!when_.empty()) j.set("when", strings(when_));
    if (!atMost_.empty()) j.set("at_most", atMost_);
    if (!atLeast_.empty()) j.set("at_least", atLeast_);
    static const char* const rules[] = {"any", "file", "folder", "parent"};
    if (pathRule_ != AnyPath) j.set("path", rules[pathRule_]);
    if (restart_) j.set("restart", true);
    if (advanced_) j.set("advanced", true);
    if (readOnly_) j.set("read_only", true);
    if (!env_.empty()) j.set("env", env_);
    if (!former_.empty()) j.set("formerly", strings(former_));
    if (!tags_.empty()) j.set("tags", strings(tags_));
    return j;
}

Schema& Schema::section(const std::string& id, const std::string& title, const std::string& about, const std::string& group) {
    const SectionInfo s = {id, title, about, group};
    for (size_t i = 0; i < sections_.size(); ++i) if (sections_[i].id == id) { sections_[i] = s; return *this; }
    sections_.push_back(s);
    return *this;
}

Param& Schema::add(const std::string& key, Type t, const std::string& def, bool list) {
    if (index_.count(key)) mistakes_.push_back(key + " is declared twice");
    const std::string s = Document::sectionOf(key);
    bool known = false;
    for (size_t i = 0; i < sections_.size(); ++i) known = known || sections_[i].id == s;
    if (!known) section(s, s.empty() ? "General" : s);
    index_[key] = params_.size();
    params_.push_back(Param(key, t, def, list));
    return params_.back();
}
Param& Schema::integer(const std::string& key, long long def) { return add(key, Integer, std::to_string(def)); }
Param& Schema::real(const std::string& key, double def) { return add(key, Real, num(def)); }

Schema& Schema::rule(const std::vector<std::string>& keys, const std::function<std::string(const Values&)>& f) {
    const Rule r = {keys, f};
    rules_.push_back(r);
    return *this;
}

const Param* Schema::find(const std::string& key) const {
    const std::map<std::string, size_t>::const_iterator i = index_.find(key);
    return i == index_.end() ? NULL : &params_[i->second];
}

Values Schema::defaults() const {
    Values v;
    for (size_t i = 0; i < params_.size(); ++i) {
        std::string out, err;
        v[params_[i].key_] = params_[i].check(params_[i].def_, out, err) ? out : params_[i].def_;
    }
    return v;
}

namespace {
bool holds(const Schema& s, const Condition& c, const Values& v) {
    const Values::const_iterator i = v.find(c.key);
    const std::string have = i == v.end() ? "" : i->second;
    if (c.op == '<' || c.op == '>') {
        const Param* p = s.find(c.key);
        if (!p || have.empty()) return false;
        const double a = numberOf(*p, have), b = numberOf(*p, c.value);
        return c.op == '<' ? a < b : a > b;
    }
    bool same = false;
    const std::vector<std::string> any = split(c.value, '|');
    for (size_t k = 0; k < any.size(); ++k) same = same || trim(any[k]) == have;
    return same == (c.op == '=');
}
}  // namespace

bool Schema::active(const Param& p, const Values& v) const {
    for (size_t i = 0; i < p.when_.size(); ++i) if (!holds(*this, p.when_[i], v)) return false;
    return true;
}

std::vector<Problem> Schema::checkTogether(const Values& v) const {
    std::vector<Problem> out;
    for (size_t i = 0; i < params_.size(); ++i) {
        const Param& p = params_[i];
        if (!active(p, v)) continue;
        const Values::const_iterator it = v.find(p.key_);
        const std::string have = it == v.end() ? "" : it->second;
        bool need = p.required_;
        if (!need && !p.requiredWhen_.empty()) {
            need = true;
            for (size_t k = 0; k < p.requiredWhen_.size(); ++k) need = need && holds(*this, p.requiredWhen_[k], v);
        }
        if (need && have.empty()) out.push_back(Problem(Problem::Error, 0, p.key_, p.label_ + " must be filled in."));
        const std::string* other[] = {&p.atMost_, &p.atLeast_};
        for (int k = 0; k < 2; ++k) {
            const Param* q = other[k]->empty() ? NULL : find(*other[k]);
            const Values::const_iterator o = q ? v.find(q->key_) : v.end();
            if (!q || have.empty() || o == v.end() || o->second.empty() || !active(*q, v)) continue;
            const double a = numberOf(p, have), b = numberOf(*q, o->second);
            if (k == 0 ? a > b : a < b)
                out.push_back(Problem(Problem::Error, 0, p.key_, p.label_ + " must not be " + (k == 0 ? "more" : "less") + " than " + q->label_ + " (" + o->second + ")."));
        }
    }
    for (size_t i = 0; i < rules_.size(); ++i) {
        const std::string e = rules_[i].f(v);
        if (!e.empty()) out.push_back(Problem(Problem::Error, 0, rules_[i].keys.empty() ? "" : rules_[i].keys[0], e));
    }
    return out;
}

std::vector<std::string> Schema::selfCheck() const {
    std::vector<std::string> m = mistakes_;
    std::set<std::string> old;
    for (size_t i = 0; i < params_.size(); ++i) {
        const Param& p = params_[i];
        std::string out, err;
        if (!p.pattern_.empty() && !p.match_) m.push_back(p.key_ + ": the pattern is not a valid regular expression");
        else if (!(p.def_.empty() && p.required_) && !p.check(p.def_, out, err)) m.push_back(p.key_ + ": its default is refused: " + err);
        if (p.type_ == Choice && p.options_.empty()) m.push_back(p.key_ + ": a choice needs options");
        for (size_t k = 0; k < p.options_.size(); ++k)
            if (p.options_[k].icon.find_first_not_of("MmLlHhVvCcSsQqTtAaZzEe0123456789+-., ") != std::string::npos) m.push_back(p.key_ + ": the icon of " + p.options_[k].value + " is not an SVG path");
        if (p.ranged_ && p.min_ > p.max_) m.push_back(p.key_ + ": its range is upside down");
        std::vector<Condition> c = p.when_;
        c.insert(c.end(), p.requiredWhen_.begin(), p.requiredWhen_.end());
        for (size_t k = 0; k < c.size(); ++k) if (!find(c[k].key)) m.push_back(p.key_ + ": depends on " + c[k].key + ", which does not exist");
        if (!p.atMost_.empty() && !find(p.atMost_)) m.push_back(p.key_ + ": compared with " + p.atMost_ + ", which does not exist");
        if (!p.atLeast_.empty() && !find(p.atLeast_)) m.push_back(p.key_ + ": compared with " + p.atLeast_ + ", which does not exist");
        for (size_t k = 0; k < p.former_.size(); ++k)
            if (find(p.former_[k]) || !old.insert(p.former_[k]).second) m.push_back(p.key_ + ": its old name " + p.former_[k] + " is taken");
    }
    return m;
}

Json Schema::json() const {
    Json j = Json::object(), s = Json::array(), p = Json::array();
    for (size_t i = 0; i < sections_.size(); ++i) {
        Json o = Json::object();
        o.set("id", sections_[i].id).set("title", sections_[i].title).set("about", sections_[i].about);
        if (!sections_[i].group.empty()) o.set("group", sections_[i].group);
        s.push(o);
    }
    for (size_t i = 0; i < params_.size(); ++i) p.push(params_[i].json());
    return j.set("title", title_).set("sections", s).set("params", p);
}

bool Schema::fromJson(const std::string& text, Schema& out, std::string& error) {
    Json j;
    if (!Json::parse(text, j) || !j.isObject()) { error = "The schema is not valid JSON."; return false; }
    Schema s;
    s.title(j.get("title").asString());
    const Json& sec = j.get("sections");
    for (size_t i = 0; i < sec.size(); ++i) {
        const Json& o = sec.at(i);
        s.section(o.get("id").asString(), o.get("title").asString(o.get("id").asString()), o.get("about").asString(), o.get("group").asString());
    }
    static const char* const known[] = {"key", "type", "list", "default", "label", "help", "unit", "placeholder", "group", "widget", "lower", "higher", "min", "max",
        "step", "strict_step", "min_length", "max_length", "regex", "regex_says", "options", "suggest", "forbid", "min_items", "max_items", "unique",
        "required", "required_when", "when", "at_most", "at_least", "path", "restart", "advanced", "read_only", "env", "formerly", "tags"};
    const Json& ps = j.get("params");
    for (size_t i = 0; i < ps.size(); ++i) {
        const Json& o = ps.at(i);
        const std::string key = o.get("key").asString(), type = o.get("type").asString("text");
        size_t t = 0;
        while (t < kTypeCount && type != kTypes[t]) ++t;
        if (key.empty()) { error = "Parameter " + num((double)i + 1) + " has no key."; return false; }
        if (t == kTypeCount) { error = key + ": there is no type called " + type + "."; return false; }
        for (size_t k = 0; k < o.members().size(); ++k) {   // a misspelt rule must not be a missing rule
            bool ok = false;
            for (size_t n = 0; n < sizeof known / sizeof known[0]; ++n) ok = ok || o.members()[k].first == known[n];
            if (!ok) { error = key + ": there is no rule called " + o.members()[k].first + "."; return false; }
        }
        Param& p = s.add(key, (Type)t, o.get("default").asText(), o.get("list").asBool());
        if (o.has("label")) p.label(o.get("label").asString());
        p.help(o.get("help").asString()).unit(o.get("unit").asString()).placeholder(o.get("placeholder").asString());
        p.group(o.get("group").asString()).widget(o.get("widget").asString()).effect(o.get("lower").asString(), o.get("higher").asString());
        if (o.has("min") || o.has("max")) p.range(o.get("min").asNumber(-1.7e308), o.get("max").asNumber(1.7e308));
        if (o.has("step")) p.step(o.get("step").asNumber());
        p.strictStep_ = o.get("strict_step").asBool();
        p.length((size_t)std::max(0.0, o.get("min_length").asNumber(0)), (size_t)std::max(0.0, o.get("max_length").asNumber(4096)));
        if (o.has("regex")) p.regex(o.get("regex").asString(), o.get("regex_says").asString());
        for (size_t k = 0; k < o.get("options").size(); ++k) {
            const Json& x = o.get("options").at(k);
            if (x.isObject()) p.option(x.get("value").asText(), x.get("label").asString(), x.get("help").asString(), x.get("icon").asString());
            else p.option(x.asText());
        }
        for (size_t k = 0; k < o.get("suggest").size(); ++k) p.suggest(o.get("suggest").at(k).asText());
        for (size_t k = 0; k < o.get("forbid").size(); ++k) p.forbid(o.get("forbid").at(k).asText());
        p.items((size_t)std::max(0.0, o.get("min_items").asNumber(0)), (size_t)std::max(0.0, o.get("max_items").asNumber(1000)));
        if (o.get("unique").asBool()) p.unique();
        if (o.get("required").asBool()) p.required();
        if (o.get("when").isString()) p.when(o.get("when").asString());
        else for (size_t k = 0; k < o.get("when").size(); ++k) p.when(o.get("when").at(k).asString());
        if (o.get("required_when").isString()) p.requiredWhen(o.get("required_when").asString());
        else for (size_t k = 0; k < o.get("required_when").size(); ++k) p.requiredWhen(o.get("required_when").at(k).asString());
        p.atMost(o.get("at_most").asString()).atLeast(o.get("at_least").asString());
        const std::string pr = o.get("path").asString("any");
        if (pr != "any" && pr != "file" && pr != "folder" && pr != "parent") { error = key + ": path must be any, file, folder or parent."; return false; }
        p.path(pr == "file" ? FileExists : pr == "folder" ? FolderExists : pr == "parent" ? ParentExists : AnyPath);
        if (o.get("restart").asBool()) p.restart();
        if (o.get("advanced").asBool()) p.advanced();
        if (o.get("read_only").asBool()) p.readOnly();
        p.env(o.get("env").asString());
        for (size_t k = 0; k < o.get("formerly").size(); ++k) p.formerly(o.get("formerly").at(k).asString());
        for (size_t k = 0; k < o.get("tags").size(); ++k) p.tag(o.get("tags").at(k).asString());
    }
    const std::vector<std::string> wrong = s.selfCheck();
    if (!wrong.empty()) { error = wrong[0] + "."; return false; }
    out = s;
    return true;
}

}  // namespace inix
