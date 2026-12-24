// INIx - what a configuration may hold. A Schema is sections of parameters; every parameter
// carries its own rules, and the same rules check the file, the program's calls and the
// graphical editor. Written in C++ (below) or loaded from JSON (docs/SCHEMA.md).
//
//   inix::Schema s;
//   s.section("server", "Server", "Network address and limits.");
//   s.integer("server.port", 8080).label("Port").range(1, 65535).restart();
//   s.text("server.name").label("Name").regex("[a-z][a-z0-9-]*", "lower-case letters, digits, dashes").required();
//   s.choice("server.mode", "safe").option("safe", "Safe").option("fast", "Fast");
//   s.list("server.peers", inix::Host).items(0, 16).unique();
//   s.integer("server.tls_port", 443).when("server.tls=on");
//
// SPDX-License-Identifier: MIT
#pragma once
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "inix/Document.h"
#include "inix/Json.h"

namespace inix {

enum Type {
    Text, Secret, Integer, Real, Switch, Choice, Path, Color, Host, Url, Email, Date, Time,
    Duration,   // 90, 90s, 5m, 1h30m, 2d; counted in seconds
    Size        // 512, 64KB, 25MB, 2GB; counted in bytes, 1 KB = 1024
};
enum PathRule { AnyPath, FileExists, FolderExists, ParentExists };

typedef std::map<std::string, std::string> Values;   // section.name -> checked text

struct Condition {          // "key=value", "key!=value", "key=a|b", "key<9", "key>9"
    std::string key, value;
    char op;                // = ! < >
    static bool parse(const std::string& text, Condition& out);
    std::string text() const;
};

class Param {
public:
    // --- description ---
    Param& label(const std::string& v) { label_ = v; return *this; }
    Param& help(const std::string& v) { help_ = v; return *this; }
    Param& unit(const std::string& v) { unit_ = v; return *this; }
    Param& placeholder(const std::string& v) { placeholder_ = v; return *this; }
    Param& group(const std::string& v) { group_ = v; return *this; }    // a sub-heading in its panel
    Param& widget(const std::string& v) { widget_ = v; return *this; }  // slider, dial, number, select, multiline
    // What a lower and a higher value do (for a switch: off and on). Shown in the explanation panel.
    Param& effect(const std::string& lower, const std::string& higher) { lower_ = lower; higher_ = higher; return *this; }
    // --- rules ---
    Param& range(double lo, double hi) { min_ = lo; max_ = hi; ranged_ = true; return *this; }
    Param& step(double v) { step_ = v; return *this; }                  // what the editor's arrows add
    Param& strictStep(double v) { step_ = v; strictStep_ = true; return *this; }  // others are refused
    Param& length(size_t lo, size_t hi) { minLen_ = lo; maxLen_ = hi; return *this; }
    // The whole value must match (ECMAScript). `says` completes "must be ...".
    Param& regex(const std::string& pattern, const std::string& says);
    Param& option(const std::string& value, const std::string& label = "", const std::string& help = "",
                  const std::string& icon = "");   // icon: an SVG path in a 24 x 24 box, drawn as a line
    Param& suggest(const std::string& value) { suggest_.push_back(value); return *this; }  // offered, not enforced
    Param& forbid(const std::string& value) { forbid_.push_back(value); return *this; }
    Param& items(size_t lo, size_t hi) { minItems_ = lo; maxItems_ = hi; return *this; }
    Param& unique() { unique_ = true; return *this; }
    Param& required() { required_ = true; return *this; }
    Param& requiredWhen(const std::string& condition);
    Param& when(const std::string& condition);       // hidden and not required otherwise; several: all must hold
    Param& atMost(const std::string& otherKey) { atMost_ = otherKey; return *this; }
    Param& atLeast(const std::string& otherKey) { atLeast_ = otherKey; return *this; }
    Param& path(PathRule r) { pathRule_ = r; return *this; }
    // Returns "" when fine, else a sentence. Runs in the program only, never in the editor.
    Param& check(const std::function<std::string(const std::string&)>& f) { check_ = f; return *this; }
    // --- behaviour ---
    Param& restart() { restart_ = true; return *this; }
    Param& advanced() { advanced_ = true; return *this; }
    Param& readOnly() { readOnly_ = true; return *this; }
    Param& env(const std::string& name) { env_ = name; return *this; }     // this variable wins over the file
    Param& formerly(const std::string& oldKey) { former_.push_back(oldKey); return *this; }
    Param& tag(const std::string& t) { tags_.push_back(t); return *this; } // free for the program's use

