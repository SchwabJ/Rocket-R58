// Hauptplatine: aus den Antworten der API genau eine Ansicht ableiten. Reine Funktionen ohne DOM, geprüft als Tabelle in
// werkzeuge/simulator/tests/test_web_platine.py. Felder: docs/plans/2026-12-22-api-platine.json.
import { t as tr } from "./sprache.js";

export const BESTAETIGUNG = "ENDGÜLTIG LÖSCHEN";   // geht so an den ESP (NC_BESTAETIGUNG), nie übersetzen
/** Getippte Bestätigung: genau dieser Text, Leerzeichen am Rand und zerlegte Umlaute (Handytastatur) sind egal. */
export const bestaetigt = t => String(t ?? "").trim().normalize("NFC") === BESTAETIGUNG;

const laeuftNoch = l => !!l?.art && !["fertig", "fehler"].includes(l.schritt);
/** Abbrechen gibt es nur beim Update über CN4 (API: bei cnp_* immer 409). */
export const abbrechbar = sw => sw?.lauf?.art === "update" && laeuftNoch(sw.lauf);

/** Schritte des Updates über CN4 in ihrer Reihenfolge, wie sie in lauf.schritt stehen. */
export const UPDATE_SCHRITTE = [["vorbereiten", tr("Vorbereiten")], ["einstieg", tr("In den Lader wechseln")], ["loeschen", tr("Altes Programm löschen")],
  ["schreiben", tr("Übertragen")], ["pruefen", tr("Prüfen")], ["starten", tr("Starten")]];
export const CNP_SCHRITTE = [["vorbereiten", tr("Vorbereiten")], ["einstieg", tr("Chip anhalten")], ["loeschen", tr("Löschen")],
  ["schreiben", tr("Schreiben")], ["pruefen", tr("Prüfen")]];   // kein „Starten“: Am Tisch liegen nur 3,3 V an, da hält sich der Chip im Reset

/**
 * Erstes Aufspielen: die fünf Messungen am CNP-Kabel vor der Brücke und vor USB, [Messpunkte, Soll]
 * (hardware/anschluss_zero/LIESMICH.md §5.2). Sind zwei Drähte vertauscht, kann USB den Chip zerstören.
 */
export const MESSUNGEN = [[tr("3V3 ↔ CN4 Pin 1"), tr("piept")], [tr("GND ↔ CN4 Pin 4"), tr("piept")], [tr("10 ↔ Chip-Pin 44"), tr("piept")],
  [tr("3V3 ↔ CN4 Pin 4"), tr("bleibt still")], [tr("5V ↔ CN4 Pin 1"), tr("bleibt still")]];
export const MESSEN = 3;   // Handgriff, in dem sie abgehakt werden
export const abgehakt = (haken, liste) => liste.every((_, i) => haken?.includes(i));
/**
 * Welcher Handgriff wirklich dran ist: Hinter dem Messen nur mit allen Haken, auch bei einem älteren Merker.
 * In der Kontrolle nach dem Ausschalten ist Messen der zweite Handgriff: Die Piepser gelten vor jedem USB-Einstecken.
 */
export function handSchritt(merk) {
  const m = merk.kontrolle ? 1 : MESSEN;
  return merk.n > m && !abgehakt(merk.haken, MESSUNGEN) ? m : merk.n || 0;
}

/**
 * Seite „Software der Hauptplatine“. e: { sw, fehlt, getrennt, miterlebt } (miterlebt: diese Seite hat den Lauf gesehen).
 * → { v, fehler }: laden | getrennt | fehlt | cnp | einschalten | lauf | fertig | fehler | lader | programm | original | unbekannt
 */
