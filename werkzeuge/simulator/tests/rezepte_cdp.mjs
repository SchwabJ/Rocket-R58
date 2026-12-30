// Rezepte in der App (test_web_rezepte.py), in einem Chrome ohne Fenster bei 390 × 844 (Chrome DevTools Protocol, keine Pakete nötig).
// Aufruf: node rezepte_cdp.mjs <Port> <Chrome> <leerer Ordner> [Ordner für Bildschirmfotos]. Ausgabe: ein JSON-Objekt.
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
  const bis = async (code, ms = 30000) => { for (let i = 0; i < ms / 100; i++) { if (await js(code)) return true; await schlaf(100); } return false; };
  const muss = async (code, ms) => {
    if (await bis(code, ms)) return;
    const da = await js(`JSON.stringify([location.hash, document.readyState, document.querySelector("#inhalt")?.innerText.slice(0, 300)])`);
    throw new Error(`kam nicht: ${code}\nda ist: ${da}\nFehler: ${fehler.join(" | ")}`);
  };
  const foto = async (name, breite = 390, hoehe = 844) => {
    if (!bilder) return;
    await cdp("Emulation.setDeviceMetricsOverride", { width: breite, height: hoehe, deviceScaleFactor: breite < 600 ? 2 : 1, mobile: breite < 600 });
    await schlaf(500);
    writeFileSync(`${bilder}/${name}_${breite}.png`, Buffer.from((await cdp("Page.captureScreenshot")).data, "base64"));
    await cdp("Emulation.setDeviceMetricsOverride", { width: 390, height: 844, deviceScaleFactor: 2, mobile: true });
  };
  const beide = async name => { await foto(name); await foto(name, 1460, 900); };
  const klick = async sel => { await muss(`!!document.querySelector(${JSON.stringify(sel)})`); await js(`document.querySelector(${JSON.stringify(sel)}).click()`); await schlaf(350); };
  const tippe = (sel, wert) => js(`{ const e = document.querySelector(${JSON.stringify(sel)}); e.value = ${JSON.stringify(wert)}; e.dispatchEvent(new Event("input", { bubbles: true })); }`);
  const get = pfad => js(`fetch(${JSON.stringify(pfad)}).then(r => r.json())`);
  const rezepte = () => get("/api/v1/rezepte");
  const zu = () => js(`document.querySelectorAll(".blatt-grund").forEach(b => b.remove())`);
  const aus = {};

  await cdp("Page.navigate", { url: url + "#/rezepte" });
  await muss('!!document.querySelector("[data-neu]")');
  await muss('!!document.querySelector("#inhalt a[href=\'#/vorbruehen\']")');   // Einstellungen sind gelesen
  aus.sicher = await js("window.isSecureContext");

  // Neues Rezept mit Vorbrühen
  await klick("[data-neu]");
  aus.wahl = await js(`[...document.querySelectorAll("[data-vorbr-wahl]")].map(b => b.innerText)`);
  aus.vorbelegt = await js(`document.querySelector("[data-vorbr-wahl].an").innerText`);
  await tippe("#f-kurzname", "Huila"); await tippe("#f-kaffee_soll", "94");
  await tippe("#f-ziel_von_s", "23"); await tippe("#f-ziel_bis_s", "28");
  await klick('[data-vorbr-wahl="an"]');
  await klick('[data-vb="vorbruehen_ms"][data-r="1"]');
  aus.stepper = await js(`document.querySelectorAll(".blatt .stepper").length`);
  await js(`document.querySelector('[data-vorbr-wahl="an"]').scrollIntoView({ block: "center" })`);
  await beide("blatt_vorbruehen");
  await klick(".blatt [data-b=sichern]");
  await muss(`!!document.querySelector("[data-aktiv]")`);
  aus.gesichert = (await rezepte()).rezepte[0];

  // Aktiv setzen stellt um, Standard
  await klick('[data-aktiv="1"]');
  await muss(`/gestellt/.test(document.getElementById("toast").innerText)`, 15000);
  aus.meldung = await js(`document.getElementById("toast").innerText`);
  const e = (await get("/api/v1/regel/einstellungen")).einstellungen, w = n => e.find(x => x.name === n).wert;
  const regeln = await get("/api/v1/regeln");
  const regel = id => regeln[id];
  aus.maschine = { soll_kaffee: w("soll_kaffee"), vorbruehen_an: w("vorbruehen_an"), vorbruehen_ms: w("vorbruehen_ms"), von: regel("shot.ziel_von_s"), bis: regel("shot.ziel_bis_s") };
  await klick('[data-standard="1"]');
  await muss(`/Standard/.test(document.querySelector('[data-rezept="1"]').innerText)`);
  aus.zeile = await js(`document.querySelector('[data-rezept="1"]').innerText`);
  await schlaf(3500);   // Meldung ist weg
  await js(`fetch("/api/v1/rezepte/1", { method: "PUT", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ dosis_g: 18, ausbeute_g: 36.5, dampf_soll: 124 }) }).then(r => r.status)`);
  await js(`location.hash = "#/maschine"`); await schlaf(400); await js(`location.hash = "#/rezepte"`);
  await muss(`!!document.querySelector('[data-rezept="1"]')`);
  if (!await js(`!!document.querySelector('[data-aktiv]')`)) await klick('[data-rezept="1"]');
  await muss(`!!document.querySelector('[data-teilen="1"]')`);
  await schlaf(1200);
  await beide("rezept_offen");

  // Aus aktuellen Einstellungen
  await klick("[data-jetzt]");
  aus.vorlage = await js(`({ kaffee: document.querySelector("#f-kaffee_soll").value, von: document.querySelector("#f-ziel_von_s").value,
    bis: document.querySelector("#f-ziel_bis_s").value, vorbr: document.querySelector("[data-vorbr-wahl].an")?.innerText })`);
  await zu();

  // Ausgeben
  await klick('[data-teilen="1"]');
  aus.ausgabeBlatt = await js(`document.querySelector(".blatt").innerText`);
  await beide("ausgeben");
  await js(`{ window._kopie = null; const c = document.execCommand.bind(document);
    document.execCommand = a => { const e = document.activeElement; if (a === "copy") window._kopie = e.value; return c(a); };
    HTMLAnchorElement.prototype.click = function () { window._datei = this.download; }; }`);
  // Echter Tipp: Kopieren geht nur aus einer Bedienung heraus. Erst tippen, wenn das Blatt steht.
  const mitte = `(() => { const k = document.querySelector(".blatt [data-b=kopieren]"), r = k.getBoundingClientRect(), x = r.x + r.width / 2, y = r.y + r.height / 2;
    return document.elementFromPoint(x, y) === k ? [x, y] : null; })()`;
  await muss("!!" + mitte);
  await schlaf(300);
  const [x, y] = await js(mitte);
  for (const type of ["mousePressed", "mouseReleased"]) await cdp("Input.dispatchMouseEvent", { type, x, y, button: "left", clickCount: 1 });
  await schlaf(400);
  aus.kopiert = await js("window._kopie");
  aus.kopierMeldung = await js(`document.getElementById("toast").innerText`);
  await klick('[data-teilen="1"]');
  await klick(".blatt [data-b=datei]");
  aus.dateiname = await js("window._datei");
  await zu();

  // Einlesen über „Einfügen“
  const paket = JSON.stringify({ format: "espresso-rezepte", version: 1, rezepte: [{ kurzname: "<img onerror>", notiz: "<img src=x onerror=window._boese=1>" }] });
  aus.vorher = (await rezepte()).rezepte.length;
  aus.aktivVorher = (await rezepte()).aktiv;
  await klick("[data-einlesen]");
  await beide("einlesen");
  await tippe("#f-einlesen", paket);
  await klick(".blatt [data-b=pruefen]");
  aus.vorschau = await js(`document.querySelector(".blatt").innerText`);
  aus.vorBestaetigung = (await rezepte()).rezepte.length;
  await beide("vorschau");
  await klick(".blatt [data-b=uebernehmen]");
  await muss(`!document.querySelector(".blatt")`);
  await schlaf(800);
  aus.nachher = (await rezepte()).rezepte.length;
  aus.aktivNachher = (await rezepte()).aktiv;
  await klick('[data-rezept="2"]');
  await schlaf(500);
  aus.bilderImBaum = await js(`document.querySelectorAll('#inhalt img, .blatt img, #toast img').length + (window._boese ? 1 : 0)`);
  await schlaf(3000);
  await beide("liste");

  // Einlesen aus einer Datei
  writeFileSync(ordner + "/probe.json", JSON.stringify({ format: "espresso-rezepte", version: 1, rezepte: [{ kurzname: "Aus Datei" }] }));
  await klick("[data-einlesen]");
  const { root } = await cdp("DOM.getDocument");
  const { nodeId } = await cdp("DOM.querySelector", { nodeId: root.nodeId, selector: ".blatt input[type=file]" });
  await cdp("DOM.setFileInputFiles", { nodeId, files: [ordner + "/probe.json"] });
  await muss(`/Aus Datei/.test(document.querySelector(".blatt").innerText)`);
  aus.vorschauDatei = await js(`document.querySelector(".blatt").innerText`);
  await zu();

  // Ablage fast voll: Die Vorschau sagt, wie viele passen; wird sie dazwischen voll, steht „x von y“ da
  const post = k => js(`fetch("/api/v1/rezepte", { method: "POST", headers: { "Content-Type": "application/json" }, body: ${JSON.stringify(JSON.stringify(k))} }).then(r => r.status)`);
  for (let i = (await rezepte()).rezepte_max - 2 - (await rezepte()).rezepte.length; i > 0; i--) await post({ kurzname: `Voll ${i}` });
  await klick("[data-einlesen]");
  await tippe("#f-einlesen", JSON.stringify({ format: "espresso-rezepte", version: 1, rezepte: [{ kurzname: "N1" }, { kurzname: "N2" }, { kurzname: "N3" }] }));
  await klick(".blatt [data-b=pruefen]");
  aus.voll = await js(`document.querySelector(".blatt").innerText`);
  await post({ kurzname: "Dazwischen" });
  await klick(".blatt [data-b=uebernehmen]");
  await muss(`/von 2/.test(document.getElementById("toast").innerText)`);
  aus.teilweise = await js(`document.getElementById("toast").innerText`);

  // Aus einem Bezug ein Rezept machen
  const neueste = async () => (await get("/api/v1/logbuch")).eintraege.reduce((a, b) => !a || b.nr > a.nr ? b : a, null);
  const davor = (await neueste())?.nr ?? 0;
  await js(`fetch("/api/v1/sim", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ aktion: "bezug", dauer_s: 24 }) }).then(r => r.status)`);
  await muss(`fetch("/api/v1/logbuch").then(r => r.json()).then(d => d.eintraege.some(e => e.nr > ${davor}))`, 60000);
  const eintrag = await neueste();
  aus.bezugDauer = eintrag.dauer_s;
  aus.bezugVorbr = [eintrag.vorbruehen_an, eintrag.vorbruehen_ms, eintrag.vorbruehen_pause_ms];
  // Aktives Rezept mit Fenster, in das der Bezug passt: Das Rezept übernimmt genau dieses Shot-Ziel
  const sende = (pfad, koerper) => js(`fetch("${pfad}", { method: "PUT", headers: { "Content-Type": "application/json" }, body: ${JSON.stringify(JSON.stringify(koerper))} }).then(r => r.status)`);
  await sende("/api/v1/rezepte/1", { ziel_von_s: 12, ziel_bis_s: 52, dosis_g: 18.2, ausbeute_g: 36.4 });
  await sende("/api/v1/rezepte/aktiv", { id: 1 });
  await schlaf(1500);
  const da = await rezepte();
  const akt = da.rezepte.find(r => r.id === da.aktiv);
  aus.aktivFenster = akt?.ziel_von_s ? [akt.ziel_von_s, akt.ziel_bis_s] : null;
  // Danach verstellt: Das Rezept nimmt trotzdem das Vorbrühen vom Bezug
  const vorbrAn = wert => js(`fetch("/api/v1/regel/einstellungen/vorbruehen_an", { method: "PUT", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ wert: ${wert} }) }).then(r => r.status)`);
  aus.verstellt = await vorbrAn(0);
  // Vorausfüllen im Blatt „Bezug ergänzen“: Rezeptwerte stehen in den Feldern und sind als Rezeptwerte gekennzeichnet
  await sende(`/api/v1/logbuch/${eintrag.nr}`, { rezept_id: 1 });
  await js(`location.hash = "#/logbuch"`);
  await klick(`#inhalt [data-nr="${eintrag.nr}"]`);
  await klick(`[data-ergaenzen="${eintrag.nr}"]`);
  await muss(`!!document.querySelector(".blatt #f-dosis_g")`);
  // Der Rezeptname soll die volle Zeile nutzen, nicht an max-width 62 % scheitern („Kaffee-Crema · Doppe“)
  aus.rezeptWahlBreite = await js(`(() => { const s = document.querySelector(".blatt #f-rezept"); return { feld: s.getBoundingClientRect().width, zeile: s.closest(".zeile").getBoundingClientRect().width }; })()`);
  aus.voraus = await js(`({ dosis: document.querySelector("#f-dosis_g").value, ausbeute: document.querySelector("#f-ausbeute_g").value,
    hinweis: document.querySelector(".blatt").innerText })`);
  await tippe("#f-dosis_g", "18"); await tippe("#f-ausbeute_g", "36,5"); await tippe("#f-mahlgrad", "11");
  await klick(".blatt [data-b=speichern]");
  await muss(`!!document.querySelector(".blatt #f-kurzname")`);
  aus.ausBezug = await js(`Object.fromEntries(["dosis_g", "ausbeute_g", "mahlgrad", "ziel_von_s", "ziel_bis_s"].map(k => [k, document.querySelector("#f-" + k).value]))`);
  aus.ausBezugVorbr = await js(`[document.querySelector("[data-vorbr-wahl].an")?.innerText, ...[...document.querySelectorAll("#f-vorbr .wertfeld")].map(x => x.innerText)]`);
  await zu();
  await vorbrAn(1);
  // Während eines Bezugs aktiv setzen und die Seite wechseln: Das Nachsehen darf nicht über die andere Seite zeichnen
  await js(`location.hash = "#/rezepte"`);
  await muss('!!document.querySelector("[data-neu]")');
  await js(`fetch("/api/v1/sim", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ aktion: "bezug", dauer_s: 16 }) }).then(r => r.status)`);
  await schlaf(2000);
  await klick('[data-rezept="1"]');
  await klick('[data-aktiv="1"]');
  aus.wartet = await js(`document.querySelector("#inhalt").innerText`);
  await js(`location.hash = "#/maschine"`);
  await schlaf(24000);
  aus.fremdeSeite = await js(`!!document.querySelector("#inhalt [data-neu]")`);

  // Hauptplatine ohne Vorbrühen: nichts davon zu sehen, Gespeichertes bleibt beim Sichern
  const vorher = (await rezepte()).rezepte.find(r => r.id === 1);
  await cdp("Page.addScriptToEvaluateOnNewDocument", { source: `
    const hole = window.fetch;
    window.fetch = async (pfad, init) => {
      const r = await hole(pfad, init);
      if (!String(pfad).endsWith("/regel/einstellungen")) return r;
      const d = await r.json();
      for (const e of d.einstellungen) if (/^vorbruehen/.test(e.name)) Object.assign(e, { wert: 0, min: 0, max: 0, gelesen: true });
      return new Response(JSON.stringify(d), { status: r.status, headers: { "Content-Type": "application/json" } });
    };
  ` });
  await cdp("Page.navigate", { url: url + "#/rezepte" });
  await muss('location.hash === "#/rezepte"');        // sonst lädt sie manchmal noch „Maschine“ neu
  await cdp("Page.reload");
  await schlaf(1500);
  await muss('!!document.querySelector("[data-neu]")');
  await schlaf(1500);
  await klick('[data-rezept="1"]');
  aus.altOffen = await js(`document.querySelector("#inhalt .aufklapp").innerText`);
  await klick('[data-bearbeiten="1"]');
  aus.altWahl = await js(`document.querySelectorAll("[data-vorbr-wahl]").length`);
  await klick(".blatt [data-b=sichern]");
  await schlaf(1500);
  const nachher = (await rezepte()).rezepte.find(r => r.id === 1);
  aus.altBehalten = [vorher.vorbruehen_an, vorher.vorbruehen_ms, nachher.vorbruehen_an, nachher.vorbruehen_ms];
  // Einstellungen › Display: Taste „Shots“ ab Werk an, ein Tipp schaltet sie aus
  await js(`location.hash = "#/anzeige"`);
  const taste = '[data-regel-setzen="anzeige.shots_taste"]';
  await muss(`!!document.querySelector('${taste}')`);
  const zeile = () => js(`[document.querySelector('${taste}').closest(".zeile").innerText.trim(), document.querySelector('${taste}').dataset.wert, document.body.innerText.includes("Vierte Taste")]`);
  aus.shotsVorher = await zeile();
  await klick(taste);
  await schlaf(1500);
  aus.shotsRegel = (await get("/api/v1/regeln"))["anzeige.shots_taste"];
  aus.shotsNachher = await zeile();
  await beide("anzeige_shots_taste");
  aus.fehler = fehler;
  console.log(JSON.stringify(aus));
} finally {
  try { ws?.close(); } catch { /* egal */ }
  proc.kill();
}
