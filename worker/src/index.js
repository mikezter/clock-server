// Obegränsad clock controller — Cloudflare Worker
//
// Routes:
//   GET  /        -> control webpage with buttons
//   POST /set     -> set the displayed image  body: {img: <int>, ttl: <seconds>, transition?: <int>}
//   GET  /gallery -> saved drawings; GET/POST /gallery/items, GET/DELETE /gallery/items/<id>
//   GET  /state   -> device polls this; returns "<img>", "12 <rev>" or, with a
//                    chosen transition, "<img> <rev> <transition>", honoring expiry
//   GET  /status  -> the same as a body for POST /set, with the seconds left
//
// State lives in one SQLite-backed Durable Object (class Panel, binding PANEL):
// reads are strongly consistent, unlike KV (up to ~60 s stale across edges).
// Optional: set a secret TOKEN to protect /set (Settings > Variables, or `wrangler secret put TOKEN`).

import { DRAW_PAGE } from "./DRAW_PAGE";
import { PAGE } from "./PAGE";
import { WEATHER_PAGE } from "./WEATHER_PAGE";
import { GALLERY_PAGE } from "./GALLERY_PAGE";
import EMOJI from "./emoji.json";
import { IMAGES } from "./IMAGES";
import { isGrey } from "./levels";
import { fetchWeather, weatherFrame } from "./weather";
import { servePwaAsset } from "./PWA";
import { DurableObject } from "cloudflare:workers";

const DEFAULT_IMG = 0;      // 0 = clock mode (what we revert to)
const DEFAULT_TTL = 60;     // seconds an image stays before reverting
const CUSTOM_IMG = 12;      // image index of the free drawing
const WEATHER_IMG = 16;     // image index of the current weather (POST /weather-now)

// Transition into the new image: kind * 4 + direction, 0 = random (the
// firmware picks). Kinds 1 dissolve, 2 wipe, 3 fall, 4 dip; directions (where
// the new picture comes from, wipe and fall only) 0 left, 1 top, 2 right,
// 3 bottom. Anything else counts as random.
const MAX_TRANSITION = 4 * 4 + 3;
const transitionOf = (v) => (Number.isInteger(v) && v >= 0 && v <= MAX_TRANSITION ? v : 0);

const isRows = (rows) =>
  Array.isArray(rows) && rows.length === 16 && rows.every((v) => Number.isInteger(v) && v >= 0 && v <= 65535);

// Gallery: saved drawings { id, name, icon, rows, grey?, createdAt }, one storage key each.
const GALLERY_PREFIX = "gallery:";
const GALLERY_MAX = 500;
const NAME_MAX = 40;
const ICON_MAX = 32; // UTF-16 units; the longest emoji (ZWJ sequences, flags) stay below

// One panel = one Durable Object. Storage uses the synchronous KV API of the
// SQLite backend (the only backend on the Workers Free plan). No timers or
// open I/O, so the object is hibernation-eligible between requests and only
// the few ms per request count as duration.
export class Panel extends DurableObject {
  // Current image index and its transition, honoring expiry (0 = clock,
  // reached with a random transition).
  getState() {
    const s = this.ctx.storage.kv.get("state");
    if (!s) return { img: DEFAULT_IMG, transition: 0 };
    if (s.expiresAt && Date.now() >= s.expiresAt) return { img: DEFAULT_IMG, transition: 0 };
    return { img: s.img, transition: s.transition ?? 0, expiresAt: s.expiresAt };
  }

  // ttl <= 0 means "stay forever until changed".
  setImg(img, ttl, transition = 0) {
    const state = { img, expiresAt: ttl > 0 ? Date.now() + ttl * 1000 : null };
    if (transition) state.transition = transition;
    this.ctx.storage.kv.put("state", state);
    return state;
  }

  reset() {
    this.ctx.storage.kv.put("state", { img: DEFAULT_IMG, expiresAt: null });
  }

