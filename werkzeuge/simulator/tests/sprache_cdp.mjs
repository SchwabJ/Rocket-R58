// Jede Seite in jeder Sprache bei 390 px öffnen: kein deutscher Resttext, nichts abgeschnitten oder waagerecht rollend, kein JS-Fehler.
// Aufruf: node sprache_cdp.mjs <Adresse> <Chrome> <leerer Profilordner> <deutsche.json> [Ordner für Bildschirmfotos].
import { spawn } from "node:child_process";
import { existsSync, readFileSync, writeFileSync } from "node:fs";

const [url, chrome, profil, deutschDatei, bilder] = process.argv.slice(2);
const deutsch = JSON.parse(readFileSync(deutschDatei, "utf8"));   // je Sprache: deutsche Texte, die dort anders heißen
const CODES = { it: 0, en: 1, de: 2, fr: 3, sv: 4 };
const FOTOS = ["maschine", "rezepte", "logbuch", "heizung", "einstellungen", "temperaturen", "shot", "ende", "region", "zeitplan", "an-der-maschine"];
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
  let nr = 0, fehler = [];
  const offen = new Map();
  ws.onmessage = e => {
    const m = JSON.parse(e.data);
    if (m.id) { offen.get(m.id)?.(m); offen.delete(m.id); return; }
    if (m.method === "Runtime.exceptionThrown") fehler.push(m.params.exceptionDetails.exception?.description || m.params.exceptionDetails.text);
    if (m.method === "Runtime.consoleAPICalled" && m.params.type === "error") fehler.push(m.params.args.map(a => a.value ?? a.description ?? "").join(" "));
  };
  const cdp = (method, params = {}) => new Promise((r, f) => { const id = ++nr; offen.set(id, m => m.error ? f(new Error(method + ": " + m.error.message)) : r(m.result)); ws.send(JSON.stringify({ id, method, params })); });
  const js = async code => {
    const r = await cdp("Runtime.evaluate", { expression: code, awaitPromise: true, returnByValue: true });
    if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description || r.exceptionDetails.text);
    return r.result.value;
  };
  await cdp("Runtime.enable"); await cdp("Page.enable");
  await cdp("Emulation.setEmulatedMedia", { features: [{ name: "prefers-reduced-motion", value: "reduce" }] });
  await cdp("Emulation.setDeviceMetricsOverride", { width: 390, height: 844, deviceScaleFactor: 2, mobile: true });

  // Sichtbare Texte (auch Platzhalter und Beschriftungen für Vorleser) und alles, was übersteht oder abgeschnitten ist
  const LESEN = `(() => {
    const sichtbar = e => { const r = e.getBoundingClientRect(); return r.width > 0 && r.height > 0 && getComputedStyle(e).visibility !== "hidden"; };
    const texte = [], schmal = [];
    const gang = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
    for (let k; (k = gang.nextNode());) if (k.data.trim() && sichtbar(k.parentElement) && !k.parentElement.closest("script, style, .nur-vorleser")) texte.push(k.data.trim().replace(/\\s+/g, " "));
    for (const e of document.querySelectorAll("[placeholder], [aria-label], [title]")) if (sichtbar(e))
      for (const a of ["placeholder", "aria-label", "title"]) if (e.getAttribute(a)) texte.push(e.getAttribute(a).replace(/\\s+/g, " "));
    const name = e => e.tagName.toLowerCase() + "." + String(e.getAttribute("class") || "").replace(/ /g, ".") + " „" + e.textContent.trim().slice(0, 40) + "“";
    const rollt = e => { for (let p = e.parentElement; p && p !== document.body; p = p.parentElement) if (/auto|scroll/.test(getComputedStyle(p).overflowX)) return true; return false; };
    for (const e of document.body.querySelectorAll("*")) {
      if (!sichtbar(e) || e.closest("svg")) continue;
      const k = e.getBoundingClientRect(), o = getComputedStyle(e);
      if ((k.right > 391 || k.left < -1) && !rollt(e)) schmal.push("steht über: " + name(e));
      // eine Wahl in einer Einstellungszeile zeigt alle Möglichkeiten, sie rollt nicht
      else if (e.matches(".zeile .r .segment") && e.scrollWidth > e.clientWidth + 1) schmal.push("Wahl rollt: " + name(e));
      else if (e.matches("button, a, h1, h2, h3, .titel, .sub, .knopf, .segment > *, .blatt-titel, .pille") && e.clientWidth > 0 && e.scrollWidth > e.clientWidth + 1 && o.display !== "inline") {
        // Gemessen wird die Schrift selbst: scrollWidth zählt auch die vergrößerten Tippflächen (::after) mit
        const g = document.createTreeWalker(e, NodeFilter.SHOW_TEXT), r = document.createRange();
        for (let t; (t = g.nextNode());) { if (!t.data.trim() || !sichtbar(t.parentElement)) continue; r.selectNodeContents(t);
          if ([...r.getClientRects()].some(x => x.right > k.right + 1 || x.left < k.left - 1)) { schmal.push("abgeschnitten: " + name(e)); break; } }
      }
    }
    return { texte, schmal, seite: document.documentElement.scrollWidth, lang: document.documentElement.lang };
  })()`;

  const bericht = {};
  await cdp("Page.navigate", { url }); await schlaf(2500);
  for (const code of Object.keys(deutsch)) {
    await js(`fetch("/api/v1/regel/einstellungen/sprache", { method: "PUT", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ wert: ${CODES[code]} }) }).then(r => r.status)`);
    await schlaf(1500);
    await js(`localStorage.setItem("r58.sprache", "${code}")`);
    await cdp("Page.navigate", { url: url + "#/maschine" }); await cdp("Page.reload", {}); await schlaf(2500);
    const seiten = await js(`import("/app.js").then(m => m.SEITEN.map(s => s.id))`);
    const soll = new Set(deutsch[code].fehlt), gleich = new Set(deutsch[code].eigen), funde = { rest: {}, schmal: {}, fehler: {}, lang: "", seiten: 0 };
    for (const id of [...seiten, "maschine?blatt=soll"]) {
      fehler = [];
      await js(`location.hash = "#/${id}"`);
      await schlaf(id === "handbuch" ? 1500 : 1200);
      const l = await js(LESEN);
      funde.seiten++; funde.lang = l.lang;
      const rest = id === "handbuch" ? [] : [...new Set(l.texte.filter(t => !gleich.has(t) && (soll.has(t) || /\\b(und|ist|nicht|noch|wird|keine?|für|über|der|das|ein(e|en)?)\\b|ß/i.test(t))))];
      if (rest.length) funde.rest[id] = rest;
      if (l.schmal.length || l.seite > 390) funde.schmal[id] = [...new Set(l.schmal)].slice(0, 6).concat(l.seite > 390 ? ["Seite " + l.seite] : []);
      if (fehler.length) funde.fehler[id] = [...new Set(fehler)].slice(0, 3);
      if (bilder && FOTOS.includes(id)) writeFileSync(`${bilder}/${code}_${id}.png`, Buffer.from((await cdp("Page.captureScreenshot", { format: "png" })).data, "base64"));
      await js(`document.querySelectorAll(".blatt-grund").forEach(e => e.remove())`);
    }
    bericht[code] = funde;
  }
  console.log(JSON.stringify(bericht));
} finally {
  ws?.close();
  proc.kill();
}
