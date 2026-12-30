// Startseite vermessen: Aussehen × Zustand × Breite in einem Chrome ohne Fenster.
// Aufruf: node layout_cdp.mjs <Adresse> <Chrome> <leerer Profilordner> [Ordner für Bildschirmfotos].
// LAYOUT_MUEHLE=1: mit eingerichteter (nur simulierter) Steckdose, dann steht rechts oben die Mühle.
import { spawn } from "node:child_process";
import { existsSync, readFileSync, writeFileSync } from "node:fs";

const [url, chrome, profil, bilder] = process.argv.slice(2);
const AUSSEHEN = ["A", "B", "C"], BREITEN = [390, 768, 900, 1100, 1460, 1920];
const schlaf = t => new Promise(r => setTimeout(r, t));
const proc = spawn(chrome, ["--headless=new", "--use-mock-keychain", "--remote-debugging-port=0", `--user-data-dir=${profil}`, "--no-first-run",
  "--disable-gpu", "--disable-extensions", "--mute-audio", "--hide-scrollbars", "about:blank"], { stdio: "ignore" });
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
  const senden = (pfad, koerper, methode = "POST") => js(`fetch("${pfad}", { method: "${methode}", headers: { "Content-Type": "application/json" }, body: ${JSON.stringify(JSON.stringify(koerper))} })
    .then(async r => { if (!r.ok) throw new Error("${pfad} " + r.status + " " + await r.text()); })`);
  const sim = k => senden("/api/v1/sim", k);
  const lage = (name, wert) => sim({ aktion: "lage", name, wert });
  const warte = async (code, was, ms = 30000) => { for (let t = 0; t < ms; t += 200) { if (await js(code)) return; await schlaf(200); } throw new Error("kommt nicht: " + was); };
  const breite = w => cdp("Emulation.setDeviceMetricsOverride", { width: w, height: 900, deviceScaleFactor: 1, mobile: w < 600 });

  // Wie ein Mensch es sieht: je Spalte die oberste Kante des ersten sichtbaren Kastens (nicht die Hüllen, die liegen immer gleich)
  const MESSEN = `(() => {
    const sichtbar = e => { const r = e.getBoundingClientRect(); return r.width > 0 && r.height > 0 && getComputedStyle(e).visibility !== "hidden"; };
    const zwei = document.querySelector("#inhalt .zwei"), links = zwei.querySelector("[data-teil=karten]"), rechts = zwei.querySelector("[data-teil=zeitplan]").parentElement;
    const kopf = zwei.querySelector("[data-teil=kopf]");
    const kaesten = spalte => [...spalte.querySelectorAll(":scope > *")].flatMap(e => e.matches("[data-teil]") ? [...e.children] : [e]).filter(sichtbar);
    // Der Termin in der Zeitplan-Pille hängt von der Uhrzeit ab („Heute“ ist kürzer): immer mit dem längsten Text messen
    for (const p of rechts.querySelectorAll(".pille")) {
      const gang = document.createTreeWalker(p, NodeFilter.SHOW_TEXT);
      for (let k; (k = gang.nextNode());) if (/\\d:\\d\\d/.test(k.data)) k.data = "Morgen 10:08";
    }
    const l = kaesten(links), r = kaesten(rechts);
    const oben = a => a.length ? Math.min(...a.map(e => e.getBoundingClientRect().top)) : null;
    const name = e => e.tagName.toLowerCase() + "." + String(e.getAttribute("class") || e.dataset.teil || "").replace(/ /g, ".");
    const alle = [...kaesten(kopf), ...l, ...r], stoss = [];
    alle.forEach((a, i) => alle.slice(i + 1).forEach(b => {
      const x = a.getBoundingClientRect(), y = b.getBoundingClientRect();
      const bx = Math.min(x.right, y.right) - Math.max(x.left, y.left), by = Math.min(x.bottom, y.bottom) - Math.max(x.top, y.top);
      if (bx > 1 && by > 1) stoss.push(name(a) + " × " + name(b) + " " + Math.round(bx) + "×" + Math.round(by));
    }));
    const inhalt = document.getElementById("inhalt");
    const zuBreit = [...inhalt.querySelectorAll("*")].filter(sichtbar).filter(e => {
      const k = e.getBoundingClientRect(), o = getComputedStyle(e);
      return k.right > document.documentElement.clientWidth + 1 || k.left < -1 ||
        (o.overflowX === "visible" && e.matches(".karte, .liste, .zeile, .knopf, button, a") && e.scrollWidth > e.clientWidth + 1 && e.clientWidth > 0);
    }).map(e => name(e) + " " + e.textContent.trim().slice(0, 30));
    const nav = document.getElementById("reiter").getBoundingClientRect();
    if (innerWidth >= 900) alle.forEach(e => { if (e.getBoundingClientRect().left < nav.right) stoss.push("Leiste × " + name(e)); });
    // „Netzstecker ziehen“: die Schrift hat die Farbe des Grundes, ohne eigenen Hintergrund wäre sie unsichtbar
    const g = document.querySelector("#baender .band.gefahr"), band = g && { grund: getComputedStyle(g).backgroundColor, schrift: getComputedStyle(g.querySelector(".band-text")).color };
    return { links: oben(l), rechts: oben(r), band, stoss, zuBreit, seite: document.documentElement.scrollWidth, teile: r.map(name) };
  })()`;

  const ZUSTAENDE = {
    bereit: async () => { await lage("fehler_aus"); await lage("bereit"); },
    standby: async () => { await lage("standby"); },
    aufheizen: async () => { await lage("einrichtung", "verbindung"); await lage("eingerichtet"); await senden("/api/v1/regel/sim", { zustand: "aufheizen" }); },
    fehler: async () => { await lage("fehler", 5); },
    bezug: async () => { await lage("fehler_aus"); await lage("bereit"); await schlaf(1500); await sim({ aktion: "bezug", dauer_s: 150 }); },   // zuletzt: danach steht noch „Shot fertig“
  };

  await cdp("Runtime.enable"); await cdp("Page.enable");
  await cdp("Emulation.setEmulatedMedia", { features: [{ name: "prefers-reduced-motion", value: "reduce" }] });
  await breite(1460);
  await cdp("Page.navigate", { url });
  await schlaf(2000);
  // LAYOUT_SPRACHE=3 (Français) oder 4 (Svenska): dieselbe Prüfung mit den langen Wörtern; die App folgt der Maschine
  if (process.env.LAYOUT_SPRACHE) {
    await senden("/api/v1/regel/einstellungen/sprache", { wert: Number(process.env.LAYOUT_SPRACHE) }, "PUT");
    await schlaf(1500);
    await cdp("Page.reload", {});   // die App fragt die Sprache sonst erst wieder nach 60 s
    await warte(`document.documentElement.lang !== "de"`, "Sprache der Maschine");
    await schlaf(1500);
  }
  if (process.env.LAYOUT_MUEHLE) await senden("/api/v1/muehle", { aktion: "einrichten", typ: "shelly", adresse: "192.0.2.61" });

  const aus = { messungen: [] };
  for (const [zustand, stellen] of Object.entries(ZUSTAENDE)) {
    await stellen();
    for (const aussehen of AUSSEHEN) {
      await senden("/api/v1/regeln", { "web.aussehen": aussehen }, "PUT");
      await breite(1460);
      await cdp("Page.navigate", { url: url + "#/maschine" });
      await cdp("Page.reload");
      await warte(`document.documentElement.dataset.aussehen === "${aussehen}" && document.querySelector("#inhalt .held-titel")?.dataset.z === "${zustand}"
        && !!document.querySelector("#inhalt [data-teil=karten] > *")`, `${aussehen} ${zustand}`);
      await schlaf(1200);
      // Die unsichtbare Tastfläche der Hinweis-Links ragt absichtlich hinaus, sie zählt nicht als „zu breit“
      await js(`document.head.insertAdjacentHTML("beforeend", "<style>.regel-hinweis::after { content: none !important }</style>")`);
      for (const w of BREITEN) {
        await breite(w);
        await schlaf(350);
        aus.messungen.push({ aussehen, zustand, breite: w, ...await js(MESSEN) });
        if (bilder) writeFileSync(`${bilder}/${aussehen}_${zustand}_${w}.png`, Buffer.from((await cdp("Page.captureScreenshot")).data, "base64"));
      }
    }
  }
  aus.fehler = fehler;
  console.log(JSON.stringify(aus));
} finally {
  try { ws?.close(); } catch { /* egal */ }
  proc.kill();
}
