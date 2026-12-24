// inix - checks, changes and edits any INI file that has a schema. SPDX-License-Identifier: MIT
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>
#include <vector>

#include "inix/Config.h"
#include "inix/Editor.h"
#include "inix/Http.h"

static inix::HttpServer* server = NULL;
static void onSignal(int) { if (server) server->stop(); }

static int usage() {
    std::fprintf(stderr,
        "inix edit   FILE SCHEMA [--host H] [--port P]   the graphical editor, in a browser\n"
        "inix check  FILE SCHEMA                         every problem, with its line; exit 1 on errors\n"
        "inix get    FILE SCHEMA KEY                     one value\n"
        "inix set    FILE SCHEMA KEY=VALUE...            all of them, or none if one is refused\n"
        "inix create FILE SCHEMA                         a new file with explained defaults\n"
        "inix schema SCHEMA                              checks the schema itself\n"
        "SCHEMA is JSON; docs/SCHEMA.md describes it.\n");
    return 2;
}
static int show(const std::string& file, const std::vector<inix::Problem>& p) {
    int errors = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        const bool e = p[i].level == inix::Problem::Error;
        errors += e;
        std::fprintf(stderr, "%s:%d: %s: %s\n", file.c_str(), p[i].line, e ? "error" : "warning", p[i].message.c_str());
    }
    return errors;
}

int main(int argc, char** argv) {
    const std::string cmd = argc > 1 ? argv[1] : "";
    const bool only = cmd == "schema";
    if (argc < (only ? 3 : 4)) return usage();
    std::string text, error;
    inix::Schema schema;
    const std::string schemaFile = argv[only ? 2 : 3], file = argv[2];
    if (!inix::readFile(schemaFile, text)) { std::fprintf(stderr, "Cannot read %s\n", schemaFile.c_str()); return 1; }
    if (!inix::Schema::fromJson(text, schema, error)) { std::fprintf(stderr, "%s: %s\n", schemaFile.c_str(), error.c_str()); return 1; }
    if (only) { std::printf("%zu sections, %zu parameters, no mistakes.\n", schema.sections().size(), schema.params().size()); return 0; }

    const bool there = access(file.c_str(), F_OK) == 0;
    if (cmd == "create" && there) { std::fprintf(stderr, "%s exists already.\n", file.c_str()); return 1; }
    if ((cmd == "check" || cmd == "get") && !there) { std::fprintf(stderr, "There is no %s.\n", file.c_str()); return 1; }
    inix::Config config(schema, file);
    std::vector<inix::Problem> p;
    if (!config.load(p)) { std::fprintf(stderr, "Cannot read or create %s\n", file.c_str()); return 1; }
    if (cmd == "create") return 0;
    if (cmd == "check") {
        const int n = show(file, p);
        if (!n) std::printf("%s is valid.\n", file.c_str());
        return n ? 1 : 0;
    }
    if (cmd == "get") {
        if (argc != 5 || !schema.find(argv[4])) { std::fprintf(stderr, "Name one of the schema's keys.\n"); return 2; }
        std::printf("%s\n", config.get(argv[4]).c_str());
        return 0;
    }
    if (cmd == "set") {
        inix::Values v;
        for (int i = 4; i < argc; ++i) {
            const char* eq = std::strchr(argv[i], '=');
            if (!eq) return usage();
            v[std::string(argv[i], (size_t)(eq - argv[i]))] = eq + 1;
        }
        if (v.empty()) return usage();
        p.clear();
        if (config.change(v, p)) return 0;
        show(file, p);
        return 1;
    }
    if (cmd != "edit") return usage();
    std::string host = "127.0.0.1";
    int port = 8090;
    for (int i = 4; i + 1 < argc; i += 2) {
        if (!std::strcmp(argv[i], "--host")) host = argv[i + 1];
        else if (!std::strcmp(argv[i], "--port")) port = std::atoi(argv[i + 1]);
        else return usage();
    }
    inix::Editor editor(config, "/api");
    inix::HttpServer s([&](const inix::Request& r) {
        if (editor.owns(r)) return editor.answer(r);
        if (r.path == "/") return inix::Editor::page();
        if (r.path == "/inix-editor.js") return inix::Editor::script();
        if (r.path == "/inix-editor.css") return inix::Editor::style();
        return inix::Response::error(404, "There is nothing here.");
    });
    if (!s.listen(host, port, error)) { std::fprintf(stderr, "%s\n", error.c_str()); return 1; }
    if (host != "127.0.0.1" && host != "localhost" && host != "::1")
        std::fprintf(stderr, "Anyone who can reach %s can change %s.\n", host.c_str(), file.c_str());
    server = &s;
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    std::printf("Editing %s at http://%s:%d/  (Ctrl-C ends)\n", file.c_str(), host == "0.0.0.0" ? "localhost" : host.c_str(), s.port());
    std::fflush(stdout);
    s.run();
    return 0;
}
