// Misst den Tabwechsel der Web-App in einem Chrome ohne Fenster (Chrome DevTools Protocol, keine Pakete nötig).
// Aufruf: node tabs_cdp.mjs <Adresse> <Chrome> <leerer Profilordner> [Verzögerung in ms]. Ausgabe: ein JSON-Objekt.
import { spawn } from "node:child_process";
import { existsSync, readFileSync } from "node:fs";

const [url, chrome, profil, ms = "300"] = process.argv.slice(2);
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
  const offen = new Map(), fehler = [], anfragen = [], laufend = new Map();
  ws.onmessage = e => {
    const m = JSON.parse(e.data);
    if (m.id) { offen.get(m.id)?.(m); offen.delete(m.id); return; }
    const p = m.params;
    if (m.method === "Network.requestWillBeSent") {
      const pfad = new URL(p.request.url).pathname;
      if (pfad.startsWith("/api/v1/ereignisse") || p.request.url.startsWith("data:")) return;
      anfragen.push(pfad); laufend.set(p.requestId, pfad);
    }
    if (m.method === "Network.loadingFinished" || m.method === "Network.loadingFailed") laufend.delete(p.requestId);
    if (m.method === "Runtime.exceptionThrown") fehler.push(p.exceptionDetails.exception?.description || p.exceptionDetails.text);
    if (m.method === "Runtime.consoleAPICalled" && p.type === "error") fehler.push(p.args.map(a => a.description || a.value).join(" "));
  };
  const cdp = (method, params = {}) => new Promise((r, f) => { const id = ++nr; offen.set(id, m => m.error ? f(new Error(method + ": " + m.error.message)) : r(m.result)); ws.send(JSON.stringify({ id, method, params })); });
  const js = async code => {
    const r = await cdp("Runtime.evaluate", { expression: code, awaitPromise: true, returnByValue: true });
    if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description || r.exceptionDetails.text);
    return r.result.value;
  };
  await cdp("Runtime.enable"); await cdp("Network.enable"); await cdp("Page.enable");
  await cdp("Emulation.setDeviceMetricsOverride", { width: 390, height: 640, deviceScaleFactor: 1, mobile: true });
  // Laufende Intervalle und Hörer an window/document mitzählen
  await cdp("Page.addScriptToEvaluateOnNewDocument", { source: `
    const I = new Set(); const si = setInterval, ci = clearInterval;
    window.setInterval = (...a) => { const i = si(...a); I.add(i); return i; };
    window.clearInterval = i => { I.delete(i); ci(i); };
    const H = []; const add = EventTarget.prototype.addEventListener, rem = EventTarget.prototype.removeEventListener;
    const zaehlt = t => t === window || t === document || t === document.body;
    EventTarget.prototype.addEventListener = function (art, f, o) { const c = typeof o === "boolean" ? o : !!o?.capture;
      if (zaehlt(this) && f && !H.some(h => h[0] === this && h[1] === art && h[2] === f && h[3] === c)) H.push([this, art, f, c]); return add.call(this, art, f, o); };
    EventTarget.prototype.removeEventListener = function (art, f, o) { const c = typeof o === "boolean" ? o : !!o?.capture;
      const i = H.findIndex(h => h[0] === this && h[1] === art && h[2] === f && h[3] === c); if (i >= 0) H.splice(i, 1); return rem.call(this, art, f, o); };
    window.__zahlen = async () => ({ intervalle: I.size, hoerer: H.length, zustandsHoerer: (await import("/app.js")).S.hoerer.size,
      ereignisHoerer: (await import("/app.js")).S.ereignisHoerer.size, elemente: document.getElementsByTagName("*").length });
  ` });
  await cdp("Network.emulateNetworkConditions", { offline: false, latency: Number(ms), downloadThroughput: -1, uploadThroughput: -1 });

  /** Bis seit „stille“ ms keine Anfrage mehr läuft und nichts mehr „Lädt“. */
  async function ruhig(stille = 600, hoechstens = 20000) {
    const start = Date.now(); let seit = Date.now(), n = anfragen.length;
    while (Date.now() - start < hoechstens) {
      await schlaf(50);
      if (laufend.size || anfragen.length !== n) { seit = Date.now(); n = anfragen.length; continue; }
      if (Date.now() - seit >= stille) return;
    }
    throw new Error("kommt nicht zur Ruhe: " + [...laufend.values()]);
  }
  // Jedes Bild ab dem Tipp festhalten: Was ist zu sehen?
  const AUFNAHME = `window.__b = []; { const t0 = performance.now(), m = document.getElementById("inhalt");
    const alt = m.lastElementChild; const bild = () => { const t = m.innerText; window.__b.push({ neu: m.lastElementChild !== alt, t: Math.round(performance.now() - t0), h1: m.querySelector("h1, .held-titel")?.textContent || "",
      lade: /Lädt|Verbinde/.test(t), laenge: t.length, y: Math.round(scrollY) }); if (performance.now() - t0 < 4000) requestAnimationFrame(bild); };
    requestAnimationFrame(bild); }`;
  async function wechsel(tat) {
    const vorher = anfragen.length;
    await js(AUFNAHME + tat);
    await schlaf(4100);
    await ruhig();
    let bilder = await js("window.__b");
    // Bis die App auf den Tipp reagiert (hashchange kommt als eigene Aufgabe), steht noch die vorige Seite da: zählt nicht
    const ab = bilder.findIndex(b => b.neu);
    const gewartet_ms = ab < 0 ? 0 : bilder[ab].t;
    if (ab > 0) bilder = bilder.slice(ab);
    const ende = bilder[bilder.length - 1];
    // „fertig“: ab diesem Bild ändert sich die Textlänge um höchstens 3 % und nichts lädt mehr
    let i = bilder.length - 1;
    while (i > 0 && !bilder[i - 1].lade && Math.abs(bilder[i - 1].laenge - ende.laenge) <= ende.laenge * 0.03) i--;
    return { gewartet_ms, anfragen: anfragen.slice(vorher), fertig_ms: bilder[i].t, erstes: bilder[0], ende,
      ladeBilder: bilder.filter(b => b.lade).length, minLaenge: Math.min(...bilder.map(b => b.laenge)) };
  }
  const tipp = id => `document.querySelector('#reiter a[href="#/${id}"]').click();`;

  await cdp("Page.navigate", { url });
  await schlaf(1500); await ruhig(1500);
  await js("window.__marke = 1; window.__links = [...document.querySelectorAll('#reiter a')];");
  const aus = { erst: {}, wieder: {}, y: {} };
  for (const id of ["kaffee", "verlauf", "einstellungen", "maschine"]) aus.erst[id] = await wechsel(tipp(id));
  // Je Tab ein eigener Bildlauf
  const tabs = ["maschine", "kaffee", "verlauf", "einstellungen"];
  let soll = 60;
  for (const id of tabs) { await js(tipp(id)); await schlaf(900); await ruhig(); aus.y[id] = await js(`scrollTo(0, ${soll}); Math.round(scrollY)`); soll += 40; }
  for (const id of tabs) aus.wieder[id] = await wechsel(tipp(id));
  aus.zurueck = await wechsel("history.back();");        // von Einstellungen nach Verlauf
  aus.vor = await wechsel("history.forward();");
  // Tipp auf den aktiven Tab: nach oben, keine neue Seite
  await js("scrollTo(0, 120)");
  aus.aktiv = await wechsel(tipp("einstellungen"));
  // Von der Unterseite über den Tab zur Hauptseite, und zurück per Pfeil
  await js('location.hash = "#/wlan"'); await schlaf(900); await ruhig();
  aus.unterseite = await wechsel(tipp("einstellungen"));
  // Die Markierung in der Leiste gleitet (Bewegung von der alten zur neuen Stelle)
  await js(tipp("maschine")); await schlaf(900); await ruhig();
  aus.gleitet = await js(tipp("verlauf") + `new Promise(r => setTimeout(() => r(document.querySelector("#reiter > .linse").getAnimations()
    .map(a => a.effect.getKeyframes().map(k => k.transform))), 60))`);
  await ruhig();
  aus.linksBleiben = await js("window.__links.every(a => a.isConnected)");
  // 50 Wechsel: erst ruhig, dann so schnell, dass jede Seite mitten im Laden verlassen wird
  const stand = async () => { await js(tipp("maschine")); await schlaf(1500); await ruhig(1500); return js("__zahlen()"); };
  for (const id of tabs) { await js(tipp(id)); await schlaf(900); await ruhig(); }
  aus.vor50 = await stand();
  for (let i = 0; i < 24; i++) { await js(tipp(tabs[(i + 1) % 4])); await schlaf(700); }
  for (let i = 0; i < 26; i++) { await js(tipp(tabs[(i + 1) % 4])); await schlaf(60 + (i % 5) * 90); }
  await ruhig(1500);
  aus.nach50 = await stand();
  aus.keinNeuladen = await js("window.__marke === 1");
  // Frisch geladen auf „Maschine“, sofort weg und zurück, während sie noch lädt: Ein geöffnetes Blatt bleibt offen
  await cdp("Page.reload"); await schlaf(100);
  const warte = async code => { for (let i = 0; i < 200; i++) { if (await js(code).catch(() => false)) return true; await schlaf(20); } return false; };
  await warte('!!document.querySelector("[data-soll-blatt]")');
  await js(tipp("kaffee")); await schlaf(30); await js(tipp("maschine"));
  await warte('!!document.querySelector("#inhalt [data-soll-blatt]")');
  await js('document.querySelector("#inhalt [data-soll-blatt]").click()');
  const offenBlatt = 'document.querySelectorAll(".blatt-grund:not(.geht)").length === 1';
  aus.blatt = [await js(offenBlatt)];
  await schlaf(3000); await ruhig();
  aus.blatt.push(await js(offenBlatt));
  aus.fehler = fehler;
  console.log(JSON.stringify(aus));
} finally {
  try { ws?.close(); } catch { /* egal */ }
  proc.kill();
}
