// SPDX-License-Identifier: MIT
#include "inix/Editor.h"

#include <algorithm>
#include <cstdlib>
#include <dirent.h>
#include <sys/stat.h>

#include "Assets.h"
#include "Text.h"

namespace inix {

Json problemsJson(const std::vector<Problem>& p) {
    Json a = Json::array();
    for (size_t i = 0; i < p.size(); ++i) {
        Json o = Json::object();
        o.set("level", p[i].level == Problem::Error ? "error" : "warning").set("line", p[i].line).set("key", p[i].key).set("message", p[i].message);
        a.push(o);
    }
    return a;
}

namespace {
Response refused(const std::vector<Problem>& p, int status = 422) {
    Json j = Json::object();
    std::string first = "The change was not accepted.";
    for (size_t i = p.size(); i-- > 0;) if (p[i].level == Problem::Error) first = p[i].message;
    return Response::json(j.set("error", first).set("problems", problemsJson(p)), status);
}
}  // namespace

bool Editor::owns(const Request& r) const { return r.path == prefix_ || startsWith(r.path, prefix_ + "/"); }

std::string Editor::locked(const Param& p, const Request& r) const {
    if (p.isReadOnly()) return "This is set by the program.";
    if (config_.fromEnv(p.key())) return "Set by the environment variable " + p.env() + ".";
    return lock_ ? lock_(p, r) : "";
}

Json Editor::state(const Request& r) const {
    Json j = config_.schema().json(), v = Json::object(), l = Json::object(), s = Json::object();
    const Values all = config_.all();
    for (size_t i = 0; i < config_.schema().params().size(); ++i) {
        const Param& p = config_.schema().params()[i];
        const std::string value = all.find(p.key())->second, why = locked(p, r);
        if (p.isSecret()) s.set(p.key(), !value.empty());   // whether there is one, never what it is
        else v.set(p.key(), value);
        if (!why.empty()) l.set(p.key(), why);
    }
    return j.set("values", v).set("secrets", s).set("locked", l).set("problems", problemsJson(config_.problems())).set("file", config_.path()).set("browse", browse_);
}

// GET /browse?key=K&path=DIR: what is in DIR, or in the nearest folder above it that exists.
Response Editor::folder(const Request& r) const {
    const Param* p = config_.schema().find(r.param("key"));
    if (!browse_ || !p || p->type() != Path || !locked(*p, r).empty()) return Response::error(403, "Folders cannot be listed from here.");
    char* here = ::realpath(".", NULL);
    const std::string home = here ? here : "/";
    std::free(here);
    std::string at = r.param("path");
    DIR* d = NULL;
    if (at.empty()) at = ".";
    for (;;) {
        char* full = ::realpath(at.c_str(), NULL);
        if (full) { at = full; std::free(full); d = ::opendir(at.c_str()); if (d) break; }
        const size_t s = at.find_last_of('/');
        if (at == "/" || at == ".") return Response::error(404, "That folder cannot be read.");
        at = s == std::string::npos ? "." : s == 0 ? "/" : at.substr(0, s);
    }
    std::vector<std::string> dirs, files;
    while (const dirent* e = ::readdir(d)) {
        struct stat st;
        const std::string n = e->d_name;
        if (n[0] == '.' || ::stat((at + "/" + n).c_str(), &st) != 0) continue;
        if (dirs.size() + files.size() < 5000) (S_ISDIR(st.st_mode) ? dirs : files).push_back(n);
    }
    ::closedir(d);
    std::sort(dirs.begin(), dirs.end());
    std::sort(files.begin(), files.end());
    Json j = Json::object(), a = Json::array(), b = Json::array();
    for (size_t i = 0; i < dirs.size(); ++i) a.push(dirs[i]);
    for (size_t i = 0; i < files.size(); ++i) b.push(files[i]);
    return Response::json(j.set("path", at).set("home", home).set("folders", a).set("files", b));
}

Response Editor::answer(const Request& r) {
    std::vector<Problem> p;
    config_.reloadIfChanged(p);
    p.clear();
    const std::string at = r.path.substr(prefix_.size());
    Json in;
    const bool sends = r.method == "PUT" || r.method == "POST";
    if (sends && (!Json::parse(r.body, in) || !in.isObject())) return Response::error(400, "Expected a JSON object.");

    if (at.empty() && r.method == "GET") return Response::json(state(r));

    // {"changes": {"key": {"from": "old", "to": "new"}}}; from is optional.
    if (at.empty() && r.method == "PUT") {
        const std::vector<Json::Member>& c = in.get("changes").members();
        Values v;
        const Values now = config_.all();
        std::vector<Problem> clash;
        for (size_t i = 0; i < c.size(); ++i) {
            const std::string& key = c[i].first;
            const Param* q = config_.schema().find(key);
            if (!q) { p.push_back(Problem(Problem::Error, 0, key, "There is no setting called " + key + ".")); continue; }
            const std::string why = locked(*q, r);
            if (!why.empty()) { p.push_back(Problem(Problem::Error, 0, key, q->label() + ": " + why)); continue; }
            if (c[i].second.has("from") && !q->isSecret() && c[i].second.get("from").asText() != now.find(key)->second)
                clash.push_back(Problem(Problem::Error, 0, key, "Somebody else changed " + q->label() + " to " + now.find(key)->second + " meanwhile."));
            v[key] = c[i].second.get("to").asText();
        }
        if (!p.empty()) return refused(p, 403);
        if (!clash.empty()) return refused(clash, 409);
        if (in.get("dry_run").asBool()) { p = config_.check(v); if (!p.empty()) return refused(p); }
        else if (!config_.change(v, p)) return refused(p);
        return Response::json(state(r));
    }
    if (at == "/browse" && r.method == "GET") return folder(r);
    if (at == "/text" && r.method == "GET") {
        Json j = Json::object();
        return Response::json(j.set("text", config_.text(true)).set("problems", problemsJson(config_.problems())));
    }
    if (at == "/text" && r.method == "PUT") {
        const std::string text = in.get("text").asString();
        if (in.has("from") && in.get("from").asString() != config_.text(true)) return Response::error(409, "The file changed meanwhile. Load it again first.");
        Values changes;
        const bool ok = config_.readText(text, changes, p);
        Json list = Json::object();
        for (Values::const_iterator i = changes.begin(); i != changes.end(); ++i) {
            const Param* q = config_.schema().find(i->first);
            const std::string why = locked(*q, r);
            if (!why.empty()) p.push_back(Problem(Problem::Error, 0, i->first, q->label() + ": " + why));
            list.set(i->first, q->isSecret() ? Config::mask() : i->second);
        }
        bool blocked = !ok;
        for (size_t i = 0; i < p.size(); ++i) blocked = blocked || p[i].level == Problem::Error;
        if (blocked) return refused(p);
        if (in.get("dry_run").asBool()) { Json j = Json::object(); return Response::json(j.set("changes", list).set("problems", problemsJson(p))); }
        p.clear();
        if (!config_.replaceText(text, p)) return refused(p);
        return Response::json(state(r));
    }
    if (at == "/history" && r.method == "GET") {
        const std::vector<Config::Version> h = config_.history();
        Json a = Json::array();
        for (size_t i = 0; i < h.size(); ++i) { Json o = Json::object(); a.push(o.set("id", h[i].id).set("time", h[i].time)); }
        return Response::json(a);
    }
    if (startsWith(at, "/history/") && r.method == "GET") {
        std::string t;
        if (!config_.historyText(at.substr(9), t, true)) return Response::error(404, "That version is not kept any more.");
        Json j = Json::object();
        return Response::json(j.set("text", t));
    }
    return Response::error(404, "There is nothing here.");
}

Response Editor::script() { return Response::asset(asset_inix_editor_js, asset_inix_editor_js_size, "text/javascript; charset=utf-8"); }
Response Editor::style() { return Response::asset(asset_inix_editor_css, asset_inix_editor_css_size, "text/css; charset=utf-8"); }
Response Editor::page() { return Response::asset(asset_inix_page_html, asset_inix_page_html_size, "text/html; charset=utf-8"); }

}  // namespace inix
