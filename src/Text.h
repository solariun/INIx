// INIx - internal text helpers. SPDX-License-Identifier: MIT
#pragma once
#include <cctype>
#include <cstdio>
#include <string>

namespace inix {

inline std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}
inline std::string lower(std::string s) {
    for (size_t i = 0; i < s.size(); ++i) s[i] = (char)std::tolower((unsigned char)s[i]);
    return s;
}
inline bool startsWith(const std::string& s, const std::string& p) { return s.compare(0, p.size(), p) == 0; }
inline std::string num(double v) { char b[40]; std::snprintf(b, sizeof b, "%.12g", v); return b; }
// Length in characters, not bytes.
inline size_t length(const std::string& s) {
    size_t n = 0;
    for (size_t i = 0; i < s.size(); ++i) if (((unsigned char)s[i] & 0xC0) != 0x80) ++n;
    return n;
}

}  // namespace inix