export function updateAnsicht({ sw, fehlt, getrennt, miterlebt }) {
  if (fehlt) return { v: "fehlt" };
  if (!sw) return { v: getrennt ? "getrennt" : "laden" };
  const l = sw.lauf;
  // Eine stumme Platine nennt kein Gerät: Dann hilft die Ansicht „meldet sich nicht“, auch bei falschem Kabel nach dem Einbau
  if (sw.geraet != null && sw.geraet !== 2 && !sw.cnp?.eingebaut) return { v: "fehlt" };
  if (laeuftNoch(l) && l.einschalten) return { v: "einschalten" };
  if (laeuftNoch(l)) return { v: l.art === "update" ? "lauf" : "cnp" };
  const gescheitert = l?.art === "update" && l.schritt === "fehler" ? l.fehler || l.text || tr("Abgebrochen") : null;
  // Kein Lauf seit dem Start des ESP, aber ein gescheitertes „letztes“: Eine Rettung ging nach dem Einschalten nicht weiter
  const verfallen = !l?.art && sw.letztes?.art === "update" && !sw.letztes.ok ? sw.letztes.text : null;
  if (sw.modus === "lader") return { v: "lader", fehler: gescheitert || verfallen };
  if (!["programm", "original"].includes(sw.modus)) return { v: "unbekannt", fehler: verfallen || (miterlebt ? gescheitert : null) };
  if (miterlebt && l?.art === "update") return gescheitert ? { v: "fehler", fehler: gescheitert } : { v: "fertig", fehler: null };
  return { v: sw.modus, fehler: null };
}

/**
 * Erstes Aufspielen über CNP. e: { sw, cnp, fehlt, getrennt, merk, geduld_um }.
 *   merk = { wo: "hand" | "bruecke" | "bereit" | "auftrag" | "chip" | "loeschen" | "abbau", n, auftrag: { art, vorher: { cnp, letztes }, antwort } }
 *     vorher: Zeitstempel vor dem Start; ein neues Ergebnis erkennt man daran, dass sie sich geändert haben (nie an der Uhr des Handys).
 *     antwort: true = der ESP hat den Start bestätigt, null = keine Antwort bekommen (dann ist offen, ob er läuft).
 *   geduld_um: Der ESP antwortet schon eine Weile wieder, meldet aber weder einen Lauf noch ein neues Ergebnis.
 * Beim Lauf schweigt der ESP im WLAN (F2: Ansehen wenige Sekunden, Aufspielen 1,5 bis 2 min). Ein Ausfall ist deshalb nie ein Fehler.
 * → { v, … }: laden | getrennt | fehlt | start | hand | bruecke | bereit | lauf | chip | loeschen | fehler | fertig | offen | neustart | abbau
 */
export function cnpAnsicht({ sw, cnp, fehlt, getrennt, merk = {}, geduld_um }) {
  if (fehlt) return { v: "fehlt" };
  if (sw && !sw.cnp?.eingebaut) return { v: "fehlt" };
  const l = sw?.lauf;
  // „bruecke_ziehen“: Der ESP hält BKGD jetzt selbst auf low. Vorher darf die Brücke nicht heraus.
  // Steht er nach „ansehen“ wieder da, war die Leitung noch low; text nennt dann den Grund.
  const ziehen = !getrennt && cnp?.zustand === "bruecke_ziehen", imLauf = laeuftNoch(l) && l.art !== "update";
  if (ziehen && !["hand", "abbau"].includes(merk.wo)) return { v: "bruecke", ziehen, knopf: !imLauf, text: cnp.text || "" };
  if (merk.wo === "bruecke" && !(imLauf && !getrennt)) return !getrennt && cnp?.zustand === "fehler" ? { v: "fehler", art: "cnp_ansehen", text: cnp.text } : { v: "bruecke", ziehen: false };
  if (!getrennt && imLauf) return { v: "lauf", art: l.art, ruht: false };
  if (merk.wo === "hand" || merk.wo === "abbau") return { v: merk.wo, n: merk.wo === "hand" ? handSchritt(merk) : merk.n || 0 };
  if (merk.wo === "auftrag" && merk.auftrag) {
    const { art, vorher = {}, antwort } = merk.auftrag, laeuft = { v: "lauf", art, ruht: !!getrennt };
    if (getrennt || !sw || !cnp) return laeuft;
    const z = sw.letztes;
    if (art === "cnp_aufspielen" && z?.art === art && z.zeit !== vorher.letztes) return z.ok ? { v: "fertig", text: z.text } : { v: "fehler", art, text: z.text };
    if (cnp.zeit != null && cnp.zeit !== vorher.cnp) {
      if (cnp.zustand === "fehler") return { v: "fehler", art, text: cnp.text };
      if (cnp.zustand === "fertig" && art === "cnp_ansehen") return { v: "chip" };
    }
    if (cnp.zustand === "leer") return { v: antwort ? "neustart" : "offen", art };   // der ESP weiß nichts mehr: er hat neu gestartet
    if (antwort !== true) return { v: "offen", art };
    return geduld_um ? { v: "neustart", art } : laeuft;
  }
  if (!sw) return { v: getrennt ? "getrennt" : "laden" };
  if (merk.wo === "chip" || merk.wo === "loeschen") return { v: cnp?.zustand === "fertig" && cnp.chip ? (merk.wo === "loeschen" && !darfAufspielen(cnp) ? "chip" : merk.wo) : cnp ? "bereit" : "laden" };
  if (merk.wo === "bereit") return { v: "bereit" };
  // Anderes Gerät oder neuer Tab: Ein halb beschriebener Chip darf nie wie „noch nichts passiert“ aussehen
  const z = sw.letztes;
  if (z?.art === "cnp_aufspielen" && !["programm", "lader"].includes(sw.modus) && (!z.ok || ausgeglichen(z.text))) return z.ok ? { v: "fertig", text: z.text } : { v: "fehler", art: z.art, text: z.text };
  return { v: "start" };
}

