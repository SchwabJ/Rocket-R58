// Halten-zum-Schalten für einen Ausgang der Hauptplatine: der Ablauf ohne DOM, damit er sich prüfen lässt
// (werkzeuge/simulator/tests/test_web_halten.py). Bindung an die Taste: platine.js, halteBinden.
//
// Regeln, weil dahinter Pumpe und Heizungen hängen:
//   · „An“ und „aus“ stehen nur da, wenn das Gerät es sagt (an === true, an === false). Eine Antwort ohne das zählt nicht.
//   · AUS geht erst hinaus, wenn die Antwort auf AN da ist, sonst könnte es AN überholen. Loslassen davor wird gemerkt; bleibt die
//     Antwort aus, wird AN nach NACHLAUF abgebrochen und AUS geschickt.
//   · „Keine Verbindung“ und Gerätefehler auf AN heißen nicht „nicht angekommen“: trotzdem AUS, und das zweimal bestätigt.
//   · Ohne Bestätigung wird AUS wiederholt, bis die Restzeit um ist, nach der das Mainboard selbst abschaltet.
//   · Wird die Seite verdeckt oder geschlossen, bricht der Browser normale Anfragen ab: AN abbrechen, AUS sofort mit keepalive,
//     nach der Rückkehr noch einmal, bis es bestätigt ist.
//   · Nie zwei Ausgänge zugleich (Sperre gilt für alle Tasten), nie von selbst verlängern.
import { t } from "./sprache.js";
const PAUSE = 300;          // ms zwischen zwei Versuchen für AUS
const NOCHMAL = 600;        // ms bis zur zweiten Bestätigung, wenn AN ohne Antwort blieb
const VERSUCHE = 3;         // so oft darf AUS scheitern, bevor es die Taste meldet
const FRIST = 1500;         // ms ohne Antwort auf AUS: Versuch gescheitert, Taste meldet es, nächster Versuch
const NACHLAUF = 700;       // ms, die ein Loslassen auf die Antwort zu AN wartet (eine Heizung darf je Druck nur 2 s laufen)
const TAKT = 100;           // ms, Restzeit nachführen
const HOECHST = 5000;       // ms, rest_ms im Beispiel der API (2026-12-22-api-platine.json): gilt nur, wenn die Antwort keine nennt

const UHR = { jetzt: () => performance.now(), stellen: (f, ms) => setTimeout(f, ms), weg: id => clearTimeout(id) };
let belegt = null;

/** Wird gerade ein Ausgang gehalten, oder ist sein AUS noch nicht bestätigt? */
export const halteAktiv = () => belegt !== null;

/**
 * senden(an, { signal, keepalive }) → Promise<{ an, rest_ms }>, wirft Error mit .status (0 = keine Verbindung).
 * melden({ phase, rest_ms, text }): wartet | an | endet | aus | abgelehnt | unbestaetigt. rest_ms ist null, wenn das Gerät keine nennt.
 */
