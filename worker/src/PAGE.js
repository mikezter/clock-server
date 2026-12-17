export const PAGE = `<!doctype html>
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
<title>Obegränsad Control</title>
<style>
  :root { --bg:#0e1116; --card:#171c24; --line:#262e3a; --txt:#e6edf3; --muted:#8b97a7; --accent:#ffd23f; }
  * { box-sizing:border-box; }
  body { margin:0; font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif;
         background:var(--bg); color:var(--txt); min-height:100vh;
         display:flex; flex-direction:column; align-items:center;
         padding:calc(32px + env(safe-area-inset-top)) 16px calc(32px + env(safe-area-inset-bottom)); }
  h1 { font-size:20px; font-weight:600; margin:0 0 4px; }
  p.sub { color:var(--muted); margin:0 0 24px; font-size:14px; }
  .grid { display:grid; grid-template-columns:repeat(2,1fr); gap:12px; width:100%; max-width:380px; }
  button { appearance:none; border:1px solid var(--line); background:var(--card); color:var(--txt);
           font-size:16px; padding:18px 12px; border-radius:14px; cursor:pointer;
           display:flex; flex-direction:column; align-items:center; gap:6px; transition:transform .06s, border-color .15s; }
  button:active { transform:scale(.96); }
  button:hover { border-color:var(--accent); }
  button .ico { font-size:26px; line-height:1; }
  button .lbl { font-size:13px; color:var(--muted); }
  .clock { background:transparent; }
  #status { margin-top:20px; font-size:13px; color:var(--muted); min-height:18px; }
  .draw-link { margin-top:16px; font-size:13px; color:var(--muted); }
  .trans { width:100%; max-width:380px; margin:0 0 16px; display:flex; flex-direction:column; gap:8px; }
  .chips { display:flex; gap:6px; }
  .chips button { flex:1; flex-direction:row; justify-content:center; padding:8px 4px; font-size:13px;
                  border-radius:10px; color:var(--muted); }
  .chips button.on { border-color:var(--accent); color:var(--txt); }
  .chips button:disabled { opacity:.35; cursor:default; }
  .chips button:disabled:hover { border-color:var(--line); }
  .draw-link a { color:var(--accent); text-decoration:none; }
  .draw-link a:hover { text-decoration:underline; }
  @media (min-width:600px) {
    .grid { grid-template-columns:repeat(3,1fr); max-width:576px; }
    .trans { max-width:576px; }
  }
</style>
</head>
<body>
  <h1>Obegränsad Display</h1>
  <p class="sub" id="sub">Tap to push to the clock · reverts after 1m</p>
  <div class="trans">
    <div class="chips" id="kinds"></div>
    <div class="chips" id="dirs"></div>
    <div class="chips" id="ttls"></div>
  </div>
  <div class="grid" id="grid"></div>
  <div id="status"></div>
  <p class="draw-link"><a href="/draw">🎨 Pixel editor</a> · <a href="/gallery">🖼️ Gallery</a> · <a href="/weather">🌦️ Weather icons</a></p>
<script>
  // image index -> label/icon. Matches your ESPHome globals:
  // 0=clock 1=test 2=smiley 3=heart 4=cloud 5=sun 6=lightning 7=battery 8=matrix 9=tetris 10=snake
  // 12=drawing 13=life 14=maze 15=cube 16=weather 17=lava 18=breakout 19=pong 20=cave_flyer 21=invaders 22=2048
  const IMAGES = [
    { img:3, ico:"❤️", lbl:"Heart" },
    { img:2, ico:"🙂", lbl:"Smiley" },
    { img:5, ico:"☀️", lbl:"Sun" },
    { img:4, ico:"☁️", lbl:"Cloud" },
    { img:6, ico:"⚡", lbl:"Lightning" },
    { img:7, ico:"🔋", lbl:"Battery" },
    { img:8, ico:"🌧️", lbl:"Matrix" },
    { img:9, ico:"🟦", lbl:"Tetris" },
    { img:10, ico:"🐍", lbl:"Snake" },
    { img:18, ico:"🧱", lbl:"Breakout" },
    { img:19, ico:"🏓", lbl:"Pong" },
    { img:20, ico:"🦇", lbl:"Cave Flyer" },
    { img:21, ico:"👾", lbl:"Invaders" },
    { img:22, ico:"🔢", lbl:"2048" },
    { img:13, ico:"🧬", lbl:"Life" },
    { img:14, ico:"🌀", lbl:"Maze" },
    { img:15, ico:"🧊", lbl:"Cube" },
    { img:17, ico:"🫧", lbl:"Lava" },
  ];
  const TTLS = [
    { s:30, lbl:"30s" },
    { s:60, lbl:"1m" },
    { s:300, lbl:"5m" },
    { s:900, lbl:"15m" },
    { s:3600, lbl:"1h" },
    { s:0, lbl:"∞" },
  ];
  const grid = document.getElementById("grid");
  const status = document.getElementById("status");
  const sub = document.getElementById("sub");

  const savedTtl = localStorage.getItem("ttl");
  let ttl = savedTtl !== null && TTLS.some(i => i.s === Number(savedTtl)) ? Number(savedTtl) : 60;

  // Transition into the image, sent as kind * 4 + direction (0 = random).
  // Directions (code) say where the new picture comes from; the arrows show
  // where it moves to: from the left (0) = →. Only wipe and fall have one.
  const KINDS = [
    { k:0, lbl:"Random" }, { k:1, lbl:"Dissolve" }, { k:2, lbl:"Wipe", dir:true },
    { k:3, lbl:"Fall", dir:true }, { k:4, lbl:"Dip" },
  ];
  const DIRS = [ { d:2, lbl:"←" }, { d:3, lbl:"↑" }, { d:0, lbl:"→" }, { d:1, lbl:"↓" } ];
  const trans = JSON.parse(localStorage.getItem("transition") || '{"k":0,"d":1}');
  const kindBtns = KINDS.map(item => chip("kinds", item.lbl, () => { trans.k = item.k; showTrans(); }));
  const dirBtns = DIRS.map(item => chip("dirs", item.lbl, () => { trans.d = item.d; showTrans(); }));
  function chip(row, lbl, onclick) {
    const b = document.createElement("button");
    b.textContent = lbl;
    b.onclick = onclick;
    document.getElementById(row).appendChild(b);
    return b;
  }
  function showTrans() {
    localStorage.setItem("transition", JSON.stringify(trans));
    const directed = !!(KINDS.find(i => i.k === trans.k) || {}).dir;
    kindBtns.forEach((b, i) => b.classList.toggle("on", KINDS[i].k === trans.k));
    dirBtns.forEach((b, i) => {
      b.disabled = !directed;
      b.classList.toggle("on", directed && DIRS[i].d === trans.d);
    });
  }
  function transitionCode() {
    const kind = KINDS.find(i => i.k === trans.k);
    if (!kind || kind.k === 0) return 0;
    return kind.k * 4 + (kind.dir ? trans.d : 0);
  }
  showTrans();

  const ttlBtns = TTLS.map(item => chip("ttls", item.lbl, () => { ttl = item.s; showTtl(); }));
  function ttlLabel(s) {
    const item = TTLS.find(i => i.s === s);
    return item ? item.lbl : s + "s";
  }
  function showTtl() {
    localStorage.setItem("ttl", String(ttl));
    ttlBtns.forEach((b, i) => b.classList.toggle("on", TTLS[i].s === ttl));
    sub.textContent = ttl > 0
      ? "Tap to push to the clock · reverts after " + ttlLabel(ttl)
      : "Tap to push to the clock · stays until dismissed";
  }
  showTtl();

  IMAGES.forEach(item => {
    const b = document.createElement("button");
    b.innerHTML = '<span class="ico">'+item.ico+'</span><span class="lbl">'+item.lbl+'</span>';
    b.onclick = () => send(item.img, ttl, item.lbl);
    grid.appendChild(b);
  });
  // Persistent "back to clock" button.
  const clk = document.createElement("button");
  clk.className = "clock";
  clk.innerHTML = '<span class="lbl">↩ Back to clock</span>';
  clk.onclick = () => reset();
  grid.appendChild(clk);
  // Current weather, fetched and drawn by the Worker (like panel-climate).
  const wx = document.createElement("button");
  wx.className = "clock";
  wx.innerHTML = '<span class="lbl">🌦️ Weather now</span>';
  wx.onclick = () => weatherNow();
  grid.appendChild(wx);

  async function weatherNow() {
    status.textContent = "Fetching weather…";
    try {
      const r = await fetch("/weather-now", {
        method:"POST",
        headers:{ "Content-Type":"application/json" },
        body: JSON.stringify({ transition: transitionCode(), ttl }),
      });
      if (!r.ok) throw new Error(r.status);
      const w = await r.json();
      status.textContent = "Weather " + Math.round(w.temp) + "° sent ✓" + (ttl > 0 ? " (reverts in " + ttlLabel(ttl) + ")" : " (stays until dismissed)");
    } catch (e) {
      status.textContent = "Failed: " + e.message;
    }
  }

  async function send(img, ttl, label) {
    status.textContent = "Sending " + label + "…";
    try {
      const r = await fetch("/set", {
        method:"POST",
        headers:{ "Content-Type":"application/json" },
        body: JSON.stringify({ img, ttl, transition: transitionCode() }),
      });
      if (!r.ok) throw new Error(r.status);
      status.textContent = label + " sent ✓" + (ttl > 0 ? " (reverts in " + ttlLabel(ttl) + ")" : " (stays until dismissed)");
    } catch (e) {
      status.textContent = "Failed: " + e.message;
    }
  }

  async function reset() {
    status.textContent = "Returning to clock…";
    try {
      const r = await fetch("/reset", { method:"POST" });
      if (!r.ok) throw new Error(r.status);
      status.textContent = "Back to clock ✓";
    } catch (e) {
      status.textContent = "Failed: " + e.message;
    }
  }

  if ("serviceWorker" in navigator) {
    navigator.serviceWorker.register("/sw.js").catch(() => {});
  }
</script>
</body>
</html>`;
