// INIx - a live configuration: one INI file held to one Schema, safe to use from many threads.
//
//   inix::Config c(schema, "app.ini");
//   std::vector<inix::Problem> p;
//   if (!c.load(p)) ...;              // a missing file is created with commented defaults
//   int port = (int)c.integer("server.port");
//   c.onChange([](const std::vector<std::string>& keys) { ... });
//   std::vector<inix::Problem> why;
//   c.change({{"server.port", "90"}}, why);   // checked, then written, or nothing at all
//
// SPDX-License-Identifier: MIT
#pragma once
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "inix/Schema.h"

namespace inix {

class Config {
public:
    Config(const Schema& schema, const std::string& path);

    // False only when the file cannot be read or created. Bad values are reported in
    // `problems` and their defaults used; the file itself is left as the person wrote it.
    bool load(std::vector<Problem>& problems);
    // Reads the file again if someone edited it. True when values changed.
    bool reloadIfChanged(std::vector<Problem>& problems);

    // All or nothing. On success the file is written (comments and order kept) and listeners run.
    bool change(const Values& values, std::vector<Problem>& problems);
    // The same checks without changing anything.
    std::vector<Problem> check(const Values& values) const;
    // Replaces the whole text. Masked secrets keep their value.
    bool replaceText(const std::string& text, std::vector<Problem>& problems);
    // What replaceText would change: key -> new value.
    bool readText(const std::string& text, Values& changes, std::vector<Problem>& problems) const;
    std::string text(bool maskSecrets) const;

    Values all() const;
    std::string get(const std::string& key) const;
    long long integer(const std::string& key) const;   // seconds and bytes too
    double real(const std::string& key) const;
    bool on(const std::string& key) const;
    std::vector<std::string> list(const std::string& key) const;
    bool fromEnv(const std::string& key) const;        // set by an environment variable
    std::vector<Problem> problems() const;             // of the last load

    void onChange(const std::function<void(const std::vector<std::string>&)>& f);

    // Earlier versions of the file, newest first, kept beside it in .NAME.history/.
    struct Version { std::string id; long long time; };
    std::vector<Version> history() const;
    bool historyText(const std::string& id, std::string& text, bool maskSecrets) const;
    void keepHistory(size_t n) { keep_ = n; }          // 20 unless set; 0 keeps none

    const Schema& schema() const { return schema_; }
    std::string path() const { return path_; }
    static const char* mask() { return "********"; }

private:
    bool readAll(const Document& d, Values& v, std::vector<Problem>& problems) const;
    void applyEnv(Values& v, std::vector<Problem>& problems);
    std::vector<Problem> checkLocked(const Values& in, Values& merged) const;
    bool store(const Document& d, const Values& v, std::vector<Problem>& problems, std::vector<std::string>& changed);
    void tell(const std::vector<std::string>& keys);
    std::string masked(const Document& d) const;
    std::string stampOf() const;
    std::string historyDir() const;

    const Schema schema_;
    const std::string path_;
    mutable std::mutex m_;
    Document doc_;
    Values v_, env_;
    std::vector<Problem> problems_;
    std::string stamp_;
    size_t keep_;
    std::vector<std::function<void(const std::vector<std::string>&)> > listeners_;
};

}  // namespace inix
