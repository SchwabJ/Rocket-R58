// Kasten „Nach dem letzten Kaffee“ (test_web_pause.py), Chrome ohne Fenster bei 390 × 844.
// Aufruf: node pause_cdp.mjs <Port> <Chrome> <leerer Ordner> [Ordner für Bildschirmfotos]. Ausgabe: ein JSON-Objekt.
import { spawn } from "node:child_process";
import { existsSync, readFileSync, writeFileSync } from "node:fs";

const [hafen, chrome, ordner, bilder] = process.argv.slice(2);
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
  const bis = async (code, ms = 30000) => { for (let i = 0; i < ms / 100; i++) { if (await js(code)) return true; await schlaf(100); } return false; };
  const muss = async (code, ms) => { if (!await bis(code, ms)) throw new Error(`kam nicht: ${code}\n${fehler.join("\n")}\n${await js('location.hash + " " + document.querySelector("#inhalt")?.innerText.slice(0, 700)')}\n${JSON.stringify((await get("/api/v1/logbuch?anzahl=2")).eintraege)}`); };
  const foto = async (name, breite = 390, hoehe = 844) => {
    if (!bilder) return;
    await cdp("Emulation.setDeviceMetricsOverride", { width: breite, height: hoehe, deviceScaleFactor: breite < 600 ? 2 : 1, mobile: breite < 600 });
    await schlaf(500);
    writeFileSync(`${bilder}/${name}_${breite}.png`, Buffer.from((await cdp("Page.captureScreenshot")).data, "base64"));
    await cdp("Emulation.setDeviceMetricsOverride", { width: 390, height: 844, deviceScaleFactor: 2, mobile: true });
  };
  const beide = async name => { await foto(name); await foto(name, 1460, 900); };
  const klick = async sel => { await muss(`!!document.querySelector(${JSON.stringify(sel)})`); await js(`document.querySelector(${JSON.stringify(sel)}).click()`); await schlaf(350); };
  const aus = {};
  const schicken = (pfad, k) => js(`fetch(${JSON.stringify("/api/v1/" + pfad)}, { method: "PUT", headers: { "Content-Type": "application/json" }, body: ${JSON.stringify(JSON.stringify(k))} }).then(r => r.json())`);
  const werte = async () => { const m = Object.fromEntries((await get("/api/v1/regel/einstellungen")).einstellungen.map(e => [e.name, e.wert])); return [m.eco_an, m.eco_nach_min, m.auto_standby_min]; };
  const zeile = id => js(`document.querySelector("#ez-${id}").innerText.replace(/\\s*\\n\\s*/g, "|")`);
  const teile = () => js(`[...document.querySelectorAll("#inhalt .pause-bild .balken2-text > span")].map(s => s.innerText.trim().replace(/\\s*\\n\\s*/g, "|"))`);
  const standby = async (n, r) => { for (let i = 0; i < n; i++) { await js(`document.querySelector('[data-standby-nach][data-r="${r}"]').click()`); await schlaf(40); } await schlaf(2500); };

  await cdp("Page.navigate", { url: url + "#/temperaturen" });
  await muss(`!!document.querySelector("#inhalt h2")`);
  await schicken("regel/einstellungen/eco_an", { wert: 1 }); await schicken("regel/einstellungen/eco_nach_min", { wert: 30 }); await schicken("regel/einstellungen/auto_standby_min", { wert: 90 });
  await schicken("regeln", { "leerlauf.absenken_nach_min": 30, "leerlauf.standby_nach_min": 45, "leerlauf.abgesenkt_kaffee_c": 90 });
  await cdp("Page.reload");
  await muss(`/30.min/.test(document.querySelector("#ez-eco_nach_min")?.innerText || "")`, 15000);
  aus.kuerzeste = await js(`document.querySelector("#ez-eco_nach_min .wertfeld").innerText`);
  await standby(6, 1);
  aus.gestellt = await werte();
  aus.esp = (await get("/api/v1/regeln"))["leerlauf.standby_nach_min"];
  aus.bild = await teile();
  await js(`document.querySelector(".pause-bild").scrollIntoView({ block: "center" })`);
  await beide("pause");
  await klick('[data-hebel-weckt]');
  await schlaf(1500);
  aus.hebelAus = await werte();
  await klick('[data-hebel-weckt]');
  await schicken("regeln", { "leerlauf.absenken_nach_min": 60 });
  await cdp("Page.reload");
  await muss(`/vorher/.test(document.querySelector("#inhalt")?.innerText || "")`, 15000);
  aus.zuSpaet = await js(`document.querySelector("#inhalt").innerText`);
  aus.bildZuSpaet = await teile();
  await js(`document.querySelector(".pause-bild").scrollIntoView({ block: "center" })`);
  await foto("pause_zu_spaet");
  await standby(12, -1);
  aus.aus = await werte();
  aus.ausText = await js(`document.querySelector("#inhalt").innerText`);
  await standby(1, 1);
  aus.wiederAn = await werte();
  // Nur die Zeit nach dem letzten Bezug steht: Ohne „Hebel weckt“ muss der Standby trotzdem bleiben
  await schicken("regel/einstellungen/eco_an", { wert: 1 }); await schicken("regel/einstellungen/eco_nach_min", { wert: 60 }); await schicken("regel/einstellungen/auto_standby_min", { wert: 0 });
  await cdp("Page.reload");
  await muss(`/60.min/.test(document.querySelector("#ez-eco_nach_min")?.innerText || "")`, 15000);
  await klick('[data-hebel-weckt]');
  await schlaf(2500);
  aus.nurEco = await werte();
  // Die Hauptplatine nimmt nichts an: Die Zeit im ESP muss stehen bleiben, sonst ginge die Maschine gar nicht mehr in Standby
  await schicken("regeln", { "leerlauf.standby_nach_min": 45 });
  await cdp("Page.reload");
  await muss(`/45.min/.test(document.querySelector("#ez-eco_nach_min")?.innerText || "")`, 15000);
  await js(`{ const echt = window.fetch; window.fetch = (u, o) => o?.method === "PUT" && String(u).includes("/regel/einstellungen/") ? Promise.reject(new TypeError("weg")) : echt(u, o); }`);
  await standby(1, 1);
  aus.ohnePlatine = (await get("/api/v1/regeln"))["leerlauf.standby_nach_min"];
  // Abgesenkt: Die Hauptseite sagt es und weckt mit einem Tipp, ohne Hebel
  await js(`location.hash = "#/maschine"`);
  await schlaf(1500);
  await cdp("Page.reload");
  await schlaf(1500);
  await muss(`!!document.querySelector(".bedienung .knopf")`, 15000);
  await js(`fetch("/api/v1/absicht", { method: "POST", headers: { "Content-Type": "application/json" }, body: '{"art":"zeitplan_aktiv","wert":false}' })`);   // sein Zeitfenster „bereit“ hielte die Kessel heiß
  await schicken("regel/einstellungen/eco_nach_min", { wert: 120 });
  await schicken("regeln", { "leerlauf.absenken_nach_min": 1, "leerlauf.standby_nach_min": 0, "leerlauf.abgesenkt_kaffee_c": 90 });
  const knoepfe = () => js(`[...document.querySelectorAll(".bedienung .knopf")].map(k => k.innerText.trim())`);
  await muss(`document.querySelector(".held-titel")?.innerText.trim() === "Abgesenkt"`, 100000);
  aus.wecken = await knoepfe();
  await foto("abgesenkt");
  await klick('.bedienung [data-knopf="ein"]');
  await muss(`document.querySelector(".held-titel")?.innerText.trim() !== "Abgesenkt"`, 30000);   // das Wecken ist ein Zustandswechsel, der bei Last dauern kann
  aus.geweckt = await knoepfe();
  aus.sollGeweckt = (await get("/api/v1/zustand")).werte["kessel.kaffee.soll"].wert;
  aus.fehler = fehler;
  console.log(JSON.stringify(aus));
} finally {
  try { ws?.close(); } catch { /* egal */ }
  proc.kill();
}
