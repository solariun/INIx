# Every rule

A schema is written in C++ (`include/inix/Schema.h`) or JSON (`examples/weather.schema.json`).
Both say the same things; `Schema::json()` and `Schema::fromJson()` convert. A misspelt rule in
JSON is an error, never ignored.

A key is `section.name`. The section is everything before the last dot, as in `[net.tls]`.

## Types

| JSON | C++ | Accepts |
|---|---|---|
| `text` | `text()` | one line, or several with `widget: multiline` |
| `secret` | `secret()` | text never sent to the page or shown in the file view |
| `integer`, `real` | `integer()`, `real()` | decimal numbers; no hex, nan or inf |
| `switch` | `toggle()` | on/off, true/false, yes/no, 1/0; stored as on/off |
| `choice` | `choice()` | one of `options`; letter case is corrected |
| `path` | `path()` | text; `path: file, folder, parent` demands it exists |
| `color` | `Color` | `#rrggbb` or `#rrggbbaa` |
| `host` | `Host` | host name, IPv4 or IPv6 |
| `url`, `email` | `Url`, `Email` | |
| `date`, `time` | `Date`, `Time` | `2026-12-31`, `18:30` or `18:30:05` |
| `duration` | `Duration` | `90`, `90s`, `5m`, `1h30m`, `2d`; compared in seconds |
| `size` | `Size` | `512`, `64KB`, `25MB`, `2GB`; compared in bytes, 1 KB = 1024 |

Any type can be a list (`"list": true`, `list(key, type)`): comma separated, `"quoted, item"`
when an entry holds a comma. Repeating the line in the file adds entries.

## Rules for one value

| JSON | C++ | Meaning |
|---|---|---|
| `min`, `max` | `range(lo, hi)` | seconds and bytes for durations and sizes |
| `step`, `strict_step` | `step()`, `strictStep()` | arrow size; strict refuses values between |
| `min_length`, `max_length` | `length(lo, hi)` | characters, not bytes; 4096 at most by default |
| `regex`, `regex_says` | `regex(pattern, says)` | the whole value must match (ECMAScript); `says` completes "must be ..." |
| `options` | `option(value, label, help, icon)` | strict list of allowed values, for any type. `icon` is an SVG path drawn in a 24 by 24 box; other characters are refused |
| `forbid` | `forbid(value)` | values refused |
| `suggest` | `suggest(value)` | offered while typing, not enforced |
| `min_items`, `max_items`, `unique` | `items(lo, hi)`, `unique()` | lists only; an empty list is allowed unless `required` |
| | `check(function)` | anything else, in C++ |

## Rules between values

| JSON | C++ | Meaning |
|---|---|---|
| `required` | `required()` | must not be empty while shown |
| `when` | `when("a.b=on")` | shown and enforced only then; several must all hold |
| `required_when` | `requiredWhen("a.b=on")` | |
| `at_most`, `at_least` | `atMost(key)`, `atLeast(key)` | compared with another parameter |
| | `Schema::rule(keys, function)` | anything else, in C++ |

Conditions: `key=value`, `key!=value`, `key=one|two`, `key<9`, `key>9`.

## Behaviour and looks

| JSON | C++ | Meaning |
|---|---|---|
| `label`, `help`, `unit`, `placeholder` | same | shown in the editor and written as notes in a new file |
| `lower`, `higher` | `effect(lower, higher)` | what happens when it is turned down and up; for a switch, off and on. Shown in the panel that explains it |
| `group` | `group()` | the panel it stands in, inside its section |
| `advanced` | `advanced()` | folded away |
| `widget` | `widget()` | `slider`, `dial`, `number`, `select`, `multiline` |
| `restart` | `restart()` | says so in the editor; applying it is the program's part |
| `read_only` | `readOnly()` | shown, not editable |
| `env` | `env("NAME")` | this environment variable wins, is shown locked and is never written to the file |
| `formerly` | `formerly("old.key")` | the old name is still read, and renamed at the next change |
| `tags` | `tag()` | words for the program's own use |

Run `inix schema FILE`, or `Schema::selfCheck()` at start-up, to catch a default that breaks its
own rules, a condition on a key that does not exist, or a pattern that does not compile.

## What each type looks like

Every parameter gets a panel with a graphical element on the left and its explanation on the
right: what it does, higher and lower, allowed values, default, when it applies, its line in the
file.

| Type | Element |
|---|---|
| number with a range | slider with the default marked, or a `dial` to turn; logarithmic for very wide ranges |
| number without | large stepper |
| switch | large switch with both meanings |
| choice | tiles, with the icons given |
| list with options | tiles to tick; other lists are chips |
| color | swatch and palette |
| duration, size | days/hours/min/sec boxes; amount and unit |
| date, time, host, url, email | a field with its picture |
| path | the folder trail, with a picker if browsing is on |
| text, secret | field with a length bar or strength bar |

## HTTP

`P` is the prefix given to `Editor`.

| Request | Body | Answer |
|---|---|---|
| `GET P` | | schema, values, which secrets are set, locks, problems |
| `PUT P` | `{"changes": {"key": {"from": "old", "to": "new"}}, "dry_run": false}` | the new state |
| `GET P/text` | | the file, secrets as `********` |
| `PUT P/text` | `{"text": "...", "from": "...", "dry_run": false}` | the new state |
| `GET P/history`, `GET P/history/ID` | | earlier versions |
| `GET P/browse?key=K&path=DIR` | | `path`, `home`, `folders`, `files` for the folder picker. Off unless the program calls `Editor::browse(true)`, and only for a path parameter this visitor may change |

Refusals carry `{"error": "sentence", "problems": [{"key", "line", "level", "message"}]}`: 422 a
rule, 403 a lock, 409 somebody changed it since `from`.
