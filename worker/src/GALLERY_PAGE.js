// GET /gallery: the drawings saved in the pixel editor (Durable Object, see
// saveGalleryItem() in index.js), laid out like the weather icons page.
// Tap a card to put it on the panel (as the free drawing, image 12).
import { levelsOf, light } from "./levels";

export const GALLERY_PAGE = `<!doctype html>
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
<title>Obegränsad Gallery</title>
<style>
  :root { --bg:#0e1116; --card:#171c24; --line:#262e3a; --txt:#e6edf3;
          --muted:#8b97a7; --accent:#ffffff; --off:#1b2230;
          --cell:7px; }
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
  p.sub { color:var(--muted); margin:0 0 14px; font-size:12px; text-align:center; max-width:560px; }
  .grid { display:grid; grid-template-columns:repeat(auto-fill, minmax(200px, 1fr));
          gap:12px; width:100%; max-width:900px; }
  .card { border:1px solid var(--line); background:var(--card); border-radius:12px;
          overflow:hidden; display:flex; flex-direction:column; }
  .card:hover { border-color:var(--accent); }
  .card button, .card a { appearance:none; border:0; background:none; color:var(--txt); font:inherit;
          cursor:pointer; touch-action:manipulation; text-decoration:none; text-align:center; }
  .show { padding:10px; display:flex; flex-direction:column; align-items:center; gap:8px; flex:1; }
  .show:active { transform:scale(.97); }
  .acts { display:flex; border-top:1px solid var(--line); }
  .card .acts > * { flex:1 1 0; padding:9px 4px; font-size:13px; color:var(--muted); }
  .card .acts > *:hover { color:var(--txt); }
  .card .acts > * + * { border-left:1px solid var(--line); }
  .card .acts .sure, .card .acts .sure:hover { color:#ff7b72; }
  .panel { display:grid;
           grid-template-columns:repeat(16, var(--cell));
           grid-template-rows:repeat(16, var(--cell));
           column-gap:calc(var(--cell) * 0.5625);
           row-gap:calc(var(--cell) * 1.375);
           padding:calc(var(--cell) * 0.5);
           background:#000; border-radius:6px; }
  .px { background:var(--off); border-radius:1px; }
  .lbl { font-size:14px; overflow-wrap:anywhere; }
  .empty { color:var(--muted); font-size:14px; margin:40px 0; text-align:center; }
  .empty a { color:var(--txt); }
  #status { position:sticky; bottom:calc(12px + env(safe-area-inset-bottom)); margin-top:16px; padding:8px 14px;
            font-size:13px; background:var(--card); border:1px solid var(--line); border-radius:10px; }
  #status:empty { visibility:hidden; }
</style>
</head>
<body>
  <div class="head"><a href="/">← Control</a><h1>Gallery</h1><a href="/draw">Pixel editor →</a></div>
  <p class="sub">Drawings saved in the pixel editor. Tap one to put it on the panel.</p>

  <div class="grid" id="items"></div>
  <div class="empty" id="empty" hidden></div>
  <div id="status" role="status"></div>

<script>
  // Wrangler may wrap functions in __name() when bundling; the page needs a stand-in.
  const __name = f => f;
  const levelsOf = ${levelsOf};
  const light = ${light};

  // The transition chosen on the control page (stored there in localStorage).
  function transition() {
    try {
      const t = JSON.parse(localStorage.getItem("transition") || "null");
      if (!t || !(t.k >= 1 && t.k <= 4)) return 0;
      return t.k * 4 + (t.k === 2 || t.k === 3 ? t.d : 0);
    } catch (e) {
      return 0;
    }
  }

  const status = document.getElementById("status");
  async function send({ rows, grey }, label) {
    status.textContent = "Sending " + label + "…";
    try {
      const r = await fetch("/custom", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ rows, grey, transition: transition() }),
      });
      status.textContent = r.ok ? label + " is on the panel ✓" : "Error " + r.status;
    } catch (e) {
      status.textContent = "Failed: " + e.message;
    }
  }

  const items = document.getElementById("items");
  const empty = document.getElementById("empty");

  function showEmpty() {
    if (items.children.length) return;
    empty.innerHTML = 'Nothing saved yet. <a href="/draw">Draw something</a> and press Save.';
    empty.hidden = false;
  }

  function card(item) {
    const el = document.createElement("div");
    el.className = "card";

    const show = document.createElement("button");
    show.className = "show";
    const p = document.createElement("div");
    p.className = "panel";
    for (const v of levelsOf(item)) {
      const d = document.createElement("div");
      d.className = "px";
      light(d, v);
      p.appendChild(d);
    }
    const l = document.createElement("div");
    l.className = "lbl"; l.textContent = item.icon + " " + item.name;
    show.append(p, l);
    show.onclick = () => send(item, item.name);

    const acts = document.createElement("div");
    acts.className = "acts";
    const edit = document.createElement("a");
    edit.textContent = "Edit";
    edit.href = "/draw?id=" + encodeURIComponent(item.id);
    const del = document.createElement("button");
    del.textContent = "Delete";
    // Second tap within 3 s deletes.
    let timer = 0;
    del.onclick = async () => {
      if (!timer) {
        del.textContent = "Really delete?"; del.classList.add("sure");
        timer = setTimeout(() => { timer = 0; del.textContent = "Delete"; del.classList.remove("sure"); }, 3000);
        return;
      }
      del.disabled = true;
      try {
        const r = await fetch("/gallery/items/" + encodeURIComponent(item.id), { method: "DELETE" });
        // 404: already gone
        if (!r.ok && r.status !== 404) throw new Error((await r.json().catch(() => ({}))).error || r.status);
        el.remove();
        status.textContent = item.name + " deleted";
        showEmpty();
      } catch (e) {
        status.textContent = "Failed: " + e.message;
        del.disabled = false;
      }
    };
    acts.append(edit, del);
    el.append(show, acts);
    items.appendChild(el);
  }

  async function load() {
    try {
      const r = await fetch("/gallery/items");
      if (!r.ok) throw new Error((await r.json().catch(() => ({}))).error || r.status);
      const list = await r.json();
      items.replaceChildren();
      empty.hidden = true;
      list.forEach(card);
      showEmpty();
    } catch (e) {
      status.textContent = "Gallery not loaded: " + e.message;
    }
  }
  load();
  // Coming back from the editor with the back button: show what was saved there.
  window.addEventListener("pageshow", e => { if (e.persisted) load(); });

  if ("serviceWorker" in navigator) {
    navigator.serviceWorker.register("/sw.js").catch(() => {});
  }
</script>
</body>
</html>`;