export function halter({ senden, melden = () => {}, uhr = UHR }) {
  const ich = {};
  let phase = "aus", haelt = false, verdeckt = false, ungewiss = false;
  let offen = null, bis = null, ende = 0, grund = null, lauf = 0, wecker = null, takt = null, frist = null;

  const rest = () => bis == null ? null : Math.max(0, bis - uhr.jetzt());
  function setze(p, text = null) {
    phase = p;
    melden({ phase: p, rest_ms: ["an", "endet", "unbestaetigt"].includes(p) ? rest() : null, text });
  }
  function stopp() {
    if (wecker) uhr.weg(wecker);
    if (takt) uhr.weg(takt);
    if (frist) uhr.weg(frist);
    wecker = takt = frist = null;
  }
  function fertig(p, text) { stopp(); lauf++; haelt = verdeckt = false; belegt = null; setze(p, text); }
  function ticken() {
    takt = uhr.stellen(() => {
      if (phase === "an" && uhr.jetzt() >= ende) { haelt = false; ausSchalten(); return; }
      if (phase === "an" || phase === "unbestaetigt") { setze(phase); ticken(); }
    }, TAKT);
  }
  /** AN ist noch offen, aber der Ausgang muss aus: AN abbrechen. Ob es angekommen ist, bleibt ungewiss. */
  function anAbbrechen() {
    if (!offen) return;
    const c = offen;
    offen = null; ungewiss = true;
    c.abort();
  }
  function ausSchalten(opt) {
    stopp();
    const nr = ++lauf, noetig = ungewiss ? 2 : 1, seit = uhr.jetzt();
    let gut = 0, schlecht = 0;
    if (!ende) ende = seit + HOECHST;
    setze("endet");
    const einmal = () => {
      let wartet = true;   // jeder Versuch zählt höchstens einmal als gescheitert
      const weiter = ms => { wartet = false; uhr.weg(frist); wecker = uhr.stellen(einmal, ms); };
      const gescheitert = () => {
        if (nr !== lauf || !wartet) return;
        if (++schlecht >= VERSUCHE || uhr.jetzt() - seit >= FRIST) {
          if (uhr.jetzt() >= ende) { fertig("unbestaetigt"); return; }
          if (phase !== "unbestaetigt") { setze("unbestaetigt"); ticken(); }
        }
        weiter(PAUSE);
      };
      frist = uhr.stellen(gescheitert, FRIST);
      senden(false, opt).then(d => {
        if (nr !== lauf) return;
        if (d?.an !== false) { gescheitert(); return; }
        // Eine verspätete Bestätigung gilt auch, wenn schon der nächste Versuch läuft
        if (++gut >= noetig) fertig(grund ? "abgelehnt" : "aus", grund);
        else if (wartet) weiter(NOCHMAL);
      }, gescheitert);
    };
    einmal();
  }

  return {
    /** true, wenn der Druck gilt; false, solange irgendein Ausgang gehalten wird oder sein AUS offen ist. */
    druecken() {
      if (belegt) return false;
      belegt = ich;
      haelt = true; ungewiss = false; grund = null; bis = null; ende = 0;
      const c = offen = new AbortController();
      setze("wartet");
      senden(true, { signal: c.signal }).then(d => {
        if (offen !== c) return;
        offen = null;
        bis = Number.isFinite(d?.rest_ms) ? uhr.jetzt() + d.rest_ms : null;
        ende = bis ?? uhr.jetzt() + HOECHST;
        if (d?.an === false) { grund = t("Der Ausgang hat nicht geschaltet."); haelt = false; }
        else if (d?.an !== true) { grund = t("Unklare Antwort vom Gerät."); ungewiss = true; haelt = false; }
        if (!haelt) { ausSchalten(); return; }
        setze("an"); ticken();
      }, e => {
        if (offen !== c) return;
        offen = null; haelt = false;
        if (e.status >= 400 && e.status < 500) { fertig("abgelehnt", e.message); return; }
        grund = e.message; ungewiss = true;
        ausSchalten();
      });
      return true;
    },
    loslassen() {
      if (!haelt) return;
      haelt = false;
      if (!offen) { ausSchalten(); return; }
      setze("endet");
      const c = offen;
      wecker = uhr.stellen(() => { if (offen === c) { anAbbrechen(); ausSchalten(); } }, NACHLAUF);
    },
    /** Seite verdeckt oder geschlossen (pagehide, visibilitychange hidden). */
    verlassen() {
      if (belegt !== ich) return;
      haelt = false; verdeckt = true;
      anAbbrechen();
      ausSchalten({ keepalive: true });
    },
    /** Seite wieder vorn (pageshow, visibilitychange visible). */
    zurueck() {
      if (belegt !== ich || !verdeckt) return;
      verdeckt = false;
      ausSchalten();
    },
    phase: () => phase,
  };
}