/** Was auf dem Chip ist, wie die Oberfläche es nennt. */
export const CHIP_SOFTWARE = { rocket: tr("Rockets Software"), eigene: tr("Eigene Software"), leer: tr("Leer"), unlesbar: tr("Nicht lesbar"), fremd: tr("Unbekannte Software") };
/** Aufspielen nur auf einen frisch angesehenen Chip, dessen Inhalt der ESP einordnen konnte. Fremde Software löscht er nie (n_cnp.h). */
export const darfAufspielen = cnp => cnp?.zustand === "fertig" && !!cnp.chip && ["rocket", "eigene", "leer", "unlesbar"].includes(cnp.software) && cnp.schutzprobe === "gut";
/** Die Schutzprobe setzt jemand von außen (GET platine/cnp, schutzprobe). Was ihr zum Aufspielen fehlt, sonst leer. */
export const schutzFehlt = cnp => cnp?.schutzprobe === "gut" ? "" : cnp?.schutzprobe === "anderer_chip" ? tr("Anderer Chip") : tr("Schutzprobe fehlt");
/** Was beim Löschen verloren geht: nur, was wirklich auf dem Chip ist. */
export function verlust(software) {
  return {
    rocket: { titel: tr("Rockets Software geht verloren"), unter: tr("Es gibt keine Kopie. Zurück geht es nicht.") },
    eigene: { titel: tr("Eigene Software wird ersetzt"), unter: tr("Alle Einstellungen im Chip gehen verloren.") },
    leer: { titel: tr("Der Chip ist leer"), unter: tr("Es geht nichts verloren.") },
  }[software] || { titel: tr("Der Inhalt ist nicht lesbar"), unter: tr("Er geht verloren, zurück geht es nicht.") };
}

/** Dateiname für die Kopfzeile X-Dateiname: nur ASCII, sonst bricht fetch ab (macOS liefert Umlaute dazu noch zerlegt). */
export const dateiname = n => String(n ?? "").normalize("NFC").replace(/[äöüÄÖÜß]/g, c => ({ ä: "ae", ö: "oe", ü: "ue", Ä: tr("Ae"), Ö: tr("Oe"), Ü: tr("Ue"), ß: "ss" }[c]))
  .replace(/[^\x20-\x7e]/g, "_") || "rocket_app.bin";

