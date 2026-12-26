// Bezug mit Waage und Mühle an einer Matter-Steckdose: docs/readme/2026/app_waage.png, app_muehle.png.
// Startet den Simulator selbst, etwa 1 Minute.
//   node werkzeuge/schaufenster/waage.mjs
import { spawn } from "node:child_process"; import fs from "node:fs"; import os from "node:os"; import path from "node:path"; import { fileURLToPath } from "node:url";
import { browser } from "./chrome.mjs";
const REPO = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../.."), ZIEL = path.join(REPO, "docs/readme/2026"), PORT = 8000 + process.pid % 900, S = `http://127.0.0.1:${PORT}`;
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), "waage-")), einst = path.join(tmp, "einstellungen.json");
fs.copyFileSync(path.join(REPO, "werkzeuge/simulator/daten/einstellungen.json"), einst);
const sim = spawn("python3", ["-B", path.join(REPO, "werkzeuge/simulator/sim.py"), "--platine", "eigen", "--stufe", "3", "--port", PORT, "--link-port", "0", "--einstellungen", einst], { stdio: "ignore" });
const api = async (m, p, o) => { const r = await fetch(`${S}/api/v1/${p}`, { method: m, headers: { "Content-Type": "application/json" }, body: o && JSON.stringify(o) }); if (r.status >= 300) throw Error(`${p}: ${r.status} ${await r.text()}`); return r.json(); };
const warte = ms => new Promise(r => setTimeout(r, ms)), bis = async (f, was) => { for (let i = 0; i < 240; i++) { if (await f().catch(() => 0)) return; await warte(250); } throw Error("kam nicht: " + was); };
let b;
try {
  await bis(() => api("GET", "zustand"), "Simulator");
  await api("PUT", "regeln", { "shot.ende_art": "gewicht", "shot.ausbeute_g": 36, "shot.dosis_doppelt_g": 18, "shot.ziel_von_s": 25, "shot.ziel_bis_s": 30 });
  await api("POST", "waage", { aktion: "suchen" });
  await bis(async () => (await api("GET", "waage")).gefunden?.length, "Waage gefunden");
  await api("POST", "waage", { aktion: "einrichten", name: (await api("GET", "waage")).gefunden[0].name });
  await bis(async () => (await api("GET", "waage")).verbunden, "Waage verbunden");
  b = await browser(390, 844, 2);
  await b.geh(S + "/#/maschine", 2500);
  await b.js("const s=new CSSStyleSheet();s.replaceSync('.band{display:none!important}main#inhalt{padding-top:38px!important}');document.adoptedStyleSheets=[...document.adoptedStyleSheets,s]");
  await api("POST", "sim", { aktion: "bezug", dauer_s: 60 });
  await bis(async () => (await api("GET", "regel/waage")).netto_g > 29, "29 g");
  await b.bild(path.join(ZIEL, "app_waage.png"));
  await api("POST", "muehle", { aktion: "koppeln", code: "00000000000" });      // kein echter Code, der Simulator prüft nur die Länge
  await bis(async () => (await api("GET", "muehle")).eingerichtet, "Mühle gekoppelt");
  await api("PUT", "regeln", { "muehle.einschalten": "aufgeheizt", "bereitschaft.n_min": 10 });
  await api("POST", "muehle", { aktion: "schalten", an: true });
  await b.js("location.hash = '#/muehle'; 1"); await warte(2500);
  await b.bild(path.join(ZIEL, "app_muehle.png"));
} finally { await b?.zu(); sim.kill(); fs.rmSync(tmp, { recursive: true, force: true }); }
