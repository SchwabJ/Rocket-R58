// Alle Seiten der App nacheinander in einem Chrome ohne Fenster (390 × 844): sichtbarer Text samt title, aria-label und ⓘ-Texten.
// Aufruf: node seiten_cdp.mjs <Adresse> <Chrome> <leerer Profilordner> [Ordner für Bildschirmfotos der Seite „Werte und Journal“].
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
    // app.js fängt Fehler beim Aufbau einer Seite und meldet sie nur auf der Konsole
    if (m.method === "Runtime.consoleAPICalled" && m.params.type === "error") fehler.push(m.params.args.map(x => x.description || x.value).join(" "));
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
  await cdp("Page.navigate", { url });
  await schlaf(2500);
  // EINHEITEN='{"anzeige.temperatur":"F"}': vorher wie jemand am anderen Handy umstellen, die offene Seite muss folgen
  if (process.env.EINHEITEN) {
    await js(`fetch("/api/v1/regeln", { method: "PUT", headers: { "Content-Type": "application/json" }, body: ${JSON.stringify(process.env.EINHEITEN)} }).then(r => { if (!r.ok) throw new Error("PUT " + r.status); })`);
    await schlaf(12000);
  }
  const ids = await js('import("/app.js").then(m => m.SEITEN.map(s => s.id))');
  const aus = { seiten: {} };
  for (const id of [...ids, "maschine?blatt=soll"]) {
    await js(`location.hash = "#/${id}"`);
    await schlaf(id === "technik" ? 2500 : 900);
    aus.seiten[id] = await js(`[document.getElementById("inhalt").textContent, document.getElementById("baender").textContent, ...[...document.querySelectorAll(".blatt-grund, .blatt")].map(e => e.textContent),
      ...[...document.querySelectorAll("#inhalt input")].flatMap(e => [e.value, e.placeholder, e.min && "min " + e.min + " max " + e.max]),
      ...[...document.querySelectorAll("#inhalt [title], #inhalt [aria-label], #inhalt [data-info]")].flatMap(e => [e.getAttribute("title"), e.getAttribute("aria-label"), e.dataset.info])].filter(Boolean).join("\\n")`);
    if (id === "technik" && bilder) {
      await js('[...document.querySelectorAll("#inhalt h2")].find(h => h.textContent.startsWith("Alle Werte"))?.scrollIntoView()');
      await schlaf(300);
      writeFileSync(`${bilder}/alle_werte.png`, Buffer.from((await cdp("Page.captureScreenshot")).data, "base64"));
    }
  }
  aus.fehler = fehler;
  console.log(JSON.stringify(aus));
} finally {
  try { ws?.close(); } catch { /* egal */ }
  proc.kill();
}
