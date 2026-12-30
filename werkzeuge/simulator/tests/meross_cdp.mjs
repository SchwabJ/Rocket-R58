// Klickweg Mühle in einem Chrome ohne Fenster: Meross-Steckdose anlernen, danach der Schlüssel von Hand, zuletzt Matter.
// Aufruf: node meross_cdp.mjs <Adresse> <Chrome> <leerer Profilordner> [Ordner für Bilder]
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
  const offen = new Map(), fehler = [], adressen = [];
  ws.onmessage = e => {
    const m = JSON.parse(e.data);
    if (m.id) { offen.get(m.id)?.(m); offen.delete(m.id); return; }
    if (m.method === "Runtime.exceptionThrown") fehler.push(m.params.exceptionDetails.exception?.description || m.params.exceptionDetails.text);
    if (m.method === "Network.requestWillBeSent") adressen.push(m.params.request.url);
  };
  const cdp = (method, params = {}) => new Promise((r, f) => { const id = ++nr; offen.set(id, m => m.error ? f(new Error(method + ": " + m.error.message)) : r(m.result)); ws.send(JSON.stringify({ id, method, params })); });
  const js = async code => {
    const r = await cdp("Runtime.evaluate", { expression: code, awaitPromise: true, returnByValue: true });
    if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description || r.exceptionDetails.text);
    return r.result.value;
  };
  const warte = async (code, was) => { for (let i = 0; i < 150; i++) { if (await js(code)) return true; await schlaf(200); } fehler.push("kommt nicht: " + was + " | " + await js(`(document.querySelector(".blatt") || document.getElementById("inhalt")).innerText.slice(0, 400)`)); return false; };
  // Ein geschlossenes Blatt fährt noch aus (bewegung.js) und steht so lange neben dem neuen
  const klick = q => js(`(() => { const e = document.querySelector(${JSON.stringify(q)}); e?.click(); return !!e; })()`);
  const tippen = (q, text) => js(`(() => { const e = document.querySelector(${JSON.stringify(q)}); e.value = ${JSON.stringify(text)}; e.dispatchEvent(new Event("input", { bubbles: true })); })()`);
  const blatt = () => js(`document.querySelector(".blatt")?.textContent || ""`);
  const hinweis = () => js(`document.querySelector(".blatt .hinweis")?.textContent || ""`);
  const muehle = () => js(`fetch("/api/v1/muehle").then(r => r.json())`);
  const senden = k => js(`fetch("/api/v1/muehle", { method: "POST", headers: { "Content-Type": "application/json" }, body: ${JSON.stringify(JSON.stringify(k))} }).then(r => r.status)`);
  const bild = async (name, zu) => {   // zu: worauf gescrollt wird
    if (!bilder) return;
    for (const [b, h] of [[390, 844], [1460, 900]]) {
      await cdp("Emulation.setDeviceMetricsOverride", { width: b, height: h, deviceScaleFactor: b < 500 ? 2 : 1, mobile: b < 500 });
      if (zu) await js(`document.querySelector(${JSON.stringify(zu)})?.scrollIntoView({ block: "center" })`);
      await schlaf(500);
      writeFileSync(`${bilder}/${name}_${b}.png`, Buffer.from((await cdp("Page.captureScreenshot", { format: "png" })).data, "base64"));
    }
    await cdp("Emulation.setDeviceMetricsOverride", { width: 390, height: 844, deviceScaleFactor: 1, mobile: true });
  };
  const seite = async () => { await cdp("Page.navigate", { url: "about:blank" }); await schlaf(200); await cdp("Page.navigate", { url: url + "#/muehle" }); await warte(`!!document.querySelector("[data-suchen]")`, "Seite Mühle"); };

  await cdp("Runtime.enable"); await cdp("Page.enable"); await cdp("Network.enable");
  await cdp("Emulation.setDeviceMetricsOverride", { width: 390, height: 844, deviceScaleFactor: 1, mobile: true });
  const aus = {};
  await seite();
  await bild("1_vorher");
  await klick("[data-suchen]");
  await warte(`document.querySelectorAll('[data-fund][data-typ="meross"]').length === 2`, "stumme Meross-Dosen als Treffer");
  aus.treffer = await js(`[...document.querySelectorAll('[data-fund][data-typ="meross"]')].map(e => e.innerText)`);
  await js(`document.querySelector("[data-fund]").scrollIntoView({ block: "center" })`);
  await bild("2_treffer");

  // Erster Weg: ohne Konto anlernen
  const start = () => klick('.blatt [data-b="start"]');
  const hinweisDa = was => warte(`!!document.querySelector(".blatt .hinweis").textContent`, was);
  await klick('[data-fund="192.0.2.63"]');
  await warte(`!!document.querySelector('.blatt [data-b="start"]')`, "Blatt Steckdose anlernen");
  aus.anlernBlatt = await blatt();
  await bild("a1_bereit");
  await klick(".blatt [data-info]");
  await warte(`document.querySelectorAll(".blatt").length === 2`, "Erklärung");
  aus.anlernInfo = await js(`[...document.querySelectorAll(".blatt")].at(-1).textContent`);
  await bild("a2_info");
  await js(`[...document.querySelectorAll('.blatt [data-b="zu"]')].at(-1).click()`);
  await senden({ aktion: "sim_anlernen", netze: [] });
  await start();
  await warte(`!!document.querySelector(".blatt .dreh")`, "sucht");
  await bild("a3_sucht");
  await hinweisDa("keine Steckdose");
  aus.keineDose = await hinweis();
  await bild("a4_keine");
  await klick('.blatt [data-b="name"]');
  await tippen("#ma-netz", "FRITZ!Box");
  await start();
  await hinweisDa("falscher Name");
  aus.falscherName = await hinweis();
  await senden({ aktion: "sim_anlernen", netze: ["Meross_SW_C3D4", "Meross_SW_A1B2"], ergebnis: "wlan_fehlt" });
  await klick('.blatt [data-b="zu"]');
  await warte(`!document.querySelector(".blatt")`, "Blatt zu");
  await klick("[data-anlernen]");
  await start();
  await warte(`document.querySelectorAll('.blatt [data-b="netz"]').length === 2`, "zwei Steckdosen");
  aus.anlernWahl = await blatt();
  await bild("a5_wahl");
  await klick('.blatt [data-netz="Meross_SW_C3D4"]');
  await hinweisDa("WLAN fehlt");
  aus.wlanFehlt = await hinweis();
  aus.nichtsVeraendert = (await muehle()).eingerichtet === false;
  await bild("a6_wlan_fehlt");
  await senden({ aktion: "sim_anlernen", ergebnis: "nicht_gefunden" });
  await start();
  await warte(`document.querySelector(".blatt").textContent.includes("nicht erreichbar")`, "Einrichten");
  await schlaf(2500);
  aus.fort = await js(`fetch("/api/v1/muehle").then(() => false, () => true)`);
  aus.fortBlatt = await blatt();
  await bild("a7_fort");
  await warte(`!!document.querySelector('.blatt [data-b="suchen"]')`, "noch einmal suchen");
  aus.nichtGefunden = await hinweis();
  await bild("a8_nicht_gefunden");
  await senden({ aktion: "sim_anlernen" });
  await klick('.blatt [data-b="suchen"]');
  await warte(`document.querySelector(".blatt .dreh")`, "findet");
  await bild("a9_findet");
  await warte(`!document.querySelector(".blatt")`, "angelernt");
  aus.anlernToast = await js(`document.getElementById("toast").textContent`);
  await schlaf(500);
  aus.angelernt = await muehle();
  await js("scrollTo(0, 0)"); await bild("a10_fertig");
  await senden({ aktion: "entfernen" });
  await seite();

  // Zweiter Weg: Schlüssel von Hand, aus dem Blatt mit der angetippten Adresse
  await klick('[data-fund="192.0.2.60"]');
  await klick('.blatt [data-b="hand"]');
  await warte(`!!document.querySelector("#m-schluessel") && !document.querySelector(".blatt")`, "Formular von Hand");
  aus.handAdresse = await js(`document.querySelector("#m-adresse").value`);
  await seite();
  await klick("[data-hand]");
  await warte(`!!document.querySelector("#m-schluessel")`, "Formular von Hand ohne Adresse");
  await bild("10_von_hand", '[data-teil="form"]');
  await tippen("#m-adresse", "192.0.2.60"); await tippen("#m-schluessel", "vonhand");
  await klick("[data-speichern]");
  await schlaf(800);
  aus.vonHand = await muehle();

  // Matter: Code mit Prüfziffer, Fehler, koppeln, entfernen. Ersetzt die eingerichtete Steckdose erst, wenn es geklappt hat
  const form = () => js(`document.querySelector('[data-teil="form"]')?.innerText || ""`);
  const falsch = () => js(`document.querySelector(".form-hinweis")?.textContent || ""`);
  const koppeln = async code => { await tippen("#m-code", code); await klick("[data-koppeln]"); };
  await klick("[data-aendern]"); await klick('[data-form-typ="matter"]');
  await warte(`!!document.querySelector("#m-code")`, "Feld für den Kopplungscode");
  await bild("11_matter", '[data-teil="form"]');
  await js(`document.querySelector('[data-teil="form"] h2 button').click()`); await schlaf(300);
  aus.matterInfo = await blatt();
  await bild("12_matter_info");
  await klick('.blatt [data-b="zu"]'); await schlaf(500);
  const vorher = adressen.length;
  await koppeln("3497-011-2333"); await schlaf(200);
  aus.matterPruefziffer = { text: await falsch(), gefragt: adressen.slice(vorher).filter(a => a.endsWith("/muehle")).length };
  await koppeln("1123-456-7898");
  await warte(`!!document.querySelector("[data-koppeln-abbrechen]")`, "Verlauf");
  aus.matterVerlauf = await form();
  await bild("13_matter_verlauf", '[data-teil="form"]');
  await warte(`!!document.querySelector(".form-hinweis")?.textContent`, "nicht gefunden");
  aus.matterNichtDa = { text: await falsch(), code: await js(`document.querySelector("#m-code").value`), typ: (await muehle()).typ };
  await bild("14_matter_nicht_gefunden", '[data-teil="form"]');
  await koppeln("41234567897"); await schlaf(400);
  aus.matterSpeicher = await falsch();
  await koppeln("21234567890");
  await warte(`!!document.querySelector("[data-koppeln-abbrechen]")`, "Verlauf zum Abbrechen");
  await klick("[data-koppeln-abbrechen]");
  await warte(`!!document.querySelector("#m-code")`, "Feld nach dem Abbrechen");
  aus.matterAbgebrochen = { text: await falsch(), laeuft: (await muehle()).matter.laeuft };
  await koppeln("0123 456 7895");
  await warte(`document.querySelector('[data-teil="oben"]').innerText.includes("P110M")`, "gekoppelt");
  aus.matterFertig = await muehle();
  aus.matterToast = await js(`document.querySelector(".toast")?.textContent || document.body.innerText.match(/Steckdose gekoppelt/)?.[0] || ""`);
  await schlaf(300);
  await bild("15_matter_gekoppelt");
  await klick("[data-aendern]"); await schlaf(300);
  aus.matterOffen = { feld: await js(`!!document.querySelector("#m-code")`), entfernen: await js(`!!document.querySelector("[data-entfernen]")`) };
  await bild("16_matter_offen", '[data-teil="form"]');
  await klick("[data-entfernen]"); await schlaf(300); await klick('.blatt [data-b="weg"]');
  await warte(`!document.querySelector("[data-aendern]")`, "entfernt");
  aus.matterMessung = (await muehle()).matter.messung;
  aus.matterWeg = (await muehle()).eingerichtet;

  aus.inAdressen = adressen.some(a => /vonhand|123|3497/.test(a.replace(url, "")));
  aus.fehler = fehler;
  console.log(JSON.stringify(aus));
} finally {
  try { ws?.close(); } catch { /* egal */ }
  proc.kill();
}