  // The lines of GET /img/12: 16 rows and, for a drawing with greys, its levels (see levels.js).
  getCustom() {
    const rows = this.ctx.storage.kv.get("custom_img") ?? new Array(16).fill(0);
    const grey = this.ctx.storage.kv.get("custom_grey");
    return grey ? [...rows, grey] : rows;
  }

  // Bumped on every new drawing so the device can tell "same 12" from "new 12".
  getRev() {
    return this.ctx.storage.kv.get("custom_rev") ?? 0;
  }

  // Store the drawing and show it, in one synchronous (atomic) step. Returns
  // whether greys were stored (an object still running old code returns nothing).
  setCustom(rows, transition = 0, grey = null) {
    this.ctx.storage.kv.put("custom_img", rows);
    if (grey) this.ctx.storage.kv.put("custom_grey", grey);
    else this.ctx.storage.kv.delete("custom_grey");
    this.ctx.storage.kv.put("custom_rev", this.getRev() + 1);
    const state = { img: CUSTOM_IMG, expiresAt: null };
    if (transition) state.transition = transition;
    this.ctx.storage.kv.put("state", state);
    return Boolean(grey);
  }

  // The weather frame has its own slot (16), so it leaves the drawing alone.
  getWeather() {
    return this.ctx.storage.kv.get("weather_img") ?? new Array(16).fill(0);
  }

  getWeatherRev() {
    return this.ctx.storage.kv.get("weather_rev") ?? 0;
  }

  setWeather(rows, transition, ttl) {
    this.ctx.storage.kv.put("weather_img", rows);
    this.ctx.storage.kv.put("weather_rev", this.getWeatherRev() + 1);
    this.setImg(WEATHER_IMG, ttl, transition);
  }

  // Newest first.
  listGallery() {
    const items = [...this.ctx.storage.kv.list({ prefix: GALLERY_PREFIX })].map(([, item]) => item);
    return items.sort((a, b) => b.createdAt - a.createdAt);
  }

  getGalleryItem(id) {
    return this.ctx.storage.kv.get(GALLERY_PREFIX + id) ?? null;
  }

  // Without id a new drawing, with id the existing one is overwritten.
  saveGalleryItem({ id, name, icon, rows, grey }) {
    const old = id ? this.getGalleryItem(id) : null;
    if (id && !old) return { error: "not found", status: 404 };
    if (!old && this.listGallery().length >= GALLERY_MAX) return { error: "gallery is full", status: 409 };
    const item = { id: old?.id ?? crypto.randomUUID(), name, icon, rows, createdAt: old?.createdAt ?? Date.now() };
    if (grey) item.grey = grey;
    this.ctx.storage.kv.put(GALLERY_PREFIX + item.id, item);
    return { item };
  }

  deleteGalleryItem(id) {
    return this.ctx.storage.kv.delete(GALLERY_PREFIX + id);
  }
}

// /gallery/items[/<id>]: only for our own pages, so no CORS headers.
async function gallery(request, panel, id) {
  const json = (data, status = 200) => Response.json(data, { status, headers: { "Cache-Control": "no-store" } });
  if (request.method === "GET") {
    if (!id) return json(await panel.listGallery());
    const item = await panel.getGalleryItem(id);
    return item ? json(item) : json({ error: "not found" }, 404);
  }
  if (request.method === "DELETE" && id) {
    return (await panel.deleteGalleryItem(id)) ? json({ ok: true }) : json({ error: "not found" }, 404);
  }
  if (request.method === "POST" && !id) {
    let body;
    try {
      body = (await request.json()) ?? {};
    } catch (e) {
      return json({ error: "bad json" }, 400);
    }
    const name = typeof body.name === "string" ? body.name.trim() : "";
    const icon = typeof body.icon === "string" ? body.icon.trim() : "";
    if (!name || name.length > NAME_MAX) return json({ error: `name must have 1–${NAME_MAX} characters` }, 400);
    if (!icon || icon.length > ICON_MAX) return json({ error: "icon must be one emoji" }, 400);
    if (!isRows(body.rows)) return json({ error: "rows must be 16 integers 0–65535" }, 400);
    if (body.grey !== undefined && !isGrey(body.grey)) return json({ error: "grey must be 512 hex digits" }, 400);
    if (body.id !== undefined && typeof body.id !== "string") return json({ error: "bad id" }, 400);
    const { item, error, status } = await panel.saveGalleryItem({ id: body.id, name, icon, rows: body.rows, grey: body.grey });
    return error ? json({ error }, status) : json(item);
  }
  return json({ error: "method not allowed" }, 405);
}

