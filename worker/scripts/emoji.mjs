// Rebuilds src/emoji.json, the data of the icon chooser in the pixel editor:
//   node scripts/emoji.mjs
// Format: [[group, [[emoji, label, search text], ...]], ...]. The search text
// holds the English and German CLDR names and keywords, lower case, without accents.
// Source: emojibase-data (MIT). Emoji newer than MAX_VERSION are left out, older
// phones would show an empty box.
import { writeFileSync } from "node:fs";

const BASE = "https://cdn.jsdelivr.net/npm/emojibase-data@18.0.0";
const MAX_VERSION = 15;
const COMPONENT = 2; // group of skin tones and hair, useless on their own

const get = async (path) => {
  const r = await fetch(`${BASE}/${path}`);
  if (!r.ok) throw new Error(`${path}: ${r.status}`);
  return r.json();
};
const [en, de, messages] = await Promise.all([get("en/data.json"), get("de/data.json"), get("en/messages.json")]);

const german = new Map(de.map((e) => [e.hexcode, e]));
const plain = (s) => s.toLowerCase().normalize("NFD").replace(/[\u0300-\u036f]/g, "");
const groups = messages.groups
  .filter((g) => g.order !== COMPONENT)
  .map((g) => [
    g.message,
    en
      .filter((e) => e.group === g.order && e.version <= MAX_VERSION)
      .sort((a, b) => a.order - b.order)
      .map((e) => {
        const d = german.get(e.hexcode);
        const words = [e.label, ...(e.tags ?? []), d?.label ?? "", ...(d?.tags ?? [])].flatMap((s) => plain(s).split(/\s+/));
        return [e.emoji, e.label, [...new Set(words)].filter(Boolean).join(" ")];
      }),
  ]);

writeFileSync(new URL("../src/emoji.json", import.meta.url), JSON.stringify(groups) + "\n");
console.log(groups.map(([name, list]) => `${name}: ${list.length}`).join("\n"));
