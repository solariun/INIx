// INIx - an INI file as text that keeps its shape: comments, blank lines and order survive
// reading, changing and writing. No rules here; see Schema.h. SPDX-License-Identifier: MIT
#pragma once
#include <string>
#include <vector>

namespace inix {

struct Problem {
    enum Level { Warning, Error };
    Level level;
    int line;             // 1-based; 0 when it is not about a line
    std::string key;      // section.name, or ""
    std::string message;  // a sentence for a person
    Problem() : level(Error), line(0) {}
    Problem(Level l, int n, const std::string& k, const std::string& m) : level(l), line(n), key(k), message(m) {}
};

class Document {
public:
    // Never fails: lines that make no sense are kept as they are and reported.
    static Document parse(const std::string& text, std::vector<Problem>* problems = NULL);
    std::string text() const;

    struct Entry { std::string key, value; int line; };
    std::vector<Entry> entries() const;           // in file order, repeated keys included
    bool has(const std::string& key) const;
    std::string get(const std::string& key, const std::string& fallback = "") const;  // the last one wins
    // Replaces the value in place, or adds the key at the end of its section (made if missing),
    // with `comment` above it. Repeated lines of the key collapse into one.
    void set(const std::string& key, const std::string& value, const std::string& comment = "");
    bool remove(const std::string& key);
    void addSection(const std::string& section, const std::string& comment = "");
    void addHeader(const std::string& comment);   // comment lines at the top

    static std::string sectionOf(const std::string& key);  // "a.b.c" -> "a.b"
    static std::string nameOf(const std::string& key);     // "a.b.c" -> "c"
    static std::string encode(const std::string& value);   // quoted only when it must be
    static std::string decode(const std::string& raw);

private:
    enum Kind { Other, Section, Value };
    struct Line { Kind kind; std::string raw, section, name, value; int number; };
    std::vector<Line> lines_;
};

// Whole-file helpers. writeFile goes through a temporary and a rename, so a reader never sees
// half a file and a full disk never loses the old one. Existing permissions are kept.
bool readFile(const std::string& path, std::string& out, size_t limit = 16u << 20);
bool writeFile(const std::string& path, const std::string& data, int modeWhenNew = 0644);

}  // namespace inix
