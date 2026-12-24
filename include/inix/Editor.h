// INIx - the graphical editor's server side. Give it the requests under one prefix and it
// answers them; the page side is web/inix-editor.js, also served from here.
//
//   inix::Editor editor(config, "/api/settings");
//   editor.lock([](const inix::Param& p, const inix::Request& r) {
//       return p.hasTag("local") && !r.local() ? "Change this on the server itself." : "";
//   });
//   if (editor.owns(request)) return editor.answer(request);
//
// SPDX-License-Identifier: MIT
#pragma once
#include <functional>
#include <string>

#include "inix/Config.h"
#include "inix/Http.h"

namespace inix {

class Editor {
public:
    Editor(Config& c, const std::string& prefix) : config_(c), prefix_(prefix), browse_(false) {}
    // Why this visitor may not change this parameter, or "".
    void lock(const std::function<std::string(const Param&, const Request&)>& f) { lock_ = f; }
    // Lets the page list folders to pick a path from. Off by default, because it shows what is on
    // the disk; even when on, only for a path parameter this visitor may change.
    void browse(bool on) { browse_ = on; }
    bool owns(const Request& r) const;
    Response answer(const Request& r);

    static Response script();   // inix-editor.js
    static Response style();    // inix-editor.css
    static Response page();     // a whole page holding just the editor, for prefix /api

private:
    Json state(const Request& r) const;
    std::string locked(const Param& p, const Request& r) const;
    Config& config_;
    std::string prefix_;
    Response folder(const Request& r) const;
    bool browse_;
    std::function<std::string(const Param&, const Request&)> lock_;
};

Json problemsJson(const std::vector<Problem>& p);

}  // namespace inix
