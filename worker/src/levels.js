// Grey levels of a drawing { rows, grey? }, shared by the Worker and its pages.
//
// rows: 16 words, bit 15 = leftmost pixel. With greys it is the black and white
//   version, lit from half brightness up.
// grey: only if there are greys: 512 hex digits, two per pixel (00 = off..ff),
//   row by row. Perceived brightness; the firmware applies the tone curve.
//
// The pages embed levelsOf() and light() via toString(), so these must not use
// anything from outside their own body.

export const isGrey = (grey) => typeof grey === "string" && /^[0-9a-f]{512}$/i.test(grey);

// The 256 levels (0..255), row by row.
export function levelsOf({ rows, grey }) {
  return Array.from({ length: 256 }, (_, i) =>
    grey ? parseInt(grey.slice(2 * i, 2 * i + 2), 16) : (rows[i >> 4] >> (15 - (i & 15))) & 1 ? 255 : 0,
  );
}

// Shows a pixel element at a level: from the unlit LED (--off) to white, with a matching glow.
export function light(el, v) {
  const t = v / 255;
  const mix = [27, 34, 48].map((off) => Math.round(off + (255 - off) * t));
  el.style.background = v ? "rgb(" + mix + ")" : "";
  el.style.boxShadow = v ? "0 0 calc(var(--cell) * 0.33) rgba(255,255,255," + (0.85 * t).toFixed(2) + ")" : "";
}
