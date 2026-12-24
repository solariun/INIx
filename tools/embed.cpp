// Turns files into C++ arrays: embed OUT.h FILE...   (web/a-b.js -> asset_a_b_js, _size)
// SPDX-License-Identifier: MIT
#include <cctype>
#include <cstdio>
#include <string>

int main(int argc, char** argv) {
    if (argc < 3) { std::fprintf(stderr, "usage: %s OUT.h FILE...\n", argv[0]); return 2; }
    FILE* o = std::fopen(argv[1], "wb");
    if (!o) { std::perror(argv[1]); return 1; }
    std::fprintf(o, "// Made by tools/embed.cpp. Do not edit.\n#pragma once\n#include <cstddef>\n");
    for (int i = 2; i < argc; ++i) {
        FILE* f = std::fopen(argv[i], "rb");
        if (!f) { std::perror(argv[i]); return 1; }
        std::string n = argv[i];
        n = n.substr(n.rfind('/') + 1);
        for (size_t k = 0; k < n.size(); ++k) if (!std::isalnum((unsigned char)n[k])) n[k] = '_';
        std::fprintf(o, "static const unsigned char asset_%s[] = {", n.c_str());
        size_t size = 0;
        for (int c; (c = std::fgetc(f)) != EOF; ++size) std::fprintf(o, "%s%d,", size % 24 ? "" : "\n", c);
        std::fprintf(o, "0};\nstatic const size_t asset_%s_size = %zu;\n", n.c_str(), size);
        std::fclose(f);
    }
    return std::fclose(o) == 0 ? 0 : 1;
}
