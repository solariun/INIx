// SPDX-License-Identifier: MIT
#include "inix/Config.h"

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <dirent.h>
#include <map>
#include <sys/stat.h>
#include <unistd.h>

#include "Text.h"

namespace inix {

Config::Config(const Schema& s, const std::string& path) : schema_(s), path_(path), v_(s.defaults()), keep_(20) {}

std::string Config::stampOf() const {
    struct stat s;
    if (stat(path_.c_str(), &s) != 0) return "";
    return num((double)s.st_mtime) + "/" + num((double)s.st_size) + "/" + num((double)s.st_ino);
}

std::string Config::historyDir() const {
    const size_t d = path_.rfind('/');
    return (d == std::string::npos ? "" : path_.substr(0, d + 1)) + "." + (d == std::string::npos ? path_ : path_.substr(d + 1)) + ".history";
}

// The document's values over the defaults. Never fails: what is wrong is reported and skipped.
bool Config::readAll(const Document& d, Values& v, std::vector<Problem>& problems) const {
    v = schema_.defaults();
    std::map<std::string, std::string> renamed;
    for (size_t i = 0; i < schema_.params().size(); ++i) {
        const Param& p = schema_.params()[i];
        for (size_t k = 0; k < p.formerly().size(); ++k) renamed[p.formerly()[k]] = p.key();
    }
    std::map<std::string, std::string> lists;
    std::map<std::string, int> seen;
    bool ok = true;
    const std::vector<Document::Entry> e = d.entries();
    for (size_t i = 0; i < e.size(); ++i) {
        std::string key = e[i].key;
        if (!schema_.find(key) && renamed.count(key)) {
            problems.push_back(Problem(Problem::Warning, e[i].line, renamed[key], key + " is now called " + renamed[key] + "."));
            key = renamed[key];
            if (d.has(key)) continue;   // the new name wins
        }
        const Param* p = schema_.find(key);
        if (!p) { problems.push_back(Problem(Problem::Warning, e[i].line, key, "There is no setting called " + key + ".")); continue; }
        std::string in = e[i].value, out, err;
        if (seen.count(key)) {
            if (p->isList()) in = lists[key] + ", " + in;
            else problems.push_back(Problem(Problem::Warning, e[i].line, key, key + " is set twice; the last one counts."));
        }
        seen[key] = e[i].line;
        lists[key] = in;
        if (p->check(in, out, err)) v[key] = out;
        else { ok = false; problems.push_back(Problem(Problem::Error, e[i].line, key, err)); }
    }
    std::vector<Problem> t = schema_.checkTogether(v);
    for (size_t i = 0; i < t.size(); ++i) {
        t[i].line = seen.count(t[i].key) ? seen[t[i].key] : 0;
        problems.push_back(t[i]);
        ok = false;
    }
    return ok;
}

void Config::applyEnv(Values& v, std::vector<Problem>& problems) {
    env_.clear();
    for (size_t i = 0; i < schema_.params().size(); ++i) {
        const Param& p = schema_.params()[i];
        const char* e = p.env().empty() ? NULL : std::getenv(p.env().c_str());
        if (!e) continue;
        std::string out, err;
        if (p.check(e, out, err)) env_[p.key()] = v[p.key()] = out;
        else problems.push_back(Problem(Problem::Error, 0, p.key(), "The environment variable " + p.env() + " is ignored: " + err));
    }
}

bool Config::load(std::vector<Problem>& problems) {
    std::lock_guard<std::mutex> lock(m_);
    problems_.clear();
    std::string t;
    if (access(path_.c_str(), F_OK) != 0) {   // first start: every parameter, explained
        Document d;
        bool secret = false;
        d.addHeader((schema_.title().empty() ? "" : schema_.title() + " settings.\n") +
                    std::string("Lines starting with # are notes. Changes made here and in the editor are both kept."));
        for (size_t s = 0; s < schema_.sections().size(); ++s) {
            const SectionInfo& info = schema_.sections()[s];
            if (!info.id.empty()) d.addSection(info.id, info.about);
            for (size_t i = 0; i < schema_.params().size(); ++i) {
                const Param& p = schema_.params()[i];
                secret = secret || p.isSecret();
                if (Document::sectionOf(p.key()) == info.id) d.set(p.key(), schema_.defaults()[p.key()], p.summary());
            }
        }
        if (!writeFile(path_, d.text(), secret ? 0600 : 0644)) return false;
    }
    if (!readFile(path_, t)) return false;
    stamp_ = stampOf();
    doc_ = Document::parse(t, &problems_);
    Values v;
    readAll(doc_, v, problems_);
    applyEnv(v, problems_);
    v_ = v;
    problems = problems_;
    return true;
}

bool Config::reloadIfChanged(std::vector<Problem>& problems) {
    Values before;
    {
        std::lock_guard<std::mutex> lock(m_);
        const std::string s = stampOf();
        if (s.empty() || s == stamp_) return false;
        before = v_;
    }
    if (!load(problems)) return false;
    std::vector<std::string> changed;
    const Values now = all();
    for (Values::const_iterator i = now.begin(); i != now.end(); ++i) if (before[i->first] != i->second) changed.push_back(i->first);
    if (!changed.empty()) tell(changed);
    return !changed.empty();
}

std::vector<Problem> Config::checkLocked(const Values& in, Values& merged) const {
    std::vector<Problem> out;
    merged = v_;
    for (Values::const_iterator i = in.begin(); i != in.end(); ++i) {
        const Param* p = schema_.find(i->first);
        std::string v, err;
        if (!p) out.push_back(Problem(Problem::Error, 0, i->first, "There is no setting called " + i->first + "."));
        else if (env_.count(i->first)) out.push_back(Problem(Problem::Error, 0, i->first, p->label() + " is set by the environment variable " + p->env() + "."));
        else if (!p->check(i->second, v, err)) out.push_back(Problem(Problem::Error, 0, i->first, err));
        else merged[i->first] = v;
    }
    if (out.empty()) {
        // Faults already in the file do not block unrelated changes; new ones do.
        const std::vector<Problem> before = schema_.checkTogether(v_), after = schema_.checkTogether(merged);
        for (size_t i = 0; i < after.size(); ++i) {
            bool old = false;
            for (size_t k = 0; k < before.size(); ++k) old = old || (before[k].key == after[i].key && before[k].message == after[i].message);
            if (!old || in.count(after[i].key)) out.push_back(after[i]);
        }
    }
    return out;
}

std::vector<Problem> Config::check(const Values& in) const {
    std::lock_guard<std::mutex> lock(m_);
    Values merged;
    return checkLocked(in, merged);
}

// Called with the lock held: file first, memory second.
bool Config::store(const Document& d, const Values& v, std::vector<Problem>& problems, std::vector<std::string>& changed) {
    std::string old;
    const std::string now = d.text(), dir = historyDir();
    if (keep_ > 0 && readFile(path_, old) && old != now) {
        mkdir(dir.c_str(), 0700);
        char name[40];
        const time_t t = std::time(NULL);
        struct tm tmv;
        gmtime_r(&t, &tmv);
        std::strftime(name, sizeof name, "%Y%m%d-%H%M%S", &tmv);
        std::string f = dir + "/" + name;
        for (int n = 1; access((f + ".ini").c_str(), F_OK) == 0 && n < 1000; ++n) {
            char more[8];
            std::snprintf(more, sizeof more, "-%03d", n);
            f = dir + "/" + name + more;
        }
        writeFile(f + ".ini", old, 0600);
        const std::vector<Version> h = history();
        for (size_t i = keep_; i < h.size(); ++i) unlink((dir + "/" + h[i].id + ".ini").c_str());
    }
    if (!writeFile(path_, now)) {
        problems.push_back(Problem(Problem::Error, 0, "", "The file could not be written: " + path_));
        return false;
    }
    for (Values::const_iterator i = v.begin(); i != v.end(); ++i) if (v_[i->first] != i->second) changed.push_back(i->first);
    doc_ = Document::parse(now);
    v_ = v;
    stamp_ = stampOf();
    return true;
}

bool Config::change(const Values& in, std::vector<Problem>& problems) {
    std::vector<std::string> changed;
    {
        std::lock_guard<std::mutex> lock(m_);
        Values merged;
        const std::vector<Problem> bad = checkLocked(in, merged);
        problems.insert(problems.end(), bad.begin(), bad.end());
        if (!bad.empty()) return false;
        Document d = doc_;
        for (Values::const_iterator i = in.begin(); i != in.end(); ++i) {
            const Param* p = schema_.find(i->first);
            for (size_t k = 0; k < p->formerly().size(); ++k) d.remove(p->formerly()[k]);
            d.set(i->first, merged[i->first], p->summary());
        }
        if (d.text() == doc_.text() && merged == v_) return true;
        if (!store(d, merged, problems, changed)) return false;
        std::vector<Problem> left;   // what was fixed is no longer a problem
        for (size_t i = 0; i < problems_.size(); ++i) if (!in.count(problems_[i].key)) left.push_back(problems_[i]);
        problems_.swap(left);
    }
    if (!changed.empty()) tell(changed);
    return true;
}

bool Config::readText(const std::string& text, Values& changes, std::vector<Problem>& problems) const {
    std::lock_guard<std::mutex> lock(m_);
    const Document d = Document::parse(text, &problems);
    Values v;
    bool ok = readAll(d, v, problems);
    for (Values::const_iterator i = v.begin(); i != v.end(); ++i) {
        const Param* p = schema_.find(i->first);
        if (env_.count(i->first) || (p->isSecret() && d.get(i->first) == mask())) continue;
        const Values::const_iterator old = v_.find(i->first);
        if (old == v_.end() || old->second != i->second) changes[i->first] = i->second;
    }
    return ok;
}

bool Config::replaceText(const std::string& text, std::vector<Problem>& problems) {
    std::vector<std::string> changed;
    {
        std::lock_guard<std::mutex> lock(m_);
        std::vector<Problem> found;
        Document d = Document::parse(text, &found);
        for (size_t i = 0; i < schema_.params().size(); ++i) {
            const Param& p = schema_.params()[i];
            if (p.isSecret() && d.has(p.key()) && d.get(p.key()) == mask()) d.set(p.key(), doc_.get(p.key()));
        }
        Values v;
        const bool ok = readAll(d, v, found);
        problems.insert(problems.end(), found.begin(), found.end());
        if (!ok) return false;
        for (Values::const_iterator i = env_.begin(); i != env_.end(); ++i) v[i->first] = i->second;
        if (d.text() == doc_.text()) return true;
        if (!store(d, v, problems, changed)) return false;
        problems_ = found;
    }
    if (!changed.empty()) tell(changed);
    return true;
}

std::string Config::masked(const Document& d) const {
    Document c = d;
    for (size_t i = 0; i < schema_.params().size(); ++i) {
        const Param& p = schema_.params()[i];
        std::vector<std::string> names = p.formerly();
        names.push_back(p.key());
        for (size_t k = 0; p.isSecret() && k < names.size(); ++k) if (!c.get(names[k]).empty()) c.set(names[k], mask());
    }
    return c.text();
}

std::string Config::text(bool hide) const { std::lock_guard<std::mutex> lock(m_); return hide ? masked(doc_) : doc_.text(); }
Values Config::all() const { std::lock_guard<std::mutex> lock(m_); return v_; }
std::vector<Problem> Config::problems() const { std::lock_guard<std::mutex> lock(m_); return problems_; }
bool Config::fromEnv(const std::string& key) const { std::lock_guard<std::mutex> lock(m_); return env_.count(key) != 0; }

std::string Config::get(const std::string& key) const {
    std::lock_guard<std::mutex> lock(m_);
    const Values::const_iterator i = v_.find(key);
    return i == v_.end() ? "" : i->second;
}
double Config::real(const std::string& key) const { const Param* p = schema_.find(key); return p ? numberOf(*p, get(key)) : 0; }
long long Config::integer(const std::string& key) const { return (long long)real(key); }
bool Config::on(const std::string& key) const { return get(key) == "on"; }
std::vector<std::string> Config::list(const std::string& key) const { return splitList(get(key)); }

void Config::onChange(const std::function<void(const std::vector<std::string>&)>& f) { std::lock_guard<std::mutex> lock(m_); listeners_.push_back(f); }
void Config::tell(const std::vector<std::string>& keys) {   // without the lock: listeners read values
    std::vector<std::function<void(const std::vector<std::string>&)> > f;
    { std::lock_guard<std::mutex> lock(m_); f = listeners_; }
    for (size_t i = 0; i < f.size(); ++i) f[i](keys);
}

std::vector<Config::Version> Config::history() const {
    std::vector<Version> v;
    DIR* d = opendir(historyDir().c_str());
    if (!d) return v;
    while (dirent* e = readdir(d)) {
        const std::string n = e->d_name;
        if (n.size() < 19 || n[0] == '.' || n.substr(n.size() - 4) != ".ini") continue;
        struct stat s;
        const Version x = {n.substr(0, n.size() - 4), stat((historyDir() + "/" + n).c_str(), &s) == 0 ? (long long)s.st_mtime : 0};
        v.push_back(x);
    }
    closedir(d);
    struct Newest { bool operator()(const Version& a, const Version& b) const { return a.id > b.id; } };
    std::sort(v.begin(), v.end(), Newest());
    return v;
}

bool Config::historyText(const std::string& id, std::string& text, bool hide) const {
    if (id.empty() || id.find_first_not_of("0123456789-") != std::string::npos) return false;
    if (!readFile(historyDir() + "/" + id + ".ini", text)) return false;
    if (hide) text = masked(Document::parse(text));
    return true;
}

}  // namespace inix