// ------------------------------------------------------------------ Einrichtung
/** Nur diese Schritte haben „Überspringen“ (API, _regeln: fuehler, wasser, ausgaenge und zuordnung nie; ohne Verbindung geht nichts). */
export const UEBERSPRINGBAR = ["takt", "display", "heizen"];
/** Diese vier geben erst das Heizen frei. Wer einen davon wiederholt, sperrt es bis zum Ende der Einrichtung wieder. */
export const PFLICHT = ["fuehler", "wasser", "ausgaenge", "zuordnung"];
/** Übersprungen steht im Text: der ESP lässt solche Schritte auf „offen“. */
export const uebersprungen = s => s?.text === "Übersprungen";
/**
 * Welcher Schritt steht auf dem Bildschirm? Die Seite springt nie von selbst: ort bleibt, bis jemand weitertippt.
 * e: { d (GET platine/einrichtung), ort } → { v: laden | liste | fertig | schritt, id, nr, s }
 */
export function einrichtungAnsicht({ d, ort }) {
  if (!d) return { v: "laden" };
  if (ort === "liste") return { v: "liste" };
  const id = d.schritte.some(s => s.id === ort) ? ort : d.schritt;
  if (!id) return { v: "fertig" };
  const nr = d.schritte.findIndex(s => s.id === id);
  return { v: "schritt", id, nr, s: d.schritte[nr] };
}
/**
 * Schritt „Ausgänge“: [[Ausgang, erledigt]] in der Reihenfolge zum Prüfen. Was erledigt ist, weiß nur der ESP: Bei vollem Kessel lehnt
 * die Platine das Kesselventil ab, und das zählt. null = gibt es bei dieser Wasserquelle nicht.
 */
export const ausgaengeStand = s => ["ventil_netz", "ventil_kessel", "pumpe"].filter(x => s?.geprueft?.[x]).map(x => [x, s.geprueft[x] !== "offen"]);
/**
 * Zuordnungsprobe: ein Wort je Heizung [Kaffee, Dampf]. proben = { kaffee: {kaffee_k, dampf_k}, dampf: … }, laeuft = Heizung, die gerade dran ist.
 * Schwellen wie in n_api_platine.c: ab 0,6 K ist ein Kessel wärmer geworden, unter 0,3 K nicht. „geprüft“ sagt erst die bestandene Probe.
 */
export const probenStand = ({ stand, laeuft, proben }) => ["kaffee", "dampf"].map((h, i) => {
  const w = proben?.[h];
  if (laeuft === h) return tr("läuft");
  if (stand === "fertig") return tr("geprüft");
  if (!w) return "offen";
  const eigen = w[h + "_k"] || 0, fremd = w[["dampf_k", "kaffee_k"][i]] || 0;
  return fremd >= 0.6 && fremd > eigen ? "falsch" : eigen < 0.3 && fremd < 0.3 ? stand === "fehler" ? tr("ohne Wirkung") : "offen" : "gemessen";
});
/** Der ESP musste beim Prüfen ein Bit ausgleichen lassen (n_cnp_lauf.c): Das Programm stimmt, sollte aber noch einmal hinein. */
export const ausgeglichen = text => /noch einmal aufspielen/.test(text ?? "");
/** Was vom Gemerkten nach einem fertigen Schritt noch gilt. Nach den Ausgängen beginnt das Umstecken neu, ein früherer Neustart zählt dafür nicht. */
export const merkeNach = (merk, id) => id === "ausgaenge" ? {} : merk;
/** Hat die Hauptplatine seit dem Merken neu angefangen? Nur so ist sicher, dass zum Umstecken wirklich der Strom weg war.
 *  merk: { laufzeit_s, um } (um: Uhr des Handys in ms), jetzt: dieselbe Uhr. Fünf Sekunden Luft für den Weg der Antwort. */
export const neuEingeschaltet = (merk, laufzeit_s, jetzt) =>
  merk?.laufzeit_s != null && laufzeit_s != null && laufzeit_s < merk.laufzeit_s + (jetzt - merk.um) / 1000 - 5 && laufzeit_s < (jetzt - merk.um) / 1000 + 5;
