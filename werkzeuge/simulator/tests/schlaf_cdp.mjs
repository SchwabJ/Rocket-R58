// Misst in einem Chrome ohne Fenster, was die Web-App fragt, wenn ihr Tab verdeckt ist (Chrome DevTools Protocol, keine Pakete).
// Aufruf: node schlaf_cdp.mjs <Adresse> <Chrome> <leerer Profilordner> <Seiten mit Komma>. Ausgabe: ein JSON-Objekt.
// Die 60 s bis zum Schlaf dauern hier 1,2 s (setTimeout mit 60000 ms wird im Test verkürzt), „verdeckt“ wird vorgetäuscht.
import { spawn } from "node:child_process";
import { existsSync, readFileSync } from "node:fs";

const [url, chrome, profil, seiten] = process.argv.slice(2);
const SCHLAF = 1200;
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
  const offen = new Map(), fehler = [], anfragen = [], stroeme = new Set();
  let neueStroeme = 0;
  ws.onmessage = e => {
    const m = JSON.parse(e.data);
    if (m.id) { offen.get(m.id)?.(m); offen.delete(m.id); return; }
    const p = m.params;
    if (m.method === "Network.requestWillBeSent") {
      const pfad = new URL(p.request.url).pathname;
      if (pfad === "/api/v1/ereignisse") { stroeme.add(p.requestId); neueStroeme++; }
      if (pfad.startsWith("/api/") || pfad.startsWith("/geraet/")) anfragen.push(pfad);
    }
    if (m.method === "Network.loadingFinished" || m.method === "Network.loadingFailed") stroeme.delete(p.requestId);
    if (m.method === "Runtime.exceptionThrown") fehler.push(p.exceptionDetails.exception?.description || p.exceptionDetails.text);
  };
  const cdp = (method, params = {}) => new Promise((r, f) => { const id = ++nr; offen.set(id, m => m.error ? f(new Error(method + ": " + m.error.message)) : r(m.result)); ws.send(JSON.stringify({ id, method, params })); });
  const js = async code => {
    const r = await cdp("Runtime.evaluate", { expression: code, awaitPromise: true, returnByValue: true });
    if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description || r.exceptionDetails.text);
    return r.result.value;
  };
  await cdp("Runtime.enable"); await cdp("Network.enable"); await cdp("Page.enable");
  await cdp("Page.addScriptToEvaluateOnNewDocument", { source: `
    const st = window.setTimeout;
    window.setTimeout = (f, ms, ...a) => st(f, ms === 60000 ? ${SCHLAF} : ms, ...a);
    let verdeckt = location.search.includes("verdeckt");
    Object.defineProperty(document, "hidden", { get: () => verdeckt });
    Object.defineProperty(document, "visibilityState", { get: () => verdeckt ? "hidden" : "visible" });
    window.__verdecken = v => { verdeckt = v; document.dispatchEvent(new Event("visibilitychange")); };
    window.__es = [];
    window.EventSource = class extends EventSource { constructor(u) { super(u); window.__es.push(this); } };
    // Stand je nach dem Aufwachen ein Band „Keine Verbindung“ oder „Getrennt“ da?
    window.__blitz = [];
    new MutationObserver(() => { if (document.querySelector("#baender .band.getrennt") || document.body?.classList.contains("getrennt")
      || document.querySelector('#inhalt .held-titel[data-z="getrennt"]')) window.__blitz.push(Date.now()); })
      .observe(document, { subtree: true, childList: true, attributes: true });
  ` });

  const offene = () => js("window.__es.filter(e => e.readyState !== 2).length");
  /** Was in den nächsten ms an Anfragen und Strömen dazukommt. */
  async function zaehle(ms) {
    const a = anfragen.length, s = neueStroeme;
    await schlaf(ms);
    return { anfragen: anfragen.slice(a), neu: neueStroeme - s };
  }
  const verdecken = v => js(`__verdecken(${v})`);
  // Für die Ströme der alten Seite meldet Chrome beim Seitenwechsel nicht immer ein Ende: sie sterben mit ihr
  const laden = async (u = url) => { stroeme.clear(); await cdp("Page.navigate", { url: u }); await schlaf(1500); };
  /** Verdeckt, bis die App schläft und das Laufende durch ist. */
  const einschlafen = async () => { await verdecken(true); await schlaf(SCHLAF + 800); };
  async function aufwachen() {
    await js("window.__blitz = []");
    const a = anfragen.length, s = neueStroeme;
    await verdecken(false);
    await js('window.dispatchEvent(new PageTransitionEvent("pageshow", { persisted: true }))');
    await schlaf(1800);
    return { anfragen: anfragen.slice(a), neu: neueStroeme - s, offen: await offene(), netzOffen: stroeme.size, blitz: await js("window.__blitz.length") };
  }

  const aus = {};
  await laden();
  // Kurz verdeckt: alles bleibt
  await verdecken(true); await schlaf(SCHLAF / 3); await verdecken(false);
  aus.kurz = { ...(await zaehle(SCHLAF + 500)), offen: await offene() };
  // Lange verdeckt, Seite für Seite: Strom zu, keine Anfrage mehr
  aus.lang = {};
  aus.wieder = {};
  for (const s of seiten.split(",")) {
    await js(`location.hash = "#/${s}"`); await schlaf(1200);
    await einschlafen();
    aus.lang[s] = { offen: await offene(), netzOffen: stroeme.size, ...(await zaehle(4500)) };
    aus.wieder[s] = await aufwachen();
  }
  await js('location.hash = "#/maschine"'); await schlaf(1200);
  // iPhone: Die verdeckte Seite friert samt Uhr ein. Zurück mit altem Stand, ehe die 60 s abgelaufen sind
  await verdecken(true);
  await js('import("/app.js").then(m => { m.S.sse.close(); m.S.empfangen -= 600000; })');
  // Antwort erst nach 1,2 s wie über ein schwaches WLAN: sonst ist der neue Stand da, ehe ein Band gezeichnet würde
  const netz = ms => cdp("Network.emulateNetworkConditions", { offline: false, latency: ms, downloadThroughput: -1, uploadThroughput: -1 });
  await netz(1200);
  aus.eingefroren = await aufwachen();
  await netz(0);
  // Ein später Fehler des alten Stroms im Schlaf weckt nichts
  await js("window.__alt = window.__es.at(-1)");
  await einschlafen();
  await js("window.__alt.onerror?.(new Event('error'))");
  aus.spaet = { ...(await zaehle(6000)), offen: await offene() };
  await aufwachen();
  // Abgelehnter Strom (alle Plätze belegt): Abfrage und neuer Versuch nach 5 s, beides darf im Schlaf nicht laufen
  const ablehnen = "{ const e = window.__es.at(-1); e.close(); e.onerror(new Event('error')); }";
  await js(ablehnen);
  aus.abfrage = await zaehle(1500);
  await einschlafen();
  aus.abgelehnt = { ...(await zaehle(6000)), offen: await offene() };
  aus.abgelehntWieder = await aufwachen();
  // Aufwachen, bevor der neue Versuch fällig ist: kein zweiter Strom hinterher
  await js(ablehnen);
  await einschlafen();
  const s0 = neueStroeme;
  await aufwachen();
  await schlaf(5000);
  aus.frueh = { neu: neueStroeme - s0, offen: await offene() };
  // pagehide schließt sofort, pageshow verbindet sofort
  await js('window.dispatchEvent(new PageTransitionEvent("pagehide", { persisted: true }))');
  await schlaf(200);
  aus.pagehide = { offen: await offene() };
  const s1 = neueStroeme;
  await js('window.dispatchEvent(new PageTransitionEvent("pageshow", { persisted: true }))');
  await schlaf(800);
  aus.pageshow = { offen: await offene(), neu: neueStroeme - s1 };
  // Schon im Hintergrund geöffnet
  await laden(url + "?verdeckt");
  await schlaf(SCHLAF);
  aus.hintergrund = { offen: await offene(), netzOffen: stroeme.size, ...(await zaehle(4500)) };
  aus.hintergrundWieder = await aufwachen();
  // ESP nicht erreichbar: auch der Neuversuch beim Start ruht, nach dem Aufwachen läuft er weiter
  await cdp("Network.setBlockedURLs", { urls: ["*/api/v1/vertrag*"] });
  await laden();
  await einschlafen();
  aus.start = await zaehle(7000);
  await cdp("Network.setBlockedURLs", { urls: [] });
  const s2 = neueStroeme;
  await verdecken(false);
  await schlaf(3000);
  aus.startWieder = { offen: await offene(), neu: neueStroeme - s2 };
  aus.fehler = fehler;
  console.log(JSON.stringify(aus));
} finally {
  try { ws?.close(); } catch { /* egal */ }
  proc.kill();
}
