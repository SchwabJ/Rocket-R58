// Prüft die gebaute Demo (docs/demo/app) wie auf GitHub Pages: statischer Server unter einem Unterpfad, Chrome ohne Fenster.
// Öffnet jede Seite der App und bedient die Demo: keine Konsolenfehler, kein Abruf außerhalb des Unterpfads, kein Absturztext.
//   node werkzeuge/demo/test/app_test.mjs                 (Node ab 22, Google Chrome; gut zwei Minuten)
//   BILDER=ORDNER node werkzeuge/demo/test/app_test.mjs   dazu Bildschirmfotos in Handy- und Desktopbreite
import { spawn, execFileSync } from "node:child_process";
import fs from "node:fs"; import http from "node:http"; import os from "node:os"; import path from "node:path"; import { fileURLToPath } from "node:url";

const REPO = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../../..");
const APP = path.join(REPO, "docs/demo/app"), UNTER = "/Rocket-R58/demo/app/", BILDER = process.env.BILDER;
const CHROME = process.env.CHROME || "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome";
const ART = { ".html": "text/html", ".js": "text/javascript", ".css": "text/css", ".json": "application/json", ".svg": "image/svg+xml" };
const warte = ms => new Promise(r => setTimeout(r, ms));
const funde = [];
const pruefe = (gut, was) => { if (!gut) funde.push(was); };

execFileSync("python3", ["-B", path.join(REPO, "werkzeuge/demo/app_bauen.py"), "--pruefen"], { stdio: "inherit" });

const server = http.createServer((a, r) => {
  const u = decodeURIComponent(new URL(a.url, "http://x").pathname);
  const d = u.startsWith(UNTER) ? path.join(APP, u.slice(UNTER.length) || "index.html") : "";
  if (!d.startsWith(APP + path.sep) || !fs.existsSync(d) || !fs.statSync(d).isFile()) { r.writeHead(404); r.end(); return; }
  r.writeHead(200, { "Content-Type": `${ART[path.extname(d)] || "application/octet-stream"}; charset=utf-8` });
  r.end(fs.readFileSync(d));
});
await new Promise(r => server.listen(0, "127.0.0.1", r));
const URSPRUNG = `http://127.0.0.1:${server.address().port}`, BASIS = URSPRUNG + UNTER;

// ------------------------------------------------------------------ Chrome über CDP, mit Ereignissen
const profil = fs.mkdtempSync(path.join(os.tmpdir(), "r58-demo-test-"));
const chrome = spawn(CHROME, ["--headless=new", "--use-mock-keychain", "--remote-debugging-port=0", "--user-data-dir=" + profil, "--hide-scrollbars", "--no-first-run",
  "--disable-background-networking", "--lang=de-DE", "about:blank"], { stdio: ["ignore", "ignore", "pipe"], env: { ...process.env, LANG: "de_DE.UTF-8" } });