export default {
  async fetch(request, env) {
    const url = new URL(request.url);
    const panel = env.PANEL.getByName("default");
    const cors = {
      "Access-Control-Allow-Origin": "*",
      "Access-Control-Allow-Methods": "GET, POST, OPTIONS",
      "Access-Control-Allow-Headers": "Content-Type, X-Token",
    };

    if (request.method === "OPTIONS") {
      return new Response(null, { headers: cors });
    }

    // --- Device polls here ---
    if (url.pathname === "/state") {
      const { img, transition } = await panel.getState();
      // Plain integers keep ESP8266 parsing trivial. For the free drawing the
      // drawing's revision follows ("12 7"): the device refetches /img/12 only
      // when it changes. A chosen transition comes third ("3 0 9"; the
      // revision is 0 for anything but 12); firmware without transitions
      // ignores it.
      // The weather (16) carries its revision the same way.
      const rev = img === CUSTOM_IMG ? await panel.getRev() : img === WEATHER_IMG ? await panel.getWeatherRev() : 0;
      let body = img === CUSTOM_IMG || img === WEATHER_IMG ? `${img} ${rev}` : String(img);
      if (transition) body = `${img} ${rev} ${transition}`;
      return new Response(body, {
        headers: { "Content-Type": "text/plain", "Cache-Control": "no-store", ...cors },
      });
    }

    // --- What is shown, as a body for POST /set: lets panel-climate put it back ---
    // ttl: seconds left, 0 = until dismissed.
    if (url.pathname === "/status" && request.method === "GET") {
      const { img, transition, expiresAt } = await panel.getState();
      const ttl = expiresAt ? Math.max(1, Math.ceil((expiresAt - Date.now()) / 1000)) : 0;
      return Response.json({ img, ttl, transition }, { headers: { "Cache-Control": "no-store", ...cors } });
    }

    // --- Webpage / app sets the image here ---
    if (url.pathname === "/set" && request.method === "POST") {
      // Optional shared-secret check.
      if (env.TOKEN) {
        const sent = request.headers.get("X-Token");
        if (sent !== env.TOKEN) {
          return new Response("forbidden", { status: 403, headers: cors });
        }
      }
      let body = {};
      try {
        body = await request.json();
      } catch (e) {
        return new Response("bad json", { status: 400, headers: cors });
      }
      const img = Number.isInteger(body.img) ? body.img : DEFAULT_IMG;
      const ttl = Number.isInteger(body.ttl) ? body.ttl : DEFAULT_TTL;
      const state = await panel.setImg(img, ttl, transitionOf(body.transition));
      return new Response(JSON.stringify(state), {
        headers: { "Content-Type": "application/json", ...cors },
      });
    }

    // --- Reset to clock mode immediately (device dismiss signal) ---
    if (url.pathname === "/reset" && request.method === "POST") {
      await panel.reset();
      return new Response(JSON.stringify({ ok: true }), {
        headers: { "Content-Type": "application/json", ...cors },
      });
    }

    // --- Control webpage ---
    if (url.pathname === "/") {
      return new Response(PAGE, {
        headers: { "Content-Type": "text/html; charset=utf-8" },
      });
    }
    // --- Pixel drawing editor ---
    if (url.pathname === "/draw") {
      return new Response(DRAW_PAGE, {
        headers: { "Content-Type": "text/html; charset=utf-8" },
      });
    }

    // --- Weather pictograms of panel-climate ---
    if (url.pathname === "/weather") {
      return new Response(WEATHER_PAGE, {
        headers: { "Content-Type": "text/html; charset=utf-8" },
      });
    }

    // --- Gallery of saved drawings ---
    if (url.pathname === "/gallery") {
      return new Response(GALLERY_PAGE, {
        headers: { "Content-Type": "text/html; charset=utf-8" },
      });
    }
    // Data of the icon chooser in the pixel editor
    if (url.pathname === "/emoji.json" && request.method === "GET") {
      return Response.json(EMOJI, { headers: { "Cache-Control": "public, max-age=86400" } });
    }
    const g = url.pathname.match(/^\/gallery\/items(?:\/([\w-]+))?$/);
    if (g) {
      try {
        return await gallery(request, panel, g[1]);
      } catch (e) {
        // Mostly right after a deploy: the Durable Object may run the old code,
        // without the methods called here, for some minutes.
        console.error("gallery:", e);
        return Response.json(
          { error: "storage is not ready, try again in a few minutes" },
          { status: 503, headers: { "Cache-Control": "no-store" } },
        );
      }
    }

    // --- PWA manifest, service worker, icons ---
    if (request.method === "GET") {
      const pwa = servePwaAsset(url.pathname);
      if (pwa) return pwa;
    }

    if (url.pathname === "/custom" && request.method === "GET") {
      const rows = await panel.getCustom();
      return new Response(rows.join("\n"), {
        headers: { "Content-Type": "text/plain", "Cache-Control": "no-store", ...cors },
      });
    }

    if (url.pathname === "/custom" && request.method === "POST") {
      let body = {};
      try {
        body = await request.json();
      } catch (e) {
        return new Response("bad json", { status: 400, headers: cors });
      }
      const rows = body.rows;
      if (!isRows(rows)) {
        return new Response("rows must be 16 integers 0–65535", { status: 400, headers: cors });
      }
      if (body.grey !== undefined && !isGrey(body.grey)) {
        return new Response("grey must be 512 hex digits", { status: 400, headers: cors });
      }
      const grey = await panel.setCustom(rows, transitionOf(body.transition), body.grey);
      return new Response(JSON.stringify(grey ? { ok: true, grey } : { ok: true }), {
        headers: { "Content-Type": "application/json", ...cors },
      });
    }

    // --- Current weather (Open-Meteo) as image 16 ---
    if (url.pathname === "/weather-now" && request.method === "POST") {
      let body = {};
      try {
        body = await request.json();
      } catch (e) {}
      let w;
      try {
        w = await fetchWeather();
      } catch (e) {
        return new Response("weather: " + e.message, { status: 502, headers: cors });
      }
      const rows = weatherFrame(w);
      const ttl = Number.isInteger(body.ttl) ? body.ttl : DEFAULT_TTL;
      await panel.setWeather(rows, transitionOf(body.transition), ttl);
      return new Response(JSON.stringify({ ok: true, temp: w.temp, code: w.code, rows }), {
        headers: { "Content-Type": "application/json", ...cors },
      });
    }

    // --- Image library: the device fetches the bitmap for the id from /state ---
    // Same format as /custom: 16 newline-separated uint16 rows, MSB = leftmost pixel.
    // A drawing with greys has its levels as a 17th line (see levels.js); older
    // firmware ignores that and shows the rows.
    const m = url.pathname.match(/^\/img\/(\d+)$/);
    if (m && request.method === "GET") {
      const id = Number(m[1]);
      const rows = id === CUSTOM_IMG ? await panel.getCustom() : id === WEATHER_IMG ? await panel.getWeather() : IMAGES[id];
      if (!rows) return new Response("not found", { status: 404, headers: cors });
      return new Response(rows.join("\n"), {
        // Library images never change; the drawing (12) and the weather (16) do.
        headers: { "Content-Type": "text/plain", "Cache-Control": id === CUSTOM_IMG || id === WEATHER_IMG ? "no-store" : "public, max-age=3600", ...cors },
      });
    }

    return new Response("not found", { status: 404, headers: cors });
  },
};


