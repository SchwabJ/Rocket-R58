// Große Bilder der Startseite (docs/readme/2026/zeig_*.png) und der kurze Film (film.webp).
//   node werkzeuge/schaufenster/bilder.mjs               nur die Bilder
//   node werkzeuge/schaufenster/aufnahme.mjs ORDNER      die App im Simulator aufnehmen (etwa 1 Minute)
//   node werkzeuge/schaufenster/bilder.mjs film ORDNER   daraus der Film
//   python3 werkzeuge/schaufenster/oled.py               Übersicht des kleinen Displays, vorher make -C firmware/shot_timer bilder
// Braucht macOS mit Google Chrome, Node ab 22 und für den Film img2webp. Schrift: Montserrat aus dem Projekt.
import fs from "node:fs"; import path from "node:path"; import { execFileSync } from "node:child_process"; import { fileURLToPath, pathToFileURL } from "node:url";
import { browser } from "./chrome.mjs";
const REPO = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../.."), ZIEL = path.join(REPO, "docs/readme/2026");
const r = f => pathToFileURL(path.join(ZIEL, f)).href, v = f => pathToFileURL(path.join(REPO, "firmware/dwin/rocket/B_T5_eigen/vorschau", f)).href;

const SCHRIFT = pathToFileURL(path.join(REPO, "firmware/dwin/schriften/Montserrat-Medium.ttf")).href;
const CSS = `*{box-sizing:border-box}body{margin:0;width:1600px;height:640px;overflow:hidden;background:radial-gradient(70% 110% at 74% 50%,#3a1d0c 0,#1c0e07 55%,#0f0704 100%);color:#f8ecd6;font-family:Montserrat,sans-serif;display:flex;align-items:center}
.t{width:620px;padding-left:82px;flex:none}h1{font-size:54px;line-height:1.1;font-weight:600;margin:0;letter-spacing:-.5px}h1 b{color:#f0a650;font-weight:600}p{font-size:25px;line-height:1.5;color:#cbb8a0;margin:26px 0 0;font-weight:500}
.g{flex:1;height:100%;position:relative;display:flex;align-items:center;justify-content:center;gap:44px;padding-right:40px}
.h{height:572px;border-radius:46px;border:2px solid #6b4a36;padding:9px;background:#0b0503;box-shadow:0 30px 60px #000a}.h img{height:100%;border-radius:36px;display:block}
.d{height:500px;border-radius:34px;border:2px solid #6b4a36;padding:12px;background:#0b0503;box-shadow:0 30px 60px #000a}.d img{height:100%;border-radius:20px;display:block}
.o{width:210px;height:210px;border-radius:50%;overflow:hidden;box-shadow:0 20px 40px #000a}.o img{width:1600px;margin:-73px 0 0 -1317px}
.s{background:#f0a650;color:#1d0e06;font-size:30px;font-weight:600;border-radius:34px 34px 34px 8px;padding:24px 32px;box-shadow:0 20px 40px #0008}.s.b{background:#2f1a0e;color:#f8ecd6;border:2px solid #6b4a36;border-radius:34px 34px 8px 34px}`;
const h = f => `<div class="h"><img src="${f}"></div>`, d = f => `<div class="d"><img src="${f}"></div>`, o = `<div class="o"><img src="${r("banner.png")}"></div>`;
const seite = (t, p, g, mehr = "") => `<!DOCTYPE html><meta charset="utf-8"><style>@font-face{font-family:Montserrat;font-weight:500;src:url("${SCHRIFT}")}@font-face{font-family:Montserrat;font-weight:600 700;src:local("Montserrat SemiBold"),url("${SCHRIFT}")}${CSS}${mehr}</style><div class="t"><h1>${t}</h1><p>${p}</p></div><div class="g">${g}</div>`;