const ende = async () => { chrome.kill(); server.close(); await warte(400); fs.rmSync(profil, { recursive: true, force: true, maxRetries: 5 }); };
let wo = "Start";
const frist = setTimeout(async () => { console.error([...new Set(funde)].join("\n") + `\nZeit überschritten bei „${wo}“`); await ende(); process.exit(1); }, BILDER ? 300000 : 180000);
try {
  const adresse = await new Promise(r => chrome.stderr.on("data", d => { const m = /ws:\/\/\S+/.exec(d); if (m) r(m[0]); }));
  const ziel = (await (await fetch(`http://127.0.0.1:${new URL(adresse).port}/json`)).json()).find(x => x.type === "page");
  const ws = new WebSocket(ziel.webSocketDebuggerUrl);
  await new Promise(r => { ws.onopen = r; });
  let id = 0;
  const offen = new Map();
  ws.onmessage = e => {
    const m = JSON.parse(e.data), p = m.params;
    if (offen.has(m.id)) { offen.get(m.id)(m); offen.delete(m.id); return; }
    if (m.method === "Runtime.exceptionThrown") funde.push(`${wo}: Ausnahme ${p.exceptionDetails.exception?.description || p.exceptionDetails.text}`);
    if (m.method === "Runtime.consoleAPICalled" && ["error", "warning", "assert"].includes(p.type))
      funde.push(`${wo}: Konsole ${p.args.map(a => a.description || a.value).join(" ")}`);
    if (m.method === "Log.entryAdded" && ["error", "warning"].includes(p.entry.level) && !p.entry.text.includes("apple-mobile-web-app-capable")) funde.push(`${wo}: ${p.entry.text} ${p.entry.url || ""}`);
    if (m.method === "Network.requestWillBeSent") {
      const u = p.request.url;
      if (!u.startsWith(BASIS) && !u.startsWith("data:") && !u.startsWith("blob:") && u !== "about:blank") funde.push(`${wo}: Abruf außerhalb ${u}`);
    }
    if (m.method === "Page.javascriptDialogOpening") s("Page.handleJavaScriptDialog", { accept: true });
  };
  const s = (method, params = {}) => new Promise(r => { offen.set(++id, r); ws.send(JSON.stringify({ id, method, params })); });
  const js = async x => {
    const r = await s("Runtime.evaluate", { expression: x, awaitPromise: true, returnByValue: true });
    if (r.result?.exceptionDetails) throw Error(`${wo}: ${r.result.exceptionDetails.exception?.description || x}`);
    return r.result?.result?.value;
  };
  /** Warten, bis der Ausdruck wahr ist. */
  const bis = async (x, was, ms = 6000) => {
    if (process.env.LAUT) console.log((performance.now() / 1000).toFixed(1), wo, "·", was);
    for (const t = Date.now(); Date.now() - t < ms; await warte(100)) if (await js(x)) return true;
    funde.push(`${wo}: nicht eingetreten: ${was}`);
    return false;
  };
  const breite = async (w, h) => s("Emulation.setDeviceMetricsOverride", { width: w, height: h, deviceScaleFactor: BILDER ? 2 : 1, mobile: w < 600 });
  const bild = async name => {
    if (!BILDER) return;
    fs.mkdirSync(BILDER, { recursive: true });
    await warte(350);
    const r = await s("Page.captureScreenshot", { format: "png" });
    fs.writeFileSync(path.join(BILDER, name + ".png"), Buffer.from(r.result.data, "base64"));
  };
  for (const d of ["Runtime.enable", "Log.enable", "Network.enable", "Page.enable"]) await s(d);
  await breite(390, 844);

  const TEXT = "document.querySelector('#inhalt').innerText";
  const geh = async (hash, warten = 500) => {
    wo = hash;
    await js(`location.hash = ${JSON.stringify("#/" + hash)}`);
    await warte(warten);
    for (let i = 0; i < 100 && await js(`/Lädt …|Verbinde …/.test(${TEXT})`); i++) await warte(100);   // auf einem vollen Rechner dauert es länger
  };
  const klick = async sel => { if (!await bis(`!!document.querySelector(${JSON.stringify(sel)})`, "Knopf " + sel)) return; await js(`document.querySelector(${JSON.stringify(sel)}).click()`); };
  const LEISTE = "document.querySelector('demo-leiste').shadowRoot";
  const leiste = async a => js(`${LEISTE}.querySelector('[data-a="${a}"]').click()`);
  const api = async (pfad, methode, koerper) => js(`fetch("/api/v1/${pfad}", ${JSON.stringify({ method: methode || "GET", ...(koerper && { body: JSON.stringify(koerper) }) })}).then(async r => ({ status: r.status, ...(await r.json()) }))`);
  const seitePruefen = async (name) => {
    const t = await js(TEXT);
    pruefe(t.trim().length > 20, `${name}: Seite ist leer`);
    pruefe(!/ließ sich nicht laden|Nicht ladbar|\bNaN\b|undefined|\[object|Lädt …|Verbinde …|Gibt es hier nicht|gibt es nur/.test(t), `${name}: verdächtiger Text: ${t.match(/.{0,30}(ließ sich nicht laden|Nicht ladbar|NaN|undefined|\[object|Lädt …|Verbinde …|Gibt es hier nicht|gibt es nur).{0,30}/s)?.[0]}`);
    pruefe(!await js("/Keine Verbindung|Demo-Werte/.test(document.querySelector('#baender').innerText)"), `${name}: Band „Keine Verbindung“ oder „Demo-Werte“`);
    pruefe(await js("document.documentElement.scrollWidth <= innerWidth"), `${name}: Seite ist breiter als das Fenster`);
  };

  wo = "Start";
  await s("Page.navigate", { url: BASIS });
  await bis("document.querySelector('#inhalt .held-titel')?.textContent.length > 2", "Startseite");
  await bis(`!!${LEISTE}.querySelector('[data-a="kaffee"]')`, "Demo-Leiste");
  await seitePruefen("maschine");
  await bild("h_maschine");

  // Jede Seite, die die App kennt. Die der Ersatzplatine und der Originalsoftware sind in der Demo nirgends verlinkt
  const NUR_ANDERE = ["licht", "toene", "fuehler", "anschluesse", "diagnose", "service", "inbetrieb", "einrichtung", "analyse"];
  const seiten = (await js("import('./app.js').then(m => m.SEITEN.map(x => x.id))")).filter(x => !NUR_ANDERE.includes(x));
  const verlinkt = new Set();
  for (const x of seiten) {
    await geh(x, x === "heizung" || x === "regler" ? 900 : 250);
    await seitePruefen(x);
    for (const h of await js("[...document.querySelectorAll('#inhalt a[href^=\"#/\"]')].map(a => a.getAttribute('href').slice(2).split('?')[0])")) verlinkt.add(h);
    await bild("h_" + x);
    await js("scrollTo(0, 1e6)");
    await bild("h_" + x + "_unten");
  }
  for (const x of NUR_ANDERE) pruefe(!verlinkt.has(x), `Seite „${x}“ ist verlinkt, wird aber nicht geprüft`);

  // Standby und Ein
  await geh("maschine");
  // Aus dem Stand beim Öffnen ist sie inzwischen (die Seiten oben) durchgewärmt
  await bis("/Bereit/.test(document.querySelector('.held-titel').textContent)", "Maschine wird bereit", 30000);
  await bild("h_bereit");
  await klick('[data-knopf="standby"]');
  await bis("/Standby/.test(document.querySelector('.held-titel').textContent)", "Standby");
  await bild("h_standby");
  await klick('[data-knopf="ein"]');
  await bis("/Heizt|Durchw|Bereit/.test(document.querySelector('.held-titel').textContent)", "Einschalten");
  await bild("h_heizt");
  // Sollwert ändern
  await klick("[data-soll-blatt]");
  await warte(400);
  await klick('.soll-tasten [data-r="1"]');
  await bis("fetch('/api/v1/zustand').then(r => r.json()).then(z => z.werte['kessel.kaffee.soll'].wert === 94)", "Soll 94 °C");
  await bild("h_soll");
  await klick('.blatt [data-b="zu"]');
  // Mühle
  await klick("[data-muehle]");
  await bis("fetch('/api/v1/muehle').then(r => r.json()).then(m => m.anzeige === 2)", "Mühle an");
  // Vorbrühen, Bezug, Logbuch (kurze Zeiten, damit der Test kurz bleibt)
  await geh("vorbruehen", 600);
  await klick("[data-vorbr-an]");
  await bis("!!document.querySelector('[data-zeit=\"vorbruehen_ms\"]')", "Vorbrühen an");
  await bild("h_vorbruehen_an");
  await api("regel/einstellungen/vorbruehen_ms", "PUT", { wert: 800 });
  await api("regel/einstellungen/vorbruehen_pause_ms", "PUT", { wert: 700 });
  await api("regeln", "PUT", { "bezugsklassen.spuelen_bis_s": 3 });
  const vorher = (await api("logbuch?anzahl=200")).eintraege.length;
  await geh("maschine");
  await leiste("kaffee");
  wo = "Bezug";
  await bis(`/Vorbrühen/.test(${LEISTE}.textContent)`, "Vorbrühen läuft");
  pruefe((await api("zustand")).werte["bezug.dauer_s"].wert === 0, "Shot-Zeit zählt schon im Vorbrühen");
  await bis(`/Hebel runter · [2-9] s/.test(${LEISTE}.textContent)`, "Shot läuft", 8000);
  await bild("h_bezug");
  await bis("fetch('/api/v1/zustand').then(r => r.json()).then(z => z.werte['bezug.dauer_s'].wert > 3.5)", "Shot länger als ein Spülen");
  await leiste("kaffee");
  await bis("/Shot fertig/.test(document.querySelector('.held-titel').textContent)", "Shot fertig");
  await bild("h_shot_fertig");
  pruefe((await api("logbuch?anzahl=200")).eintraege.length === vorher + 1, "Bezug steht nicht im Logbuch");
  // Waage: Der Bezug endet beim Zielgewicht von selbst, danach stehen Gewicht und Kurve im Logbuch
  await geh("maschine");
  await leiste("kaffee");
  wo = "Bezug mit Waage";
  await bis("!!document.querySelector('[data-waage-ziel]') && !!document.querySelector('.shot-kurve')", "Ziel und Kurve im Bezug", 12000);
  pruefe((await api("regel/waage", "POST", { aktion: "ziel", ziel_g: 12 })).ziel_g === 12, "Ziel im Bezug");
  await warte(3000);
  await bild("h_bezug_waage");
  await bis("/Shot fertig/.test(document.querySelector('.held-titel').textContent)", "Shot endet nach Gewicht", 20000);
  await bis("fetch('/api/v1/logbuch?anzahl=1').then(r => r.json()).then(l => l.eintraege[0].waage?.beendet === 'gewicht' && Math.abs(l.eintraege[0].waage.gewicht_g - 12) < 1)", "Gewicht im Logbuch", 8000);
  await geh("logbuch", 600);
  await klick("#inhalt [data-nr]");
  await bis("!!document.querySelector('.aufklapp .shot-kurve') && /von 12/.test(document.querySelector('#inhalt').innerText)", "Kurve im Logbuch");
  await bild("h_logbuch_waage");
  await geh("waage", 400);
  await klick("[data-entfernen]");
  await klick('.blatt [data-b="weg"]');
  await klick("[data-suchen]");
  await klick('[data-fund="0"]');
  await bis("!!document.querySelector('[data-tara]')", "Waage wieder eingerichtet");
  // Zwischen den Bezügen ist sie aus, der Hebel schaltet sie ein. Die Karte zeigt so lange „–“
  pruefe(await js("!!document.querySelector('#inhalt [data-regel=\"waage.aus_nach_min\"]')"), "Ausschalten nach dem Bezug");
  await api("waage", "POST", { aktion: "aus" });
  const schalter = an => `document.querySelector('#inhalt [data-waage-schalten]')?.getAttribute('aria-checked') === '${an}'`;
  await bis(schalter(false), "Waage aus");
  await klick("#inhalt [data-waage-schalten]");
  await bis(`${schalter(true)} && !!document.querySelector('[data-tara]')`, "Waage von Hand an");
  await klick("#inhalt [data-waage-schalten]");
  await bis(`${schalter(false)} && !document.querySelector('[data-tara]')`, "Waage von Hand aus");
  await geh("maschine");
  await leiste("kaffee");
  await bis("document.querySelectorAll('.shot-paar b')[1]?.innerText === '–'", "Karte mit Waage ohne Wert");
  await bis("/^\\d/.test(document.querySelectorAll('.shot-paar b')[1]?.innerText || '')", "Gewicht kommt nach", 9000);
  await leiste("kaffee");
  await bis("/Shot fertig/.test(document.querySelector('.held-titel').textContent)", "Shot von Hand beendet");
  // Auto-PID
  await geh("regler", 900);
  await klick('[data-lern="starten"][data-kessel="kaffee"]');
  await bis("!!document.querySelector('[data-lern=\"abbrechen\"]')", "Anlernen läuft");
  await bild("h_anlernen");
  await klick('[data-lern="abbrechen"]');
  // Was es in der Demo nicht gibt: freundliche Antwort, kein 401, kein Absturz
  for (const [p, k] of [["wlan", { ssid: "x" }], ["matter", { aktion: "kopplung_starten" }], ["zugang", { neu: "x" }], ["mqtt", {}], ["admin/neustart", {}], ["platine/software/aktualisieren", {}]]) {
    const r = await api(p, "POST", k);
    pruefe(r.status === 409 && r.fehler === "In der Demo nicht möglich", `${p}: ${r.status} ${r.fehler}`);
  }
  // Regel und Rezept überleben das Neuladen
  await api("regeln", "PUT", { "shot.ziel_von_s": 22 });
  pruefe((await api("rezepte", "POST", { kurzname: "Testbohne" })).status === 201, "Rezept anlegen");
  pruefe((await api("rezepte/standard", "PUT", { id: 2 })).status === 200 && (await api("rezepte")).standard === 2, "Als Standard");
  wo = "Neuladen";
  await s("Page.reload");
  await warte(900);
  pruefe((await api("regeln"))["shot.ziel_von_s"] === 22, "Regel nach dem Neuladen weg");
  pruefe((await api("rezepte")).rezepte.some(r => r.kurzname === "Testbohne"), "Rezept nach dem Neuladen weg");
  pruefe((await api("rezepte")).standard === 2, "Standard nach dem Neuladen weg");
  pruefe((await api("rezepte/standard", "PUT", { id: null })).status === 200 && (await api("rezepte")).standard === null, "Standard aufheben");
  // Störung zeigen, Seiten dazu, quittieren
  await geh("maschine", 700);
  await leiste("stoer");
  wo = "Störung";
  await bis("/Fehler/.test(document.querySelector('#inhalt').innerText)", "Fehlerbild");
  await warte(800);
  await bild("h_stoerung");
  await geh("fehler", 600);
  await seitePruefen("fehler (Störung)");
  await geh("fehler?nr=12", 600);
  await seitePruefen("fehler 12");
  await bild("h_fehler12");
  await bis(`/Quittieren/.test(${LEISTE}.textContent)`, "Ursache weg", 15000);
  await leiste("stoer");
  await bis("fetch('/api/v1/zustand').then(r => r.json()).then(z => z.regel.fehler.length === 0 && z.regel.zustand.nr === 3)", "quittiert");

  // Bedienen über die Oberfläche: nichts davon darf ins Leere gehen (das fällt unten bei „unbekannt“ auf)
  await geh("temperaturen", 700);   // nach dem Quittieren steht die Maschine im Standby
  await klick("[data-heiz-an]");
  await bis("fetch('/api/v1/regel/einstellungen').then(r => r.json()).then(e => e.einstellungen.find(x => x.name === 'heiz_summe_prozent').wert === 200)", "beide Heizungen zugleich");
  await bild("h_beide_heizungen");
  await geh("zeitplan", 600);
  await klick("[data-plan-aktiv]");
  await bis("fetch('/api/v1/plaene').then(r => r.json()).then(p => p.plaene[0].aktiv === false)", "Plan ausgeschaltet");
  // Uhrzeit: von Hand stellen, danach wieder aus dem Internet
  await geh("region", 600);
  await klick('[data-einheit="uhr.quelle"][data-wert="manuell"]');
  await bis("!!document.querySelector('[data-uhr=\"zeit\"]')?.value", "Felder zum Stellen der Uhr");
  await bild("h_uhr_manuell");
  pruefe((await api("uhr", "POST", { zeit: "2027-03-04T05:06" })).zeit === "2027-03-04T05:06", "Uhr von Hand gestellt");
  pruefe((await api("uhr", "POST", { zeit: "2027-02-31T05:06" })).status === 400, "ungültige Uhrzeit angenommen");
  await klick('[data-einheit="uhr.quelle"][data-wert="internet"]');
  await bis("fetch('/api/v1/uhr').then(r => r.json()).then(u => u.quelle === 'internet' && !u.zeit.startsWith('2027-03-04'))", "Uhr wieder aus dem Internet");
  pruefe((await api("uhr", "POST", { zeit: "2027-03-04T05:06" })).status === 409, "Uhr trotz Internet gestellt");
  pruefe((await api("regeln", "PUT", { "uhr.zone": "Mond/Krater" })).status === 400, "unbekannte Zeitzone angenommen");
  await geh("erinnerungen", 600);
  await klick('[data-erledigt="rueckspuelen"]');
  await klick('.blatt [data-b="ja"]');
  await bis("fetch('/api/v1/wartung').then(r => r.json()).then(w => w.wartungen[0].seit === 0)", "Rückspülen erledigt");
  for (const [p, m, k] of [["muehle", "POST", { aktion: "entfernen" }], ["muehle", "POST", { aktion: "einrichten", typ: "shelly", adresse: "muehle.local" }],
    ["plaene", "PUT", { plaene: [{ name: "Test", tage: [1], art: "ein_um", zeit: "07:00", aktiv: true, modus: "bereit" }] }], ["rezepte/1", "PUT", { mahlgrad: "11" }],
    ["logbuch/" + (await api("logbuch?anzahl=1")).eintraege[0].nr, "PUT", { notiz: "Test" }]]) pruefe((await api(p, m, k)).status < 300, `${m} ${p} geht nicht`);
  // Service: Ausgang halten
  await api("regel/befehl", "POST", { befehl: "standby" });
  pruefe((await api("platine/service", "POST", { an: true })).status === 200, "Service an");
  pruefe((await api("platine/service/ausgang", "POST", { ausgang: "pumpe", an: true })).rest_ms === 5000, "Pumpe im Service");
  await geh("platine-service", 900);
  await bild("h_service_an");
  await api("platine/service", "POST", { an: false });
  // Anlernen bis zum Ende
  await api("regel/befehl", "POST", { befehl: "ein" });
  pruefe((await api("platine/lernen", "POST", { aktion: "starten", kessel: "kaffee" })).status === 200, "Anlernen starten");
  await bis("fetch('/api/v1/platine/lernen').then(r => r.json()).then(l => !l.laeuft && l.kessel[0].stand === 'fertig')", "angelernt", 30000);
  await geh("regler", 900);
  await seitePruefen("regler angelernt");
  await bild("h_angelernt");
  // Die beiden anderen Störungen
  for (const nr of [1, 4]) {
    await geh("maschine", 500);
    await leiste("stoer");
    wo = "Störung F" + nr;
    if (!(await api("zustand")).regel.fehler.some(f => f.nr === nr)) funde.push(`erwartet war F0${nr}`);
    for (const x of ["maschine", "platine-diagnose", "fehler?nr=" + nr]) {
      await geh(x, 900);
      const t = await js(TEXT);
      pruefe(t.length > 40 && !/\bNaN\b|undefined|\[object|ließ sich nicht/.test(t), `F0${nr} ${x}: ${t.slice(0, 200)}`);
      await bild(`h_f${nr}_${x.split("?")[0]}`);
    }
    await bis(`/Quittieren/.test(${LEISTE}.textContent)`, "Ursache weg", 15000);
    await leiste("stoer");
    await bis("fetch('/api/v1/zustand').then(r => r.json()).then(z => z.regel.fehler.length === 0)", "quittiert");
  }
  // Die Leiste passt auch auf schmale Handys, mit den längsten Beschriftungen
  for (const w of [320, 360, 375, 390]) {
    await breite(w, 800);
    await warte(200);
    const ueber = await js(`(() => { const w = ${LEISTE}, k = [...w.querySelectorAll('button')];
      k[1].textContent = "Hebel runter · 28 s"; k[2].textContent = "Störung läuft …";
      const l = w.querySelector('.l').getBoundingClientRect();
      return l.left < 0 || l.right > innerWidth || k.some(b => b.scrollWidth > b.clientWidth + 1 || b.getBoundingClientRect().right > l.right) || w.querySelector('.l').scrollWidth > w.querySelector('.l').clientWidth; })()`);
    pruefe(!ueber, `Demo-Leiste läuft bei ${w} px über`);
    await bild("h_breite_" + w);
  }
  await breite(390, 844);

  // Desktop, die wichtigsten Seiten; die übrigen Aussehen
  await breite(1280, 860);
  await geh("maschine");
  await klick('[data-knopf="ein"]');
  await bis("/Heizt|Durchw|Bereit|Shot fertig/.test(document.querySelector('.held-titel').textContent)", "Einschalten (Desktop)");
  for (const x of ["maschine", "heizung", "regler", "platine-diagnose", "einstellungen", "rezepte"]) { await geh(x, 800); await seitePruefen(x + " (Desktop)"); await bild("d_" + x); }
  await breite(390, 844);
  for (const a of ["A", "C"]) { await api("regeln", "PUT", { "web.aussehen": a }); await geh("einstellungen", 300); await geh("maschine", 900); await bild("h_aussehen_" + a); }
  // Eine fremde Sicherung bringt nur gültige Werte hinein, nie HTML
  wo = "fremde Sicherung";
  const boese = '<img src=x onerror="window.__boese=1">';
  const plan = { id: "p1", name: "Werktag", tage: [1], art: "bereit_um", zeit: "06:45", aus: "09:00", modus: "bereit", aktiv: true };
  for (const k of [{ regeln: { "shot.ziel_von_s": boese } }, { regeln: { "shot.ziel_von_s": 9999 } }, { regeln: { "anzeige.nacht_von": boese } }, { regeln: { "web.aussehen": boese } },
    { regeln: { [boese]: 1 } }, ...["id", "name", "zeit", "aus", "art", "modus"].map(f => ({ plaene: { plaene: [{ ...plan, [f]: boese }] } })), { plaene: { plaene: [{ ...plan, tage: [boese] }] } }]) {
    const code = await js(`fetch("/api/v1/admin/sicherung", ${JSON.stringify({ method: "POST", body: JSON.stringify(k) })}).then(r => r.status)`);
    pruefe(code === 400, `fremde Sicherung angenommen (${code}): ${JSON.stringify(k).slice(0, 90)}`);
  }
  pruefe(await js(`fetch("/api/v1/regeln", ${JSON.stringify({ method: "PUT", body: JSON.stringify({ "shot.ziel_von_s": boese }) })}).then(r => r.status)`) === 400, "Regel mit HTML angenommen");
  pruefe(await js(`fetch("/api/v1/plaene", ${JSON.stringify({ method: "PUT", body: JSON.stringify({ plaene: [{ ...plan, zeit: boese }] }) })}).then(r => r.status)`) === 400, "Plan mit HTML angenommen");
  const eigene = await api("admin/sicherung");
  pruefe(await js(`fetch("/api/v1/admin/sicherung", ${JSON.stringify({ method: "POST", body: JSON.stringify(eigene) })}).then(r => r.status)`) === 200, "die eigene Sicherung lässt sich nicht einspielen");
  await geh("maschine", 600); await geh("zeitplan", 600);
  pruefe(!await js("window.__boese"), "Code aus der Sicherung lief");
  // Zurücksetzen
  wo = "Zurücksetzen";
  await leiste("neu");
  await warte(1000);
  pruefe((await api("regeln"))["shot.ziel_von_s"] === 25, "Zurücksetzen: Regel noch geändert");
  pruefe(!(await api("rezepte")).rezepte.some(r => r.kurzname === "Testbohne"), "Zurücksetzen: Rezept noch da");

  const unbekannt = await js("window.__demoUnbekannt");
  pruefe(!unbekannt.length, "Anfragen ohne Antwort im Modell: " + unbekannt.join(", "));
  console.log(`${seiten.length} Seiten geöffnet`);
} finally {
  clearTimeout(frist);
  await ende();
}
if (funde.length) { console.error([...new Set(funde)].join("\n")); console.error(`FEHLGESCHLAGEN: ${funde.length} Funde`); process.exit(1); }
console.log("Demo in Ordnung");
