// Alle Waagenseiten in fünf Sprachen und drei Aussehen auf dem schmalen iPhone: Jeder sichtbare Text muss in seinem Knopf, seiner Zeile
// oder Karte bleiben. Gemessen wird der Text selbst, nicht sein Element (.knopf .nw hat keine eigene Fläche).
// Aufruf: node waage_texte_cdp.mjs <Port> <Chrome> <leerer Ordner> [Ordner für Bildschirmfotos]
import { spawn } from "node:child_process";
import { existsSync, readFileSync, writeFileSync } from "node:fs";

const [port, chrome, ordner, bilder] = process.argv.slice(2), url = `http://127.0.0.1:${port}/`;
const SPRACHEN = ["it", "en", "de", "fr", "sv"];
const schlaf = ms => new Promise(r => setTimeout(r, ms));
const proc = spawn(chrome, ["--headless=new", "--remote-debugging-port=0", `--user-data-dir=${ordner}/profil`, "--no-first-run", "--disable-gpu", "--hide-scrollbars", "about:blank"], { stdio: "ignore" });
let ws;
try {
  const datei = `${ordner}/profil/DevToolsActivePort`;
  for (let i = 0; i < 100 && !existsSync(datei); i++) await schlaf(100);
  const cp = readFileSync(datei, "utf8").split("\n")[0];
  let ziel;
  for (let i = 0; i < 50 && !ziel; i++) { ziel = (await (await fetch(`http://127.0.0.1:${cp}/json/list`)).json()).find(t => t.type === "page"); if (!ziel) await schlaf(100); }
  ws = new WebSocket(ziel.webSocketDebuggerUrl);
  await new Promise((r, f) => { ws.onopen = r; ws.onerror = f; });
  let nr = 0;
  const offen = new Map();
  ws.onmessage = e => { const m = JSON.parse(e.data); offen.get(m.id)?.(m); offen.delete(m.id); };
  const cdp = (method, params = {}) => new Promise((r, f) => { const id = ++nr; offen.set(id, m => m.error ? f(new Error(method + ": " + m.error.message)) : r(m.result)); ws.send(JSON.stringify({ id, method, params })); });
  const js = async code => {
    const r = await cdp("Runtime.evaluate", { expression: code, awaitPromise: true, returnByValue: true });
    if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description || r.exceptionDetails.text);
    return r.result.value;
  };
  const muss = async (code, ms = 12000) => { for (let t = 0; t < ms; t += 150) { if (await js(code)) return; await schlaf(150); } throw new Error("kommt nicht: " + code); };
  const senden = async (pfad, koerper, method = "POST") => {
    const r = await fetch(url + "api/v1/" + pfad, { method, headers: { "Content-Type": "application/json" }, body: JSON.stringify(koerper) });
    if (!r.ok) throw new Error(`${pfad} ${r.status} ${await r.text()}`);
  };
  const MESSEN = `(() => {
    const aus = new Set(), blatt = document.querySelector(".blatt"), gang = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
    for (let k; (k = gang.nextNode());) {
      const e = k.parentElement;
      if (!k.data.trim() || e.closest("script, style, #toast") || (blatt && !blatt.contains(e)) || !e.checkVisibility({ opacityProperty: true, visibilityProperty: true })) continue;
      const b = document.createRange();
      b.selectNodeContents(k);
      const r = b.getBoundingClientRect(), t = k.data.trim().slice(0, 40);
      if (r.width < 1) continue;
      if (r.right > innerWidth + 1 || r.left < -1) aus.add("aus dem Bild: " + t);
      for (let p = e; p && p !== document.body; p = p.parentElement) {
        const c = p.getBoundingClientRect();
        if (p.matches("button, a, .knopf, .pille, .zeile, .karte, .liste") && c.width && (r.right > c.right + 1 || r.left < c.left - 1)) { aus.add("ragt aus " + p.tagName.toLowerCase() + "." + p.className + ": " + t); break; }
        if (/hidden|clip/.test(getComputedStyle(p).overflowX) && c.width && (r.right > c.right + 1 || r.left < c.left - 1)) { aus.add("abgeschnitten: " + t); break; }
      }
    }
    return [...aus];
  })()`;

  await cdp("Page.enable");
  await cdp("Emulation.setDeviceMetricsOverride", { width: 375, height: 812, deviceScaleFactor: 1, mobile: true });
  await senden("waage", { aktion: "einrichten", adresse: "192.0.2.70" });
  await senden("regeln", { "shot.ende_art": "zuerst", "shot.ausbeute_g": 30, "shot.ende_s": 90 }, "PUT");
  const plaene = { plaene: (await (await fetch(url + "api/v1/plaene")).json()).plaene }, aus = {};
  for (const sprache of SPRACHEN) for (const aussehen of ["A", "B", "C"]) {
    await senden("regel/einstellungen/sprache", { wert: SPRACHEN.indexOf(sprache) }, "PUT");
    await senden("regeln", { "web.aussehen": aussehen }, "PUT");
    await cdp("Page.navigate", { url: url + "#/waage" });
    await schlaf(200);
    await js(`localStorage.setItem("r58.sprache", "${sprache}"); localStorage.setItem("r58.aussehen2", "${aussehen}"); 1`);
    await cdp("Page.reload");
    const messen = async name => {
      await schlaf(500);
      const fall = `${sprache} ${aussehen} ${name}`;
      aus[fall] = await js(MESSEN);
      if (bilder) writeFileSync(`${bilder}/${fall.replace(/ /g, "_")}.png`, Buffer.from((await cdp("Page.captureScreenshot")).data, "base64"));
    };
    await muss(`document.documentElement.lang === "${sprache}" && document.documentElement.dataset.aussehen === "${aussehen}" && !!document.querySelector('#inhalt [data-regel="waage.aus_nach_min"]')`);
    await messen("waage");
    await js(`document.querySelector("[data-fein]").click(); 1`);
    await muss(`!!document.querySelector('.blatt [data-b="zu"]')`);
    await messen("fein");
    await js(`document.querySelector('.blatt [data-b="zu"]').click(); 1`);
    await muss(`!document.querySelector(".blatt")`);
    await js(`location.hash = "#/maschine"; 1`);
    await senden("sim", { aktion: "bezug", dauer_s: 8 });
    await muss(`document.querySelectorAll("#inhalt .shot-paar b").length === 2`);
    await messen("live");
    // Die Taste daneben hängt von Plan und Uhrzeit ab: der längste Termin, danach „Kein Plan“
    await js(`{ const n = document.querySelector("#inhalt .pille .nw"); if (n) n.textContent = n.textContent.replace(/\\d+:\\d\\d/, "10:08"); } 1`);
    await messen("plan");
    await senden("plaene", { plaene: [] }, "PUT");
    await senden("sim", { aktion: "waage", grund: "waage_neu" });
    await muss(`document.querySelectorAll('[data-teil="shot-wahl"] .zeile').length === 3`);
    await muss(`!/\\d:\\d\\d/.test(document.querySelector('[data-teil="zeitplan"]').innerText)`);
    await messen("grund");
    await senden("plaene", plaene, "PUT");
    await js(`location.hash = "#/einstellungen"; 1`);
    await muss(`!!document.querySelector('#inhalt a[href="#/waage"]')`);
    await messen("gruppe");
    await muss(`fetch("/api/v1/regel/waage").then(r => r.json()).then(w => !w.bezug)`);
  }
  console.log(JSON.stringify(aus));
} finally {
  ws?.close();
  const zu = new Promise(r => proc.once("exit", r));
  proc.kill();
  await zu;
}
