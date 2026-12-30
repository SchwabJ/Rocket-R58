// „Bezüge | Heizung“ durch Halten und Ziehen umordnen, mit echten Berührungen in einem Chrome ohne Fenster (390 × 844).
// Aufruf: node reihenfolge_cdp.mjs <Adresse> <Chrome> <leerer Profilordner> [Ordner für Bildschirmfotos].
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
  await cdp("Emulation.setTouchEmulationEnabled", { enabled: true });
  const laden = async hash => { await cdp("Page.navigate", { url: url + (hash || "") }); await schlaf(2500); };
  const gehe = async hash => { await js(`location.hash = "${hash}"`); await schlaf(900); };
  const stand = () => js(`({ hash: location.hash, segment: [...document.querySelectorAll('#inhalt nav[aria-label="Verlauf"] a')].map(a => a.textContent),
    gemerkt: localStorage.getItem("r58.verlauf.erst") })`);
  const mitte = titel => js(`(() => { const r = [...document.querySelectorAll('#inhalt nav[aria-label="Verlauf"] a')].find(a => a.textContent === "${titel}").getBoundingClientRect();
    return { x: r.x + r.width / 2, y: r.y + r.height / 2, w: r.width }; })()`);
  const finger = (type, p) => cdp("Input.dispatchTouchEvent", { type, touchPoints: p ? [{ x: p.x, y: p.y }] : [] });
  const foto = async n => { if (bilder) writeFileSync(`${bilder}/${n}.png`, Buffer.from((await cdp("Page.captureScreenshot")).data, "base64")); };
  async function ziehen(titel, dx, halten, fotoName) {
    const p = await mitte(titel);
    await finger("touchStart", p);
    await schlaf(halten);
    for (let i = 1; i <= 8; i++) { await finger("touchMove", { x: p.x + dx * i / 8, y: p.y }); await schlaf(20); }
    await schlaf(250);
    if (fotoName) await foto(fotoName);
    await finger("touchEnd");
    await schlaf(900);
  }
  const tippen = async titel => { const p = await mitte(titel); await finger("touchStart", p); await schlaf(60); await finger("touchEnd"); await schlaf(900); };

  const aus = {};
  await laden("#/verlauf");
  aus.anfang = await stand();
  await tippen("Heizung");
  aus.getippt = await stand();
  await gehe("#/maschine"); await gehe("#/verlauf");
  aus.zurueckNachTippen = await stand();
  await ziehen("Heizung", -200, 40);          // ohne Halten: kein Umordnen
  aus.gewischt = await stand();
  await gehe("#/logbuch");
  aus.stil = await js(`(() => { const a = document.querySelector('#inhalt nav[aria-label="Verlauf"] a'), s = getComputedStyle(a);
    const k = new MouseEvent("contextmenu", { bubbles: true, cancelable: true }); a.dispatchEvent(k);
    return { auswahl: s.webkitUserSelect, touch: s.touchAction, menue: k.defaultPrevented, ziehbar: a.draggable }; })()`);
  await ziehen("Heizung", -200, 500, "beim_ziehen");
  aus.gezogen = await stand();
  await foto("getauscht");
  await gehe("#/maschine"); await gehe("#/verlauf");
  aus.reiter = await stand();
  await gehe("#/strom");
  await js('document.querySelector("#inhalt a.zurueck").click()'); await schlaf(900);
  aus.zurueck = await stand();
  await gehe("#/logbuch");
  aus.direkt = await stand();
  await laden("#/verlauf"); await laden("#/verlauf");
  aus.neuGeladen = await stand();
  await gehe("#/aussehen"); await schlaf(600);
  aus.zeile = await js(`[...document.querySelectorAll("#inhalt [data-verlauf-erst]")].map(b => [b.textContent, b.getAttribute("aria-pressed")])`);
  await foto("aussehen");
  await js('document.querySelector(\'#inhalt [data-verlauf-erst="logbuch"]\')?.click()'); await schlaf(500);
  await gehe("#/verlauf");
  aus.perZeile = await stand();
  // Mit der Maus: ziehen ohne Halten ordnet um, ein Klick mit kleinem Zittern wechselt die Seite
  await cdp("Emulation.setTouchEmulationEnabled", { enabled: false });
  await cdp("Emulation.setDeviceMetricsOverride", { width: 1460, height: 810, deviceScaleFactor: 1, mobile: false });
  const maus = (type, x, y) => cdp("Input.dispatchMouseEvent", { type, x, y, button: "left", buttons: type === "mouseReleased" ? 0 : 1, clickCount: 1 });
  const mausZug = async (titel, dx) => {
    const p = await mitte(titel);
    await maus("mousePressed", p.x, p.y);
    for (let i = 1; i <= 8; i++) { await maus("mouseMoved", p.x + dx * i / 8, p.y); await schlaf(10); }
    await maus("mouseReleased", p.x + dx, p.y);
    await schlaf(900);
  };
  await laden("#/logbuch");
  await mausZug("Heizung", -500);
  aus.mausGezogen = await stand();
  await mausZug("Heizung", 3);
  aus.mausGeklickt = await stand();
  aus.fehler = fehler;
  console.log(JSON.stringify(aus));
} finally {
  try { ws?.close(); } catch { /* egal */ }
  proc.kill();
}
