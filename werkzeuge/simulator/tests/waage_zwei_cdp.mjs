// Zweite Waage für das Kaffeemehl in der App (test_web_waage.py, Klasse Zweite), Chrome ohne Fenster bei 390 × 844.
// Aufruf wie waage_cdp.mjs. Ausgabe: ein JSON-Objekt.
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

  const post = (pfad, k, methode = "POST") => js(`fetch(${JSON.stringify("/api/v1/" + pfad)}, { method: "${methode}", headers: { "Content-Type": "application/json" }, body: ${JSON.stringify(JSON.stringify(k))} }).then(r => r.status)`);
  const waage = k => post("sim", { aktion: "waage", ...k });
  const seite = async id => { await js(`location.hash = "#/${id}"`); await schlaf(900); };
  const blatt = () => js(`document.querySelector(".blatt")?.innerText ?? null`);
  const aus_ = b => js(`document.querySelector('.blatt [data-b="${b}"]')?.disabled ?? null`);
  const zahl = () => js(`document.querySelector(".blatt .waage-zahl")?.innerText ?? null`);
  const DZ = "#inhalt [data-dosis]", MIT = "#inhalt [data-teil=zweite]";

  await cdp("Page.navigate", { url: url + "#/maschine" });
  await muss('!!document.querySelector(".held-titel")');
  // Jede Waage hat ihre eigene Seite, und die zweite braucht die erste nicht
  const ZEILE2 = '#inhalt a[href="#/waage-siebtraeger"]', ZWEI = `["[data-suchen2]", "[data-sieb]"].map(s => !!document.querySelector("#inhalt " + s))`;
  await seite("an-der-maschine");
  await muss(`document.querySelector('${ZEILE2}')?.innerText.includes("nicht eingerichtet")`);
  aus.zeile2 = [await js(`document.querySelector('${ZEILE2}').innerText`)];
  await beide("geraete");
  await seite("waage");
  await muss(`!!document.querySelector("[data-suchen]")`);
  aus.ersteSeite = await js(ZWEI);
  await klick("#inhalt .zurueck");
  await klick(ZEILE2);
  await muss(`!!document.querySelector("[data-suchen2]")`);
  aus.ohneErste = await js(ZWEI);
  await post("waage", { aktion: "einrichten", name: "Nano", art: "direkt" });
  await foto("zweite_leer");
  await klick("[data-suchen2]");
  await muss(`!!document.querySelector("[data-fund2]")`, 12000);
  aus.gefunden = await js(`[...document.querySelectorAll("[data-fund2]")].map(b => b.innerText)`);
  await beide("zweite_gefunden");
  await klick("[data-fund2]");
  await muss(`!!document.querySelector("[data-weg2]")`, 12000);
  aus.eingerichtet = await js(`document.querySelector("${MIT}").innerText`);
  // Akku der zweiten Waage: Zeile auf der Seite, Hinweis auf „Maschine“. Die Seite fragt alle 3 s
  const AKKU = `${MIT} [data-akku]`, akkuDa = soll => muss(`(e => ${soll})(document.querySelector('${AKKU}'))`, 12000);
  const akkuJetzt = () => js(`(e => e && [e.innerText.replace(/\\s+/g, " ").trim(), e.querySelectorAll("rect.an").length])(document.querySelector('${AKKU}'))`);
  const band = '#baender a[href="#/waage-siebtraeger"]';
  const zeigen = () => js(`document.querySelector('${AKKU}').scrollIntoView({ block: "center" })`);
  await akkuDa("!!e");
  aus.akkuVoll = await akkuJetzt();
  await waage({ akku: { balken: 1, laedt: false } });
  await akkuDa('e?.innerText.includes("fast leer")');
  aus.akkuWenig = await akkuJetzt();
  await zeigen();
  await beide("waage_akku");
  await seite("maschine");
  await muss(`!!document.querySelector('${band}')`, 12000);
  aus.band = await js(`document.querySelector('${band}').closest(".band").innerText.replace(/\\s+/g, " ").trim()`);
  await beide("waage_akku_band");
  await seite("waage-siebtraeger");
  await waage({ akku: { balken: 1, laedt: true } });
  await akkuDa('e?.innerText.includes("lädt")');
  aus.akkuLaedt = await akkuJetzt();
  await zeigen();
  await beide("waage_akku_laedt");
  await seite("maschine");
  await muss(`!document.querySelector('${band}')`, 12000);
  await seite("waage-siebtraeger");
  await waage({ akku: { balken: -1, laedt: false } });
  await akkuDa("!e");
  await waage({ akku: { balken: 2, laedt: false } });
  await akkuDa("!!e");
  aus.akkuZwei = await akkuJetzt();
  await waage({ akku: null });
  await akkuDa("!e");
  await waage({ akku: { balken: 0, laedt: false } });
  await akkuDa('e?.innerText.includes("fast leer")');
  await klick('#inhalt [data-regel-setzen="waage.akku_warnung"]');
  await akkuDa('e && !e.innerText.includes("fast leer")');
  aus.akkuAus = [(await get("/api/v1/regeln"))["waage.akku_warnung"], (await get("/api/v1/zustand")).meldungen.map(m => m.id).includes("waage_akku")];
  await klick('#inhalt [data-regel-setzen="waage.akku_warnung"]');
  await akkuDa('e?.innerText.includes("fast leer")');
  await waage({ akku: { balken: 3, laedt: false } });
  await akkuDa('e && !e.innerText.includes("fast leer")');
  // Die Waage unter der Tasse genauso. Meldet sie keinen Akku, steht dort auch kein Schalter
  const TASSE = "#inhalt [data-teil=stand]", band1 = '#baender a[href="#/waage"]', schalter = `!!document.querySelector('${TASSE} [data-regel-setzen="waage.akku_warnung"]')`;
  await seite("waage");
  await muss(`!!document.querySelector('${TASSE} [data-name="1"]')`);
  aus.tasseOhne = [await js(`!!document.querySelector("${TASSE} [data-akku]")`), await js(schalter)];
  await waage({ akku_tasse: { balken: 1, laedt: false } });
  await muss(`document.querySelector("${TASSE} [data-akku]")?.innerText.includes("fast leer")`, 12000);
  aus.tasse = [await js(schalter), await js(`document.querySelectorAll("${TASSE} [data-akku] rect.an").length`)];
  await beide("waage_akku_tasse");
  await waage({ akku: { balken: 1, laedt: false } });
  await seite("maschine");
  await muss(`!!document.querySelector('${band1}') && !!document.querySelector('${band}')`, 12000);
  aus.baender = await js(`['${band1}', '${band}'].map(b => document.querySelector(b).closest(".band").innerText.replace(/\\s+/g, " ").trim())`);
  await beide("waage_akku_beide");
  await waage({ akku: { balken: 3, laedt: false }, akku_tasse: null });
  await muss(`!document.querySelector('${band1}') && !document.querySelector('${band}')`, 12000);
  await seite("waage-siebtraeger");

  // Eigener Name: der Gerätename bleibt, leer führt zu ihm zurück
  const NAME = `${MIT} [data-name="2"]`, name = async t => {
    await klick(NAME);
    await tippe("#w-name", t);
    if (t) await beide("waage_name");
    await klick('.blatt [data-b="ok"]');
    await muss(`!document.querySelector(".blatt")`);
    return [await js(`document.querySelector('${NAME}').innerText`), (await get("/api/v1/waage/dosis")).name];
  };
  aus.benannt = await name("Große Waage");
  await foto("zweite_da");
  aus.zurueck = await name("");
  await seite("an-der-maschine");
  await muss(`document.querySelector('${ZEILE2}')?.innerText.includes("Kaffeewaage")`);
  aus.zeile2.push(await js(`document.querySelector('${ZEILE2}').innerText`));
  await foto("geraete_da");
  await seite("waage-siebtraeger");
  // Vom Startbildschirm geöffnet reicht die Seite am iPhone unter Uhr und Kamera: „Zurück“ bleibt darunter, auch gescrollt scheint nichts durch
  await cdp("Emulation.setSafeAreaInsetsOverride", { insets: { top: 59, topMax: 59 } });
  await schlaf(300);
  aus.uhr = await js(`(() => { const s = getComputedStyle(document.body, "::before"); return [Math.round(document.querySelector(".zurueck").getBoundingClientRect().top), s.position, s.height, s.backgroundColor === getComputedStyle(document.body).backgroundColor]; })()`);
  await foto("uhr");
  await cdp("Emulation.setSafeAreaInsetsOverride", { insets: { top: 0, topMax: 0 } });

  // Siebträger: gewogen anlegen, von Hand anlegen, umbenennen, löschen
  const SIEB = "#inhalt [data-teil=siebe]", siebe = async () => (await get("/api/v1/waage/dosis")).siebtraeger;
  await waage({ brutto: 0 });
  await klick(SIEB + ' [data-sieb=""]');
  await muss(`document.querySelector(".blatt .waage-zahl")?.innerText.startsWith("0,0")`);
  aus.siebLeer = [await blatt(), await aus_("leer"), await aus_("ok")];
  await waage({ brutto: 450.2, ruhig: false });
  await muss(`document.querySelector(".blatt .waage-zahl").innerText.startsWith("450,2")`);
  aus.unruhig = await aus_("leer");
  await waage({ ruhig: true });
  await muss(`!document.querySelector('.blatt [data-b="leer"]').disabled`);
  await tippe("#f-sieb-name", "Bodenlos");
  await klick('.blatt [data-b="leer"]');
  aus.gewogen = await js(`document.querySelector("#f-sieb-g").value`);
  await beide("sieb_neu");
  await klick('.blatt [data-b="ok"]');
  await muss(`!document.querySelector(".blatt")`);
  for (const [n, g] of [["1er Auslauf", "3"], ["1er Auslauf", "500"], ["2er Auslauf", "600,5"]]) {
    if (g !== "500") await klick(SIEB + ' [data-sieb=""]');
    await tippe("#f-sieb-name", n); await tippe("#f-sieb-g", g);
    await klick('.blatt [data-b="ok"]');
    if (g === "3") aus.siebUnsinn = [!!await blatt(), (await siebe()).length];
    else await muss(`!document.querySelector(".blatt")`);
  }
  await beide("siebe");
  aus.siebe = await js(`document.querySelector("${SIEB}").innerText`);
  await klick(SIEB + ' [data-sieb="2"]');
  await tippe("#f-sieb-name", "Einer");
  await klick('.blatt [data-b="ok"]');
  await muss(`document.querySelector("${SIEB}").innerText.includes("Einer")`);
  aus.umbenannt = await siebe();
  await klick(SIEB + ' [data-sieb="2"]');
  await foto("sieb_aendern");
  aus.siebDa = await blatt();
  await klick('.blatt [data-b="loeschen"]');
  await muss(`!document.querySelector("${SIEB}").innerText.includes("Einer")`);
  aus.siebDanach = await siebe();

  // Blatt „Dosis“: nichts darauf, dann der gefüllte Siebträger
  await waage({ brutto: 0 });
  await seite("maschine");
  await muss(`!!document.querySelector("${DZ}")`);
  aus.ohneDosis = await js(`document.querySelector("${DZ}").innerText`);
  await post("regeln", { "shot.dosis_doppelt_g": 18, "shot.ausbeute_g": 36, "shot.ende_art": "verhaeltnis" }, "PUT");
  await muss(`document.querySelector("${DZ}").innerText.includes("18,0")`);
  await klick(DZ);
  await muss(`document.querySelector(".blatt .waage-zahl")?.innerText.startsWith("0,0")`);
  aus.leer = [await blatt(), await aus_("nimm")];
  await tippe("#f-gewogen", "17");
  await waage({ brutto: 468.5 });
  await muss(`document.querySelector(".blatt .waage-zahl").innerText.startsWith("18,3")`);
  aus.vollText = await blatt();
  aus.voll = [await aus_("nimm"), await js(`document.querySelector("#f-gewogen").value`)];
  await beide("dosis_waage");
  await klick('.blatt [data-b="nimm"]');
  await muss(`!document.querySelector(".blatt") && document.querySelector("${DZ}").innerText.includes("18,3")`);
  aus.zeile = [await js(`!!document.querySelector(".blatt")`), await js(`document.querySelector("${DZ}").innerText`), (await get("/api/v1/zustand")).regel.waage.ziel_g];
  // Blatt zu: Die Verbindung endet von selbst
  aus.verbunden = (await get("/api/v1/waage/dosis")).zustand;
  await schlaf(6500);
  aus.danach = (await get("/api/v1/waage/dosis")).zustand;

  // Waage aus: einschalten geht von hier
  await waage({ schlaeft: true });
  await klick(DZ);
  await muss(`!!document.querySelector('.blatt [data-b="an"]')`);
  aus.aus = await blatt();
  await foto("dosis_waage_aus");
  await klick('.blatt [data-b="an"]');
  await muss(`!!document.querySelector(".blatt .waage-zahl")`);
  await klick('.blatt [data-b="zu"]');

  await seite("waage-siebtraeger");
  await klick("[data-weg2]");
  await muss(`!!document.querySelector("[data-suchen2]")`);
  aus.weg = [(await get("/api/v1/waage/dosis")).eingerichtet, (await get("/api/v1/waage")).eingerichtet];
  await seite("maschine");
  await klick(DZ);
  await schlaf(800);
  aus.ohneZweite = [await js(`document.querySelector(".blatt [data-zweite]").innerHTML`), await js(`[...document.querySelector("#f-sieb").options].map(o => o.text)`)];
  // Siebträger mit Kaffee von Hand: 619 g − 600,5 g
  await tippe("#f-sieb", "3"); await tippe("#f-gewogen", "619");
  aus.rechnung = await blatt();
  await beide("dosis_hand");
  await klick('.blatt [data-b="ok"]');
  await muss(`!document.querySelector(".blatt")`);
  await muss(`document.querySelector("${DZ}").innerText.includes("18,5")`);
  aus.vonHand = [(await siebe()).length, (await get("/api/v1/zustand")).regel.waage.ziel_g];
  // Bei „Gewicht“ bleibt das Ziel, die Dosis ändert nur das Verhältnis. Der Kaffee allein geht mit gespeichertem Leergewicht genauso
  await post("regeln", { "shot.ende_art": "gewicht" }, "PUT");
  await muss(`document.querySelector("${DZ}").innerText.includes("36")`);
  await klick(DZ);
  await muss(`!document.querySelector("[data-sieb]").hidden`);
  await tippe("#f-gewogen", "20");
  aus.fest = await blatt();
  await klick('.blatt [data-b="ok"]');
  await muss(`!document.querySelector(".blatt")`);
  await schlaf(1200);
  aus.festDanach = [(await get("/api/v1/zustand")).regel.waage.ziel_g, (await get("/api/v1/zustand")).regel.waage.dosis_g];

  // Ende des Bezugs ohne Rezept: Die Dosis nimmt das Ziel mit
  await seite("ende");
  aus.arten = await js(`[...document.querySelectorAll("[data-wert]")].map(b => b.innerText.replace("✓", "").trim())`);
  await post("regeln", { "shot.dosis_doppelt_g": null, "shot.ausbeute_g": null }, "PUT");
  await seite("maschine"); await seite("ende");
  await klick('[data-wert="verhaeltnis"]');
  await muss(`!!document.querySelector('[data-regel="shot.dosis_doppelt_g"]')`);
  await schlaf(400);
  const regeln = async () => { const r = await get("/api/v1/regeln"); return [r["shot.ende_art"], r["shot.dosis_doppelt_g"], r["shot.ausbeute_g"]]; };
  aus.endeVorgabe = await regeln();
  for (let i = 0; i < 5; i++) await klick('[data-regel="shot.dosis_doppelt_g"][data-r="1"]');
  await schlaf(400);
  aus.endeDosis = await regeln();
  await beide("ende_ratio");

  // Im Rezept
  const wertVon = id => js(`document.querySelector("#f-${id}")?.value ?? null`);
  const subs = () => js(`document.querySelector('[data-ende-wahl="verhaeltnis"] .sub').innerText`);
  await seite("rezepte");
  await klick("[data-neu]");
  await tippe("#f-kurzname", "Ratio");
  await klick('[data-ende-wahl="verhaeltnis"]');
  aus.rezeptVorgabe = [await wertVon("dosis_g"), await wertVon("ausbeute_g"), await wertVon("ratio"), await subs()];
  await tippe("#f-ratio", "2,5");
  aus.rezeptRatio = [await wertVon("ausbeute_g"), await wertVon("ratio"), await subs()];
  await tippe("#f-dosis_g", "20");
  aus.rezeptDosis = [await wertVon("ausbeute_g"), await wertVon("ratio"), await subs()];
  await tippe("#f-ausbeute_g", "60");
  aus.rezeptAusbeute = [await wertVon("dosis_g"), await wertVon("ratio")];
  aus.rezeptSiebe = await js(`[...document.querySelector("#f-siebtraeger").options].map(o => o.text)`);
  await tippe("#f-siebtraeger", "3");
  await js(`document.querySelector("#f-ende").scrollIntoView({ block: "center" })`);
  await beide("rezept_ratio");
  await klick('[data-ende-wahl="gewicht"]');
  aus.ohneRatio = [await wertVon("ratio"), await wertVon("siebtraeger")];
  await tippe("#f-dosis_g", "15");
  aus.gewichtFest = await wertVon("ausbeute_g");
  await klick('[data-ende-wahl="verhaeltnis"]');
  aus.siebBleibt = await wertVon("siebtraeger");
  await klick(".blatt [data-b=sichern]");
  await muss(`!document.querySelector(".blatt")`);
  aus.rezept = (await get("/api/v1/rezepte")).rezepte.find(r => r.kurzname === "Ratio");
  await foto("rezept_ratio_offen");
  // Der Siebträger ist weg: Das Rezept steht wieder auf „Automatisch“
  await post("waage/dosis", { aktion: "siebtraeger_loeschen", id: 3 });
  await klick("[data-bearbeiten]");
  await muss(`!!document.querySelector("#f-siebtraeger")`);
  aus.siebWeg = await wertVon("siebtraeger");
  await klick(".blatt [data-b=sichern]");
  await muss(`!document.querySelector(".blatt")`);
  aus.siebWegDanach = (await get("/api/v1/rezepte")).rezepte.find(r => r.kurzname === "Ratio").siebtraeger;
  aus.fehler = fehler;
  console.log(JSON.stringify(aus));
} finally {
  try { ws?.close(); } catch { /* egal */ }
  proc.kill();
}
