# Obegränsad Clock — Cloud Control

Cloudflare APIs and limits change: fetch current docs (https://developers.cloudflare.com/workers/, `/platform/limits/`) before Workers or Durable Objects work. Repo entry point: `../AGENTS.md`.

## What this is
A Cloudflare Worker that lets me control an IKEA Obegränsad 16×16 LED matrix
(running ESPHome on a Wemos D1 Mini / ESP8266) from the internet, without
opening any ports. The device polls the Worker; the Worker never reaches in.

## Architecture
- **Worker** (`src/index.js`, deployed via wrangler) serves:
  - `GET /`        → control webpage with buttons (the `PAGE` constant)
  - `GET /draw`    → 16×16 pixel editor webpage (the `DRAW_PAGE` constant)
  - `GET /weather` → weather pictograms of `panel-climate` as panel previews (`WEATHER_PAGE`); a tap sends
    the frame via `POST /custom`. Imports `../climate/weather-icons.json`, the file the Go service embeds:
    change icons there, then deploy the Worker and rebuild `panel-climate`
  - `GET /gallery` → saved drawings (`GALLERY_PAGE`), same look as `/weather`; a tap sends the frame via `POST /custom`,
    "Edit" opens `/draw?id=<id>`, "Delete" needs a second tap
  - `GET/POST /gallery/items`, `GET/DELETE /gallery/items/<id>` → JSON entries `{id, name, icon, rows, grey?, createdAt}`.
    POST without `id` adds, with `id` overwrites (404 if it is gone). Max. 500 entries, name max. 40 characters
  - `GET /emoji.json` → data of the icon chooser (`src/emoji.json`, English and German search words; rebuild with
    `node scripts/emoji.mjs`)
  - `POST /set`    → sets displayed image; body `{img:<int>, ttl:<seconds>, transition?:<int>}`
  - `POST /reset`  → back to the clock immediately (device dismiss signal)
  - `POST /weather-now` → body `{transition?, ttl?}`: the Worker fetches Open-Meteo (Berlin, like `panel-climate`'s
    defaults) and shows the frame as image 16 (own slot `weather_img`/`weather_rev`, the drawing stays)
    for `ttl` seconds (default 60 s, `0` = until dismissed), then the clock. Drawing logic in `src/weather.js`, a copy of `weatherFrame()` in
    `climate/weather.go` (no stale dot). Button "Weather now" on `/`
  - `GET /state`   → device polls this every 2 s (43,200 requests/day, each also a DO request; Workers Free allows 100,000/day for each); returns plain text:
    `"<img>"`, `"12 <rev>"`/`"16 <rev>"`, or with a chosen transition `"<img> <rev> <transition>"` (rev 0 except for 12 and 16)
  - `GET /status` → what is shown as JSON `{img, ttl, transition}` (`ttl` = seconds left, 0 = until dismissed), a body
    for `POST /set`: `panel-climate` puts the image back with it
  - Transition code (`transitionOf()` in `src/index.js`, `Transition::start_coded()` in the firmware):
    `kind * 4 + direction`, 0 = random; kinds 1 dissolve, 2 wipe, 3 fall, 4 dip; directions, where the new
    picture comes from (wipe and fall only): 0 left, 1 top, 2 right, 3 bottom. Expiry/reset → `"0"` (random).
    Chosen in `PAGE.js` (localStorage `transition`), also sent by the pixel editor with `/custom`.
  - `GET /img/<id>` → 16 newline-separated uint16 rows (MSB = leftmost pixel): ids 1..7
    from `src/IMAGES.js` (taken from the firmware's old images.h), id 12 = the free
    drawing, id 16 = the weather; 404 otherwise. A drawing with greys has a 17th line: 512 hex digits, two per
    pixel (`00` off..`ff`, perceived brightness), row by row; its 16 rows are then the black and white version
    (lit from `80` up). Format and helpers: `src/levels.js`. The device fetches the bitmap for the id it got from `/state`.
  - `GET/POST /custom` → read (same lines as `/img/12`) / store the free drawing: `{rows, grey?, transition?}`. POST also
    switches to image 12 and answers `"grey": true` if greys were stored
- **Durable Object** `Panel` (binding `PANEL`, one instance `getByName("default")`,
  SQLite backend: the only DO backend on Workers Free). Stores `state`
  `{img, expiresAt, transition?}`, `custom_img` (16 rows), `custom_grey` (only with greys) and the gallery (one key `gallery:<id>` per
  drawing) via `ctx.storage.kv`.
  Strongly consistent, unlike the KV namespace used before (old namespace
  `8e8eb8dbe0504f03a12626e460cdfcda` still exists, unbound). Auto-revert is
  server-side: when ttl elapses, `/state` returns 0 (clock mode).
- Free plan budget: 100k DO requests/day, 13k GB-s/day. Plain request handling
  without timers is hibernation-eligible, so duration is only the ms per request.
- Optional `TOKEN` secret gates `/set` via an `X-Token` header (currently unused).

## Device side (ESPHome, repo root)
- Component `../components/worker_sync` (`worker_sync:` in `../obegraensad-clock.yaml`), non-blocking
  over ESPAsyncTCP, plain HTTP. Firmware docs: `../AGENTS.md`, `../components/worker_sync/NOTES.md`.
- Every 2 s `GET /state`, and only if the id is a bitmap it does not have yet (or a new revision
  of 12) `GET /img/<id>`; `POST /reset` when dismissed on the panel. It parses the raw HTTP
  response itself (Content-Length or chunked), so keep responses small and plain.
- Image indices: 0=clock 1=test 2=smiley 3=heart 4=cloud 5=sun 6=lightning 7=battery (bitmaps
  from the Worker), 8=matrix 9=tetris 10=snake 13=life 14=maze 15=cube (animations in the
  firmware), 11=all white (disabled), 12=free drawing, 16=weather (bitmap from the Worker). The physical button dismisses a shown image (POST /reset) or
  steps the brightness.

## Pixel editor (DRAW_PAGE)
- 16×16 grid, square cells, white-on-black theme.
- Geometry matches the REAL panel measurements: pixel 0.5", h-gap 0.28125",
  v-gap 0.6875" → at cell=24px, column-gap=14px, row-gap=33px (~27:40 ratio).
- Every pixel has a level 0..255. The palette on the left offers 16 of them in even steps (`PALETTE`), the
  darkest still lit on a fully dimmed panel, no "off"; loaded or pasted drawings may have any.
- Click/drag to paint with the chosen level; starting on a pixel that already has it erases.
- "Save" asks for name and icon and stores the drawing in the gallery; `/draw?id=<id>` edits an entry ("Save"
  overwrites, "Save as new" copies, "Clear" detaches from the entry). Unsaved work survives a reload as `draft` in
  localStorage.
- "Paste C array" reads one or more arrays (`parseCArrays()` in `src/carray.js`) into the editor or the gallery. The
  page embeds that function and those of `src/levels.js` (the gallery page too) via `toString()`: keep them
  self-contained. The pages also define `__name`, which
  Wrangler's bundler puts into functions.
- `DRAW_PAGE` is a template literal: backslashes in its script must be doubled.
- Outputs an `Image16x16 IMG_CUSTOM = {...}` block (one 16-bit hex word per row), with greys a `const uint8_t` array of 256
  levels.
- bit order assumes MSB-first (bit 15 = leftmost column, c=0).
  If drawings come out mirrored L-R on the panel, change `(1 << (15 - c))`
  to `(1 << c)` in getDrawing() (and back in `levelsOf()`).

## Deploy
`npx wrangler deploy` (from `worker/`). The Durable Object can run the old code for some minutes after a
deploy (seen: 3 min); until then new `Panel` methods fail with "The RPC receiver does not implement the method". Tests: `npx vitest run` (routes, expiry, custom drawing, gallery, C array parser).

## Next planned feature
More library images (`src/IMAGES.js` + buttons in `PAGE.js`) now only need a Worker
deploy, no firmware flash. The device could cache the last ~5 fetched bitmaps in RAM
(5 × 32 B) to skip refetching.