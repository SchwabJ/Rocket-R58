// Nimmt die App im Simulator auf: Aufheizen im Zeitraffer, bereit, ein Shot von 28 s. Die Bilder braucht „bilder.mjs film“.
// Drei davon kommen gleich nach docs/readme/2026: app_aufheizen.png, app_start_bereit.png, app_bezug.png (Shot bei 27 s, auch im Banner).
//   python3 werkzeuge/simulator/sim.py --demo --stufe 3 --port 8072 --link-port 0 --einstellungen /tmp/film_einst.json
//   node werkzeuge/schaufenster/aufnahme.mjs ORDNER [http://127.0.0.1:8072]
import fs from "node:fs"; import path from "node:path"; import { fileURLToPath } from "node:url";
import { browser } from "./chrome.mjs";
const aus = process.argv[2], S = process.argv[3] || "http://127.0.0.1:8072";
fs.mkdirSync(aus, { recursive: true });
const ZIEL = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../../docs/readme/2026"), nimm = (n, z) => fs.copyFileSync(path.join(aus, n + ".png"), path.join(ZIEL, z + ".png"));
const api = async (m, p, o) => { const r = await fetch(`${S}/api/v1/${p}`, { method: m, headers: { "Content-Type": "application/json" }, body: JSON.stringify(o) }); if (r.status >= 300) throw Error(`${p}: ${r.status} ${await r.text()}`); };
const b = await browser(390, 844, 2), bild = n => b.bild(path.join(aus, n + ".png"));
// Das erste Bild, auf dem passt (Ausdruck im Text der Seite) vor und nach der Aufnahme gilt, wird zum Standbild z
const reihe = async (n, abstand, dauer, passt, z) => {
  const t0 = Date.now(), gilt = async () => b.js(`${passt}.test(document.querySelector('#inhalt').innerText)`);
  let da = false;
  for (let i = 0; Date.now() - t0 < dauer; i++) {
    const t = Date.now(), name = `${n}_${String(i).padStart(3, "0")}`, vorher = !da && await gilt();
    await bild(name);
    if (vorher && await gilt()) { nimm(name, z); da = true; }
    await b.warte(Math.max(0, abstand - Date.now() + t));
  }
  if (!da) throw Error("kein Bild für " + z);
};

await api("PUT", "regeln", { "shot.ziel_von_s": 25, "shot.ziel_bis_s": 30, "bereitschaft.n_min": 10 });
await api("POST", "absicht", { art: "soll_kaffee", wert: 96 });
await api("POST", "muehle", { aktion: "einrichten", typ: "shelly", adresse: "192.0.2.62" });
await api("PUT", "plaene", { plaene: [{ name: "Morgens", tage: [1, 2, 3, 4, 5, 6, 7], art: "bereit_um", zeit: "06:30", aus: "21:00" }] });
await api("POST", "sim", { aktion: "szenario", name: "kalt" });
await b.geh(S + "/#/maschine", 2500);
await b.js("const s=new CSSStyleSheet();s.replaceSync('.band{display:none!important}main#inhalt{padding-top:38px!important}');document.adoptedStyleSheets=[...document.adoptedStyleSheets,s]");
await api("POST", "sim", { aktion: "ein" });
await api("POST", "sim", { aktion: "zeitraffer", faktor: 60 });
await reihe("a", 300, 27000, "/\\b6\\d\\s*°C/", "app_aufheizen");
for (let i = 0; i < 40 && !(await b.js("document.querySelector('h1')?.innerText || ''")).startsWith("Bereit"); i++) await b.warte(300);
await api("POST", "sim", { aktion: "zeitraffer", faktor: 1 }); await b.warte(1200); await bild("bereit");
await api("POST", "muehle", { aktion: "schalten", an: true }); await b.warte(2500); await bild("bereit2"); nimm("bereit2", "app_start_bereit");
await api("POST", "sim", { aktion: "bezug", dauer_s: 28 });
await reihe("b", 400, 31500, "/(^|\\n)27\\s*\\n\\s*Sekunden/", "app_bezug");
console.log((await b.js("document.querySelector('#inhalt').innerText")).slice(0, 300));
await b.zu();
