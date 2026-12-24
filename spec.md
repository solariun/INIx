# INIx - specification (spec-driven development)

What this repository is, what was decided, what is proven and what is open. Updated with every
change.

### Changelog

| Date | Change |
|---|---|
| 2026-12-24 | Tests build on Linux (a missing `#include <stdexcept>`). |
| 2026-12-24 | **Graphical panels** ("a full graphical interface to show each parameter on section internal panels, a graphical element for each item", "also with a panel that explains each one"): D12, D13. New rules `lower`/`higher`, option `icon`, widget `dial`; folder picker (`browse`, off by default). 119 checks. |
| 2026-12-24 | **First version.** Asked for as "a real INI graphical editor with graphical sections, panels and parameters and all that is needed for each parameter" and "an INI API we can reuse, powerful, that can also say what is needed, including regex for controlling the values when applied, arrays of strict values and anything that makes it fully production ready", in its own repository and used by MeshKiln as a submodule. Document, Schema, Config, HttpServer, Editor; the `inix` program; the web editor; 116 checks. |

## 0. Decisions

| # | Decision |
|---|---|
| D1 | **Strict C++11, no third-party libraries, MIT.** POSIX only (macOS, Linux). |
| D2 | **One description of each parameter.** File reading, `change()`, the command line, the editor's controls and the notes in a new file all come from the Schema. Nothing is declared twice. |
| D3 | **The file belongs to the person.** Comments, order, blank lines, unknown keys and nonsense lines survive every change. A bad value is reported and its default used in memory; the file is not "repaired". |
| D4 | **All or nothing.** A change that breaks any rule changes nothing. Memory changes only after the file is safely written (temporary file, fsync, rename). |
| D5 | **Old faults do not block unrelated changes**, but touching a faulty parameter demands it be right. |
| D6 | **The server has the last word.** The page repeats the simple checks for quick feedback and asks the server (`dry_run`) for the rest. |
| D7 | **Secrets never leave**: not in values, not in the file view, not in history. The mask `********` in edited text means "keep it". Files that can hold a secret are created 0600. |
| D8 | **Changes say what they replace** (`from`), so two people editing at once get a 409 for the parameters that clash and nothing is silently overwritten. |
| D9 | **A misspelt rule is an error** in JSON schemas, never a missing rule. |
| D10 | **Patterns match the whole value**, with a 1024 character limit, because `std::regex` can exhaust the stack or take exponential time. |
| D11 | **A small HTTP server is included** so the editor needs nothing else. It refuses unknown host names (DNS rebinding), changes sent from other sites, chunked bodies and oversized bodies. It has no TLS and no accounts: `Editor::lock` lets the program decide who may change what. |
| D12 | **Every parameter is a panel of two halves**: a graphical element chosen from its type and limits, and an explanation built from the same schema. No page code per parameter. |
| D13 | **Folder browsing is opt-in** and only for path parameters the visitor may change, because it reveals names on the server. |

## 1. Parts

| File | Holds |
|---|---|
| `include/inix/Document.h` | the INI text, edited in place; `readFile`, `writeFile` |
| `include/inix/Schema.h` | types, rules, conditions, JSON form |
| `include/inix/Config.h` | live values, atomic changes, listeners, environment, history |
| `include/inix/Http.h`, `Json.h` | the server and JSON |
| `include/inix/Editor.h` | the editor's requests |
| `web/inix-editor.js`, `.css` | the page side; `InixEditor.mount`, `.control` (small) and `.graphic` (large) |
| `tools/inix.cpp`, `tools/embed.cpp` | the program; files to C++ arrays |

To add a type: `Type` and `kTypes`, a case in `Param::checkOne`, `faultOne`, `control` and `graphic` in the
page, a line in `docs/SCHEMA.md`, a check in `tests/test_schema.cpp`. To add a rule: a setter and
field in `Param`, `checkOne` or `checkTogether`, `json()`, `fromJson()` (and its `known` list).

## 2. File format

`[section]`, `name = value`, notes starting with `#` or `;` on their own line. No notes after a
value: `color = #fff` must work. Quotes are needed only for leading or trailing spaces, a leading
quote, or line breaks (`\n`). A repeated key: lists add up, others take the last and warn.

## 3. Evidence

| # | What | How |
|---|---|---|
| E1 | Untouched lines stay byte for byte; odd values survive a round trip | `test_document`, 24 checks |
| E2 | Types, patterns (including a runaway one), lists, conditions, JSON round trip, schema mistakes | `test_schema`, 36 checks |
| E3 | Atomic changes, secrets, history, hand edits, environment, symbolic links, four writers at once | `test_config`, 29 checks |
| E4 | API, locks, conflicts, host and origin guards, uploads, folder browsing | `test_editor`, 30 checks |
| E5 | The editor in a browser: panels, live cross-checks, review, save, file view | by hand with `examples/weather.schema.json` and MeshKiln, 2026-12-24, macOS: dial and slider by mouse, folder picker, review and save, light and dark, 375 px wide |

## 4. Open

| # | Point |
|---|---|
| P1 | Two processes changing one file at the same moment: the later write wins. Threads are safe. |
| P2 | Closed: builds and passes its tests on Ubuntu 24.04 (MeshKiln's GitHub run, 2026-12-24). |
| P3 | The editor speaks English only. |
