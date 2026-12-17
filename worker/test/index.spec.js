import { SELF, fetchMock } from "cloudflare:test";
import { describe, it, expect } from "vitest";
import { weatherFrame } from "../src/weather";
import { parseCArrays } from "../src/carray";
import worker from "../src/index";

const BASE = "http://example.com";
const post = (path, body) =>
	SELF.fetch(BASE + path, {
		method: "POST",
		headers: { "Content-Type": "application/json" },
		body: body === undefined ? undefined : JSON.stringify(body),
	});
const text = async (path) => (await SELF.fetch(BASE + path)).text();

describe("clock-server", () => {
	it("starts in clock mode with an empty drawing", async () => {
		expect(await text("/state")).toBe("0");
		expect(await text("/custom")).toBe(new Array(16).fill(0).join("\n"));
	});

	it("/set shows an image, /reset returns to the clock", async () => {
		const r = await post("/set", { img: 3, ttl: 0 });
		expect(r.status).toBe(200);
		expect(await r.json()).toEqual({ img: 3, expiresAt: null });
		expect(await text("/state")).toBe("3");
		await post("/reset");
		expect(await text("/state")).toBe("0");
	});

	it("/set with a transition names it in /state, until the image expires", async () => {
		const now = Date.now();
		const r = await post("/set", { img: 3, ttl: 60, transition: 9 });
		expect((await r.json()).transition).toBe(9);
		expect(await text("/state")).toBe("3 0 9");
		const realNow = Date.now;
		Date.now = () => now + 61_000;
		try {
			expect(await text("/state")).toBe("0");
		} finally {
			Date.now = realNow;
		}
		// unknown codes count as random
		await post("/set", { img: 4, ttl: 0, transition: 99 });
		expect(await text("/state")).toBe("4");
		await post("/custom", { rows: new Array(16).fill(1), transition: 14 });
		expect(await text("/state")).toMatch(/^12 \d+ 14$/);
	});

	it("/status is a body for /set that brings the image back", async () => {
		const status = async () => JSON.parse(await text("/status"));
		await post("/set", { img: 19, ttl: 0, transition: 11 });
		const game = await status();
		expect(game).toEqual({ img: 19, ttl: 0, transition: 11 });
		await post("/custom", { rows: new Array(16).fill(1) });
		await post("/set", game);
		expect(await text("/state")).toBe("19 0 11");
		await post("/set", { img: 3, ttl: 60 });
		expect((await status()).ttl).toBeGreaterThan(55);
		expect((await status()).ttl).toBeLessThanOrEqual(60);
		await post("/reset");
		expect(await status()).toEqual({ img: 0, ttl: 0, transition: 0 });
	});

	it("an expired image reverts to the clock", async () => {
		const now = Date.now();
		await post("/set", { img: 5, ttl: 60 });
		expect(await text("/state")).toBe("5");
		const realNow = Date.now;
		Date.now = () => now + 61_000;
		try {
			expect(await text("/state")).toBe("0");
		} finally {
			Date.now = realNow;
		}
	});

	it("POST /custom stores the rows and switches to image 12", async () => {
		const rows = Array.from({ length: 16 }, (_, i) => (i * 4099) & 0xffff);
		expect((await post("/custom", { rows })).status).toBe(200);
		expect(await text("/custom")).toBe(rows.join("\n"));
		const first = await text("/state");
		expect(first).toMatch(/^12 \d+$/);
		// a new drawing bumps the revision, re-showing the same one does not
		expect(await text("/state")).toBe(first);
		await post("/custom", { rows });
		expect(await text("/state")).not.toBe(first);
	});

	it("GET /img/<id> serves library bitmaps and the drawing", async () => {
		for (const id of [1, 2, 3, 4, 5, 6, 7]) {
			const rows = (await text("/img/" + id)).split("\n");
			expect(rows).toHaveLength(16);
			expect(rows.every((v) => /^\d+$/.test(v) && Number(v) <= 65535)).toBe(true);
		}
		// test pattern: full top edge, border on the rest
		expect((await text("/img/1")).split("\n")[0]).toBe("65535");
		// 12 mirrors /custom
		const rows = Array.from({ length: 16 }, (_, i) => (i * 257) & 0xffff);
		await post("/custom", { rows });
		expect(await text("/img/12")).toBe(rows.join("\n"));
		for (const id of [0, 8, 9, 10, 11, 13, 14, 15, 99]) {
			expect((await SELF.fetch(BASE + "/img/" + id)).status).toBe(404);
		}
	});

	it("POST /weather-now shows the current weather as image 16 for 60 s, the drawing stays", async () => {
		const drawing = new Array(16).fill(7);
		await post("/custom", { rows: drawing });
		const om = { current: { temperature_2m: 3.4, weather_code: 61, is_day: 1 }, hourly: { temperature_2m: [3.4, 4, 5, 6] } };
		fetchMock.activate();
		fetchMock.disableNetConnect();
		fetchMock.get("https://api.open-meteo.com").intercept({ path: /^\/v1\/forecast\?/ }).reply(200, JSON.stringify(om));
		const now = Date.now();
		try {
			const r = await post("/weather-now", { transition: 9 });
			expect(r.status).toBe(200);
			const rows = weatherFrame({ temp: 3.4, in3h: 6, code: 61, day: true });
			expect((await r.json()).rows).toEqual(rows);
			fetchMock.assertNoPendingInterceptors();
		} finally {
			fetchMock.deactivate();
		}
		expect(await text("/state")).toBe("16 1 9");
		expect((await text("/img/16")).split("\n").map(Number)).toEqual(weatherFrame({ temp: 3.4, in3h: 6, code: 61, day: true }));
		expect(await text("/custom")).toBe(drawing.join("\n"));
		const realNow = Date.now;
		Date.now = () => now + 61_000;
		try {
			expect(await text("/state")).toBe("0");
		} finally {
			Date.now = realNow;
		}
	});

	it("POST /weather-now honors custom ttl including 0 (indefinite)", async () => {
		const om = { current: { temperature_2m: 12, weather_code: 0, is_day: 1 }, hourly: { temperature_2m: [12, 12, 12, 12] } };
		fetchMock.activate();
		fetchMock.disableNetConnect();
		fetchMock.get("https://api.open-meteo.com").intercept({ path: /^\/v1\/forecast\?/ }).reply(200, JSON.stringify(om));
		const now = Date.now();
		try {
			const r = await post("/weather-now", { ttl: 0 });
			expect(r.status).toBe(200);
			fetchMock.assertNoPendingInterceptors();
		} finally {
			fetchMock.deactivate();
		}
		const realNow = Date.now;
		Date.now = () => now + 3_600_000;
		try {
			expect(await text("/state")).toMatch(/^16 \d+$/);
		} finally {
			Date.now = realNow;
		}
	});

	it("weatherFrame draws the trend dot right of the number", () => {
		const rows = weatherFrame({ temp: 3, in3h: 5, code: 0, day: true });
		const plain = weatherFrame({ temp: 3, in3h: 3, code: 0, day: true });
		expect(rows.slice(0, 9)).toEqual(plain.slice(0, 9));
		expect(rows[10]).not.toBe(plain[10]);
	});

	it("gallery: save, list, load, overwrite, delete", async () => {
		const rows = Array.from({ length: 16 }, (_, i) => i * 3);
		const before = await text("/state");
		const a = await (await post("/gallery/items", { name: " Coffee ", icon: "☕", rows })).json();
		expect(a).toMatchObject({ name: "Coffee", icon: "☕", rows });
		const b = await (await post("/gallery/items", { name: "Cat", icon: "🐈", rows })).json();
		expect(b.id).not.toBe(a.id);
		expect(await text("/state")).toBe(before); // saving does not touch the panel

		const path = "/gallery/items/" + a.id;
		const changed = await post("/gallery/items", { id: a.id, name: "Tea", icon: "🍵", rows: new Array(16).fill(1) });
		expect(await changed.json()).toMatchObject({ id: a.id, name: "Tea", createdAt: a.createdAt });
		expect(await (await SELF.fetch(BASE + path)).json()).toMatchObject({ name: "Tea", icon: "🍵" });
		const list = await (await SELF.fetch(BASE + "/gallery/items")).json();
		expect(list.map((i) => i.name).sort()).toEqual(["Cat", "Tea"]);

		expect((await SELF.fetch(BASE + path, { method: "DELETE" })).status).toBe(200);
		expect((await SELF.fetch(BASE + path, { method: "DELETE" })).status).toBe(404);
		expect((await SELF.fetch(BASE + path)).status).toBe(404);
		// a deleted drawing is not brought back under its old id
		expect((await post("/gallery/items", { id: a.id, name: "Tea", icon: "🍵", rows })).status).toBe(404);
	});

	const GREY = Array.from({ length: 256 }, (_, i) => i.toString(16).padStart(2, "0")).join("");

	it("a drawing with greys has its levels as a 17th line, until the next one without", async () => {
		const rows = new Array(16).fill(255);
		expect(await (await post("/custom", { rows, grey: GREY })).json()).toEqual({ ok: true, grey: true });
		expect(await text("/img/12")).toBe([...rows, GREY].join("\n"));
		expect(await text("/custom")).toBe(await text("/img/12"));
		expect(await (await post("/custom", { rows })).json()).toEqual({ ok: true });
		expect(await text("/img/12")).toBe(rows.join("\n"));
		for (const grey of ["", "00", 5, null, "g".repeat(512), GREY + "\n"]) {
			expect((await post("/custom", { rows, grey })).status).toBe(400);
			expect((await post("/gallery/items", { name: "X", icon: "☕", rows, grey })).status).toBe(400);
		}
	});

	it("gallery: keeps greys, overwriting without greys drops them", async () => {
		const item = { name: "Grey", icon: "☕", rows: new Array(16).fill(255) };
		const a = await (await post("/gallery/items", { ...item, grey: GREY })).json();
		const load = async () => (await SELF.fetch(BASE + "/gallery/items/" + a.id)).json();
		expect(a.grey).toBe(GREY);
		expect((await load()).grey).toBe(GREY);
		await post("/gallery/items", { ...item, id: a.id });
		expect(await load()).not.toHaveProperty("grey");
	});

	it("gallery: rejects bad entries", async () => {
		const good = { name: "X", icon: "☕", rows: new Array(16).fill(0) };
		for (const bad of [{ name: " " }, { name: "x".repeat(41) }, { icon: "" }, { icon: 5 }, { rows: [1] }, { id: 7 }]) {
			expect((await post("/gallery/items", { ...good, ...bad })).status).toBe(400);
		}
		expect((await SELF.fetch(BASE + "/gallery/items", { method: "POST", body: "null" })).status).toBe(400);
	});

	// For some minutes after a deploy the busy Durable Object can still run the old
	// code: the new Worker then calls methods it does not have (seen live 2026-12-17).
	it("gallery: a Durable Object with old code gives a readable 503, not a crash", async () => {
		const missing = (name) => async () => {
			throw new TypeError(`The RPC receiver does not implement the method "${name}".`);
		};
		const names = ["listGallery", "getGalleryItem", "saveGalleryItem", "deleteGalleryItem"];
		const oldPanel = Object.fromEntries(names.map((n) => [n, missing(n)]));
		const env = { PANEL: { getByName: () => oldPanel } };
		const body = JSON.stringify({ name: "Cat", icon: "🐈", rows: new Array(16).fill(1) });
		for (const [path, init] of [
			["/gallery/items", { method: "POST", body }],
			["/gallery/items", {}],
			["/gallery/items/abc", {}],
			["/gallery/items/abc", { method: "DELETE" }],
		]) {
			const r = await worker.fetch(new Request(BASE + path, init), env);
			expect(r.status).toBe(503);
			expect((await r.json()).error).toContain("try again");
		}
	});

	it("serves the icon data", async () => {
		const groups = await (await SELF.fetch(BASE + "/emoji.json")).json();
		const heart = groups.flatMap(([, list]) => list).find(([e]) => e === "❤️");
		expect(heart[2]).toContain("herz");
	});

	it("parseCArrays reads pasted C code", () => {
		const rows = Array.from({ length: 16 }, (_, i) => i * 4097);
		const hex = rows.map((v) => "0x" + v.toString(16).padStart(4, "0"));
		expect(parseCArrays(`Image16x16 IMG_A = {\n${hex.join(",\n")}\n};`)).toEqual([{ name: "IMG_A", rows }]);
		expect(parseCArrays(hex.join(", "))).toEqual([{ name: "", rows }]);
		const bytes = rows.flatMap((v) => [v >> 8, v & 255]);
		const two = `/* {1} */ const uint8_t a[32] PROGMEM = {${bytes}}; // x\nstatic const uint16_t b[16] = {{ ${rows}, }};`;
		expect(parseCArrays(two)).toEqual([{ name: "a", rows }, { name: "b", rows }]);
		const grey = Array.from({ length: 256 }, (_, i) => i);
		expect(parseCArrays(`const uint8_t g[256] = {${grey}};`)).toEqual([{ name: "g", rows: [...Array(8).fill(0), ...Array(8).fill(0xffff)], grey: GREY }]);
		const bw = rows.flatMap((w) => Array.from({ length: 16 }, (_, c) => ((w >> (15 - c)) & 1) * 255));
		expect(parseCArrays(`{${bw}}`)).toEqual([{ name: "", rows }]);
		expect(parseCArrays(`{${grey.with(0, 256)}}`)).toEqual([{ name: "", error: "value too large" }]);
		expect(parseCArrays("int c[3] = {1, 2, 3};")).toEqual([{ name: "c", error: "3 values instead of 16" }]);
		expect(parseCArrays("void f() { return; }")).toEqual([]);
		expect(parseCArrays("hello")).toEqual([]);
	});

	it("rejects bad input", async () => {
		expect((await post("/custom", { rows: [1, 2, 3] })).status).toBe(400);
		expect((await post("/custom", { rows: new Array(16).fill(70000) })).status).toBe(400);
		const bad = await SELF.fetch(BASE + "/set", { method: "POST", body: "{" });
		expect(bad.status).toBe(400);
		expect((await SELF.fetch(BASE + "/nope")).status).toBe(404);
	});

	it("serves the pages", async () => {
		for (const p of ["/", "/draw", "/weather", "/gallery"]) {
			const r = await SELF.fetch(BASE + p);
			expect(r.status).toBe(200);
			expect(r.headers.get("Content-Type")).toContain("text/html");
			const html = await r.text();
			expect(html).toContain('rel="manifest" href="/manifest.webmanifest"');
			expect(html).toContain('navigator.serviceWorker.register("/sw.js")');
		}
	});

	it("serves PWA manifest, service worker, and icons", async () => {
		const m = await SELF.fetch(BASE + "/manifest.webmanifest");
		expect(m.status).toBe(200);
		expect(m.headers.get("Content-Type")).toContain("application/manifest+json");
		const manifest = await m.json();
		expect(manifest.display).toBe("standalone");
		expect(manifest.start_url).toBe("/");
		expect(manifest.icons.some((i) => i.sizes === "192x192")).toBe(true);
		expect(manifest.icons.some((i) => i.sizes === "512x512")).toBe(true);

		const sw = await SELF.fetch(BASE + "/sw.js");
		expect(sw.status).toBe(200);
		expect(sw.headers.get("Content-Type")).toContain("application/javascript");
		expect(await sw.text()).toContain('addEventListener("fetch"');

		const svg = await SELF.fetch(BASE + "/icon.svg");
		expect(svg.status).toBe(200);
		expect(svg.headers.get("Content-Type")).toContain("image/svg+xml");

		for (const icon of ["/icon-180.png", "/icon-192.png", "/icon-512.png"]) {
			const r = await SELF.fetch(BASE + icon);
			expect(r.status).toBe(200);
			expect(r.headers.get("Content-Type")).toBe("image/png");
			const bytes = new Uint8Array(await r.arrayBuffer());
			// PNG magic header
			expect(Array.from(bytes.slice(0, 4))).toEqual([0x89, 0x50, 0x4e, 0x47]);
		}
	});
});
