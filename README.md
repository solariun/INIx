# INIx

INI files with rules, and a graphical editor made from those rules. Strict C++11, no
third-party libraries, MIT.

You describe each parameter once: its type, limits, pattern, allowed values, what it depends
on. INIx uses that one description to

- read the file and report every mistake with its line, falling back to safe values;
- refuse bad changes from code, from the command line and from the page, all or nothing;
- write the file back with your comments, order and layout kept;
- draw the editor: panels inside each section, a graphical element for every parameter (dials,
  sliders, tiles, swatches, folder picker) beside a panel that explains it, live checks, a review
  before saving, the raw file, and earlier versions to go back to.

New here, or picking the project up again? Read [spec.md](spec.md) first: decisions, behaviour,
evidence and open points. [docs/SCHEMA.md](docs/SCHEMA.md) lists every rule.

## Try the editor

```bash
make
./bin/inix edit weather.ini examples/weather.schema.json
```

It creates `weather.ini` and serves the editor at http://127.0.0.1:8090/.

## In a program

```cpp
#include "inix/Config.h"

inix::Schema s;
s.title("My program");
s.section("server", "Server", "Network address and limits.");
s.integer("server.port", 8080).label("Port").range(1, 65535).restart();
s.text("server.name", "main").label("Name")
    .regex("[a-z][a-z0-9-]*", "lower-case letters, digits and dashes").required();
s.choice("server.mode", "safe").label("Mode").option("safe", "Safe").option("fast", "Fast");
s.list("server.peers", inix::Host).label("Peers").items(0, 8).unique();
s.text("server.cert").label("Certificate").when("server.tls=on").requiredWhen("server.tls=on");
s.toggle("server.tls", false).label("Encrypt");

inix::Config config(s, "app.ini");
std::vector<inix::Problem> problems;
if (!config.load(problems)) return 1;            // the file is made, with notes, if missing
long long port = config.integer("server.port");
config.onChange([](const std::vector<std::string>& keys) { /* apply them */ });
```

`Config` is safe to use from many threads. `change()` checks everything first; if one value is
refused, nothing changes and `problems` says why.

## The editor inside your own server

```cpp
#include "inix/Editor.h"

inix::Editor editor(config, "/api/settings");
editor.lock([](const inix::Param& p, const inix::Request& r) {   // optional
    return p.hasTag("local") && !r.local() ? "Change this on the server itself." : "";
});
inix::HttpServer server([&](const inix::Request& r) {
    if (editor.owns(r)) return editor.answer(r);
    if (r.path == "/inix-editor.js") return inix::Editor::script();
    if (r.path == "/inix-editor.css") return inix::Editor::style();
    return myPage(r);
});
```

```html
<link rel="stylesheet" href="/inix-editor.css">
<div id="settings"></div>
<script src="/inix-editor.js"></script>
<script>InixEditor.mount(document.getElementById("settings"), { base: "/api/settings" });</script>
```

Set `--ix-accent`, `--ix-bg` and the other variables at the top of `web/inix-editor.css` to match
your page. `InixEditor.control(param, value, onInput)` draws one small control for a form of
your own, `InixEditor.graphic(...)` the large one. `editor.browse(true)` lets people pick folders on
the server; it is off by default because it shows folder names.

## Command line

| Command | Does |
|---|---|
| `inix edit FILE SCHEMA [--host H] [--port P]` | the editor in a browser |
| `inix check FILE SCHEMA` | every problem with its line; exit 1 on errors |
| `inix get FILE SCHEMA KEY` | one value |
| `inix set FILE SCHEMA KEY=VALUE...` | all of them, or none |
| `inix create FILE SCHEMA` | a new file with explained defaults |
| `inix schema SCHEMA` | checks the schema itself |

## Use it as a submodule

```bash
git submodule add ../INIx external/INIx
make -C external/INIx
```

Compile with `-Iexternal/INIx/include` and link `external/INIx/build/lib/libinix.a`.

## Tests

`make test` runs 119 checks in four programs. Linux and macOS are the targets.

## Limits

- No TLS and no accounts. Use `lock()` or a proxy; `inix edit` listens on this computer only
  unless told otherwise.
- A value matched against a pattern may be at most 1024 characters.
- Changing the schema's own `check()` functions needs the program: the page cannot run them, so
  it asks the server while you type.
