// Zeitplan auch unter Einstellungen: Zeile mit dem nächsten Termin, Pfeil führt dorthin zurück, wo man herkam.
// Aufruf: node zeitplan_cdp.mjs <Port> <Chrome> <leerer Ordner> [Ordner für Bildschirmfotos]
import { spawn } from "node:child_process";
import { existsSync, readFileSync, writeFileSync } from "node:fs";

const [port, chrome, ordner, bilder] = process.argv.slice(2), url = `http://127.0.0.1:${port}/`;
const schlaf = ms => new Promise(r => setTimeout(r, ms));
const proc = spawn(chrome, ["--headless=new", "--use-mock-keychain", "--remote-debugging-port=0", `--user-data-dir=${ordner}/profil`, "--no-first-run", "--disable-gpu", "--hide-scrollbars", "about:blank"], { stdio: "ignore" });
let ws;
try {
  const datei = `${ordner}/profil/DevToolsActivePort`;
  for (let i = 0; i < 100 && !existsSync(datei); i++) await schlaf(100);
  const cp = readFileSync(datei, "utf8").split("\n")[0];
  let ziel;
  for (let i = 0; i < 50 && !ziel; i++) { ziel = (await (await fetch(`http://127.0.0.1:${cp}/json/list`)).json()).find(t => t.type === "page"); if (!ziel) await schlaf(100); }
  ws = new WebSocket(ziel.webSocketDebuggerUrl);
  await new Promise((r, f) => { ws.onopen = r; ws.onerror = f; });
  let nr = 0;
  const offen = new Map();
  ws.onmessage = e => { const m = JSON.parse(e.data); offen.get(m.id)?.(m); offen.delete(m.id); };
  const cdp = (method, params = {}) => new Promise((r, f) => { const id = ++nr; offen.set(id, m => m.error ? f(new Error(method + ": " + m.error.message)) : r(m.result)); ws.send(JSON.stringify({ id, method, params })); });
  const js = async code => {
    const r = await cdp("Runtime.evaluate", { expression: code, awaitPromise: true, returnByValue: true });
    if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description || r.exceptionDetails.text);
    return r.result.value;
  };
  const muss = async (code, ms = 30000) => { for (let t = 0; t < ms; t += 150) { if (await js(code)) return; await schlaf(150); } throw new Error("kommt nicht: " + code + " · " + await js("document.querySelector('#inhalt')?.innerText.slice(0, 300)")); };
  const senden = async (pfad, koerper, method = "POST") => {
    const r = await fetch(url + "api/v1/" + pfad, { method, headers: { "Content-Type": "application/json" }, body: JSON.stringify(koerper) });
    if (!r.ok) throw new Error(`${pfad} ${r.status} ${await r.text()}`);
  };
  const zeile = '[href="#/zeitplan"]', aus = {};
  await cdp("Emulation.setDeviceMetricsOverride", { width: 390, height: 900, deviceScaleFactor: 2, mobile: true });
  const weg = async () => { await js(`document.querySelector('${zeile}').click()`); await muss('location.hash === "#/zeitplan" && document.querySelector("a.zurueck") && document.querySelector("#inhalt h1")'); return js('document.querySelector("a.zurueck").getAttribute("href") + " " + document.querySelector("a.zurueck").textContent.trim()'); };
  await senden("plaene", { aktiv: true, plaene: [] }, "PUT");
  await cdp("Page.navigate", { url: url + "#/einstellungen" });
  await muss(`document.querySelector('${zeile}')`);
  await muss(`document.querySelector('${zeile}')?.innerText.includes("Kein Plan")`);
  aus.leer = await js(`document.querySelector('${zeile}').innerText`);
  await senden("plaene", { aktiv: true, plaene: [{ name: "Test", tage: [1, 2, 3, 4, 5, 6, 7], art: "bereit_um", zeit: "08:00", aus: null, aktiv: true }] }, "PUT");
  await muss(`/[^0-9]8:00/.test(document.querySelector('${zeile}')?.innerText)`);
  aus.plan = await js(`document.querySelector('${zeile}').innerText`);
  aus.breit = await js('document.documentElement.scrollWidth <= innerWidth');
  if (bilder) writeFileSync(`${bilder}/einstellungen_zeitplan.png`, Buffer.from((await cdp("Page.captureScreenshot")).data, "base64"));
  aus.zurueckEinstellungen = await weg();
  await js('document.querySelector("a.zurueck").click()');
  await muss('location.hash === "#/einstellungen"');
  await js('location.hash = "#/maschine"');
  await muss(`document.querySelector('${zeile}')`);
  aus.zurueckMaschine = await weg();
  console.log(JSON.stringify(aus));
} finally {
  ws?.close();
  const zu = new Promise(r => proc.once("exit", r));
  proc.kill();
  await zu;
}