const BILDER = {
  morgen: ["Aufstehen.<br><b>Sie ist schon warm.</b>", "Zeitplan nach Wochentagen und die Restzeit, bis auch die Brühgruppe heiß ist.", h(r("app_kalender.png")) + h(r("app_start_bereit.png"))],
  shot: ["Jeder Shot<br><b>auf die Sekunde.</b>", "Am Handy, am großen Display und auf dem kleinen runden. Mit deinem <span style=\"white-space:nowrap\">Shot-Ziel</span>.", h(r("app_bezug.png")) + d(r("display_shot.png")) + o],
  waage: ["Hebel hoch.<br><b>Sie hört selbst auf.</b>", "Die Funkwaage wiegt mit, bei deinem Zielgewicht stoppt die Pumpe. Was noch nachtropft, hat sie gelernt.", h(r("app_waage.png")) + d(r("display_waage.png"))],
  kaffee: ["Der war gut?<br><b>Noch mal genauso.</b>", "Rezepte für jede Bohne, in der App und am Display, mit Stopp nach Gewicht, nach Zeit oder von Hand.", h(r("app_rezepte.png")) + d(r("display_bearbeiten.png"))],
  muehle: ["Maschine an.<br><b>Mühle an.</b>", "Die Maschine schaltet eine Matter-Steckdose direkt. Ohne Hub, ohne Konto, ohne Cloud.", h(r("app_muehle.png")) + d(r("display_hauptseite.png"))],
  regler: ["Sie lernt.<br><b>Bei jedem Kaffee.</b>", "Auto-PID: Die Maschine misst ihre Kessel selbst und stellt die Regler danach ein.", h(r("app_regler.png")) + h(r("app_gelernt.png"))],
  beide: ["Kaffee und Dampf.<br><b>Gleichzeitig.</b>", "Beide Kessel dürfen zusammen heizen. Du bestimmst, mit wie viel Watt.", h(r("app_beide.png")) + d(r("display_hauptseite.png"))],
  diagnose: ["Klartext.<br><b>Statt Rätselraten.</b>", "Was los ist, was du prüfen kannst und was die Fühler gerade melden.", h(r("app_diagnose.png")) + h(r("app_fehler.png"))],
  vorbruehen: ["Vorbrühen.<br><b>Ohne Umbau.</b>", "Pumpe kurz an, Pause, dann der Bezug. Die Shot-Zeit startet erst danach.", d(v("50_vorbruehen_de.png")) + `<img style="width:290px;filter:drop-shadow(0 20px 40px #000a)" src="${r("oled_vorbruehen.png")}">`],
  zuhause: ["Sag es<br><b>einfach laut.</b>", "Apple Home, Home Assistant und Homebridge. Die Maschine selbst braucht kein Internet.", `<div style="display:flex;flex-direction:column;gap:20px;align-items:flex-start"><div class="s b" style="align-self:flex-end">„Hey Siri, Rocket einschalten.“</div><div class="s">Kaffeekessel 96 °C</div><div class="s">Dampfkessel 124 °C</div><div class="s">Bereit</div></div>` + h(r("app_start_bereit.png"))],
  pflege: ["Rückspülen<br><b>mit Ansage.</b>", "Ein Schritt nach dem anderen, mit Countdown. Dazu Erinnerungen für Filter und Entkalken.", d(r("display_spuelen.png")) + d(r("display_spuelzug.png"))],
  verlauf: ["Sieh, was<br><b>sie tut.</b>", "Beide Kessel im Verlauf, dazu der geschätzte Stromverbrauch mit Kosten.", h(r("app_verlauf.png")) + h(r("app_strom.png"))],
  updates: ["Wird besser.<br><b>Ohne Schraubenzieher.</b>", "Hauptplatine, ESP und beide Displays bekommen Updates über WLAN.", h(r("app_platine.png")) + d(v("88_update_de.png"))],
};

async function zeigen(b, html, datei) {
  const f = path.join(ZIEL, `.seite${process.pid}.html`);
  fs.writeFileSync(f, html); await b.geh(pathToFileURL(f).href, 120);
  await b.js("Promise.all([document.fonts.ready,...[...document.images].map(i=>i.decode())]).then(()=>1)");
  await b.bild(datei); fs.unlinkSync(f);
}

if (process.argv[2] === "film") {
  const ein = path.resolve(process.argv[3]), liste = n => fs.readdirSync(ein).filter(f => f.startsWith(n + "_")).sort().map(f => path.join(ein, f));
  const A = liste("a").slice(6), B = liste("b"), jede = (l, n) => l.filter((_, i) => i % n === 0), halten = (f, n) => Array(n).fill(f);
  const los = B.findIndex((f, i) => i > 0 && fs.statSync(f).size < fs.statSync(B[0]).size * 0.9);
  const TEIL = [
    ["Sie sagt dir,<br><b>wann sie bereit ist.</b>", "Heizen und Durchwärmen in einer Restzeit.", jede(A, 2)],
    ["Warm.<br><b>Die Mühle geht an.</b>", "Von selbst, wenn du willst.", [...halten(path.join(ein, "bereit.png"), 8), ...halten(path.join(ein, "bereit2.png"), 14)]],
    ["Hebel hoch.<br><b>Der Shot läuft mit.</b>", "Grün heißt: im Shot-Ziel.", [...jede(B.slice(los), 1), ...halten(B.at(-1), 22)]]];
  const b = await browser(1240, 640, 1), tmp = fs.mkdtempSync("/tmp/film-"), args = [];
  let n = 0;
  for (const [t, p, bilder] of TEIL) {
    let alt = null, letzte = null;
    for (const f of bilder) {
      if (f !== alt) { letzte = path.join(tmp, String(n++).padStart(4, "0") + ".png"); await zeigen(b, seite(t, p, h(pathToFileURL(f).href), "body{width:1240px}.t{width:680px}.g{padding-right:90px}"), letzte); }
      alt = f; args.push(letzte);
    }
  }
  await b.zu();
  execFileSync("img2webp", ["-loop", "0", "-mixed", "-kmax", "12", "-q", "90", "-m", "4", "-d", "90", ...args, "-o", path.join(ZIEL, "film.webp")]);
  fs.rmSync(tmp, { recursive: true });
  console.log("film.webp", args.length, "Bilder", Math.round(fs.statSync(path.join(ZIEL, "film.webp")).size / 1024), "KB");
} else {
  const b = await browser(1600, 640, 1);
  for (const [n, x] of Object.entries(BILDER)) await zeigen(b, seite(...x), path.join(ZIEL, `zeig_${n}.png`));
  await b.zu(); console.log(Object.keys(BILDER).join(" "));
}
