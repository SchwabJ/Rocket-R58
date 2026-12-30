// Vorbrühen in der App, in einem Chrome ohne Fenster bei 390 × 844 (Chrome DevTools Protocol, keine Pakete nötig).
// Aufruf: node vorbruehen_cdp.mjs <Adresse> <Chrome> <leerer Profilordner> [Ordner für Bildschirmfotos]. Ausgabe: ein JSON-Objekt.
import { spawn } from "node:child_process";
import { existsSync, readFileSync, writeFileSync } from "node:fs";

const [url, chrome, profil, bilder] = process.argv.slice(2);
const schlaf = t => new Promise(r => setTimeout(r, t));
const proc = spawn(chrome, ["--headless=new", "--use-mock-keychain", "--remote-debugging-port=0", `--user-data-dir=${profil}`, "--no-first-run",
  "--disable-gpu", "--disable-extensions", "--mute-audio", "about:blank"], { stdio: "ignore" });
let ws;
try {
  const datei = `${profil}/DevToolsActivePort`;
  for (let i = 0; i < 100 && !existsSync(datei); i++) await schlaf(100);
  const port = readFileSync(datei, "utf8").split("\n")[0];
  let ziel;
  for (let i = 0; i < 50 && !ziel; i++) { ziel = (await (await fetch(`http://127.0.0.1:${port}/json/list`)).json()).find(t => t.type === "page"); if (!ziel) await schlaf(100); }
  ws = new WebSocket(ziel.webSocketDebuggerUrl);
  await new Promise((r, f) => { ws.onopen = r; ws.onerror = f; });
  let nr = 0;
  const offen = new Map(), fehler = [];
  ws.onmessage = e => {
    const m = JSON.parse(e.data);
    if (m.id) { offen.get(m.id)?.(m); offen.delete(m.id); return; }
    if (m.method === "Runtime.exceptionThrown") fehler.push(m.params.exceptionDetails.exception?.description || m.params.exceptionDetails.text);
  };
  const cdp = (method, params = {}) => new Promise((r, f) => { const id = ++nr; offen.set(id, m => m.error ? f(new Error(method + ": " + m.error.message)) : r(m.result)); ws.send(JSON.stringify({ id, method, params })); });
  const js = async code => {
    const r = await cdp("Runtime.evaluate", { expression: code, awaitPromise: true, returnByValue: true });
    if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description || r.exceptionDetails.text);
    return r.result.value;
  };
  await cdp("Runtime.enable"); await cdp("Page.enable");
  await cdp("Emulation.setDeviceMetricsOverride", { width: 390, height: 844, deviceScaleFactor: 2, mobile: true });
  // Eine Hauptplatine bis 1.10 nachstellen (localStorage „alt“): Was sie nicht kennt, meldet sie mit 0 bis 0
  await cdp("Page.addScriptToEvaluateOnNewDocument", { source: `
    const hole = window.fetch;
    window.fetch = async (pfad, init) => {
      const r = await hole(pfad, init);
      if (!localStorage.getItem("alt") || !String(pfad).endsWith("/regel/einstellungen")) return r;
      const d = await r.json();
      for (const e of d.einstellungen) if (/^vorbruehen|^sonde_schwelle$/.test(e.name)) Object.assign(e, { wert: 0, min: 0, max: 0, gelesen: true });
      return new Response(JSON.stringify(d), { status: r.status, headers: { "Content-Type": "application/json" } });
    };
  ` });
  const bis = async (code, ms = 30000) => { for (let i = 0; i < ms / 100; i++) { if (await js(code)) return true; await schlaf(100); } return false; };
  const gehe = async (hash, da) => { await js(`location.hash = ${JSON.stringify(hash)}`); await schlaf(300); if (da) await bis(da); await schlaf(900); };
  const foto = async name => { if (bilder) writeFileSync(`${bilder}/${name}.png`, Buffer.from((await cdp("Page.captureScreenshot")).data, "base64")); };
  const seite = () => js(`({ text: document.getElementById("inhalt").innerText,
    stepper: document.querySelectorAll("#inhalt .stepper").length,
    zeile: document.querySelector('#inhalt a[href="#/vorbruehen"]')?.innerText ?? null,
    leereKoepfe: [...document.querySelectorAll("#inhalt h2")].filter(h => !h.nextElementSibling || h.nextElementSibling.tagName === "H2").map(h => h.innerText) })`);
  const wert = name => js(`fetch("/api/v1/regel/einstellungen").then(r => r.json()).then(d => d.einstellungen.find(e => e.name === "${name}").wert)`);
  const aus = {};

  await cdp("Page.navigate", { url: url + "#/rezepte" });
  await bis('!!document.querySelector("#inhalt a[href=\'#/vorbruehen\']")');
  await schlaf(900);
  aus.kaffee = await seite(); await foto("kaffee_aus");
  await gehe("#/vorbruehen", '!!document.querySelector("[data-vorbr-an]")');
  aus.vorbrAus = await seite(); await foto("vorbruehen_aus");
  await js('document.querySelector("[data-vorbr-an]")?.click()');
  await bis('document.querySelectorAll("#inhalt .stepper").length === 2');
  await schlaf(900);
  aus.vorbrAn = await seite(); await foto("vorbruehen_an");
  // Zwei schnelle Tipps auf + zählen beide
  await js(`{ const k = () => document.querySelector('[data-vorbr="vorbruehen_ms"][data-r="1"]'); k()?.click(); k()?.click(); }`);
  await schlaf(2500);
  aus.ms = await wert("vorbruehen_ms");
  aus.nachTipp = await seite();
  // Gedrückt halten läuft weiter, und die Zahl läuft sichtbar mit
  const mitte = await js(`(() => { const r = document.querySelector('[data-vorbr="vorbruehen_pause_ms"][data-r="1"]')?.getBoundingClientRect(); return r && [r.x + r.width / 2, r.y + r.height / 2]; })()`);
  if (mitte) {
    await cdp("Input.dispatchMouseEvent", { type: "mousePressed", x: mitte[0], y: mitte[1], button: "left", clickCount: 1 });
    await schlaf(1200);
    aus.haltend = (await seite()).text;
    await cdp("Input.dispatchMouseEvent", { type: "mouseReleased", x: mitte[0], y: mitte[1], button: "left", clickCount: 1 });
    await schlaf(2500);
    aus.pause = await wert("vorbruehen_pause_ms");
  }
  await gehe("#/rezepte");
  aus.kaffeeAn = await seite(); await foto("kaffee_an");
  await gehe("#/logbuch");
  aus.logbuch = await seite();
  await gehe("#/wasser", '!!document.getElementById("ez-bezug_max_s")');
  aus.wasser = await seite(); await foto("wasser");

  // Ein Bezug auf der Startseite: erst „Vorbrühen“, dann die laufende Zeit
  await gehe("#/maschine");
  await js(`fetch("/api/v1/sim", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ aktion: "bezug", dauer_s: 40 }) }).then(r => r.status)`);
  const karte = () => js(`({ timer: document.querySelector("#inhalt .timer")?.innerText ?? null, text: document.querySelector("#inhalt").innerText })`);
  await bis('!!document.querySelector("#inhalt .timer")');
  await schlaf(1500);
  aus.shotVorbrueht = await karte(); await foto("start_vorbruehen");
  aus.gezaehlt = await bis('/^[1-9]/.test(document.querySelector("#inhalt .timer")?.innerText ?? "")', 20000);
  await schlaf(600);
  aus.shot = await karte(); await foto("start_shot");

  await js('localStorage.setItem("alt", "1")');
  await cdp("Page.reload"); await schlaf(1500);
  await gehe("#/wasser", '!!document.getElementById("ez-bezug_max_s")');
  aus.altWasser = await seite(); await foto("alt_wasser");
  await gehe("#/rezepte"); await schlaf(1500);
  aus.altKaffee = await seite(); await foto("alt_kaffee");
  await gehe("#/vorbruehen"); await schlaf(1000);
  aus.altSeite = await seite();
  aus.fehler = fehler;
  console.log(JSON.stringify(aus));
} finally {
  try { ws?.close(); } catch { /* egal */ }
  proc.kill();
}
