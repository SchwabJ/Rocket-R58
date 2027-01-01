// Waage in der App (test_web_waage.py) mit der nachgemachten Waage des Simulators, Chrome ohne Fenster bei 390 × 844.
// Aufruf: node waage_cdp.mjs <Port> <Chrome> <leerer Ordner> [Ordner für Bildschirmfotos]. Ausgabe: ein JSON-Objekt.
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
  const waage = async () => (await get("/api/v1/zustand")).regel.waage;
  const bis = async (code, ms = 30000) => { for (let i = 0; i < ms / 100; i++) { if (await js(code)) return true; await schlaf(100); } return false; };
  const muss = async (code, ms) => { if (!await bis(code, ms)) throw new Error(`kam nicht: ${code}\n${fehler.join("\n")}\n${await js('location.hash + " " + document.querySelector("#inhalt")?.innerText.slice(0, 700)')}\n${JSON.stringify((await get("/api/v1/logbuch?anzahl=2")).eintraege)}\n${JSON.stringify(await waage())}`); };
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
  const aus = {};

  const post = (pfad, k, methode = "POST") => js(`fetch(${JSON.stringify("/api/v1/" + pfad)}, { method: "${methode}", headers: { "Content-Type": "application/json" }, body: ${JSON.stringify(JSON.stringify(k))} }).then(r => r.json())`);
  const sim = k => post("sim", k);
  const text = sel => js(`document.querySelector(${JSON.stringify(sel)})?.innerText ?? null`);
  const inhalt = () => text("#inhalt");
  const seite = async id => { await js(`location.hash = "#/${id}"`); await schlaf(900); };
  const laeuft = async () => (await waage()).bezug;
  const ende = async (ms = 60000) => { for (let i = 0; i < ms / 250; i++) { if (!await laeuft()) return true; await schlaf(250); } throw new Error("Bezug endet nicht"); };
  const wahl = () => js(`[...document.querySelectorAll('#inhalt [data-regel-setzen="shot.ende_art"]')].map(b => b.dataset.wert + (b.getAttribute("aria-pressed") === "true" ? "*" : ""))`);
  const live = () => js(`({ alt: !!document.querySelector("#inhalt .timer"), werte: [...document.querySelectorAll("#inhalt .shot-paar b")].map(b => b.innerText),
    kurve: document.querySelector("#inhalt .shot-kurve path")?.getAttribute("d") ?? null, wahl: document.querySelector('[data-teil="shot-wahl"]')?.innerText ?? null })`);

  // Ohne Waage: der laufende Shot sieht aus wie bisher
  await cdp("Page.navigate", { url: url + "#/maschine" });
  await muss('!!document.querySelector(".held-titel")');
  // Bluetooth unter Verbindungen: an heißt „bei Bedarf“, darunter steht, ob es gerade läuft
  const BT = '[data-regel-setzen="funk.bluetooth"]', zeile = () => js(`document.querySelector('${BT}').closest(".zeile").innerText.trim() + " " + document.querySelector('${BT}').getAttribute("aria-checked")`);
  await seite("verbindungen");
  await muss(`!!document.querySelector('${BT}')`);
  aus.bluetooth = [await zeile()];
  await klick(BT);
  await muss(`document.querySelector('${BT}').closest(".zeile").innerText.trim().endsWith("\\naus")`, 12000);
  aus.bluetooth.push(await zeile(), (await get("/api/v1/regeln"))["funk.bluetooth"]);
  await foto("bluetooth");
  await klick(BT);
  aus.bluetooth.push((await get("/api/v1/regeln"))["funk.bluetooth"]);
  await seite("maschine");
  await sim({ aktion: "bezug", dauer_s: 5 });
  await muss('!!document.querySelector("#inhalt .timer")');
  await schlaf(1500);
  aus.ohne = await live();
  await ende();
  await seite("an-der-maschine");
  aus.zeileOhne = await text('#inhalt a[href="#/waage"]');
  await klick('#inhalt a[href="#/waage"]');
  await muss(`!!document.querySelector("[data-suchen]")`);
  aus.titel = await text("#inhalt .zurueck + h1");   // der Seiten-Titel heißt wie seine Zeile in den Einstellungen
  aus.wahlAufWaage = await wahl();   // die Ziele gehören zum Kaffee
  aus.ausOhne = await js(`!!document.querySelector('#inhalt [data-regel="waage.aus_nach_min"]')`);
  await seite("rezepte");
  await klick('#inhalt a[href="#/ende"]');
  await muss(`!!document.querySelector('#inhalt [data-regel-setzen="shot.ende_art"]')`);
  aus.wahlOhne = await wahl();
  // „Zeit“ geht ohne Waage
  await klick('[data-regel-setzen="shot.ende_art"][data-wert="zeit"]');
  await muss(`!!document.querySelector('#inhalt [data-regel="shot.ende_s"]')`);
  aus.zeitZeile = await js(`!!document.querySelector('#inhalt [data-regel="shot.ausbeute_g"]')`);
  await post("regeln", { "shot.ende_s": 12 }, "PUT");
  await schlaf(1200);
  await seite("maschine");
  await sim({ aktion: "bezug", dauer_s: 40 });
  await muss(`!!document.querySelector('[data-teil="shot-wahl"] .schalter')`);
  aus.zeitLive = await live();
  await foto("live_nur_zeit");
  await ende(25000);
  for (let i = 0; i < 60 && !(await get("/api/v1/logbuch?anzahl=1")).eintraege[0].waage; i++) await schlaf(250);
  aus.nachZeit = (await get("/api/v1/logbuch?anzahl=1")).eintraege[0];

  // Suchen, einrichten, tarieren
  await seite("waage");
  await klick("[data-suchen]");
  // Fix 3 (P8b): zusätzlich zum Seiteninhalt gezielt der Kopf der Wagenseite. kopfInfo() (ui.js:291) rendert
  // ein nacktes <h2>, kein Wrapper-Element → #inhalt h2. Guards lassen einen falschen Selektor früh scheitern.
  aus.sucht = await inhalt();
  const selKopf = "#inhalt h2";
  aus.suchtkopf = await text(selKopf);
  if (!aus.suchtkopf?.trim()) throw new Error(`Kopf-Selektor „${selKopf}“ lieferte keinen Text`);
  if (!/waage unter der tasse/i.test(aus.suchtkopf)) throw new Error(`Kopf-Selektor „${selKopf}“ enthält die Überschrift nicht`);
  await muss(`!!document.querySelector("[data-fund]")`);
  aus.funde = await js(`[...document.querySelectorAll("[data-fund]")].map(b => b.innerText)`);
  await foto("waage_suchen");
  await klick("[data-fund]");
  await muss(`/Verbunden/.test(document.querySelector("#inhalt").innerText)`);
  await muss(`!!document.querySelector("[data-tara]")`);
  await klick("[data-tara]");
  aus.tara = await text("#toast");
  aus.verbunden = await inhalt();
  await seite("ende");
  await klick('[data-regel-setzen="shot.ende_art"][data-wert="zuerst"]');
  await muss(`!!document.querySelector('#inhalt [data-regel="shot.ausbeute_g"]')`);
  aus.ohneZiel = await js(`document.querySelector('#inhalt [data-regel="shot.ausbeute_g"]').innerText`);
  await klick('#inhalt [data-regel="shot.ausbeute_g"]');
  await tippe("[data-wert-feld]", "30");
  await klick('.blatt [data-b="ok"]');
  await post("regeln", { "shot.ende_s": 40, "shot.dosis_doppelt_g": 15, "shot.ziel_von_s": 25, "shot.ziel_bis_s": 30 }, "PUT");
  await muss(`/40.s/.test(document.querySelector("#inhalt").innerText)`, 15000);   // auch am Display Geändertes kommt an
  await klick('#inhalt [data-regel="shot.ende_s"][data-r="-1"]').catch(() => {});
  await schlaf(1500);
  aus.endeSeite = await inhalt();
  aus.wahlMit = await wahl();
  await beide("ende");
  await seite("rezepte");
  aus.kaffeeOhneRezept = await inhalt();
  await beide("kaffee_ohne_rezept");
  await seite("waage");
  await muss(`!!document.querySelector('#inhalt [data-regel="waage.aus_nach_min"]')`);
  await klick('#inhalt [data-regel="waage.aus_nach_min"][data-r="1"]');
  await schlaf(700);
  aus.ausNach = [await text('#inhalt [data-teil="aus"]'), (await get("/api/v1/regeln"))["waage.aus_nach_min"]];
  aus.ausNachInfo = await js(`document.querySelector('#inhalt [data-teil="aus"] [data-info]')?.dataset.info ?? null`);
  await klick('#inhalt [data-regel="waage.aus_nach_min"][data-r="-1"]');
  await beide("waage_verbunden");
  await klick("[data-fein]");
  aus.fein = await text(".blatt");
  await klick('.blatt [data-regel-setzen="shot.ende_ab"][data-wert="tropfen"]');
  await schlaf(700);
  aus.feinTropfen = await text(".blatt");
  await foto("waage_fein");
  await klick('.blatt [data-regel-setzen="shot.ende_ab"][data-wert="hebel"]');
  await klick('.blatt [data-b="zu"]');
  // Die Mahlempfehlung gehört zur Mühle, auch ohne eingerichtete Steckdose
  aus.empfWaage = await text("#inhalt");
  await seite("muehle");
  const empf = async () => [await text('#inhalt'), (await get("/api/v1/regeln"))["shot.empfehlung"]];
  await muss(`document.querySelector('#inhalt')?.innerText.includes("0,5")`);
  aus.empfAn = await empf();
  await beide("muehle_empfehlung");
  await klick('#inhalt [data-regel="shot.empfehlung_dosis_prozent"][data-r="1"]');
  await muss(`document.querySelector('#inhalt')?.innerText.includes("0,6")`);
  await klick('#inhalt [data-regel="shot.empfehlung_dosis_prozent"][data-r="-1"]');
  await klick('#inhalt [data-regel-setzen="shot.empfehlung"]');
  await muss(`!document.querySelector('#inhalt [data-regel="shot.empfehlung_dosis_prozent"]')`);
  aus.empfAus = await empf();
  await klick('#inhalt [data-regel-setzen="shot.empfehlung"]');
  await seite("waage");
  for (const [lage, name] of [["antwortet_nicht", "stumm"], ["verbindet", "verbindet"], ["aus", "schlaeft"]]) {
    await sim({ aktion: "waage", lage });
    await schlaf(3600);
    aus[name] = await text('#inhalt [data-teil="stand"]');
  }
  await sim({ aktion: "waage", lage: null });
  await seite("an-der-maschine");
  aus.zeileMit = await text('#inhalt a[href="#/waage"]');
  await foto("einstellungen");
  // „Waage“ auf der Startseite schaltet sie nur zusätzlich an und aus
  const SCHALTER = "[data-waage-schalten]", lage = async () => [await js(`document.querySelector('#inhalt ${SCHALTER}').closest(".zeile").innerText.trim()`), await js(`document.querySelector('#inhalt ${SCHALTER}').getAttribute("aria-checked")`), (await waage()).stand];
  await seite("maschine");
  await muss(`!!document.querySelector('#inhalt ${SCHALTER}')`);
  await post("waage", { aktion: "aus" });
  await muss(`document.querySelector('#inhalt ${SCHALTER}').getAttribute("aria-checked") === "false"`);
  aus.schalter = [await lage()];
  await foto("start_waage_aus");
  await klick("#inhalt " + SCHALTER);
  await schlaf(300);
  aus.schalter.push((await lage())[1]);
  await schlaf(4000);
  aus.schalter.push(await lage());
  await foto("start_waage");
  aus.schalterEnde = [(await waage()).ende.art, (await waage()).ziel_g];
  await klick("#inhalt " + SCHALTER);
  await schlaf(2500);
  aus.schalter.push(await lage());
  aus.hebel = [];
  for (const art of ["zeit", "zuerst"]) {
    await post("regeln", { "shot.ende_art": art }, "PUT");
    await sim({ aktion: "bezug", dauer_s: 16 });
    await schlaf(5000);
    aus.hebel.push((await waage()).stand);
    if (art === "zuerst") { await klick("#inhalt " + SCHALTER).catch(() => {}); await schlaf(600); aus.schalterFest = (await lage())[1]; }
    await ende();
    await schlaf(5000);
  }

  // Zwischen den Bezügen ist sie aus, das ist kein Fehler. Mit dem Hebel geht sie an: Die Karte springt dabei nicht um
  const fassungen = async ms => {
    const l = [], lies = `(() => { const k = document.querySelector("#inhalt .shot-paar, #inhalt .timer")?.closest(".karte"), t = k?.innerText || "";
      return !/Durchfluss|Schnitt/.test(t) ? "" : (k.querySelector(".shot-paar") ? "waage " + (k.querySelectorAll(".shot-paar b")[1].innerText === "–" ? "–" : "g") : "ohne") + (/zählt nicht/.test(document.querySelector("#inhalt").innerText) ? " Grund" : ""); })()`;
    for (const bisMs = Date.now() + ms; Date.now() < bisMs;) { const x = await js(lies); if (x && x !== l[l.length - 1]) l.push(x); await schlaf(60); }
    return l;
  };
  await post("waage", { aktion: "aus" });
  await schlaf(1500);
  await seite("waage");
  aus.ausSeite = await text('#inhalt [data-teil="stand"]');
  aus.ausRot = await js(`document.querySelectorAll('#inhalt [data-teil="stand"] .rot, #inhalt .meldung').length`);
  await foto("waage_aus");
  await seite("an-der-maschine");
  aus.ausZeile = await text('#inhalt a[href="#/waage"]');
  await seite("maschine");
  await sim({ aktion: "bezug", dauer_s: 16 });     // drei Bezüge bis 15 s in 3 min gelten als Reinigung und fehlen im Logbuch
  aus.vonAus = await fassungen(10000);
  await ende();
  await post("waage", { aktion: "aus" });
  await sim({ aktion: "waage", lage: "aus" });
  await schlaf(9000);
  await sim({ aktion: "bezug", dauer_s: 16 });
  const spaet = fassungen(12000);
  await schlaf(9000);
  await sim({ aktion: "waage", lage: null });      // kommt erst nach 9 s: Dieser Bezug bleibt dabei
  aus.bleibtAus = await spaet;
  await ende();
  await schlaf(6000);

  // Bezug live, mitten hinein: Ziel und Automatik gelten für diesen Bezug
  await sim({ aktion: "bezug", dauer_s: 60 });
  await schlaf(6000);
  await seite("maschine");
  await muss(`document.querySelectorAll("#inhalt .shot-paar b").length === 2`);
  await schlaf(4000);
  await klick('[data-waage-ziel="1"]'); await klick('[data-waage-ziel="-1"]'); await klick('[data-waage-ziel="-1"]');
  await schlaf(900);
  aus.zielLive = await waage();
  await klick('[data-automatik]');
  await schlaf(900);
  aus.vonHand = (await waage()).von_hand;
  await klick('[data-automatik]');
  await schlaf(900);
  aus.wieder = (await waage()).von_hand;
  await klick('[data-waage-ziel="1"]');
  while ((await waage()).netto_g < 26 && await laeuft()) await schlaf(200);
  aus.live = await live();
  await beide("live");
  await ende();
  aus.sofort = await live();
  await schlaf(6500);
  aus.fertig = await live();
  await beide("fertig");

  // Logbuch: Gewicht, Verhältnis, Durchfluss und die Kurve
  await seite("logbuch");
  await muss(`/von 30.g/.test(document.querySelector("#inhalt").innerText)`);
  await klick("#inhalt [data-nr]");
  await muss(`!!document.querySelector(".shot-kurve svg")`);
  aus.logbuch = await js(`({ zeile: document.querySelector("#inhalt [data-nr]").innerText, wege: document.querySelectorAll(".shot-kurve path").length,
    werte: [...document.querySelectorAll(".aufklapp .kennzahlen > div")].map(d => d.innerText), auf: [...document.querySelectorAll("#inhalt .aufklapp")].map(a => a.innerText).join("|") })`);
  await js(`document.querySelector("#inhalt [data-nr]").scrollIntoView({ block: "start" })`);
  await beide("logbuch");



  // Gewicht zählt nicht mehr
  await seite("maschine");
  await sim({ aktion: "bezug", dauer_s: 20 });   // kürzer gälte er nach den kurzen davor als Rückspülen
  await schlaf(6000);
  await sim({ aktion: "waage", grund: "tasse_weg" });
  await schlaf(1500);
  aus.tasse = await live();
  await foto("live_tasse_weg");
  await ende();
  for (let i = 0; i < 60 && !(await get("/api/v1/logbuch?anzahl=1")).eintraege[0].waage?.gewicht_zaehlt_nicht; i++) await schlaf(250);
  const tasseNr = (await get("/api/v1/logbuch?anzahl=1")).eintraege[0].nr;
  await seite("logbuch");
  await muss(`document.querySelector("#inhalt [data-nr]")?.dataset.nr === "${tasseNr}"`);   // der Reiter zeigt erst seinen letzten Stand
  await klick("#inhalt [data-nr]");
  await muss(`!!document.querySelector("#inhalt .aufklapp")`);
  aus.tasseLogbuch = await js(`[...document.querySelectorAll("#inhalt .aufklapp")].map(a => a.innerText).join("|")`);

  // Ende des Bezugs im Rezept
  await seite("rezepte");
  await klick("[data-neu]");
  await tippe("#f-kurzname", "Haus-Espresso"); await tippe("#f-getraenk", "Espresso"); await tippe("#f-dosis_g", "15"); await tippe("#f-ausbeute_g", "32");
  await tippe("#f-ziel_von_s", "25"); await tippe("#f-ziel_bis_s", "30"); await tippe("#f-mahlgrad", "12");
  aus.rezeptWahl = await js(`[...document.querySelectorAll("[data-ende-wahl]")].map(b => b.innerText.trim())`);
  await klick('[data-ende-wahl="zuerst"]');
  await js(`document.querySelector("#f-ende").scrollIntoView({ block: "center" })`);
  await beide("rezept");
  await klick(".blatt [data-b=sichern]");
  await muss(`!!document.querySelector("[data-aktiv]")`);
  aus.rezept = (await get("/api/v1/rezepte")).rezepte[0];
  aus.rezeptOffen = await inhalt();
  await klick(`[data-aktiv="${aus.rezept.id}"]`);
  await schlaf(1500);
  aus.kaffeeMitRezept = await js(`({ alles: document.querySelector("#inhalt").innerText, ziele: document.querySelectorAll("#inhalt .zielfenster").length })`);
  await beide("kaffee_mit_rezept");
  // Brew Ratio: gewogene Dosis eintragen, das Ziel folgt dem Verhältnis des Rezepts
  const DZ = "#inhalt [data-dosis]", dosisZeile = () => js(`document.querySelector("${DZ}").innerText`);
  const zielNeu = () => js(`document.querySelector(".blatt [data-ziel-neu]").innerText`);
  const endeIst = art => post(`rezepte/${aus.rezept.id}`, { ende_art: art }, "PUT");
  await endeIst("verhaeltnis");
  await seite("maschine");
  await muss(`!!document.querySelector("${DZ}")`);
  aus.dosis = [await dosisZeile()];
  await klick(DZ);
  aus.dosis.push(await zielNeu());
  await tippe("#f-gewogen", "15,6");
  aus.dosis.push(await zielNeu());
  await foto("dosis_blatt");
  await klick(".blatt [data-b=ok]");
  await muss(`document.querySelector("${DZ}").innerText.includes("15,6")`);
  aus.dosis.push(await dosisZeile(), (await waage()).ziel_g);
  await beide("dosis_gewogen");
  await klick(DZ);
  await tippe("#f-gewogen", "30");
  await klick(".blatt [data-b=ok]");
  aus.dosisFalsch = [await js(`!!document.querySelector(".blatt")`), (await waage()).dosis_g];
  await klick(".blatt [data-b=weg]");
  await muss(`document.querySelector("${DZ}").innerText.includes("15,0")`);
  aus.dosis.push(await dosisZeile());
  // Rezept am Display gewechselt, während die Seite offen steht: Der Name folgt gleich, nicht erst nach einer Minute
  const titelIst = t => muss(`document.querySelector("${DZ} .titel")?.innerText === ${JSON.stringify(t)}`, 8000);
  aus.dosisTitel = [];
  for (const [id, t] of [[null, "Dosis"], [aus.rezept.id, "Haus-Espresso"]]) {
    await post("rezepte/aktiv", { id }, "PUT");
    aus.dosisTitel.push(await titelIst(t).then(() => t, () => js(`document.querySelector("${DZ} .titel")?.innerText ?? null`)));
  }
  await endeIst("zuerst");
  await seite("ende");
  await muss(`!!document.querySelector('#inhalt a[href="#/rezepte"] .sub')`);
  aus.vorrang = await js(`[...document.querySelectorAll('#inhalt a[href="#/rezepte"]')].at(-1).innerText`);
  aus.nurRezept = await js(`document.querySelectorAll('#inhalt [data-regel-setzen="shot.ende_art"], #inhalt [data-regel^="shot."]').length`);
  await seite("waage");
  await beide("waage_mit_rezept");

  // Entfernen fragt nach
  await klick("[data-entfernen]");
  await klick('.blatt [data-b="weg"]');
  await muss(`!!document.querySelector("[data-suchen]")`);
  await schlaf(1200);
  aus.entfernt = (await get("/api/v1/waage")).eingerichtet;
  await post("rezepte/aktiv", { id: null }, "PUT");

  // Vorausfüllen im Blatt „Bezug ergänzen“ (Version A): gemessener Wert steht im Feld und ist
  // als gewogen gekennzeichnet, ein Rezeptwert als „nicht gewogen“, ein gespeicherter Wert geht vor. Nichts sichern.
  // (Am Ende: das angelegte Rezept darf rezepte[0] der anderen Abschnitte nicht mehr verändern.)
  const fgNeu = await post("rezepte", { kurzname: "Ohne Waage" });
  await post(`rezepte/${fgNeu.id}`, { dosis_g: 18.5, ausbeute_g: 37 }, "PUT");
  const fgDa = (await get("/api/v1/logbuch?anzahl=8")).eintraege.find(e => e.waage?.gewicht_g != null);
  if (!fgDa) throw new Error("Vorausfüllen: kein Logbuch-Eintrag mit Gewicht in den letzten 8")
  const fgNr = fgDa.nr;
  await post(`logbuch/${fgNr}`, { rezept_id: fgNeu.id, dosis_g: null, ausbeute_g: null, mahlgrad: null, notiz: null, bewertung: null }, "PUT");
  aus.vorausEintrag = { gewicht_g: fgDa.waage?.gewicht_g ?? null, dosisGewogen: fgDa.waage?.dosis_gewogen ?? null, rezeptDosis: 18.5 };
  const ergaenzen = async () => {
    await seite("maschine"); await seite("logbuch");   // wirklich neu navigieren, sonst bleibt der Seiten-Cache stehen
    if (!await js(`!!document.querySelector('[data-ergaenzen="${fgNr}"]')`)) await klick(`#inhalt [data-nr="${fgNr}"]`);
    await klick(`[data-ergaenzen="${fgNr}"]`);
    await muss(`!!document.querySelector(".blatt #f-dosis_g")`);
  };
  await ergaenzen();
  aus.voraus = await js(`({ dosis: document.querySelector("#f-dosis_g").value, ausbeute: document.querySelector("#f-ausbeute_g").value,
    hinweis: document.querySelector(".blatt").innerText })`);
  await klick(".blatt [data-b=zu]");
  await muss(`!document.querySelector(".blatt")`);
  await post(`logbuch/${fgNr}`, { dosis_g: 20 }, "PUT");
  await ergaenzen();
  aus.vorausHand = await js(`({ dosis: document.querySelector("#f-dosis_g").value, hinweis: document.querySelector(".blatt").innerText })`);
  await klick(".blatt [data-b=zu]");
  await muss(`!document.querySelector(".blatt")`);

  // Gerätename fehlt: per Adresse eingerichtet steht in den Einstellungen „unbekannt“ statt leer (Paket 01)
  await post("waage", { aktion: "einrichten", adresse: "192.0.2.77", art: "waage" });
  await seite("an-der-maschine");
  aus.zeileIp = await text('#inhalt a[href="#/waage"]');
  await post("waage", { aktion: "entfernen" });   // zurück auf den Stand ohne Waage, wie der Test ihn erwartet

  await seite("ende");
  aus.wahlNachher = await wahl();
  aus.breite = await js(`document.documentElement.scrollWidth`);
  aus.fehler = fehler;
  console.log(JSON.stringify(aus));
} finally {
  try { ws?.close(); } catch { /* egal */ }
  proc.kill();
}
