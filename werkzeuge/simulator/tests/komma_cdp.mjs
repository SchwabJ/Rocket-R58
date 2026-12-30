// „Kaffee je Bezug“ mit Nachkommastelle in einem Chrome ohne Fenster bei 390 × 844 (Chrome DevTools Protocol, keine Pakete).
// Aufruf: node komma_cdp.mjs <Adresse> <Chrome> <leerer Profilordner> [Bilderordner]. Ausgabe: ein JSON-Objekt.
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
  const warte = async (code, was) => { for (let i = 0; i < 250; i++) { if (await js(code).catch(() => false)) return; await schlaf(40); } throw new Error("fehlt: " + was); };
  const bild = async name => { if (bilder) writeFileSync(`${bilder}/${name}.png`, Buffer.from((await cdp("Page.captureScreenshot")).data, "base64")); };
  await cdp("Runtime.enable"); await cdp("Page.enable");
  await cdp("Emulation.setDeviceMetricsOverride", { width: 390, height: 844, deviceScaleFactor: 2, mobile: true });

  const feld = '.blatt-grund:not(.geht) [data-wert-feld]';
  const zeile = `[...document.querySelectorAll('#inhalt .zeile')].find(z => z.querySelector('.titel')?.textContent === 'Kaffee je Bezug')`;
  const wert = () => js(`(${zeile}).querySelector('.r').innerText.split('\\n')[0].replace(/\\u00a0/g, ' ')`);
  const offenBlatt = () => warte(`!!document.querySelector('${feld}') && document.activeElement === document.querySelector('${feld}')`, "Eingabeblatt mit Fokus");
  const tippen = async text => { await js(`document.querySelector('${feld}').select()`); await cdp("Input.insertText", { text }); };
  const sichern = () => js(`document.querySelector('.blatt-grund:not(.geht) [data-b=ok]').click()`);
  const zu = () => warte(`!document.querySelector('.blatt-grund:not(.geht)')`, "Blatt zu");
  const aus = {};

  await cdp("Page.navigate", { url: url + "#/shot" });
  await warte(`!!(${zeile})`, "Zeile Kaffee je Bezug");
  aus.vorher = await wert();
  await js(`(${zeile}).querySelector('button').click()`);      // „Festlegen“
  await offenBlatt();
  aus.art = await js(`(f => [f.type, f.inputMode])(document.querySelector('${feld}'))`);
  await tippen("18,3");
  await schlaf(400);
  aus.fokus = await js(`(f => ({ rahmen: getComputedStyle(f).outlineStyle, zeile: getComputedStyle(f.closest('.zeile')).boxShadow }))(document.querySelector('${feld}'))`);
  await bild("dialog");
  await sichern(); await zu();
  await warte(`(${zeile}).innerText.includes('18,3')`, "18,3 g");
  aus.komma = await wert();
  aus.gespeichert = await js(`fetch('/api/v1/regeln').then(r => r.json()).then(r => r['shot.dosis_doppelt_g'])`);
  await schlaf(900); await bild("zeile");
  await js(`(${zeile}).querySelector('[data-r="1"]').click()`);
  await warte(`(${zeile}).innerText.includes('18,4')`, "18,4 g");
  aus.plus = await wert();
  // Wert antippen: Feld ist vorbelegt; zu viele Stellen werden abgelehnt, ein Punkt geht wie ein Komma
  await js(`(${zeile}).querySelector('.wert-tipp').click()`);
  await offenBlatt();
  aus.vorbelegt = await js(`document.querySelector('${feld}').value`);
  await tippen("18,25"); await sichern(); await schlaf(200);
  aus.zuViel = await js(`document.querySelector('.blatt-grund:not(.geht) .f-fehler').textContent`);
  await tippen("19.5"); await sichern(); await zu();
  await warte(`(${zeile}).innerText.includes('19,5')`, "19,5 g");
  aus.punkt = await wert();
  // Dieselbe Regel unter „Alle Regeln“
  await js(`location.hash = "#/regeln"`);
  const regel = `document.getElementById('r-shot.dosis_doppelt_g')`;
  await warte(`!!(${regel})`, "Regelseite");
  aus.regelFeld = await js(`[(${regel}).value, (${regel}).type, (${regel}).inputMode]`);
  await js(`(f => { f.value = "20,1"; f.dispatchEvent(new Event("input", { bubbles: true })); f.dispatchEvent(new Event("change", { bubbles: true })); })(${regel})`);
  await js(`document.querySelector('[data-speichern]').click()`);
  await warte(`fetch('/api/v1/regeln').then(r => r.json()).then(r => r['shot.dosis_doppelt_g'] === 20.1)`, "20,1 gespeichert");
  aus.regelDanach = await js(`(${regel}).value`);
  aus.fehler = fehler;
  console.log(JSON.stringify(aus));
} finally {
  try { ws?.close(); } catch { /* egal */ }
  proc.kill();
}
