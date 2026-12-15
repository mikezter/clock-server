// GET /weather: every weather pictogram of panel-climate as full 16x16 frames
// with the panel's real pixel spacing. Icons and font come from the same file
// the Go service embeds, so the page draws exactly what the panel shows.
// Tap a card to put that frame on the panel (as the free drawing, image 12).
import ASSETS from "../../climate/weather-icons.json";

export const WEATHER_PAGE = `<!doctype html>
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
<title>Obegränsad Weather Icons</title>
<style>
  :root { --bg:#0e1116; --card:#171c24; --line:#262e3a; --txt:#e6edf3;
          --muted:#8b97a7; --accent:#ffffff; --on:#ffffff; --off:#1b2230;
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
  h2 { font-size:14px; font-weight:600; color:var(--muted); margin:22px 0 10px; }
  p.sub { color:var(--muted); margin:0 0 6px; font-size:12px; text-align:center; max-width:560px; }
  .grid { display:grid; grid-template-columns:repeat(auto-fill, minmax(200px, 1fr));
          gap:12px; width:100%; max-width:900px; }
  .card { appearance:none; border:1px solid var(--line); background:var(--card); color:var(--txt);
          border-radius:12px; padding:10px; cursor:pointer; display:flex; flex-direction:column;
          align-items:center; gap:8px; font:inherit; touch-action:manipulation; }
  .card:hover { border-color:var(--accent); }
  .card:active { transform:scale(.97); }
  .panel { display:grid;
           grid-template-columns:repeat(16, var(--cell));
           grid-template-rows:repeat(16, var(--cell));
           column-gap:calc(var(--cell) * 0.5625);
           row-gap:calc(var(--cell) * 1.375);
           padding:calc(var(--cell) * 0.5);
           background:#000; border-radius:6px; }
  .px { background:var(--off); border-radius:1px; }
  .px.on { background:var(--on); box-shadow:0 0 calc(var(--cell) * 0.33) rgba(255,255,255,0.85); }
  .lbl { font-size:13px; }
  .meta { font-size:11px; color:var(--muted); text-align:center; min-height:14px; }
  #status { margin-top:16px; font-size:13px; color:var(--muted); min-height:18px; }
</style>
</head>
<body>
  <div class="head"><a href="/">← Control</a><h1>Weather icons</h1></div>
  <p class="sub">What panel-climate shows between the climate frames: pictogram, temperature now,
    dot next to it = warmer (top) or colder (bottom) in 3 h, dot bottom right = data over 1 h old.
    Tap a card to put it on the panel.</p>

  <h2>Pictograms · WMO weather codes</h2>
  <div class="grid" id="icons"></div>
  <h2>Variants</h2>
  <div class="grid" id="variants"></div>
  <div id="status"></div>

<script>
  const ASSETS = ${JSON.stringify(ASSETS)};
  const ICONS = ASSETS.icons, FONT = ASSETS.font;

  // Same logic as weatherFrame() in climate/weather.go.
  const width = s => [...s].reduce((w, c) => w + FONT[c][0].length + 1, -1);
  function textAt(rows, s, x, y) {
    for (const c of s) {
      const g = FONT[c];
      g.forEach((line, dy) => [...line].forEach((px, dx) => {
        if (px === "#" && x + dx >= 0 && x + dx < 16) rows[y + dy] |= 1 << (15 - (x + dx));
      }));
      x += g[0].length + 1;
    }
  }
  function frame(icon, temp, trend, stale) {
    const rows = new Array(16).fill(0);
    ICONS[icon].forEach((line, y) => [...line].forEach((px, x) => {
      if (px === "#") rows[y] |= 1 << (15 - x);
    }));
    const t = Math.round(temp) || 0;
    const s = t + "°", tw = width(s);
    if (!trend || tw + 2 > 16) {
      textAt(rows, s, Math.floor((16 - tw) / 2), 10);
    } else {
      const x = Math.floor((16 - tw - 2) / 2);
      textAt(rows, s, x, 10);
      rows[trend > 0 ? 10 : 14] |= 1 << (15 - (x + tw + 1));
    }
    if (stale) rows[15] |= 1;
    return rows;
  }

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
  async function send(rows, label) {
    status.textContent = "Sending " + label + "…";
    try {
      const r = await fetch("/custom", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ rows, transition: transition() }),
      });
      status.textContent = r.ok ? label + " is on the panel ✓" : "Error " + r.status;
    } catch (e) {
      status.textContent = "Failed: " + e.message;
    }
  }

  function card(parent, label, meta, rows) {
    const b = document.createElement("button");
    b.className = "card";
    const p = document.createElement("div");
    p.className = "panel";
    for (let r = 0; r < 16; r++) for (let c = 0; c < 16; c++) {
      const d = document.createElement("div");
      d.className = "px" + (rows[r] & (1 << (15 - c)) ? " on" : "");
      p.appendChild(d);
    }
    const l = document.createElement("div");
    l.className = "lbl"; l.textContent = label;
    const m = document.createElement("div");
    m.className = "meta"; m.textContent = meta;
    b.append(p, l, m);
    b.onclick = () => send(rows, label);
    parent.appendChild(b);
  }

  // name, label, WMO codes (wmoIcon() in climate/weather.go), sample temperature
  const LIST = [
    ["sun", "Clear, day", "0–1 by day", 21],
    ["moon", "Clear, night", "0–1 at night", 3],
    ["partly_day", "Partly cloudy, day", "2 by day", 14],
    ["partly_night", "Partly cloudy, night", "2 at night", 6],
    ["cloud", "Overcast", "3 and anything unknown", 10],
    ["fog", "Fog", "45, 48", 4],
    ["drizzle", "Drizzle", "51–57", 8],
    ["rain", "Rain, showers", "61–67, 80–82", 12],
    ["snow", "Snow", "71–77, 85–86", -3],
    ["thunder", "Thunderstorm", "95–99", 24],
  ];
  const icons = document.getElementById("icons");
  for (const [name, label, codes, temp] of LIST) card(icons, label, "WMO " + codes, frame(name, temp, 0, false));
  // Icons added to the JSON but not to LIST still show up.
  for (const name of Object.keys(ICONS)) {
    if (!LIST.some(e => e[0] === name)) card(icons, name, "not mapped", frame(name, 0, 0, false));
  }

  const variants = document.getElementById("variants");
  card(variants, "Warmer in 3 h", "dot top right of the number", frame("sun", 18, 1, false));
  card(variants, "Colder in 3 h", "dot bottom right of the number", frame("moon", 2, -1, false));
  card(variants, "Steady", "less than 1 °C change", frame("cloud", 10, 0, false));
  card(variants, "-12°, colder", "too wide: no trend dot", frame("snow", -12, -1, false));
  card(variants, "Old data", "last fetch over 1 h ago", frame("rain", 7, 0, true));
  card(variants, "Single digit, warmer", "", frame("partly_day", 5, 1, false));

  if ("serviceWorker" in navigator) {
    navigator.serviceWorker.register("/sw.js").catch(() => {});
  }
</script>
</body>
</html>`;
