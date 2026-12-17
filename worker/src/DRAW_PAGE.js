import { parseCArrays } from "./carray";
import { levelsOf, light } from "./levels";

export const DRAW_PAGE = `<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">
<meta name="theme-color" content="#0e1116">
<meta name="apple-mobile-web-app-capable" content="yes">
<meta name="apple-mobile-web-app-status-bar-style" content="black-translucent">
<meta name="apple-mobile-web-app-title" content="Obegränsad">
<link rel="manifest" href="/manifest.webmanifest">
<link rel="icon" type="image/svg+xml" href="/icon.svg">
<link rel="icon" type="image/png" sizes="192x192" href="/icon-192.png">
<link rel="apple-touch-icon" sizes="180x180" href="/icon-180.png">
<title>Obegränsad Pixel Editor</title>
<style>
  :root { --bg:#0e1116; --card:#171c24; --line:#262e3a; --txt:#e6edf3;
          --muted:#8b97a7; --accent:#ffffff; --off:#1b2230;
          /* Panel geometry in cell units, scaled from the real panel
             (pixel 0.5", h-gap 0.28125", v-gap 0.6875"):
             column-gap = 0.5625 cell, row-gap = 1.375 cell, padding = 0.5 cell.
             Total: width 16 + 15*0.5625 + 1 = 25.44 cells, with the palette
                    on the left (2.5 + 0.75 gap) 28.69 cells,
                    height 16 + 15*1.375 + 1 = 37.63 cells.
             The cell size is the largest that fits both the viewport width and
             the height left over for header + buttons, capped at 24px. */
          --chrome:200px;
          --cell:min(24px, calc((100vw - 36px) / 28.69), calc((100vh - var(--chrome)) / 37.63)); }
  @media (min-width:600px) { :root { --chrome:150px; } }
  @supports (height:100dvh) {
    :root { --cell:min(24px, calc((100vw - 36px) / 28.69), calc((100dvh - var(--chrome)) / 37.63)); }
  }
  * { box-sizing:border-box; }
  html, body { background:var(--bg); }
  body { margin:0; font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif;
         color:var(--txt); min-height:100vh;
         display:flex; flex-direction:column; align-items:center;
         padding:calc(12px + env(safe-area-inset-top)) 16px calc(24px + env(safe-area-inset-bottom)); }
  .head { display:flex; align-items:center; gap:10px; margin:0 0 2px; }
  .head a { color:var(--muted); text-decoration:none; font-size:13px; }
  .head a:hover { color:var(--txt); }
  h1 { font-size:17px; font-weight:600; margin:0; }
  p.sub { color:var(--muted); margin:0 0 10px; font-size:12px; text-align:center; }

  .panel { display:grid;
           grid-template-columns:repeat(16, var(--cell));
           grid-template-rows:repeat(16, var(--cell));
           column-gap:calc(var(--cell) * 0.5625);
           row-gap:calc(var(--cell) * 1.375);
           padding:calc(var(--cell) * 0.5);
           background:#000;
           border-radius:10px; border:1px solid var(--line); }
  #panel { touch-action:none; user-select:none; -webkit-user-select:none;
           -webkit-touch-callout:none; cursor:crosshair; }
  /* Lit pixels get their grey from light(). */
  .px { background:var(--off); border-radius:2px; pointer-events:none; }

  /* One grey per panel row, drawn like the pixels it paints. */
  .stage { display:flex; gap:calc(var(--cell) * 0.75); }
  #palette { display:flex; flex-direction:column; width:calc(var(--cell) * 2.5 + 2px);
             background:#000; border:1px solid var(--line); border-radius:10px; }
  #palette button { flex:1 1 0; min-height:0; padding:0; border:0; background:none;
                    display:flex; align-items:center; justify-content:center; }
  #palette .px { width:var(--cell); height:var(--cell); }
  #palette button:hover .px { outline:1px solid var(--muted); outline-offset:2px; }
  #palette button[aria-checked=true] .px { outline:2px solid var(--accent); outline-offset:2px; }

  .bars { display:flex; flex-direction:column; gap:8px; margin:10px 0 14px;
          width:100%; max-width:560px; }
  .bar { display:flex; gap:8px; justify-content:center; flex:3 1 0; }
  .bar + .bar { flex-grow:2.4; }
  @media (min-width:600px) { .bars { flex-direction:row; } }
  button { appearance:none; border:1px solid var(--line); background:var(--card);
           color:var(--txt); font-size:14px; padding:10px 12px; border-radius:10px;
           cursor:pointer; touch-action:manipulation; flex:1 1 0; min-width:0;
           white-space:nowrap; }
  button:hover { border-color:var(--accent); }
  button.primary { background:var(--accent); color:#000; border-color:var(--accent);
                   font-weight:600; flex-grow:1.6; }
  button:disabled { opacity:.7; }

  .code { display:grid; gap:4px 16px; width:100%; max-width:560px; align-items:start; }
  .code > * { min-width:0; }
  @media (min-width:600px) { .code { grid-template-columns:1fr 1fr; } }
  summary { color:var(--muted); font-size:13px; cursor:pointer; padding:6px 0; }
  #out { background:#0a0d12; border:1px solid var(--line);
         border-radius:10px; padding:14px; font-family:ui-monospace,SFMono-Regular,Menlo,monospace;
         font-size:12px; color:#b9c4d4; white-space:pre; overflow-x:auto; margin-top:6px; }
  .hint { color:var(--muted); font-size:12px; margin-top:6px; }
  .hint.bad { color:#ff7b72; }
  .bar.small { margin:8px 0; }
  .bar.small button { font-size:13px; padding:8px 10px; }
  #paste { width:100%; min-height:150px; resize:vertical; display:block; margin-top:6px;
           background:#0a0d12; color:#b9c4d4; border:1px solid var(--line); border-radius:10px; padding:14px;
           font-family:ui-monospace,SFMono-Regular,Menlo,monospace; font-size:12px; white-space:pre; }
  .mini { --cell:3px; border-radius:6px; flex:none; width:max-content; }
  .mini .px { border-radius:1px; }
  #found { display:flex; flex-wrap:wrap; gap:8px; margin-top:8px; }
  #found:empty { display:none; }

  dialog { border:1px solid var(--line); background:var(--card); color:var(--txt); border-radius:14px;
           padding:16px; width:min(420px, calc(100vw - 24px)); max-height:calc(100dvh - 24px); }
  dialog::backdrop { background:rgba(0,0,0,.65); }
  dialog h2 { font-size:15px; font-weight:600; margin:0 0 12px; }
  dialog input { width:100%; background:#0a0d12; color:var(--txt); border:1px solid var(--line);
                 border-radius:10px; padding:10px 12px; font:inherit; font-size:16px; }
  dialog label { display:block; color:var(--muted); font-size:12px; margin-bottom:4px; }
  .what { display:flex; gap:14px; align-items:center; margin-bottom:12px; }
  .what > div:last-child { flex:1; min-width:0; }
  #icon { font-size:34px; line-height:1.2; margin-top:8px; }
  #emoji { height:min(230px, 34dvh); overflow-y:auto; margin:8px 0 12px; overscroll-behavior:contain; }
  #emoji h3 { font-size:11px; font-weight:600; color:var(--muted); margin:8px 0 4px; text-transform:capitalize; }
  #emoji p { font-size:13px; color:var(--muted); }
  .emo { display:grid; grid-template-columns:repeat(auto-fill, minmax(40px, 1fr)); }
  .emo button { border:1px solid transparent; background:none; font-size:24px; line-height:1; padding:7px 0;
                border-radius:8px; content-visibility:auto; contain-intrinsic-size:40px 40px; }
  .emo button.on { border-color:var(--accent); background:var(--off); }
  #saveError { color:#ff7b72; font-size:13px; margin:0 0 10px; }
  #saveError:empty { display:none; }

  #toast { position:fixed; left:50%; transform:translateX(-50%); z-index:1;
           bottom:calc(16px + env(safe-area-inset-bottom)); display:flex; gap:12px; align-items:center;
           width:max-content; max-width:calc(100vw - 24px); background:var(--card); border:1px solid var(--line);
           border-radius:10px; padding:8px 14px; font-size:13px; box-shadow:0 4px 20px rgba(0,0,0,.6); }
  #toast[hidden] { display:none; }
  #toast button { flex:none; padding:5px 10px; font-size:13px; }
</style>
</head>
<body>
  <div class="head"><a href="/">← Control</a><h1>Pixel Editor · 16×16</h1></div>
  <p class="sub" id="sub">Pick a grey, tap or drag to paint · start on the same grey to erase</p>

  <div class="stage">
    <div id="palette" role="radiogroup" aria-label="Grey level"></div>
    <div id="panel" class="panel"></div>
  </div>

  <div class="bars">
    <div class="bar">
      <button id="clear">Clear</button>
      <button id="invert">Invert</button>
      <button id="gallery">Gallery</button>
    </div>
    <div class="bar">
      <button id="save">Save</button>
      <button id="send" class="primary">Send to clock</button>
    </div>
  </div>

  <div class="code">
    <details>
      <summary>Copy C array</summary>
      <div id="out"></div>
      <div class="bar small"><button id="copy">Copy C array</button></div>
      <div class="hint" id="outHint"></div>
    </details>
    <details>
      <summary>Paste C array</summary>
      <textarea id="paste" spellcheck="false" autocapitalize="off" autocomplete="off" aria-label="C arrays"
        placeholder="Image16x16 IMG_HEART = {&#10;  0x0000,&#10;  …&#10;};"></textarea>
      <div id="found"></div>
      <div class="hint" id="pasteHint"></div>
      <div class="bar small">
        <button id="pasteLoad" disabled>Load into editor</button>
        <button id="pasteSave" disabled>Save to gallery</button>
      </div>
    </details>
  </div>

  <dialog id="dlg">
    <form id="saveForm">
      <h2 id="dlgTitle">Save to gallery</h2>
      <div class="what">
        <div id="dlgPreview"></div>
        <div>
          <label for="name">Name</label>
          <input id="name" maxlength="40" required autocomplete="off" enterkeyhint="done">
          <div id="icon" aria-label="Chosen icon"></div>
        </div>
      </div>
      <label for="search">Icon</label>
      <input id="search" type="search" placeholder="Search: heart, coffee, Katze…" autocomplete="off">
      <div id="emoji"></div>
      <p id="saveError" role="alert"></p>
      <div class="bar">
        <button type="button" id="dlgCancel">Cancel</button>
        <button type="submit" id="saveNew" value="new">Save as new</button>
        <button type="submit" id="saveOk" class="primary">Save</button>
      </div>
    </form>
  </dialog>
  <div id="toast" role="status" hidden><span></span><button></button></div>

<script>
  // Wrangler may wrap functions in __name() when bundling; the page needs a stand-in.
  const __name = f => f;
  const parseCArrays = ${parseCArrays};
  const levelsOf = ${levelsOf};
  const light = ${light};

  const N = 16;
  const panel = document.getElementById("panel");
  const out = document.getElementById("out");
  // Perceived brightness per pixel, 0 (off) to 255, as the firmware's Canvas::set() takes it.
  const grid = Array.from({length:N}, () => new Array(N).fill(0));
  const cells = [];

  // Build cells row-major (row 0 at top).
  for (let r = 0; r < N; r++) {
    for (let c = 0; c < N; c++) {
      const d = document.createElement("div");
      d.className = "px";
      panel.appendChild(d);
      cells.push(d);
    }
  }

  // ---- Palette: 16 of the 256 levels, evenly spaced to the eye, white on top ----
  // The darkest, 34, still lights up with the panel dimmed all the way (10 bits, the 4 lowest
  // planes dropped). Off is not offered: painting over the same grey erases.
  const PALETTE = Array.from({length:16}, (_, i) => Math.round(255 - (255 - 34) * i / 15));
  const palette = document.getElementById("palette");
  let level = 255; // the chosen grey
  function choose(v) {
    level = v;
    [...palette.children].forEach((b, i) => {
      b.setAttribute("aria-checked", PALETTE[i] === v);
      b.tabIndex = PALETTE[i] === v ? 0 : -1;
    });
  }
  for (const v of PALETTE) {
    const b = document.createElement("button");
    const d = document.createElement("div");
    const label = v === 255 ? "White" : "Grey " + Math.round(v / 2.55) + " %";
    b.type = "button"; b.title = label;
    b.setAttribute("role", "radio"); b.setAttribute("aria-label", label);
    d.className = "px";
    light(d, v);
    b.appendChild(d);
    b.onclick = () => choose(v);
    palette.appendChild(b);
  }
  palette.onkeydown = e => {
    const step = { ArrowDown: 1, ArrowRight: 1, ArrowUp: -1, ArrowLeft: -1 }[e.key];
    if (!step) return;
    e.preventDefault();
    const i = (PALETTE.indexOf(level) + step + PALETTE.length) % PALETTE.length;
    choose(PALETTE[i]);
    palette.children[i].focus();
  };
  choose(level);

  const HINT = document.getElementById("sub").textContent;
  let current = null; // gallery entry being edited: {id, name, icon}, null = new drawing
  let dirty = false;  // changed since it was loaded or saved

  let painting = false;
  let paintValue = 0; // set on pointerdown: the chosen grey, or 0 (=> erase) if the target had it already
  let last = null;    // last painted cell, for filling in fast strokes

  function setCell(r, c, v) {
    if (r < 0 || r >= N || c < 0 || c >= N) return;
    grid[r][c] = v;
    light(cells[r * N + c], v);
  }

  // Map a pointer position to the NEAREST cell, so touches landing in the
  // (large) gaps between rows still count. Uses the centers of the first and
  // last cell, so it follows whatever size the CSS gave the panel.
  function cellFromEvent(e) {
    const a = cells[0].getBoundingClientRect();
    const b = cells[N * N - 1].getBoundingClientRect();
    const x0 = a.left + a.width / 2, y0 = a.top + a.height / 2;
    const x1 = b.left + b.width / 2, y1 = b.top + b.height / 2;
    const clamp = v => Math.max(0, Math.min(N - 1, v));
    return {
      r: clamp(Math.round((e.clientY - y0) / (y1 - y0) * (N - 1))),
      c: clamp(Math.round((e.clientX - x0) / (x1 - x0) * (N - 1))),
    };
  }

  // Paint every cell on the straight line from the last cell to p, so quick
  // finger strokes do not leave holes.
  function strokeTo(p) {
    const from = last || p;
    const steps = Math.max(Math.abs(p.r - from.r), Math.abs(p.c - from.c));
    for (let i = 0; i <= steps; i++) {
      const t = steps ? i / steps : 0;
      setCell(Math.round(from.r + (p.r - from.r) * t),
              Math.round(from.c + (p.c - from.c) * t), paintValue);
    }
    last = p;
    changed();
  }

  panel.addEventListener("pointerdown", e => {
    const p = cellFromEvent(e);
    painting = true;
    last = null;
    paintValue = grid[p.r][p.c] === level ? 0 : level; // direction decided by first cell
    strokeTo(p);
    panel.setPointerCapture(e.pointerId);
    e.preventDefault();
  });
  panel.addEventListener("pointermove", e => {
    if (!painting) return;
    const p = cellFromEvent(e);
    if (last && p.r === last.r && p.c === last.c) return;
    strokeTo(p);
  });
  const stop = () => { painting = false; last = null; };
  window.addEventListener("pointerup", stop);
  window.addEventListener("pointercancel", stop);

  // Starts a new drawing: a following Save must not overwrite the loaded one.
  document.getElementById("clear").onclick = () => {
    const undo = snapshot();
    const drawn = !isEmpty();
    setDrawing({ rows: new Array(N).fill(0) }, null, true);
    if (drawn) toast("Cleared", "Undo", undo);
  };
  document.getElementById("invert").onclick = () => {
    for (let r=0;r<N;r++) for (let c=0;c<N;c++) setCell(r,c, 255 - grid[r][c]);
    changed();
  };
  document.getElementById("copy").onclick = () => {
    navigator.clipboard.writeText(out.textContent).then(() => {
      const b = document.getElementById("copy");
      const t = b.textContent; b.textContent = "Copied ✓";
      setTimeout(() => b.textContent = t, 1200);
    });
  };

  // The transition chosen on the control page (stored there in localStorage).
  function drawTransition() {
    try {
      const t = JSON.parse(localStorage.getItem("transition") || "null");
      if (!t || !(t.k >= 1 && t.k <= 4)) return 0;
      return t.k * 4 + (t.k === 2 || t.k === 3 ? t.d : 0);
    } catch (e) {
      return 0;
    }
  }

  document.getElementById("send").onclick = async () => {
    const drawing = getDrawing();
    const b = document.getElementById("send");
    const t = b.textContent;
    b.textContent = "Sending…"; b.disabled = true;
    try {
      const r = await fetch("/custom", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        // Same transition as chosen on the control page (kind * 4 + direction).
        body: JSON.stringify({ ...drawing, transition: drawTransition() }),
      });
      // Stored greys are confirmed. For some minutes after a deploy the storage can still run
      // the old code, without greys.
      if (r.ok && drawing.grey && !(await r.json().catch(() => ({}))).grey) {
        toast("Sent in black and white only, try again in a few minutes");
      }
      b.textContent = r.ok ? "Sent ✓" : "Error " + r.status;
    } catch (e) {
      b.textContent = "Failed";
    }
    setTimeout(() => { b.textContent = t; b.disabled = false; }, 2000);
  };

  // A drawing is { rows, grey? }, see levels.js. Bit 15 = leftmost column (c=0).
  const isEmpty = () => !grid.some(row => row.some(Boolean));
  function getDrawing() {
    const rows = grid.map(row => row.reduce((word, v, c) => v >= 128 ? word | (1 << (15 - c)) : word, 0));
    if (grid.every(row => row.every(v => v === 0 || v === 255))) return { rows };
    return { rows, grey: grid.flat().map(v => v.toString(16).padStart(2, "0")).join("") };
  }

  function render() {
    const id = plain(current ? current.name : "CUSTOM").toUpperCase()
      .replace(/[^A-Z0-9]+/g, "_").replace(/^_+|_+$/g, "") || "CUSTOM";
    const { rows, grey } = getDrawing();
    const hex = (v, digits) => "0x" + v.toString(16).toUpperCase().padStart(digits, "0");
    out.textContent = grey
      ? "const uint8_t IMG_" + id + "[256] = {\\n" +
        grid.map(row => "  " + row.map(v => hex(v, 2)).join(", ")).join(",\\n") + "\\n};"
      : "Image16x16 IMG_" + id + " = {\\n" + rows.map(w => "  " + hex(w, 4)).join(",\\n") + "\\n};";
    document.getElementById("outHint").textContent = grey
      ? "One byte per pixel, row by row: 0x00 = off, 0xFF = white."
      : "One 16-bit word per row, bit 15 = leftmost pixel.";
    document.getElementById("sub").textContent =
      current ? current.icon + " " + current.name + (dirty ? " · not saved" : "") : HINT;
  }

  // ---- Current drawing and its draft ----
  // Unsaved work is kept in localStorage, so a look at the gallery or a reload
  // does not lose it. Opening a saved drawing leaves the draft alone until the
  // first change.
  function changed() {
    dirty = true;
    render();
    try {
      if (current || !isEmpty()) localStorage.setItem("draft", JSON.stringify({ ...getDrawing(), current }));
      else localStorage.removeItem("draft");
    } catch (e) {}
  }
  function readDraft() {
    try {
      const d = JSON.parse(localStorage.getItem("draft") || "null");
      return d && Array.isArray(d.rows) && d.rows.length === N ? d : null;
    } catch (e) {
      return null;
    }
  }
  function setCurrent(entry) {
    current = entry && { id: entry.id, name: entry.name, icon: entry.icon };
    history.replaceState(null, "", current ? "/draw?id=" + encodeURIComponent(current.id) : "/draw");
  }
  function setDrawing(drawing, entry, isDirty) {
    levelsOf(drawing).forEach((v, i) => setCell(i >> 4, i % N, v));
    setCurrent(entry);
    dirty = false;
    if (isDirty) changed(); else render();
  }
  const snapshot = () => ({ ...getDrawing(), current, dirty });

  // Short message at the bottom. action: a snapshot to go back to, or a function.
  let toastTimer = 0;
  function toast(text, label, action) {
    const el = document.getElementById("toast");
    const b = el.querySelector("button");
    el.querySelector("span").textContent = text;
    b.hidden = !label;
    b.textContent = label || "";
    b.onclick = () => {
      el.hidden = true;
      if (typeof action === "function") action();
      else setDrawing(action, action.current, action.dirty);
    };
    el.hidden = false;
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => { el.hidden = true; }, label ? 8000 : 3000);
  }
  const openGallery = () => { location.href = "/gallery"; };
  document.getElementById("gallery").onclick = openGallery;

  function miniPanel(drawing) {
    const p = document.createElement("div");
    p.className = "panel mini";
    for (const v of levelsOf(drawing)) {
      const d = document.createElement("div");
      d.className = "px";
      light(d, v);
      p.appendChild(d);
    }
    return p;
  }

  // ---- Icon chooser ----
  const emojiBox = document.getElementById("emoji");
  const search = document.getElementById("search");
  const plain = s => s.toLowerCase().normalize("NFD").replace(/[\\u0300-\\u036f]/g, "");
  let emoji = null; // [[group, [[emoji, label, search text], ...]], ...], see scripts/emoji.mjs
  let icon = "";

  function setIcon(value) {
    icon = value;
    document.getElementById("icon").textContent = value;
    emojiBox.querySelectorAll("button").forEach(b => b.classList.toggle("on", b.textContent === value));
  }
  function emojiGrid(list) {
    const g = document.createElement("div");
    g.className = "emo";
    for (const [e, label] of list) {
      const b = document.createElement("button");
      b.type = "button";
      b.textContent = e; b.title = label; b.setAttribute("aria-label", label);
      b.classList.toggle("on", e === icon);
      b.onclick = () => setIcon(e);
      g.appendChild(b);
    }
    return g;
  }
  // Every word typed must start a word of the emoji's name or keywords;
  // emoji with the word in their own name come first.
  function findEmoji(query) {
    const words = plain(query).split(" ").filter(Boolean);
    const hits = [];
    for (const [, list] of emoji) for (const e of list) {
      const text = " " + e[2], label = " " + plain(e[1]);
      if (!words.every(w => text.includes(" " + w))) continue;
      const score = words.every(w => (label + " ").includes(" " + w + " ")) ? 0
        : words.every(w => (text + " ").includes(" " + w + " ")) ? 1 : 2;
      hits.push([score, e]);
    }
    return hits.sort((a, b) => a[0] - b[0]).map(h => h[1]);
  }
  function note(text) {
    const p = document.createElement("p");
    p.textContent = text;
    emojiBox.replaceChildren(p);
  }
  function showEmoji() {
    if (!emoji) return;
    emojiBox.scrollTop = 0;
    if (search.value.trim()) {
      const hits = findEmoji(search.value);
      if (hits.length) emojiBox.replaceChildren(emojiGrid(hits)); else note("No icon found");
      return;
    }
    emojiBox.replaceChildren(...emoji.flatMap(([group, list]) => {
      const h = document.createElement("h3");
      h.textContent = group;
      return [h, emojiGrid(list)];
    }));
  }
  async function loadEmoji() {
    if (emoji) return showEmoji();
    note("Loading icons…");
    try {
      const r = await fetch("/emoji.json");
      if (!r.ok) throw new Error(r.status);
      emoji = await r.json();
      showEmoji();
    } catch (e) {
      note("Icons not loaded: " + e.message);
    }
  }
  search.oninput = showEmoji;
  search.onkeydown = e => {
    if (e.key !== "Enter") return;
    e.preventDefault(); // Enter takes the first hit instead of saving
    const first = search.value.trim() && emojiBox.querySelector("button");
    if (first) setIcon(first.textContent);
  };

  // ---- Save dialog ----
  const dlg = document.getElementById("dlg");
  const nameInput = document.getElementById("name");
  const saveError = document.getElementById("saveError");

  // Asks for name and icon and stores the drawing. Resolves to the stored entry,
  // or to null if cancelled. With an id, "Save" overwrites that entry.
  function saveDialog({ rows, grey, id, name, icon: startIcon, title }) {
    return new Promise(resolve => {
      let saved = null, busy = false;
      document.getElementById("dlgTitle").textContent = title || "Save to gallery";
      document.getElementById("dlgPreview").replaceChildren(miniPanel({ rows, grey }));
      document.getElementById("saveNew").hidden = !id;
      nameInput.value = name || "";
      search.value = "";
      saveError.textContent = "";
      setIcon(startIcon || "🎨");
      dlg.onclose = () => resolve(saved);
      dlg.oncancel = e => { if (busy) e.preventDefault(); };
      document.getElementById("dlgCancel").onclick = () => { if (!busy) dlg.close(); };
      document.getElementById("saveForm").onsubmit = async e => {
        e.preventDefault();
        if (busy) return;
        const asNew = e.submitter && e.submitter.value === "new";
        const body = { rows, grey, name: nameInput.value.trim(), icon };
        if (id && !asNew) body.id = id;
        if (!body.name) { saveError.textContent = "Please enter a name."; return; }
        busy = true;
        saveError.textContent = "";
        try {
          const r = await fetch("/gallery/items", {
            method: "POST",
            headers: { "Content-Type": "application/json" },
            body: JSON.stringify(body),
          });
          if (r.ok) {
            saved = await r.json();
            dlg.close();
          } else if (r.status === 404 && body.id) {
            id = undefined;
            document.getElementById("saveNew").hidden = true;
            saveError.textContent = "It was deleted from the gallery. Save again to add it as new.";
          } else {
            const info = await r.json().catch(() => ({}));
            saveError.textContent = "Not saved: " + (info.error || r.status);
          }
        } catch (err) {
          saveError.textContent = "Not saved: " + err.message;
        }
        busy = false;
      };
      dlg.showModal();
      nameInput.focus();
      loadEmoji();
    });
  }

  document.getElementById("save").onclick = async () => {
    if (isEmpty()) return toast("Nothing drawn yet");
    const drawing = getDrawing();
    const saved = await saveDialog({ ...drawing, ...current });
    if (!saved) return;
    if (drawing.grey && saved.grey !== drawing.grey) {
      setCurrent(saved);
      changed(); // the greys live on in the draft
      return toast("Saved in black and white only, try again in a few minutes");
    }
    try { localStorage.removeItem("draft"); } catch (e) {}
    setCurrent(saved);
    dirty = false;
    render();
    toast("Saved " + saved.icon + " " + saved.name, "Gallery", openGallery);
  };

  // ---- Paste C arrays ----
  const paste = document.getElementById("paste");
  let pasted = []; // readable arrays in the text field

  // IMG_COFFEE_CUP -> "Coffee cup"; the editor's own default name says nothing.
  function niceName(id) {
    const s = id.replace(/^(img|image|icon|bitmap)_/i, "").replace(/_+/g, " ").trim();
    if (!s || s.toLowerCase() === "custom") return "";
    return (s[0].toUpperCase() + (s === s.toUpperCase() ? s.slice(1).toLowerCase() : s.slice(1))).slice(0, 40);
  }
  paste.oninput = () => {
    const all = parseCArrays(paste.value);
    const bad = all.filter(a => a.error);
    pasted = all.filter(a => a.rows);
    const hint = document.getElementById("pasteHint");
    const msgs = bad.map(a => (a.name || "Array") + ": " + a.error);
    if (pasted.length > 1) msgs.unshift(pasted.length + " drawings found, they are saved one after the other.");
    if (!all.length && paste.value.trim()) msgs.push("No C array found.");
    hint.textContent = msgs.join(" ");
    hint.classList.toggle("bad", !pasted.length);
    document.getElementById("found").replaceChildren(...pasted.map(miniPanel));
    document.getElementById("pasteLoad").disabled = pasted.length !== 1;
    document.getElementById("pasteSave").disabled = !pasted.length;
  };
  document.getElementById("pasteLoad").onclick = () => {
    const undo = snapshot();
    setDrawing(pasted[0], null, true);
    scrollTo({ top: 0, behavior: "smooth" });
    toast("Loaded into the editor", "Undo", undo);
  };
  document.getElementById("pasteSave").onclick = async () => {
    const list = pasted;
    let count = 0, saved = null;
    for (const a of list) {
      const title = list.length > 1 ? "Save " + (count + 1) + " of " + list.length : "";
      saved = await saveDialog({ rows: a.rows, grey: a.grey, name: niceName(a.name), title });
      if (!saved) break;
      count++;
    }
    if (!count) return;
    if (count === list.length) { paste.value = ""; paste.oninput(); }
    toast(count === 1 && saved ? "Saved " + saved.icon + " " + saved.name : "Saved " + count + " of " + list.length,
      "Gallery", openGallery);
  };

  // ---- Start: /draw?id=<gallery id> opens a saved drawing, /draw the draft ----
  (async () => {
    render();
    const id = new URLSearchParams(location.search).get("id");
    const draft = readDraft();
    if (draft && (!id || (draft.current && draft.current.id === id))) {
      setDrawing(draft, draft.current, true);
      return;
    }
    if (!id) return;
    try {
      const r = await fetch("/gallery/items/" + encodeURIComponent(id));
      const item = await r.json().catch(() => ({}));
      if (!r.ok) throw new Error(r.status === 404 ? "it is no longer in the gallery" : item.error || r.status);
      if (dirty) return; // already painting
      setDrawing(item, item, false);
      if (draft) toast("Your unsaved drawing is still there", "Restore", { ...draft, dirty: true });
    } catch (e) {
      setCurrent(null);
      toast("Not opened: " + e.message);
    }
  })();

  if ("serviceWorker" in navigator) {
    navigator.serviceWorker.register("/sw.js").catch(() => {});
  }
</script>
</body>
</html>`;
