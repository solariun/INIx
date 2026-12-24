// SPDX-License-Identifier: MIT
#include "inix/Document.h"

#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

#include "Text.h"

namespace inix {

std::string Document::sectionOf(const std::string& key) {
    const size_t d = key.rfind('.');
    return d == std::string::npos ? "" : key.substr(0, d);
}
std::string Document::nameOf(const std::string& key) {
    const size_t d = key.rfind('.');
    return d == std::string::npos ? key : key.substr(d + 1);
}

std::string Document::encode(const std::string& v) {
    bool quote = !v.empty() && (v[0] == ' ' || v[0] == '\t' || v[0] == '"' || v[v.size() - 1] == ' ' || v[v.size() - 1] == '\t');
    for (size_t i = 0; i < v.size(); ++i) if ((unsigned char)v[i] < 0x20) quote = true;
    if (!quote) return v;
    std::string s = "\"";
    for (size_t i = 0; i < v.size(); ++i) {
        if (v[i] == '"' || v[i] == '\\') { s += '\\'; s += v[i]; }
        else if (v[i] == '\n') s += "\\n";
        else if (v[i] == '\r') s += "\\r";
        else if (v[i] == '\t') s += "\\t";
        else if ((unsigned char)v[i] >= 0x20) s += v[i];
    }
    return s + "\"";
}

std::string Document::decode(const std::string& raw) {
    if (raw.size() < 2 || raw[0] != '"') return raw;
    std::string s;
    size_t i = 1;
    for (; i < raw.size() && raw[i] != '"'; ++i) {
        if (raw[i] != '\\' || i + 1 >= raw.size()) { s += raw[i]; continue; }
        const char c = raw[++i];
        s += c == 'n' ? '\n' : c == 'r' ? '\r' : c == 't' ? '\t' : c;
    }
    // Quoted only when the closing quote ends the line: `"a, b", "c"` is a list, not one string.
    return i + 1 == raw.size() ? s : raw;
}

Document Document::parse(const std::string& text, std::vector<Problem>* problems) {
    Document d;
    std::string section;
    size_t a = startsWith(text, "\xEF\xBB\xBF") ? 3 : 0;
    int n = 0;
    while (a < text.size()) {
        size_t b = text.find('\n', a);
        if (b == std::string::npos) b = text.size();
        Line l;
        l.kind = Other;
        l.number = ++n;
        l.raw = text.substr(a, b - a);
        if (!l.raw.empty() && l.raw[l.raw.size() - 1] == '\r') l.raw.resize(l.raw.size() - 1);
        a = b + 1;
        const std::string t = trim(l.raw);
        if (!t.empty() && t[0] != '#' && t[0] != ';') {
            const size_t eq = t.find('=');
            if (t[0] == '[' && t[t.size() - 1] == ']') {
                l.kind = Section;
                section = trim(t.substr(1, t.size() - 2));
            } else if (eq != std::string::npos && eq > 0) {
                l.kind = Value;
                l.name = trim(t.substr(0, eq));
                l.value = decode(trim(t.substr(eq + 1)));
            } else if (problems) {
                problems->push_back(Problem(Problem::Warning, n, "", "This line is neither a [section], a name = value, nor a comment."));
            }
        }
        l.section = section;
        d.lines_.push_back(l);
    }
    return d;
}

std::string Document::text() const {
    std::string s;
    for (size_t i = 0; i < lines_.size(); ++i) s += lines_[i].raw + "\n";
    return s;
}

std::vector<Document::Entry> Document::entries() const {
    std::vector<Entry> v;
    for (size_t i = 0; i < lines_.size(); ++i) if (lines_[i].kind == Value) {
        const Line& l = lines_[i];
        const Entry e = {l.section.empty() ? l.name : l.section + "." + l.name, l.value, l.number};
        v.push_back(e);
    }
    return v;
}

bool Document::has(const std::string& key) const {
    const std::string s = sectionOf(key), n = nameOf(key);
    for (size_t i = 0; i < lines_.size(); ++i)
        if (lines_[i].kind == Value && lines_[i].name == n && lines_[i].section == s) return true;
    return false;
}

std::string Document::get(const std::string& key, const std::string& fallback) const {
    const std::string s = sectionOf(key), n = nameOf(key);
    std::string v = fallback;
    for (size_t i = 0; i < lines_.size(); ++i)
        if (lines_[i].kind == Value && lines_[i].name == n && lines_[i].section == s) v = lines_[i].value;
    return v;
}

void Document::addHeader(const std::string& comment) {
    std::istringstream in(comment);
    std::string c;
    size_t at = 0;
    while (std::getline(in, c)) {
        Line l;
        l.kind = Other; l.number = 0; l.raw = c.empty() ? "#" : "# " + c;
        lines_.insert(lines_.begin() + (long)at++, l);
    }
}

void Document::addSection(const std::string& section, const std::string& comment) {
    for (size_t i = 0; i < lines_.size(); ++i) if (lines_[i].kind == Section && lines_[i].section == section) return;
    Line l;
    l.number = 0; l.section = section;
    if (!lines_.empty() && !trim(lines_.back().raw).empty()) { l.kind = Other; l.raw = ""; lines_.push_back(l); }
    l.kind = Section; l.raw = "[" + section + "]";
    lines_.push_back(l);
    std::istringstream in(comment);
    std::string c;
    while (std::getline(in, c)) { l.kind = Other; l.raw = "# " + c; lines_.push_back(l); }
}

void Document::set(const std::string& key, const std::string& value, const std::string& comment) {
    const std::string s = sectionOf(key), n = nameOf(key);
    const std::string body = value.empty() ? "" : " " + encode(value);
    bool done = false;
    for (size_t i = lines_.size(); i-- > 0;) {   // from the end: the last one is the one in force
        Line& l = lines_[i];
        if (l.kind != Value || l.name != n || l.section != s) continue;
        if (done) { lines_.erase(lines_.begin() + (long)i); continue; }
        done = true;
        if (l.value == value) continue;
        const size_t eq = l.raw.find('=');
        l.raw = l.raw.substr(0, eq + 1) + body;
        l.value = value;
    }
    if (done) return;
    if (!s.empty()) addSection(s);
    // After the last line of the section that is not blank.
    size_t at = 0;
    for (size_t i = 0; i < lines_.size(); ++i)
        if (lines_[i].section == s && (lines_[i].kind != Other || !trim(lines_[i].raw).empty())) at = i + 1;
    std::istringstream in(comment);
    std::string c;
    Line l;
    l.number = 0; l.section = s;
    while (std::getline(in, c)) { l.kind = Other; l.raw = "# " + c; lines_.insert(lines_.begin() + (long)at++, l); }
    l.kind = Value; l.name = n; l.value = value; l.raw = n + " =" + body;
    lines_.insert(lines_.begin() + (long)at, l);
}

bool Document::remove(const std::string& key) {
    const std::string s = sectionOf(key), n = nameOf(key);
    bool any = false;
    for (size_t i = lines_.size(); i-- > 0;)
        if (lines_[i].kind == Value && lines_[i].name == n && lines_[i].section == s) { lines_.erase(lines_.begin() + (long)i); any = true; }
    return any;
}

bool readFile(const std::string& path, std::string& out, size_t limit) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    out.clear();
    char b[65536];
    size_t n;
    while ((n = std::fread(b, 1, sizeof b, f)) > 0 && out.size() + n <= limit) out.append(b, n);
    const bool ok = n == 0 && !std::ferror(f);
    std::fclose(f);
    return ok;
}

bool writeFile(const std::string& path, const std::string& data, int modeWhenNew) {
    struct stat s;
    const int mode = stat(path.c_str(), &s) == 0 ? (int)(s.st_mode & 0777) : modeWhenNew;
    // Through a symbolic link: replace the file it points to, not the link.
    std::string target = path;
    char* real = realpath(path.c_str(), NULL);
    if (real) { target = real; std::free(real); }
    std::string tmp = target + ".XXXXXX";
    const int fd = mkstemp(&tmp[0]);
    if (fd < 0) return false;
    size_t done = 0;
    while (done < data.size()) {
        const ssize_t n = write(fd, data.data() + done, data.size() - done);
        if (n <= 0) break;
        done += (size_t)n;
    }
    bool ok = done == data.size() && fchmod(fd, (mode_t)mode) == 0 && fsync(fd) == 0;
    ok = close(fd) == 0 && ok;
    ok = ok && std::rename(tmp.c_str(), target.c_str()) == 0;
    if (!ok) unlink(tmp.c_str());
    return ok;
}

}  // namespace inix
