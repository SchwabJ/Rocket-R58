// Gedrückt halten auf − und + stellt weiter: erst einzeln, dann in Fünferschritten, für den Weg von 96 auf 60 °C.
// Der Ablauf ist ohne DOM, damit er sich prüfen lässt (werkzeuge/simulator/tests/test_web_stellen.py). Nicht für Ausgänge der
// Hauptplatine: Dafür gibt es halten.js, das loslassen heißt dort „aus“.
export const HALT_AB = 450;       // ms gedrückt, bis es weiterläuft
const TAKT = 130;                 // ms je Schritt
const EINZELN = 5;                // so viele Schritte zu 1, danach zu 5

/** Wert nach dem n-ten Schritt (n ab 0) in Richtung r (−1 oder 1). */
export function haltSchritt(n, wert, r) {
  if (n < EINZELN) return wert + r;
  return r > 0 ? Math.floor(wert / 5) * 5 + 5 : Math.ceil(wert / 5) * 5 - 5;
}

const UHR = { stellen: (f, ms) => setTimeout(f, ms), weg: id => clearTimeout(id) };
/** Läuft, bis aus() kommt oder schritt(n) false liefert (Grenze erreicht). gelaufen(): Gab es schon einen Schritt? */
export function halteLauf(schritt, uhr = UHR) {
  let n = 0, id = uhr.stellen(function weiter() { id = schritt(n++) === false ? null : uhr.stellen(weiter, TAKT); }, HALT_AB);
  return { aus() { if (id != null) uhr.weg(id); id = null; }, gelaufen: () => n > 0 };
}

/** Tasten unter el, die wahl trifft. schritt(taste, n) → false an der Grenze. Der Klick nach dem Halten zählt nicht noch einmal. */
export function halteBinden(el, wahl, schritt) {
  let lauf = null, finger = null, klickWeg = false;
  const ende = e => {
    if (!lauf || (e.pointerId != null && e.pointerId !== finger)) return;
    lauf.aus();
    klickWeg = lauf.gelaufen() && e.type === "pointerup";
    lauf = finger = null;
    if (klickWeg) setTimeout(() => { klickWeg = false; }, 50);
  };
  const ab = e => {
    const taste = e.target.closest?.(wahl);
    if (!taste || taste.disabled || e.button !== 0 || lauf) return;
    klickWeg = false;
    finger = e.pointerId;
    lauf = halteLauf(n => schritt(taste, n));
  };
  const klick = e => { if (klickWeg && e.target.closest?.(wahl)) { klickWeg = false; e.stopImmediatePropagation(); e.preventDefault(); } };
  const menue = e => { if (e.target.closest?.(wahl)) e.preventDefault(); };
  el.addEventListener("pointerdown", ab);
  el.addEventListener("click", klick, true);
  el.addEventListener("contextmenu", menue);
  // Loslassen am Dokument: Der Finger kann die Taste verlassen haben, oder sie wurde neu gezeichnet
  for (const art of ["pointerup", "pointercancel"]) document.addEventListener(art, ende);
  window.addEventListener("blur", ende);
  return () => { ende({}); for (const art of ["pointerup", "pointercancel"]) document.removeEventListener(art, ende); window.removeEventListener("blur", ende); };
}
