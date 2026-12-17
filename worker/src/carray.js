// Reads 16x16 bitmaps out of pasted C code. The pixel editor embeds this function
// via toString(), so it must not use anything from outside its own body.
//
// Accepts any number of arrays, with or without declaration around them:
//   Image16x16 IMG_X = { 0x0000, ... };      16 words, bit 15 = leftmost pixel
//   const uint8_t x[32] PROGMEM = { ... };   32 bytes, two per row, left one first
//   0x0000, 0x0FF0, ...                      just the 16 numbers
// Returns [{ name, rows }] or, for an array of numbers that does not fit, [{ name, error }].
export function parseCArrays(text) {
  const src = text.replace(/\/\*[\s\S]*?\*\//g, " ").replace(/\/\/.*$/gm, " ");
  const number = /^(0x[\da-f]+|0b[01]+|\d+)[ul]*$/i;
  const found = [];

  function add(name, body) {
    const tokens = body.split(/[\s,;]+/).filter(Boolean);
    if (!tokens.length || !tokens.every((t) => number.test(t))) return; // other code
    const v = tokens.map((t) => Number(t.replace(/[ul]+$/i, "")));
    if (v.length === 16 && v.every((n) => n <= 0xffff)) {
      found.push({ name, rows: v });
    } else if (v.length === 32 && v.every((n) => n <= 0xff)) {
      found.push({ name, rows: Array.from({ length: 16 }, (_, r) => (v[2 * r] << 8) | v[2 * r + 1]) });
    } else if (v.length === 16 || v.length === 32) {
      found.push({ name, error: "value too large" });
    } else {
      found.push({ name, error: v.length + " values instead of 16" });
    }
  }

  if (src.includes("{")) {
    const array = /(?:([A-Za-z_]\w*)\s*(?:\[[^\]]*\]\s*)*(?:PROGMEM\s*)?=?\s*)?\{[\s{]*([^{}]*)\}/g;
    for (const m of src.matchAll(array)) add(m[1] || "", m[2]);
  } else {
    add("", src);
  }
  return found;
}
