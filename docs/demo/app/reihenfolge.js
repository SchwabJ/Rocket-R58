// Reiter „Kaffee“: Reihenfolge von Rezepte und Logbuch, je Gerät gespeichert. Die linke Seite öffnet der Reiter.
// Umordnen: eine Hälfte kurz halten, dann ziehen. Dasselbe ohne Geste: Einstellungen › Aussehen › „Zuerst zeigen“.
export const KAFFEE = ["rezepte", "logbuch"];
const SCHLUESSEL = "r58.kaffee.erst";
const HALTEN_MS = 350, SPIEL_PX = 10, TAUSCH_MS = 220;
const LEISTE = 'nav.segment[aria-label="Kaffee"]';

let merk = null;   // gilt auch, wenn der Browser nichts speichern lässt (dann bis zum Neuladen)
export function kaffeeReihenfolge() {
  try { merk = localStorage.getItem(SCHLUESSEL) ?? merk; } catch { /* egal */ }
  return merk === "logbuch" ? ["logbuch", "rezepte"] : [...KAFFEE];
}
export function kaffeeErstSetzen(id) {
  merk = id;
  try { localStorage.setItem(SCHLUESSEL, id); } catch { /* egal */ }
  kaffeeOrdnen();
}
const idVon = a => a.getAttribute("href").slice(2);
// Schon gezeichnete Köpfe (auch die der gehaltenen Seiten) bekommen dieselbe Reihenfolge, auch im DOM (Vorlesen, Tastatur)
export function kaffeeOrdnen(wurzel = document) {
  const soll = kaffeeReihenfolge();
  wurzel.querySelectorAll(LEISTE).forEach(n => {
    const ist = [...n.querySelectorAll(":scope > a")];
    if (ist.length === 2 && idVon(ist[0]) !== soll[0]) n.insertBefore(ist[1], ist[0]);
  });
}

export function ziehenStarten() {
  let z = null, sperreBis = 0;
  const loesen = () => {
    if (!z) return;
    clearTimeout(z.uhr);
    z.a.classList.remove("zieht");
    z.a.parentElement?.classList.remove("ordnet");
    for (const e of [z.a, z.b]) { e.style.transform = ""; e.style.transition = ""; }
    z = null;
  };
  document.addEventListener("pointerdown", e => {
    const a = e.target.closest?.(`${LEISTE} > a`);
    if (!a || e.button !== 0) return;
    loesen();
    sperreBis = 0;
    const b = [...a.parentElement.querySelectorAll(":scope > a")].find(k => k !== a);
    if (!b) return;
    z = { a, b, id: e.pointerId, x: e.clientX, y: e.clientY, bereit: false, getauscht: false };
    z.uhr = setTimeout(() => {
      z.bereit = true;
      z.a.classList.add("zieht");
      z.a.parentElement.classList.add("ordnet");
      z.b.style.transition = `transform ${TAUSCH_MS}ms ease`;
    }, HALTEN_MS);
  });
  document.addEventListener("pointermove", e => {
    if (!z || e.pointerId !== z.id) return;
    const dx = e.clientX - z.x;
    if (!z.bereit) { if (Math.hypot(dx, e.clientY - z.y) > SPIEL_PX) loesen(); return; }   // Wischen oder Rollen, kein Halten
    const rechts = z.b.offsetLeft > z.a.offsetLeft, weg = z.b.offsetLeft - z.a.offsetLeft;
    const nach = rechts ? Math.min(Math.max(dx, 0), weg) : Math.max(Math.min(dx, 0), weg);
    z.getauscht = Math.abs(nach) > Math.abs(weg) / 2;
    z.a.style.transform = `translateX(${nach}px)`;
    z.b.style.transform = z.getauscht ? `translateX(${-weg}px)` : "";
  });
  document.addEventListener("pointerup", e => {
    if (!z || e.pointerId !== z.id) return;
    const { a, b, bereit, getauscht } = z;
    loesen();
    if (!bereit) return;   // ein normaler Tipp wechselt die Seite
    sperreBis = Date.now() + 500;
    if (getauscht) kaffeeErstSetzen(idVon(a.offsetLeft < b.offsetLeft ? b : a));
  });
  document.addEventListener("pointercancel", e => { if (z && e.pointerId === z.id) loesen(); });
  // Erst nach dem Halten gehört die Bewegung dem Segment, vorher rollt die Seite wie gewohnt
  document.addEventListener("touchmove", e => { if (z?.bereit) e.preventDefault(); }, { passive: false });
  document.addEventListener("click", e => {
    if (Date.now() < sperreBis && e.target.closest?.(LEISTE)) { e.preventDefault(); e.stopPropagation(); }
  }, true);
  document.addEventListener("contextmenu", e => { if (e.target.closest?.(LEISTE)) e.preventDefault(); });
  document.addEventListener("dragstart", e => { if (e.target.closest?.(LEISTE)) e.preventDefault(); });
}