    // Checks one value alone and gives its normal form ("YES" -> "on", " 08 " -> "8").
    bool check(const std::string& in, std::string& out, std::string& error) const;

    struct Option { std::string value, label, help, icon; };
    const std::string& key() const { return key_; }
    Type type() const { return type_; }
    bool isList() const { return list_; }
    const std::string& def() const { return def_; }
    const std::string& label() const { return label_; }
    const std::string& help() const { return help_; }
    const std::string& unit() const { return unit_; }
    const std::string& env() const { return env_; }
    const std::vector<Option>& options() const { return options_; }
    const std::vector<std::string>& formerly() const { return former_; }
    const std::vector<Condition>& conditions() const { return when_; }
    bool isRequired() const { return required_; }
    bool isRestart() const { return restart_; }
    bool isAdvanced() const { return advanced_; }
    bool isReadOnly() const { return readOnly_; }
    bool isSecret() const { return type_ == Secret; }
    bool hasTag(const std::string& t) const;
    double min() const { return min_; }
    double max() const { return max_; }
    std::string summary() const;   // label, help and limits in one line, for the file's comments
    Json json() const;

private:
    friend class Schema;
    Param(const std::string& key, Type t, const std::string& def, bool list);
    bool checkOne(const std::string& in, std::string& out, std::string& why) const;
    std::string key_, def_, label_, help_, unit_, placeholder_, group_, widget_, lower_, higher_, pattern_, patternSays_, atMost_, atLeast_, env_;
    Type type_;
    bool list_, ranged_, strictStep_, unique_, required_, restart_, advanced_, readOnly_;
    double min_, max_, step_;
    size_t minLen_, maxLen_, minItems_, maxItems_;
    PathRule pathRule_;
    std::vector<Option> options_;
    std::vector<std::string> suggest_, forbid_, former_, tags_;
    std::vector<Condition> when_, requiredWhen_;
    std::function<std::string(const std::string&)> check_;
    std::function<bool(const std::string&)> match_;
};

struct SectionInfo { std::string id, title, about, group; };

class Schema {
public:
    Schema() {}
    Schema& title(const std::string& t) { title_ = t; return *this; }
    // `group` gathers sections under one heading in the editor's list.
    Schema& section(const std::string& id, const std::string& title, const std::string& about = "", const std::string& group = "");
    Param& add(const std::string& key, Type t, const std::string& def, bool list = false);
    Param& text(const std::string& key, const std::string& def = "") { return add(key, Text, def); }
    Param& secret(const std::string& key) { return add(key, Secret, ""); }
    Param& integer(const std::string& key, long long def);
    Param& real(const std::string& key, double def);
    Param& toggle(const std::string& key, bool def) { return add(key, Switch, def ? "on" : "off"); }
    Param& choice(const std::string& key, const std::string& def) { return add(key, Choice, def); }
    Param& path(const std::string& key, const std::string& def) { return add(key, Path, def); }
    Param& list(const std::string& key, Type item, const std::string& def = "") { return add(key, item, def, true); }
    // A rule over several values: returns "" or a sentence, shown at the first of `keys`.
    Schema& rule(const std::vector<std::string>& keys, const std::function<std::string(const Values&)>& f);

    const std::string& title() const { return title_; }
    const std::vector<SectionInfo>& sections() const { return sections_; }
    const std::deque<Param>& params() const { return params_; }
    const Param* find(const std::string& key) const;
    Values defaults() const;
    bool active(const Param& p, const Values& v) const;   // its `when` conditions hold
    // Everything that needs more than one value: required, atMost, atLeast, rules.
    std::vector<Problem> checkTogether(const Values& v) const;
    // Mistakes in the schema itself: bad defaults, unknown keys in conditions, bad patterns.
    std::vector<std::string> selfCheck() const;

    Json json() const;
    static bool fromJson(const std::string& text, Schema& out, std::string& error);

private:
    std::string title_;
    std::vector<SectionInfo> sections_;
    std::deque<Param> params_;   // deque: a Param& stays valid while more are added
    std::map<std::string, size_t> index_;
    struct Rule { std::vector<std::string> keys; std::function<std::string(const Values&)> f; };
    std::vector<Rule> rules_;
    std::vector<std::string> mistakes_;
};

bool parseDuration(const std::string& s, double& seconds);
bool parseSize(const std::string& s, double& bytes);
std::vector<std::string> splitList(const std::string& s);          // a, "b, c", d
std::string joinList(const std::vector<std::string>& items);
double numberOf(const Param& p, const std::string& value);         // seconds, bytes or the number

}  // namespace inix
