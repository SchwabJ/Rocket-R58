// Die fest eingebaute Waage der Ersatzplatine in der App (test_web_waage_platine.py), Chrome ohne Fenster bei 390 × 844.
// Aufruf: node waage_platine_cdp.mjs <Port> <Chrome> <leerer Ordner>. Ausgabe: ein JSON-Objekt.
import { spawn } from "node:child_process";
import { existsSync, readFileSync } from "node:fs";

const [hafen, chrome, ordner] = process.argv.slice(2);
const url = `http://maschine.test:${hafen}/`, profil = ordner + "/profil";
const schlaf = t => new Promise(r => setTimeout(r, t));
const proc = spawn(chrome, ["--headless=new", "--use-mock-keychain", "--remote-debugging-port=0", `--user-data-dir=${profil}`, "--no-first-run",
  "--disable-gpu", "--disable-extensions", "--mute-audio", "--host-resolver-rules=MAP maschine.test 127.0.0.1", "about:blank"], { stdio: "ignore" });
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
  const get = pfad => js(`fetch(${JSON.stringify(pfad)}).then(r => r.json())`);
  const waage = async () => (await get("/api/v1/zustand")).regel.waage;
  // Gewartet wird auf den Zustand, nie auf eine feste Zeit
  const bis = async (was, ms = 30000) => { for (let i = 0; i < ms / 200; i++) { if (await was()) return true; await schlaf(200); } return false; };
  const post = (pfad, k, methode = "POST") => js(`fetch(${JSON.stringify("/api/v1/" + pfad)}, { method: "${methode}", headers: { "Content-Type": "application/json" }, body: ${JSON.stringify(JSON.stringify(k))} }).then(r => r.status)`);
  const text = sel => js(`document.querySelector(${JSON.stringify(sel)})?.innerText ?? null`);
  const muss = async (code, ms = 30000) => {
    if (!await bis(() => js(code), ms)) throw new Error(`kam nicht: ${code}\n${fehler.join("\n")}\n${await text("#inhalt")}\n${JSON.stringify(await waage())}`);
  };
  const seite = async id => { await js(`location.hash = "#/${id}"`); await muss(`location.hash === "#/${id}"`); };
  const aus = {};

  await cdp("Page.navigate", { url: url + "#/maschine" });
  await muss('!!document.querySelector(".held-titel")');
  const ZEILE = '#inhalt a[href="#/waage"]';
  await seite("an-der-maschine");
  await muss(`document.querySelector(${JSON.stringify(ZEILE)})?.innerText.includes("nicht eingerichtet")`);
  aus.zeileOhne = await text(ZEILE);
  // Die Waage sitzt fest auf der Ersatzplatine: keine Suche, kein Name, kein Entfernen
  await post("sim", { aktion: "waage", platine: true });
  if (!await bis(() => waage().then(w => w.quelle === "platine"))) throw new Error(`quelle ist nicht „platine“: ${JSON.stringify(await waage())}`);
  await seite("waage");
  await muss(`document.querySelector("#inhalt .zeile .titel")?.innerText === "Eingebaut"`);
  aus.seite = await js(`({ titel: document.querySelector("#inhalt .zeile .titel")?.innerText ?? null,
    unter: document.querySelector("#inhalt .zeile .sub")?.innerText ?? null,
    zahl: document.querySelector("#inhalt .waage-zahl")?.innerText ?? null,
    suchen: !!document.querySelector("#inhalt [data-suchen]"),
    entfernen: !!document.querySelector("#inhalt [data-entfernen]"),
    name: !!document.querySelector("#inhalt [data-name]"),
    tarieren: !!document.querySelector("#inhalt [data-tara]"),
    schalter: !!document.querySelector("#inhalt [data-waage-schalten]") })`);
  await seite("an-der-maschine");
  await muss(`document.querySelector(${JSON.stringify(ZEILE)})?.innerText.includes("eingebaut")`);
  aus.zeile = await text(ZEILE);
  // Ohne das Feld ist wieder keine Waage da
  await post("sim", { aktion: "waage", platine: false });
  if (!await bis(() => waage().then(w => w.quelle === null))) throw new Error(`quelle ist nicht leer: ${JSON.stringify(await waage())}`);
  await seite("waage");
  await muss(`!!document.querySelector("#inhalt [data-suchen]")`);
  await seite("an-der-maschine");
  await muss(`document.querySelector(${JSON.stringify(ZEILE)})?.innerText.includes("nicht eingerichtet")`);
  aus.danach = await text(ZEILE);
  aus.fehler = fehler;
  console.log(JSON.stringify(aus));
} finally {
  try { ws?.close(); } catch { /* egal */ }
  proc.kill();
}
