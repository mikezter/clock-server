// Current weather as a panel frame, for the "Weather now" button (POST /weather-now).
// Same data and drawing as climate/weather.go (fetchWeather, wmoIcon, weatherFrame)
// and the preview in WEATHER_PAGE.js; icons and font come from the shared JSON.
import ASSETS from "../../climate/weather-icons.json";

const LAT = 52.51, LON = 13.45; // Berlin 10243, the defaults of panel-climate

// { temp, in3h, code, day } from Open-Meteo, or throws.
export async function fetchWeather() {
	const q = new URLSearchParams({
		latitude: LAT.toFixed(2),
		longitude: LON.toFixed(2),
		current: "temperature_2m,weather_code,is_day",
		hourly: "temperature_2m",
		forecast_hours: "4",
		timezone: "Europe/Berlin",
	});
	const r = await fetch("https://api.open-meteo.com/v1/forecast?" + q);
	if (!r.ok) throw new Error("open-meteo " + r.status);
	const j = await r.json();
	const c = j.current ?? {};
	if (typeof c.temperature_2m !== "number") throw new Error("open-meteo: bad response");
	const h = j.hourly?.temperature_2m ?? [];
	return {
		temp: c.temperature_2m,
		in3h: typeof h[3] === "number" ? h[3] : c.temperature_2m,
		code: c.weather_code,
		day: c.is_day === 1,
	};
}

export function wmoIcon(code, day) {
	if (code <= 1) return day ? "sun" : "moon";
	if (code === 2) return day ? "partly_day" : "partly_night";
	if (code === 45 || code === 48) return "fog";
	if (code >= 51 && code <= 57) return "drizzle";
	if ((code >= 61 && code <= 67) || (code >= 80 && code <= 82)) return "rain";
	if ((code >= 71 && code <= 77) || code === 85 || code === 86) return "snow";
	if (code >= 95) return "thunder";
	return "cloud";
}

const FONT = ASSETS.font;
const width = (s) => [...s].reduce((w, c) => w + FONT[c][0].length + 1, -1);
function textAt(rows, s, x, y) {
	for (const c of s) {
		const g = FONT[c];
		g.forEach((line, dy) => [...line].forEach((px, dx) => {
			if (px === "#" && x + dx >= 0 && x + dx < 16) rows[y + dy] |= 1 << (15 - (x + dx));
		}));
		x += g[0].length + 1;
	}
}

// Pictogram in rows 0..8, temperature in rows 10..14, trend dot right of it
// at the top (warmer in 3 h) or bottom (colder) if it fits.
export function weatherFrame(w) {
	const rows = new Array(16).fill(0);
	ASSETS.icons[wmoIcon(w.code, w.day)].forEach((line, y) => [...line].forEach((px, x) => {
		if (px === "#") rows[y] |= 1 << (15 - x);
	}));
	const s = (Math.round(w.temp) || 0) + "°", tw = width(s);
	const d = w.in3h - w.temp;
	const trend = d >= 1 ? 10 : d <= -1 ? 14 : 0;
	if (!trend || tw + 2 > 16) {
		textAt(rows, s, Math.floor((16 - tw) / 2), 10);
	} else {
		const x = Math.floor((16 - tw - 2) / 2);
		textAt(rows, s, x, 10);
		rows[trend] |= 1 << (15 - (x + tw + 1));
	}
	return rows;
}
