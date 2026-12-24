// Glas und Bewegung: gleitende Linse in Reiterleiste und Segmenten,
// Blätter gleiten auf und ab. Nur transform und opacity werden animiert.
// Die Seiten zeichnen ihr HTML oft neu (setHTML, Router). Darum hängt hier nichts an einzelnen Elementen: Ein Beobachter
// am <body> findet Segmente und Blätter, merkt sich je Segment die letzte Linsenlage und lässt die Linse von dort gleiten.

const FEDER = "cubic-bezier(.3, 1.12, .5, 1)";   // Federkurve mit höchstens etwa 2 % Überschwingen
const DAUER = 360;
const ruhig = matchMedia("(prefers-reduced-motion: reduce)");

// ------------------------------------------------------------------ Linse
// Behälter: die Reiterleiste und jedes .segment. Aktiv ist das Kind mit .an, .aktiv oder aria-current="page".
// Lage je Behälter (Schlüssel aus Name und Beschriftungen), damit ein neu gezeichnetes Segment dort weitermacht.
const lagen = new Map();
const AKTIV = ':scope > :is(.an, .aktiv, [aria-current="page"])';

function schluessel(b) {
  if (b.id === "reiter") return "reiter";
  const texte = [...b.children].filter(k => !k.classList.contains("linse")).map(k => k.textContent.trim()).join("|");
  return (b.getAttribute("aria-label") || b.id || "") + "|" + texte;
}
const tf = (l, z) => `translate(${l.x}px, ${l.y}px) scale(${l.w / z.w}, ${l.h / z.h})`;

function linseSetzen(b, ohneBewegung) {
  const aktiv = b.querySelector(AKTIV);
  let linse = b.querySelector(":scope > .linse");
  if (!aktiv || !aktiv.offsetWidth) { if (linse) linse.style.opacity = "0"; return; }
  b.classList.add("mit-linse");
  const neu = !linse || !linse._ziel;   // auch eine mitkopierte Linse ohne Lage gilt als neu
  if (!linse) {
    linse = document.createElement("span");
    linse.className = "linse";
    linse.setAttribute("aria-hidden", "true");
    b.appendChild(linse);
  }
  // Layoutwerte (offset*) statt getBoundingClientRect: unbeeinflusst vom Skalieren beim Drücken und vom Blatt, das gerade aufgleitet
  const z = { x: aktiv.offsetLeft, y: aktiv.offsetTop, w: aktiv.offsetWidth, h: aktiv.offsetHeight };
  const alt = linse._ziel;
  if (!neu && alt && alt.x === z.x && alt.y === z.y && alt.w === z.w && alt.h === z.h) return;
  linse._ziel = z;
  linse.style.opacity = "";
  linse.style.width = `${z.w}px`;
  linse.style.height = `${z.h}px`;
  linse.style.transform = `translate(${z.x}px, ${z.y}px)`;
  const k = schluessel(b), vorher = lagen.get(k), jetzt = performance.now();
  if (ohneBewegung || !vorher || document.hidden) { lagen.set(k, { z, von: null, t0: 0 }); return; }
  const gleich = vorher.z.x === z.x && vorher.z.y === z.y && vorher.z.w === z.w && vorher.z.h === z.h;
  if (gleich) {
    // Neu gezeichnet, während die Linse noch gleitet: dieselbe Bewegung ab derselben Stelle fortsetzen
    if (neu && vorher.von && jetzt - vorher.t0 < DAUER) gleiten(linse, vorher.von, z, jetzt - vorher.t0);
    return;
  }
  const von = vorher.z;
  lagen.set(k, { z, von, t0: jetzt });
  gleiten(linse, von, z, 0);
}
function gleiten(linse, von, z, schon) {
  if (ruhig.matches) {   // Weniger Bewegung: Linse am Ziel einblenden statt gleiten
    linse.animate([{ opacity: 0 }, { opacity: 1 }], { duration: 200, easing: "ease-out" }).currentTime = schon;
    return;
  }
  const a = linse.animate([{ transform: tf(von, z) }, { transform: `translate(${z.x}px, ${z.y}px)` }], { duration: DAUER, easing: FEDER });
  a.currentTime = schon;
}
export function linsenPruefen(ohneBewegung = false) {
  document.querySelectorAll("nav#reiter, .segment").forEach(b => linseSetzen(b, ohneBewegung));
}

// ------------------------------------------------------------------ Blatt schließen
// Blätter werden an vielen Stellen sofort entfernt (Router, Abbrechen, Seitenwechsel). Damit das so bleibt und ein Blatt
// sofort wieder geöffnet werden kann, gleitet ein stummes Abbild nach unten weg und entfernt sich dann selbst.
function blattWeg(alt) {
  if (alt.classList.contains("geht")) return;
  const k = alt.cloneNode(true);
  k.classList.add("geht");
  k.setAttribute("aria-hidden", "true");
  k.inert = true;
  document.body.appendChild(k);
  const bl = k.querySelector(".blatt");
  if (bl && alt._scroll) bl.scrollTop = alt._scroll;
  setTimeout(() => k.remove(), 420);   // Rückfall, falls animationend ausbleibt (Tab im Hintergrund)
  k.addEventListener("animationend", e => { if (e.target === k) k.remove(); });
}
// Scrollstand merken (ein entferntes Blatt meldet keinen mehr)
// und den Kopf des Blatts gläsern machen, sobald Inhalt unter ihn scrollt
document.addEventListener("scroll", e => {
  const bl = e.target;
  if (!bl?.classList?.contains("blatt")) return;
  bl.parentElement._scroll = bl.scrollTop;
  bl.classList.toggle("gescrollt", bl.scrollTop > 0);
}, true);

// ------------------------------------------------------------------ Start
let gestartet = false;
export function bewegungStarten() {
  if (gestartet) return;   // start() in app.js läuft ohne Verbindung mehrfach
  gestartet = true;
  new MutationObserver(liste => {
    // Läuft als Mikroaufgabe vor dem nächsten Bild: die Linse steht, bevor das neue HTML zu sehen ist
    for (const m of liste) for (const n of m.removedNodes) if (n.classList?.contains("blatt-grund")) blattWeg(n);
    linsenPruefen();
  }).observe(document.body, { childList: true, subtree: true });
  linsenPruefen(true);
  document.fonts?.ready.then(() => linsenPruefen(true));
  window.addEventListener("resize", () => linsenPruefen(true));
}
