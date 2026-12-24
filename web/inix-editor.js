// INIx - the graphical INI editor, and its controls for use on their own.
// SPDX-License-Identifier: MIT
//
//   const ed = InixEditor.mount(element, { base: "/api/settings", headers: () => ({}), onSaved: state => {} });
//   const c  = InixEditor.control(param, value, v => {});   // one small control: { el, set(value), check() }
//   const g  = InixEditor.graphic(param, value, v => {});   // the same, drawn large: dial, slider, tiles ...
//
// All rules come from the schema the server sends. The page checks what it can at once; the
// server checks everything again and has the last word.
(function () {
  "use strict";

  function h(tag, props, ...kids) {
    const e = document.createElement(tag);
    for (const [k, v] of Object.entries(props || {})) {
      if (v === undefined || v === null || v === false) continue;
      if (k.startsWith("on")) e.addEventListener(k.slice(2), v);
      else if (k === "class") e.className = v;
      else if (k in e && k !== "list" && k !== "form") e[k] = v;
      else e.setAttribute(k, v === true ? "" : v);
    }
    for (const kid of kids.flat(Infinity)) if (kid !== null && kid !== undefined && kid !== false) e.append(kid);
    return e;
  }

  let serial = 0;
  const numeric = p => p.type === "integer" || p.type === "real";
  const split = s => {           // a, "b, c", d
    const out = []; let item = "", quoted = false, was = false;
    for (let i = 0; i <= s.length; i++) {
      const c = s[i];
      if (i === s.length || (c === "," && !quoted)) { const t = was ? item : item.trim(); if (was || t) out.push(t); item = ""; was = false; }
      else if (c === '"' && (quoted || !item.trim())) { if (!quoted) item = ""; quoted = !quoted; was = true; }
      else if (c === "\\" && quoted && i + 1 < s.length) item += s[++i];
      else if (!was || quoted) item += c;
    }
    return out;
  };
  const join = a => a.map(s => s && !/[",]/.test(s) && s.trim() === s ? s : '"' + s.replace(/["\\]/g, "\\$&") + '"').join(", ");

  const UNITS = {
    duration: { "": 1, ms: .001, s: 1, sec: 1, m: 60, min: 60, h: 3600, d: 86400, w: 604800 },
    size: { "": 1, b: 1, k: 1024, kb: 1024, kib: 1024, m: 2 ** 20, mb: 2 ** 20, mib: 2 ** 20, g: 2 ** 30, gb: 2 ** 30, gib: 2 ** 30, t: 2 ** 40, tb: 2 ** 40, tib: 2 ** 40 },
  };
  function amount(p, s) {        // a number, or NaN
    s = String(s).trim().toLowerCase();
    const u = UNITS[p.type];
    if (!u) return /^[-+]?(\d+\.?\d*|\.\d+)(e[-+]?\d+)?$/.test(s) ? Number(s) : NaN;
    let sum = 0, rest = s;
    if (!s) return NaN;
    while (rest) {
      const m = /^([\d.]+)\s*([a-z]*)\s*/.exec(rest);
      if (!m || !(m[2] in u) || isNaN(Number(m[1]))) return NaN;
      sum += Number(m[1]) * u[m[2]]; rest = rest.slice(m[0].length);
    }
    return sum;
  }

  // What is wrong with one value on its own, or "". Mirrors the server for quick feedback.
  function faultOne(p, s) {
    if (numeric(p) || UNITS[p.type]) {
      const v = amount(p, s);
      if (isNaN(v)) return p.type === "duration" ? "must be a length of time like 90s, 5m or 1h30m" : p.type === "size" ? "must be a size like 512KB, 25MB or 2GB" : "must be a number";
      if (p.type === "integer" && !Number.isInteger(v)) return "must be a whole number";
      const u = p.type === "duration" ? " seconds" : p.type === "size" ? " bytes" : p.unit ? " " + p.unit : "";
      if (p.min !== undefined && (v < p.min || v > p.max)) return `must be from ${p.min} to ${p.max}${u}`;
      if (p.strict_step) { const k = (v - (p.min || 0)) / p.step; if (Math.abs(k - Math.round(k)) > 1e-6) return `must go in steps of ${p.step}`; }
    }
    if (p.type === "color" && !/^#([0-9a-f]{6}|[0-9a-f]{8})$/i.test(s)) return "must be a color like #3a7bd5";
    if (p.type === "email" && !/^[^\s@,;<>()]+@[^\s@]+\.[^\s@]+$/.test(s)) return "must be an e-mail address";
    if (p.type === "url" && !/^[a-z][a-z0-9+.-]*:\/\/\S+$/i.test(s)) return "must be an address like https://example.org/path";
    if (p.type === "date" && !/^\d{4}-\d\d-\d\d$/.test(s)) return "must be a date like 2026-12-31";
    if (p.type === "time" && !/^\d\d:\d\d(:\d\d)?$/.test(s)) return "must be a time like 18:30";
    if (p.options && !p.options.some(o => o.value.toLowerCase() === s.toLowerCase())) return "must be one of: " + p.options.map(o => o.label).join(", ");
    if ((p.forbid || []).includes(s)) return "must not be " + s;
    if (p.min_length && [...s].length < p.min_length) return `must have at least ${p.min_length} characters`;
    if (p.max_length !== undefined && [...s].length > p.max_length) return `must have at most ${p.max_length} characters`;
    if (p.regex) {
      let ok = true;
      try { ok = new RegExp("^(?:" + p.regex + ")$").test(s); } catch (e) { /* the server decides */ }
      if (!ok) return "must be " + (p.regex_says || "of the form " + p.regex);
    }
    return "";
  }
  function fault(p, value) {
    let why = "";
    if (p.list) {
      const v = split(value);
      v.forEach((s, i) => { if (!why) { const w = faultOne(p, s); if (w) why = `entry ${i + 1} (${s}) ${w}`; } });
      if (!why && p.unique && new Set(v).size !== v.length) why = "lists an entry twice";
      if (!why && v.length && p.min_items && v.length < p.min_items) why = `needs at least ${p.min_items} entries`;
      if (!why && p.max_items !== undefined && v.length > p.max_items) why = `takes at most ${p.max_items} entries`;
    } else if (value === "") {
      if (p.default && (numeric(p) || UNITS[p.type] || p.type === "switch" || p.type === "choice")) why = "must have a value";
    } else why = faultOne(p, value);
    if (!why && p.required && value === "") why = "must be filled in";
    return why ? `${p.label} ${why}.` : "";
  }

  // "key=value", "key!=a|b", "key<9"
  function holds(cond, get, params) {
    const m = /^([^=!<>]+)(!=|=|<|>)(.*)$/.exec(cond);
    if (!m) return true;
    const key = m[1].trim(), have = get(key), want = m[3].trim();
    if (m[2] === "<" || m[2] === ">") {
      const p = params && params[key] || { type: "real" }, a = amount(p, have), b = amount(p, want);
      return m[2] === "<" ? a < b : a > b;
    }
    return want.split("|").map(s => s.trim()).includes(have) === (m[2] === "=");
  }
  const active = (p, get, params) => (p.when || []).every(c => holds(c, get, params));

  // --- one control ---------------------------------------------------------------------------
  function control(p, value, onInput, opts) {
    opts = opts || {};
    const id = "ix" + (++serial), off = !!opts.disabled, says = id + "e";
    let el, set, now = value;
    const put = v => { now = v; onInput(v); };
    const aria = { id, disabled: off, "aria-describedby": says };

    if (p.type === "switch" && !p.list) {
      const box = h("input", { ...aria, type: "checkbox", role: "switch", class: "ix-switch", onchange: () => put(box.checked ? "on" : "off") });
      set = v => { box.checked = v === "on"; };
      el = box;
    } else if (p.options && p.list) {
      const boxes = p.options.map(o => h("input", { type: "checkbox", value: o.value, disabled: off, onchange: () => put(join(p.options.filter((_, i) => boxes[i].checked).map(o => o.value))) }));
      set = v => { const s = split(v); boxes.forEach(b => { b.checked = s.includes(b.value); }); };
      el = h("div", { class: "ix-checks", role: "group", id }, p.options.map((o, i) => h("label", { title: o.help }, boxes[i], o.label)));
    } else if (p.options && !p.list && p.options.length <= 4 && p.options.reduce((n, o) => n + o.label.length + 4, 0) < (opts.narrow ? 38 : 60) && p.widget !== "select") {
      const rs = p.options.map(o => h("input", { type: "radio", name: id, value: o.value, disabled: off, onchange: () => put(o.value) }));
      set = v => rs.forEach(r => { r.checked = r.value === v; });
      el = h("div", { class: "ix-seg", role: "radiogroup", id }, p.options.map((o, i) => h("label", { title: o.help }, rs[i], h("span", {}, o.label))));
    } else if (p.options && !p.list) {
      const s = h("select", { ...aria, onchange: () => put(s.value) }, p.options.map(o => h("option", { value: o.value }, o.label)));
      set = v => { s.value = v; };
      el = s;
    } else if (p.list) {
      const chips = h("div", { class: "ix-chips", id });
      const field = h("input", { type: "text", placeholder: p.placeholder || "Add one, then press Enter", disabled: off, "aria-label": "Add to " + p.label,
        onkeydown: e => { if (e.key === "Enter" || e.key === ",") { e.preventDefault(); take(); } else if (e.key === "Backspace" && !field.value && split(now).length) { const a = split(now); a.pop(); put(join(a)); draw(); } },
        onblur: () => take() });
      const take = () => { const add = split(field.value); if (!add.length) return; field.value = ""; put(join(split(now).concat(add))); draw(); };
      const draw = () => {
        const a = split(now);
        chips.replaceChildren(...a.map((s, i) => h("span", { class: "ix-chip" + (faultOne(p, s) ? " bad" : ""), title: faultOne(p, s) }, s,
          off ? null : h("button", { type: "button", "aria-label": "Remove " + s, onclick: () => { const b = split(now); b.splice(i, 1); put(join(b)); draw(); } }, "\u00d7"))), off ? "" : field);
      };
      set = v => { now = v; draw(); };
      el = chips;
    } else if (p.type === "secret") {
      const f = h("input", { ...aria, type: "password", autocomplete: "new-password", placeholder: opts.hasSecret ? "Set. Type to replace it" : "Not set", oninput: () => put(f.value) });
      const clear = opts.hasSecret && !off ? h("button", { type: "button", class: "ix-small", onclick: () => { f.value = ""; f.placeholder = "Will be removed"; onInput("", true); } }, "Remove") : null;
      set = v => { f.value = v; };
      el = h("div", { class: "ix-row" }, f, clear);
    } else if (numeric(p)) {
      const span = p.max - p.min, st = p.step || (p.type === "integer" ? 1 : "any");
      const n = h("input", { ...aria, type: "text", inputMode: "decimal", class: "ix-num",
        oninput: () => { if (range) range.value = n.value; put(n.value.trim()); },
        onkeydown: e => {
          const d = e.key === "ArrowUp" ? 1 : e.key === "ArrowDown" ? -1 : 0, v = amount(p, n.value);
          if (!d || isNaN(v)) return;
          e.preventDefault();
          const by = (st === "any" ? 0.1 : st) * (e.shiftKey ? 10 : 1);
          let x = Number((v + d * by).toPrecision(12));
          if (p.min !== undefined) x = Math.min(p.max, Math.max(p.min, x));
          n.value = x; if (range) range.value = x; put(String(x));
        } });
      const slide = p.widget === "slider" || (p.widget !== "number" && p.min !== undefined && st !== "any" && span / st <= 400);
      const range = slide ? h("input", { type: "range", min: p.min, max: p.max, step: st, disabled: off, tabIndex: -1, "aria-hidden": "true", oninput: () => { n.value = range.value; put(range.value); } }) : null;
      set = v => { n.value = v; if (range) range.value = v; };
      el = h("div", { class: "ix-row" }, range, h("span", { class: "ix-unit" }, n, p.unit ? h("i", {}, p.unit) : null));
    } else if (p.type === "color") {
      const c = h("input", { type: "color", disabled: off, "aria-label": p.label, oninput: () => { t.value = c.value; put(c.value); } });
      const t = h("input", { ...aria, type: "text", class: "ix-num", oninput: () => { if (/^#[0-9a-f]{6}/i.test(t.value)) c.value = t.value.slice(0, 7); put(t.value.trim()); } });
      set = v => { t.value = v; if (v) c.value = v.slice(0, 7); };
      el = h("div", { class: "ix-row" }, c, t);
    } else {
      const kind = p.type === "date" ? "date" : p.type === "time" ? "time" : "text";
      const f = p.widget === "multiline" ? h("textarea", { ...aria, rows: 4, oninput: () => put(f.value) })
        : h("input", { ...aria, type: kind, step: p.type === "time" ? 1 : undefined, spellcheck: false, placeholder: p.placeholder || "", oninput: () => put(f.value) });
      let words = null;
      if (p.suggest && kind === "text") { words = h("datalist", { id: id + "l" }, p.suggest.map(s => h("option", { value: s }))); f.setAttribute("list", id + "l"); }
      set = v => { f.value = v; };
      el = words ? h("div", {}, f, words) : f;
    }
    set(value);
    return { el, id, says, set: v => { now = v; set(v); }, check: () => fault(p, now), value: () => now };
  }

  // --- one graphical element ------------------------------------------------------------------
  // The same contract as control(), drawn large: dials, sliders, rockers, tiles, trays, crumbs.
  function svg(tag, props, ...kids) {
    const e = document.createElementNS("http://www.w3.org/2000/svg", tag);
    for (const [k, v] of Object.entries(props || {})) e.setAttribute(k, v);
    e.append(...kids);
    return e;
  }
  const line = (d, cls) => svg("svg", { viewBox: "0 0 24 24", class: "ix-icon" + (cls ? " " + cls : ""), "aria-hidden": "true" }, svg("path", { d }));
  const ICONS = {
    folder: "M3 6h6l2 2h10v11H3z", file: "M6 3h8l4 4v14H6zM14 3v4h4", key: "M6 11h12v9H6zM9 11V8a3 3 0 0 1 6 0v3", day: "M4 6h16v14H4zM4 10h16M8 3v4M16 3v4",
    time: "M12 3a9 9 0 1 0 .01 0M12 7v5l3 2", text: "M4 6h16M4 11h16M4 16h9", net: "M4 5h16v6H4zM4 14h16v6H4zM7 8h1M7 17h1", power: "M12 3v8M7 6a8 8 0 1 0 10 0", mail: "M3 6h18v13H3zM3 7l9 6 9-6",
    link: "M10 14l4-4M8 11l-3 3a3.500 3.500 0 0 0 5 5l3-3M16 13l3-3a3.500 3.500 0 0 0-5-5l-3 3", list: "M8 6h12M8 12h12M8 18h12M4 6h.01M4 12h.01M4 18h.01", check: "M5 12l5 5 9-10",
  };
  const pretty = v => { const n = Number(v); return v === "" || isNaN(n) ? v : n.toLocaleString("en", { maximumFractionDigits: 6 }); };

  // Position 0..1 on a scale; wide scales are logarithmic so that small values can be hit too.
  function scale(p) {
    const lo = p.min, hi = p.max, st = p.step || (p.type === "integer" ? 1 : (hi - lo) / 200), log = lo >= 0 && !p.strict_step && (hi - lo) / st > 1200;
    const a = Math.max(st, hi / 2000), L = Math.log((hi - lo) / a + 1);
    const snap = v => {   // on a wide scale, round to about two figures
      let s = st;
      if (log) while (v > s * 40) s *= 10;
      v = log ? Math.round(v / s) * s : lo + Math.round((v - lo) / s) * s;
      return Math.min(hi, Math.max(lo, Number(v.toPrecision(12))));
    };
    return { at: v => Math.min(1, Math.max(0, log ? Math.log((v - lo) / a + 1) / L : (v - lo) / (hi - lo))), value: t => t >= 1 ? hi : snap(log ? lo + a * (Math.exp(t * L) - 1) : lo + t * (hi - lo)), step: st };
  }

  function dialFace(p, off, onTurn) {
    const sc = scale(p), full = p.unit === "\u00b0", from = full ? -180 : -135, sweep = full ? 360 : 270, R = 52;
    const pt = (t, r) => { const a = (from + sweep * t) * Math.PI / 180; return [70 + r * Math.sin(a), 70 - r * Math.cos(a)]; };
    const arc = (a, b) => { if (b < a) [a, b] = [b, a]; b = Math.min(b, a + .9999); const [x, y] = pt(a, R), [u, v] = pt(b, R); return `M${x} ${y}A${R} ${R} 0 ${sweep * (b - a) > 180 ? 1 : 0} 1 ${u} ${v}`; };
    const zero = p.min < 0 && p.max > 0 ? sc.at(0) : 0, fill = svg("path", { class: "ix-dial-fill" }), knob = svg("circle", { r: 8, class: "ix-dial-knob" });
    const face = svg("svg", { viewBox: "0 0 140 140", class: "ix-dial", "aria-hidden": "true" }, svg("path", { d: arc(0, 1), class: "ix-dial-track" }));
    for (let i = 0; i <= 10; i++) { const [x, y] = pt(i / 10, 62), [u, v] = pt(i / 10, 66); face.append(svg("path", { d: `M${x} ${y}L${u} ${v}`, class: "ix-dial-tick" })); }
    if (p.default !== "") { const [x, y] = pt(sc.at(Number(p.default)), 64); face.append(svg("circle", { cx: x, cy: y, r: 3, class: "ix-mark" })); }
    face.append(fill, knob);
    if (!off) {
      const turn = e => {
        const b = face.getBoundingClientRect(); let a = Math.atan2(e.clientX - b.left - b.width / 2, b.top + b.height / 2 - e.clientY) * 180 / Math.PI;
        onTurn(sc.value(Math.min(1, Math.max(0, (a - from) / sweep))));
      };
      face.addEventListener("pointerdown", e => { face.setPointerCapture(e.pointerId); turn(e); });
      face.addEventListener("pointermove", e => { if (face.hasPointerCapture(e.pointerId)) turn(e); });
    }
    return { el: face, set: v => { const t = sc.at(isNaN(v) ? p.min : v), [x, y] = pt(t, R); fill.setAttribute("d", Math.abs(t - zero) < .002 ? "" : arc(zero, t)); knob.setAttribute("cx", x); knob.setAttribute("cy", y); } };
  }

  function graphic(p, value, onInput, opts) {
    opts = opts || {};
    const id = "ix" + (++serial), off = !!opts.disabled, says = id + "e", aria = { id, disabled: off, "aria-describedby": says };
    let el, set, now = value;
    const put = v => { now = v; onInput(v); };
    const framed = (icon, ...kids) => h("div", { class: "ix-frame" }, line(ICONS[icon], "big"), h("div", { class: "ix-frame-in" }, kids));
    const offers = f => p.suggest ? h("div", { class: "ix-offers" }, p.suggest.map(s => h("button", { type: "button", disabled: off, onclick: () => f(s) }, s))) : null;

    if (p.type === "switch" && !p.list) {
      const box = h("input", { ...aria, type: "checkbox", role: "switch", onchange: () => put(box.checked ? "on" : "off") });
      set = v => { box.checked = v === "on"; };
      el = h("div", { class: "ix-rocker" }, box, h("span", { "aria-hidden": "true" }, "Off"), h("span", { "aria-hidden": "true" }, line(ICONS.power), "On"));
    } else if (p.options && p.options.length <= 16) {
      const many = !!p.list, grows = p.options.length > 2 && p.options.every(o => /^\d/.test(o.label) && !o.icon);
      const rs = p.options.map(o => h("input", { type: many ? "checkbox" : "radio", name: id, value: o.value, disabled: off, onchange: () => put(many ? join(p.options.filter((_, i) => rs[i].checked).map(o => o.value)) : o.value) }));
      set = v => { const s = many ? split(v) : [v]; rs.forEach(r => { r.checked = s.includes(r.value); }); };
      const bars = i => svg("svg", { viewBox: "0 0 24 24", class: "ix-icon ix-bars", "aria-hidden": "true" }, ...p.options.map((_, k) => svg("rect", { x: 2 + k * 20 / p.options.length, width: 20 / p.options.length - 1.5, height: 5 + 15 * (k + 1) / p.options.length, y: 17 - 15 * (k + 1) / p.options.length, class: k <= i ? "on" : "" })));
      el = h("div", { class: "ix-tiles", role: many ? "group" : "radiogroup", id, "aria-label": p.label }, p.options.map((o, i) => h("label", {}, rs[i], h("span", {}, o.icon ? line(o.icon) : grows ? bars(i) : many ? line(ICONS.check, "tick") : h("i", { class: "ix-lamp" }), o.label))));
    } else if (p.options && !p.list || p.widget === "multiline") {
      return control(p, value, onInput, opts);
    } else if (p.list) {
      const c = control(p, value, onInput, opts);
      return { ...c, el: framed(p.type === "host" ? "net" : "list", c.el) };
    } else if (numeric(p)) {
      const ranged = p.min !== undefined && p.max < 1e300 && p.min > -1e300, st = p.step || (p.type === "integer" ? 1 : ranged ? (p.max - p.min) / 100 : 1), sc = ranged ? scale(p) : null;
      const n = h("input", { ...aria, type: "text", inputMode: "decimal", class: "ix-big",
        oninput: () => { draw(); put(n.value.trim()); }, onkeydown: e => { const d = e.key === "ArrowUp" ? 1 : e.key === "ArrowDown" ? -1 : 0; if (d) { e.preventDefault(); by(d * (e.shiftKey ? 10 : 1)); } } });
      const go = v => { n.value = v; draw(); put(String(v)); };
      const by = d => { const v = amount(p, n.value); let x = Number(((isNaN(v) ? Number(p.default) || 0 : v) + d * st).toPrecision(12)); if (ranged) x = Math.min(p.max, Math.max(p.min, x)); go(x); };
      const step = (t, d) => h("button", { type: "button", class: "ix-step", disabled: off, "aria-label": (d < 0 ? "Lower " : "Raise ") + p.label, onclick: () => by(d) }, t);
      const read = h("div", { class: "ix-read" }, n, p.unit ? h("i", {}, p.unit) : null);
      const dial = ranged && p.widget !== "slider" && (p.widget === "dial" || p.unit === "\u00b0" && p.widget !== "number") ? dialFace(p, off, go) : null;
      let draw;
      if (dial) {
        draw = () => dial.set(amount(p, n.value));
        el = h("div", { class: "ix-dialbox" }, step("\u2212", -1), h("div", { class: "ix-dialwrap" }, dial.el, read), step("+", 1));
      } else if (ranged && p.widget !== "number") {
        const r = h("input", { type: "range", min: 0, max: 1000, step: "any", disabled: off, tabIndex: -1, "aria-hidden": "true", oninput: () => go(sc.value(r.value / 1000)) });
        const mark = p.default !== "" ? h("i", { class: "ix-def", title: "Default: " + p.default }) : null;
        if (mark) mark.style.setProperty("--at", sc.at(Number(p.default)));
        const track = h("div", { class: "ix-track" }, r, mark);
        draw = () => { const v = amount(p, n.value), t = isNaN(v) ? 0 : sc.at(v); r.value = t * 1000; track.style.setProperty("--at", t); };
        el = h("div", { class: "ix-slide" }, h("div", { class: "ix-stepper" }, step("\u2212", -1), read, step("+", 1)), track, h("div", { class: "ix-ends" }, h("span", {}, pretty(p.min)), h("span", {}, pretty(p.max))));
      } else { draw = () => {}; el = h("div", { class: "ix-stepper" }, step("\u2212", -1), read, step("+", 1)); }
      set = v => { n.value = v; draw(); };
    } else if (p.type === "duration") {
      const U = [["d", 86400, "days"], ["h", 3600, "hours"], ["m", 60, "min"], ["s", 1, "sec"]];
      const f = U.map(([, , t], i) => h("input", { ...(i ? { disabled: off } : aria), type: "text", inputMode: "numeric", class: "ix-big", "aria-label": p.label + ", " + t, oninput: () => put(U.map(([u], k) => +f[k].value ? f[k].value.trim() + u : "").join("") || "0s") }));
      set = v => { let s = amount(p, v); if (isNaN(s)) s = 0; U.forEach(([, k], i) => { const q = i === 3 ? Number(s.toFixed(3)) : Math.floor(s / k); f[i].value = q; s -= q * k; }); };
      el = framed("time", h("div", { class: "ix-parts" }, f.map((x, i) => h("label", {}, x, h("small", {}, U[i][2])))));
    } else if (p.type === "size") {
      const names = ["KB", "MB", "GB", "TB"], n = h("input", { ...aria, type: "text", inputMode: "decimal", class: "ix-big", oninput: () => send() });
      const rs = names.map(u => h("input", { type: "radio", name: id, value: u, disabled: off, onchange: () => send() }));
      const send = () => put(n.value.trim() + (rs.find(r => r.checked) || rs[1]).value);
      set = v => { const b = amount(p, v); let k = 0; while (k < 3 && b >= 1024 ** (k + 2)) k++; n.value = isNaN(b) ? v : Number((b / 1024 ** (k + 1)).toFixed(3)); rs[k].checked = true; };
      el = h("div", { class: "ix-sizebox" }, h("div", { class: "ix-read" }, n), h("div", { class: "ix-tiles", role: "radiogroup", "aria-label": "Unit" }, names.map((u, i) => h("label", {}, rs[i], h("span", {}, u)))));
    } else if (p.type === "color") {
      const c = h("input", { type: "color", disabled: off, "aria-label": p.label, oninput: () => { t.value = c.value; put(c.value); } });
      const t = h("input", { ...aria, type: "text", class: "ix-num", oninput: () => { if (/^#[0-9a-f]{6}/i.test(t.value)) c.value = t.value.slice(0, 7); put(t.value.trim()); } });
      set = v => { t.value = v; if (/^#[0-9a-f]{6}/i.test(v)) c.value = v.slice(0, 7); };
      const pal = [...new Set([p.default, "#e5484d", "#f08c2e", "#f2c94c", "#46a758", "#2f9e9e", "#3a7bd5", "#8e4ec6", "#ffffff", "#808080", "#000000"].filter(Boolean))];
      el = h("div", { class: "ix-colorbox" }, c, h("div", {}, t, h("div", { class: "ix-swatches" }, pal.map(s => { const b = h("button", { type: "button", disabled: off, "aria-label": s, title: s, onclick: () => { set(s); put(s); } }); b.style.background = s; return b; }))));
    } else if (p.type === "path") {
      const crumbs = h("div", { class: "ix-crumbs" }), f = h("input", { ...aria, type: "text", spellcheck: false, placeholder: p.placeholder || "", oninput: () => { draw(); put(f.value); } });
      const draw = () => { const parts = f.value.split("/").filter(Boolean); crumbs.replaceChildren(...(parts.length ? parts.map((s, i) => h("span", { class: i === parts.length - 1 ? "last" : "" }, s)) : [h("span", {}, "nothing chosen")])); };
      set = v => { f.value = v; draw(); };
      const pick = opts.browse && !off ? h("button", { type: "button", onclick: () => opts.browse(p, f.value, v => { set(v); put(v); }) }, "Choose") : null;
      el = framed("folder", crumbs, h("div", { class: "ix-row" }, f, pick));
    } else if (p.type === "secret") {
      const f = h("input", { ...aria, type: "password", autocomplete: "new-password", placeholder: opts.hasSecret ? "Set. Type to replace it" : "Not set", oninput: () => { draw(); put(f.value); } });
      const eye = h("button", { type: "button", disabled: off, onclick: () => { f.type = f.type === "password" ? "text" : "password"; eye.textContent = f.type === "password" ? "Show" : "Hide"; } }, "Show");
      const clear = opts.hasSecret && !off ? h("button", { type: "button", onclick: () => { f.value = ""; f.placeholder = "Will be removed"; draw(); onInput("", true); } }, "Remove") : null;
      const meter = h("div", { class: "ix-meter" }, [0, 1, 2, 3].map(() => h("i", {}))), word = h("small", {});
      const draw = () => {
        const v = f.value, kinds = [/[a-z]/, /[A-Z]/, /\d/, /[^A-Za-z0-9]/].filter(r => r.test(v)).length, s = !v ? 0 : v.length < 8 ? 1 : v.length >= 16 || v.length >= 12 && kinds > 2 ? 4 : v.length >= 12 || kinds > 2 ? 3 : 2;
        [...meter.children].forEach((b, i) => b.classList.toggle("on", i < s)); word.textContent = ["", "Weak", "Fair", "Good", "Strong"][s];
      };
      set = v => { f.value = v; draw(); };
      el = framed("key", h("div", { class: "ix-row" }, f, eye, clear), h("div", { class: "ix-row" }, meter, word));
    } else {
      const kind = p.type === "date" ? "date" : p.type === "time" ? "time" : "text", top = p.max_length;
      const f = h("input", { ...aria, type: kind, step: p.type === "time" ? 1 : undefined, spellcheck: false, placeholder: p.placeholder || "", oninput: () => { draw(); put(f.value); } });
      const fill = h("i", {}), num = h("small", {}), draw = () => { if (top) { const n = [...f.value].length; fill.style.width = Math.min(100, 100 * n / top) + "%"; num.textContent = `${n} of ${top}`; } };
      set = v => { f.value = v; draw(); };
      el = framed({ date: "day", time: "time", host: "net", url: "link", email: "mail" }[p.type] || "text", f, offers(s => { set(s); put(s); }), top ? h("div", { class: "ix-row" }, h("div", { class: "ix-len" }, fill), num) : null);
    }
    set(value);
    return { el, id, says, set: v => { now = v; set(v); }, check: () => fault(p, now), value: () => now };
  }

  // 31536000 seconds -> "365 days"
  function measure(type, v) {
    const u = type === "size" ? [["TB", 2 ** 40], ["GB", 2 ** 30], ["MB", 2 ** 20], ["KB", 1024], ["bytes", 1]] : [["days", 86400], ["h", 3600], ["min", 60], ["s", 1]];
    const [n, k] = u.find(([, k]) => v >= k && Number.isInteger(v / k * 10)) || u[u.length - 1];
    return `${pretty(v / k)} ${n}`;
  }

  // What a value may be, in words.
  function allowed(p) {
    const u = p.unit ? (p.unit === "\u00b0" || p.unit === "%" ? "" : " ") + p.unit : "", out = [];
    const kinds = { integer: "a whole number", real: "a number", path: p.path === "folder" ? "a folder that exists" : p.path === "file" ? "a file that exists" : "a file or folder name", color: "a color such as #3a7bd5", host: "a host name or IP address", url: "an address such as https://example.org",
      email: "an e-mail address", date: "a date", time: "a time of day", duration: "a length of time", size: "a size", text: "text", secret: "text, never shown again" };
    if (p.options) out.push((p.list ? "any of " : "one of ") + p.options.map(o => o.label).join(", ")); else if (p.type === "switch") out.push("on or off"); else out.push((p.list ? "a list; each entry is " : "") + (p.regex ? p.regex_says || p.regex : kinds[p.type] || "text"));
    if (p.min !== undefined && p.max < 1e300) out.push(p.type === "duration" || p.type === "size" ? `from ${measure(p.type, p.min)} to ${measure(p.type, p.max)}` : `from ${pretty(p.min)}${u} to ${pretty(p.max)}${u}`);
    if (p.strict_step) out.push("in steps of " + pretty(p.step));
    const count = (lo, hi, t) => { if (lo || hi !== undefined) out.push(hi === undefined ? `at least ${lo} ${t}` : lo ? `${lo} to ${hi} ${t}` : `up to ${hi} ${t}`); };
    count(p.min_length, p.max_length, "characters");
    count(p.min_items, p.max_items, p.min_items === 1 && p.max_items === undefined ? "entry" : "entries");
    if (p.forbid) out.push("not " + p.forbid.join(", "));
    const s = out.join(", ");
    return s[0].toUpperCase() + s.slice(1);
  }

  // --- the whole editor ----------------------------------------------------------------------
  function mount(root, opts) {
    const base = opts.base, extra = opts.headers || (() => ({}));
    let state = null, params = {}, edits = {}, faults = {}, at = opts.section || "", find = "", tab = "form", timer = 0, dead = false;

    async function call(method, path, body) {
      let r;
      try {
        r = await fetch(base + path, { method, headers: { ...(body ? { "Content-Type": "application/json" } : {}), ...extra() }, body: body && JSON.stringify(body) });
      } catch (e) { throw Object.assign(new Error("The server does not answer. Is it running?"), { problems: [] }); }
      const j = await r.json().catch(() => ({ error: "The server's answer could not be read." }));
      if (!r.ok) throw Object.assign(new Error(j.error), { status: r.status, problems: j.problems || [] });
      return j;
    }

    const saved = k => params[k].type === "secret" ? "" : state.values[k];
    const get = k => k in edits ? edits[k] : (k in params ? saved(k) : "");
    const lockOf = p => state.locked[p.key] || "";
    const show = v => v === "" ? "empty" : v;
    const name = (p, v) => p.type === "secret" ? (v === "" ? "removed" : "a new secret") : p.options && !p.list ? (p.options.find(o => o.value === v) || { label: v }).label : show(v) + (p.unit && v !== "" ? " " + p.unit : "");

    const search = h("input", { type: "search", placeholder: "Find a setting", "aria-label": "Find a setting", oninput: () => { find = search.value.trim().toLowerCase(); draw(); } });
    const nav = h("nav", { class: "ix-nav", "aria-label": "Sections" });
    const body = h("div", { class: "ix-body" });
    const bar = h("div", { class: "ix-bar", hidden: true });
    const live = h("div", { class: "ix-live", role: "status" });
    const tabs = h("div", { class: "ix-tabs", role: "tablist" }, [["form", "Settings"], ["file", "File"], ["history", "Earlier versions"]].map(([id, t]) =>
      h("button", { type: "button", role: "tab", "data-tab": id, onclick: () => { tab = id; draw(); } }, t)));
    root.classList.add("ix");
    root.replaceChildren(h("div", { class: "ix-side" }, search, nav), h("div", { class: "ix-main" }, tabs, live, body, bar));

    function say(text, bad) { live.textContent = text; live.className = "ix-live" + (text ? " on" : "") + (bad ? " bad" : ""); }

    function edit(p, v, force) {
      if (v === saved(p.key) && !force) delete edits[p.key]; else edits[p.key] = v;
      delete faults[p.key];
      say("");
      clearTimeout(timer);
      timer = setTimeout(ask, 350);
      refresh();
    }

    // The server's opinion while typing: patterns, comparisons and the program's own checks.
    async function ask() {
      if (dead || !Object.keys(edits).length) return;
      const asked = JSON.stringify(edits);
      try { await call("PUT", "", { dry_run: true, changes: changes() }); if (asked === JSON.stringify(edits)) faults = {}; }
      catch (e) { if (asked !== JSON.stringify(edits) || !e.problems.length) return; faults = {}; e.problems.forEach(q => { if (q.level === "error") faults[q.key] = q.message; }); }
      refresh();
    }
    const changes = () => Object.fromEntries(Object.entries(edits).map(([k, v]) => [k, params[k].type === "secret" ? { to: v } : { from: saved(k), to: v }]));
    const wrong = k => { const p = params[k]; if (!active(p, get, params)) return ""; const f = k in edits ? fault(p, edits[k]) : ""; return f || faults[k] || ""; };

    // --- form ---
    let rows = [];
    const opened = new Set();
    // One parameter: its graphical element on the left, the panel that explains it on the right.
    function card(p) {
      const why = lockOf(p), secret = p.type === "secret";
      const c = graphic(p, get(p.key), (v, force) => edit(p, v, force), { disabled: !!why, hasSecret: state.secrets[p.key], browse: state.browse ? pickPath : null });
      const err = h("p", { class: "ix-err", id: c.says, role: "alert" });
      const back = h("button", { type: "button", class: "ix-reset", onclick: () => { c.set(p.default || ""); edit(p, p.default || ""); } }, "Use the default");
      const named = c.el.id === c.id && !/^(INPUT|SELECT|TEXTAREA)$/.test(c.el.tagName);
      const choices = (p.options || []).filter(o => o.help).map(o => h("li", { "data-v": o.value }, h("b", {}, o.label), " " + o.help));
      const where = h("code", {}), sw = p.type === "switch", split1 = p.key.lastIndexOf(".");
      const fact = (t, ...v) => h("div", {}, h("dt", {}, t), h("dd", {}, v));
      const lowEl = p.lower ? h("div", { class: "ix-way" }, h("b", {}, sw ? "Off" : "\u2193 Lower"), h("span", {}, p.lower)) : null, highEl = p.higher ? h("div", { class: "ix-way" }, h("b", {}, sw ? "On" : "\u2191 Higher"), h("span", {}, p.higher)) : null;
      const cond = (p.when || []).map(w => { const m = /^([^=!<>]+)(!=|=|<|>)(.*)$/.exec(w), q = m && params[m[1].trim()]; return q ? `${q.label} is ${{ "!=": "not ", "=": "", "<": "below ", ">": "above " }[m[2]]}${m[3].split("|").map(v => name(q, v.trim())).join(" or ")}` : w; });
      const el = h("article", { class: "ix-card", "data-key": p.key },
        h("div", { class: "ix-do" },
          h("div", { class: "ix-head" }, named ? h("span", { class: "ix-name" }, p.label) : h("label", { class: "ix-name", htmlFor: c.id }, p.label), p.required ? h("span", { class: "ix-req", title: "Required" }, "*") : null, h("span", { class: "ix-new" }, "changed")),
          c.el, err, why ? h("p", { class: "ix-lock" }, why) : null),
        h("aside", { class: "ix-why", "aria-label": "About " + p.label },
          h("p", {}, p.help || p.label + "."), highEl || lowEl ? h("div", { class: "ix-ways" }, highEl, lowEl) : null, choices.length ? h("ul", { class: "ix-means" }, choices) : null,
          h("dl", {}, fact("Allowed", allowed(p)), secret ? null : fact("Default", name(p, p.default || ""), why ? null : [" ", back]), cond.length ? fact("Only when", cond.join(", and ")) : null,
            fact("Applies", p.restart ? "after a restart" : "as soon as it is saved"), p.env ? fact("Variable", p.env + " wins over the file") : null, fact("In the file", where))));
      rows.push(() => {
        const w = wrong(p.key), v = get(p.key);
        el.hidden = !active(p, get, params);
        el.classList.toggle("changed", p.key in edits);
        el.classList.toggle("bad", !!w);
        err.textContent = w;
        back.hidden = v === p.default;
        choices.forEach(li => li.classList.toggle("on", (p.list ? split(v) : [v]).includes(li.dataset.v)));
        if (sw) { if (highEl) highEl.classList.toggle("on", v === "on"); if (lowEl) lowEl.classList.toggle("on", v !== "on"); }
        where.textContent = `[${p.key.slice(0, split1)}] ${p.key.slice(split1 + 1)} = ${secret ? "********" : v}`;
      });
      return el;
    }

    // Folders and files on the server, one level at a time.
    function pickPath(p, value, done) {
      const list = h("ul", { class: "ix-files" }), at = h("div", { class: "ix-crumbs" }), dlg = h("dialog", { class: "ix-dialog", "aria-label": "Choose " + p.label });
      let here = "", home = "";
      const short = s => s === home ? "." : home !== "/" && s.startsWith(home + "/") ? s.slice(home.length + 1) : s, under = n => (here === "/" ? "" : here) + "/" + n;
      const pick = v => { dlg.close(); done(short(v)); };
      async function open(path) {
        let j;
        try { j = await call("GET", `/browse?key=${encodeURIComponent(p.key)}&path=${encodeURIComponent(path)}`); } catch (e) { list.replaceChildren(h("li", {}, e.message)); return; }
        here = j.path; home = j.home;
        const parts = here.split("/").filter(Boolean);
        at.replaceChildren(...["", ...parts].map((s, i) => h("button", { type: "button", onclick: () => open("/" + parts.slice(0, i).join("/")) }, s || "/")));
        list.replaceChildren(...j.folders.map(n => h("li", {}, h("button", { type: "button", onclick: () => open(under(n)) }, line(ICONS.folder), n))),
          ...(p.path === "folder" ? [] : j.files.map(n => h("li", {}, h("button", { type: "button", onclick: () => pick(under(n)) }, line(ICONS.file), n)))), j.folders.length + j.files.length ? "" : h("li", {}, "Empty"));
      }
      dlg.append(h("h2", {}, "Choose: " + p.label), at, list, h("div", { class: "ix-end" }, h("button", { type: "button", onclick: () => dlg.close() }, "Cancel"), p.path === "file" ? null : h("button", { type: "button", class: "ix-go", onclick: () => pick(here) }, "Use this folder")));
      dlg.addEventListener("close", () => dlg.remove());
      root.append(dlg); dlg.showModal(); open(value);
    }
    const matches = p => !find || [p.key, p.label, p.help, ...(p.options || []).map(o => o.label)].join(" ").toLowerCase().includes(find);
    const sectionOf = k => k.slice(0, Math.max(0, k.lastIndexOf(".")));

    function panel(s) {
      const mine = state.params.filter(p => sectionOf(p.key) === s.id && matches(p));
      if (!mine.length) return null;
      const groups = new Map();
      for (const p of mine.filter(p => !p.advanced || find)) groups.set(p.group || "", [...(groups.get(p.group || "") || []), p]);
      const more = mine.filter(p => p.advanced && !find);
      const box = (el, ps) => { rows.push(() => { el.hidden = !ps.some(p => active(p, get, params)); }); return el; };   // no empty frames
      return h("section", { class: "ix-panel" }, h("h2", {}, s.title), s.about ? h("p", { class: "ix-about" }, s.about) : null,
        [...groups].map(([g, ps]) => box(h("div", { class: "ix-group" }, g ? h("h3", {}, g) : null, ps.map(card)), ps)),
        more.length ? box(h("details", { class: "ix-group", open: opened.has(s.id) || more.some(p => p.key in edits), ontoggle: e => opened[e.target.open ? "add" : "delete"](s.id) }, h("summary", {}, `Advanced (${more.length})`), more.map(card)), more) : null);
    }

    function refresh() {
      rows.forEach(f => f());
      const n = Object.keys(edits).length, bad = Object.keys(edits).concat(Object.keys(faults)).some(wrong);
      nav.querySelectorAll("button").forEach(b => {
        const keys = state.params.filter(p => sectionOf(p.key) === b.dataset.id).map(p => p.key);
        b.classList.toggle("changed", keys.some(k => k in edits));
        b.classList.toggle("bad", keys.some(wrong));
      });
      bar.hidden = !n || tab !== "form";
      bar.replaceChildren(h("span", {}, n === 1 ? "1 change not saved" : n + " changes not saved"),
        h("button", { type: "button", onclick: () => { edits = {}; faults = {}; say(""); draw(); } }, "Discard"),
        h("button", { type: "button", class: "ix-go", disabled: bad, onclick: review }, "Review and save"));
    }

    function review() {
      const dlg = h("dialog", { class: "ix-dialog", "aria-label": "Review changes" });
      const keys = Object.keys(edits), again = keys.filter(k => params[k].restart);
      dlg.append(h("h2", {}, "Save these changes?"),
        h("div", { class: "ix-scroll" }, h("table", {}, h("tbody", {}, keys.map(k => h("tr", {}, h("th", {}, params[k].label, h("small", {}, k)),
          h("td", {}, params[k].type === "secret" ? (state.secrets[k] ? "set" : "not set") : name(params[k], saved(k))), h("td", { "aria-hidden": "true" }, "\u2192"), h("td", {}, h("b", {}, name(params[k], edits[k])))))))),
        again.length ? h("p", { class: "ix-lock" }, again.map(k => params[k].label).join(", ") + " will apply after the program restarts.") : "",
        h("div", { class: "ix-end" }, h("button", { type: "button", onclick: () => dlg.close() }, "Keep editing"),
          h("button", { type: "button", class: "ix-go", onclick: async () => {
            dlg.close();
            try { take(await call("PUT", "", { changes: changes() })); edits = {}; faults = {}; draw(); say(`Saved to ${state.file}.`); if (opts.onSaved) opts.onSaved(state); }
            catch (e) {
              faults = {}; e.problems.forEach(q => { faults[q.key] = q.message; });
              if (e.status === 409) { take(await call("GET", "")); draw(); }
              refresh(); say(e.message, true);
            }
          } }, "Save")));
      dlg.addEventListener("close", () => dlg.remove());
      root.append(dlg); dlg.showModal();
    }

    // --- file ---
    async function fileTab(text, note) {
      body.replaceChildren(h("p", { class: "ix-about" }, "Loading\u2026"));
      let from;
      try { from = (await call("GET", "/text")).text; } catch (e) { say(e.message, true); return; }
      if (tab !== "file") return;
      const list = h("ul", { class: "ix-problems" });
      const area = h("textarea", { class: "ix-file", spellcheck: false, value: text === undefined ? from : text, "aria-label": "The INI file", oninput: () => { save.disabled = true; clearTimeout(timer); timer = setTimeout(check, 400); } });
      const save = h("button", { type: "button", class: "ix-go", disabled: true, onclick: async () => {
        try { take(await call("PUT", "/text", { from, text: area.value })); edits = {}; draw(); say(`Saved to ${state.file}.`); if (opts.onSaved) opts.onSaved(state); }
        catch (e) { report(e.problems.length ? e.problems : [{ level: "error", line: 0, message: e.message }]); }
      } }, "Save the file");
      const go = n => { const a = area.value.split("\n").slice(0, n - 1).join("\n").length + (n > 1 ? 1 : 0); area.focus(); area.setSelectionRange(a, a + area.value.split("\n")[n - 1].length); area.scrollTop = (n - 5) * parseFloat(getComputedStyle(area).lineHeight); };
      const report = ps => list.replaceChildren(...ps.map(q => h("li", { class: q.level }, q.line ? h("button", { type: "button", onclick: () => go(q.line) }, "Line " + q.line) : null, " ", q.message)));
      async function check() {
        const t = area.value;
        try {
          const r = await call("PUT", "/text", { from, text: t, dry_run: true });
          if (t !== area.value) return;
          const n = Object.keys(r.changes).length;
          report([...r.problems, { level: "note", message: t === from ? "No changes." : n ? "Changes " + Object.keys(r.changes).join(", ") + "." : "Only notes and layout change." }]);
          save.disabled = t === from;
        } catch (e) { if (t === area.value) report(e.problems.length ? e.problems : [{ level: "error", line: 0, message: e.message }]); }
      }
      body.replaceChildren(h("p", { class: "ix-about" }, note || `${state.file}, exactly as it is on disk. Passwords are shown as ********; leave that to keep them.`), area, list,
        h("div", { class: "ix-end" }, h("button", { type: "button", onclick: () => { const a = h("a", { href: URL.createObjectURL(new Blob([area.value])), download: state.file.split("/").pop() }); a.click(); URL.revokeObjectURL(a.href); } }, "Download"), save));
      check();
    }

    // --- history ---
    async function historyTab() {
      let list;
      try { list = await call("GET", "/history"); } catch (e) { say(e.message, true); return; }
      if (tab !== "history") return;
      body.replaceChildren(h("p", { class: "ix-about" }, list.length ? "Each save keeps the file as it was before. Open one to compare it and put it back." : "Nothing here yet. Each save keeps the file as it was before."),
        h("ul", { class: "ix-history" }, list.map(v => h("li", {}, h("span", {}, new Date(v.time * 1000).toLocaleString()), h("button", { type: "button", onclick: async () => {
          try { const t = (await call("GET", "/history/" + v.id)).text; tab = "file"; marks(); fileTab(t, "The version replaced on " + new Date(v.time * 1000).toLocaleString() + ". Saving puts it back."); } catch (e) { say(e.message, true); }
        } }, "Open")))));
    }

    function marks() {
      tabs.querySelectorAll("button").forEach(b => b.setAttribute("aria-selected", b.dataset.tab === tab));
      root.classList.toggle("ix-wide", tab !== "form");
      bar.hidden = tab !== "form" || !Object.keys(edits).length;
    }
    function draw() {
      if (!state || dead) return;
      marks();
      rows = [];
      if (tab === "file") return fileTab();
      if (tab === "history") return historyTab();
      const secs = state.sections.filter(s => state.params.some(p => sectionOf(p.key) === s.id && matches(p)));
      if (!secs.some(s => s.id === at) && state.sections.length) at = (secs[0] || state.sections[0]).id;
      let last = null;
      nav.replaceChildren(...secs.flatMap(s => {
        const head = s.group && s.group !== last ? h("h4", {}, s.group) : null; last = s.group;
        return [head, h("button", { type: "button", "data-id": s.id, "aria-current": !find && s.id === at ? "true" : null, onclick: () => { at = s.id; find = search.value = ""; draw(); body.scrollTop = 0; } }, s.title)].filter(Boolean);
      }));
      const old = state.problems.length ? h("ul", { class: "ix-problems" }, state.problems.map(q => h("li", { class: q.level }, (q.line ? "Line " + q.line + ": " : "") + q.message))) : null;
      const panels = (find ? secs : secs.filter(s => s.id === at)).map(panel).filter(Boolean);
      body.replaceChildren(...[old, ...panels, panels.length ? null : h("p", { class: "ix-about" }, "No setting matches.")].filter(Boolean));
      refresh();
    }
    function take(s) { state = s; params = Object.fromEntries(s.params.map(p => [p.key, p])); }
    const leave = e => { if (Object.keys(edits).length) e.preventDefault(); };
    addEventListener("beforeunload", leave);
    const load = () => call("GET", "").then(s => { take(s); draw(); }, e => say(e.message, true));
    load();
    return { reload: load, dirty: () => Object.keys(edits).length > 0, destroy: () => { dead = true; clearTimeout(timer); removeEventListener("beforeunload", leave); root.replaceChildren(); } };
  }

  window.InixEditor = { mount, control, graphic, fault, active, split, join, h };
})();
