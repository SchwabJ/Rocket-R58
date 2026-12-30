// Sprache auf der Seite Region und Automatik der Mühle ohne Steckdose, in einem Chrome ohne Fenster.
// Aufruf: node region_muehle_cdp.mjs <Adresse> <Chrome> <leerer Profilordner>.
import { spawn } from "node:child_process";
import { existsSync, readFileSync } from "node:fs";

const [url, chrome, profil] = process.argv.slice(2);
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
  const warte = async (code, was) => { for (let i = 0; i < 150; i++) { if (await js(code)) return true; await schlaf(200); } fehler.push("kommt nicht: " + was + " | " + await js(`location.hash + " " + document.getElementById("inhalt").textContent.slice(0, 200) + " | " + document.getElementById("baender").textContent.slice(0, 120)`)); return false; };
  const lage = name => js(`fetch("/api/v1/sim", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ aktion: "lage", name: "${name}" }) }).then(r => r.status)`);
  const hole = pfad => js(`fetch("${pfad}").then(r => r.json())`);

  // Mitschreiben, ob die App selbst ans Display schreibt (das macht der ESP). test.lage stellt zustand.sprache_display nach,
  // das der Simulator nicht meldet. Beides liegt in sessionStorage, die App lädt beim Sprachwechsel neu
  await cdp("Runtime.enable"); await cdp("Page.enable");
  await cdp("Page.addScriptToEvaluateOnNewDocument", { source: `
    const echt = window.fetch;
    // Der Zustand kommt absichtlich spät: So steht die Seite beim Direktaufruf, bevor der Regelrechner bekannt ist (wie am ESP möglich)
    const spaet = new Promise(r => setTimeout(r, 2500));
    const hoeren = EventSource.prototype.addEventListener;
    const mitLage = e => { const l = sessionStorage.getItem("test.lage");
      return l ? new MessageEvent("zustand", { data: JSON.stringify({ ...JSON.parse(e.data), sprache_display: l }) }) : e; };
    EventSource.prototype.addEventListener = function (art, f) { hoeren.call(this, art, art === "zustand" ? e => spaet.then(() => f(mitLage(e))) : f); };
    window.fetch = async (ziel, opt) => {
      if (String(ziel).includes("/api/v1/zustand")) await spaet;
      if (String(ziel).includes("/platine/anzeige/roh")) sessionStorage.setItem("test.roh", 1 + Number(sessionStorage.getItem("test.roh")));
      return echt(ziel, opt);
    };` });
  await cdp("Emulation.setDeviceMetricsOverride", { width: 390, height: 844, deviceScaleFactor: 1, mobile: true });
  await cdp("Page.navigate", { url });
  await schlaf(1500);

  const aus = {};
  await lage("bereit");
  await cdp("Page.navigate", { url: "about:blank" }); await schlaf(300);   // sonst wäre es nur ein Sprung im Dokument
  await cdp("Page.navigate", { url: url + "#/region" });   // Direktaufruf: die Seite muss selbst nachladen
  const knopf = w => `document.querySelector('#inhalt [data-einst-wahl="sprache"][data-wert="${w}"]')`;
  await warte(`!!${knopf(1)}`, "Sprache auf Region");
  const stand = () => js(`({ gesperrt: [...document.querySelectorAll('#inhalt [data-einst-wahl="sprache"]')].map(b => b.disabled),
    text: document.querySelector("#ez-sprache")?.textContent || "", an: document.querySelector('#inhalt [data-einst-wahl="sprache"].an')?.dataset.wert || null })`);
  const gespeichert = () => hole("/api/v1/regel/einstellungen/sprache").then(e => e.wert);
  const roh = () => js(`Number(sessionStorage.getItem("test.roh"))`);
  const tippen = async w => {
    await js(`${knopf(w)}?.click()`);
    await schlaf(6000);   // speichern, nächster Zustand, ggf. neu laden in der neuen Sprache
    await warte(`!!${knopf(w)}`, "Region nach dem Umstellen");
    return { gespeichert: await gespeichert(), roh: await roh(), sprache: await js("document.documentElement.lang") };
  };
  const hinweisBei = async lage => {
    await js(`sessionStorage.setItem("test.lage", "${lage}")`);
    await schlaf(2500);
    return js(`document.querySelector('#inhalt [role="status"]')?.textContent || ""`);
  };
  aus.bereit = await stand();
  aus.bereitGetippt = await tippen(1);
  await lage("standby");
  await warte(`${knopf(1)}?.disabled === false`, "im Standby frei");
  aus.standby = await stand();
  aus.gewaehlt = await tippen(1);
  aus.zurueck = await tippen(2);
  aus.hinweise = {};
  for (const lage of ["wartet", "laeuft", "satz_anders", "fertig"]) aus.hinweise[lage] = await hinweisBei(lage);
  await js(`sessionStorage.removeItem("test.lage")`);

  // Mühle ohne Steckdose: Automatik steht da und lässt sich speichern
  await cdp("Page.navigate", { url: url + "#/muehle" });
  await warte(`!!document.querySelector('#inhalt [data-regel-setzen="muehle.einschalten"]')`, "Automatik der Mühle");
  aus.muehle = await js(`({ waehlbar: [...document.querySelectorAll('#inhalt [data-regel-setzen="muehle.einschalten"]')].map(b => b.dataset.wert),
    ausschalten: !!document.querySelector('#inhalt [data-regel-setzen="muehle.aus_mit_standby"]') })`);
  aus.muehle.vorher = await hole("/api/v1/regeln").then(r => r["muehle.einschalten"]);
  await js(`document.querySelector('#inhalt [data-regel-setzen="muehle.einschalten"][data-wert="maschine"]')?.click()`);
  await schlaf(1200);
  aus.muehle.ausVorher = await hole("/api/v1/regeln").then(r => r["muehle.aus_mit_standby"] ?? null);
  await js(`document.querySelector('#inhalt [data-regel-setzen="muehle.aus_mit_standby"]')?.click()`);
  await schlaf(1200);
  aus.muehle.ausNachher = await hole("/api/v1/regeln").then(r => r["muehle.aus_mit_standby"] ?? null);
  aus.muehle.nachher = await hole("/api/v1/regeln").then(r => r["muehle.einschalten"]);
  // Die Zeit, um die sie nach dem Wiegen weiterläuft, steht nur bei „Nur zum Mahlen“ zur Wahl
  const gewaehlt = w => `document.querySelector('#inhalt [data-regel-setzen="muehle.einschalten"][data-wert="${w}"]')?.getAttribute("aria-pressed") === "true"`;
  const nachlaufZeile = () => js(`!!document.querySelector('#inhalt [data-regel="muehle.nachlauf_s"]')`);
  await js(`document.querySelector('#inhalt [data-regel-setzen="muehle.einschalten"][data-wert="bedarf"]')?.click()`);
  await warte(`!!document.querySelector('#inhalt [data-regel="muehle.nachlauf_s"]')`, "Nachlaufen bei „Nur zum Mahlen“");
  aus.muehle.nachlauf = await hole("/api/v1/regeln").then(r => r["muehle.nachlauf_s"] ?? null);
  await js(`document.querySelector('#inhalt [data-regel-setzen="muehle.einschalten"][data-wert="hand"]')?.click()`);
  await warte(gewaehlt("hand"), "auswahl „Von Hand“");
  aus.muehle.nachlaufBeiHand = await nachlaufZeile();
  aus.muehle.eingerichtet = await hole("/api/v1/muehle").then(r => r.eingerichtet);
  aus.fehler = fehler;
  console.log(JSON.stringify(aus));
} finally {
  try { ws?.close(); } catch { /* egal */ }
  proc.kill();
}
