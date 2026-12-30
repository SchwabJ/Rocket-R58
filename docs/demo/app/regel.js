// Gemeinsame Bausteine für die Seiten des Regelrechners: Erkennung, Anfragen an /api/v1/regel mit Auftragsabfrage (202),
// verständliche Fehlertexte, Einstellungen mit Anzeigeeinheit und Grenzen, Fehler- und Einrichtungskarten für „Jetzt“.
// Regelrechner ist der STM32 der Ersatzplatine oder unsere eigene Software auf der Originalplatine (Trägerplatine). Beide
// liefern den Block „regel“ im Zustand (regelDa); was es nur auf der Ersatzplatine gibt, fragt ersatzDa. Sonst fehlt der Block,
// dann bleibt alles aus. Auf der Trägerplatine kann er im laufenden Betrieb kommen und gehen.
import { einheit, istPsi, tWert, tZurueck, dWert, dZurueck, tStellen, dStellen, pWert, pZurueck } from "./einheiten.js";
import { S, esc, api, toast, setHTML, darfSenden, zahl, w } from "./app.js";
import { schalter, feldBreite, nurAnzeige, festeEinheit } from "./ui.js";
import { t as tr, kernText, locale } from "./sprache.js";

const R = "/api/v1/regel";

// ------------------------------------------------------------------ Erkennung
/** Block „regel“ aus dem Zustand von N (nur mit Regelrechner vorhanden). */
export const regel = () => S.zustand?.regel || null;
export const regelDa = () => !!S.zustand?.regel;
/** Regelrechner auf der Ersatzplatine: Licht, Töne, Mini-Display, Strom, Drücke, Waage, Lecksensor, STM32-Update. */
export const ersatzDa = () => regelDa() && (regel().geraet ?? "ersatzplatine") === "ersatzplatine";
/** Unsere eigene Software auf der Originalplatine (geraet = 2). */
export const originalDa = () => regelDa() && !ersatzDa();
/** Eigene Software der Originalplatine ab 1.<ab>? */
const originalAb = ab => {
  const [haupt = 0, neben = 0] = String(regel()?.stm32?.firmware ?? "").split(".").map(Number);
  return originalDa() && (haupt > 1 || haupt === 1 && neben >= ab);
};
/** Helligkeit im Standby und Status-LED kann die eigene Software der Originalplatine ab 1.9 (RR_B_ANZEIGE_LICHT). */
export const lichtDa = () => originalAb(9);
/** Das große Display dunkelt ab 1.21 von selbst ab (RR_B_ANZEIGE_SCHONER). */
export const schonerDa = () => originalAb(21);
export const zustandNr = () => regel()?.zustand?.nr ?? null;
export const schrittNr = () => regel()?.schritt?.nr ?? 0;
/** Zustände, in denen „nur im Standby“-Einstellungen änderbar sind (wie im Regelrechner), und kein Einrichtungsschritt läuft. */
export const RUHE = [2, 3, 11, 12];
export const ruheOk = () => RUHE.includes(zustandNr()) && schrittNr() === 0;

/** Ruhiger Hinweis einer Seite, die es mit dieser Platine nicht gibt (da = Bedingung der Seite: regelDa oder ersatzDa). */
export const fehltHier = da => `<div class="karte"><p class="lesetext">${tr("Diese Seite gibt es nur {a}.", { a: da === regelDa && S.system?.leitung?.platine ? tr("mit eigener Software auf der Platine") : tr("auf der Ersatzplatine") })}</p></div>`;
/** Seite nur bei vorhandener Regel-Schnittstelle (da = ersatzDa: nur auf der Ersatzplatine); sonst ruhiger Hinweis.
    erzeuge() liefert die eigentliche Seite. Verschwindet der Regelrechner bei offener Seite, kommt der Hinweis zurück.
    senden: Die Seite besteht nur aus Einstellungen und Befehlen, ohne Sendefreigabe steht dort „Nur Anzeige“. */
export function regelSeite(erzeuge, platine = regelDa, { senden = false } = {}) {
  let el, inner = null, laeuft = false;
  const da = () => platine() && (!senden || darfSenden());
  async function abgleich() {
    if (inner && S.zustand && !da()) { inner.abbauen?.(); inner = null; laeuft = false; }
    if (!el || inner || laeuft || !S.zustand) return;
    if (!da()) { setHTML(el, platine() ? nurAnzeige() : fehltHier(platine)); return; }
    laeuft = true;
    inner = erzeuge();
    el._html = null;
    el.innerHTML = "";
    await inner.aufbauen(el);
    if (S.zustand) inner.zustand?.(S.zustand);
  }
  return {
    async aufbauen(e) { el = e; await abgleich(); },
    zustand(z) { if (inner && da()) inner.zustand?.(z); else abgleich(); },
    abbauen() { inner?.abbauen?.(); inner = null; el = null; },
  };
}

// ------------------------------------------------------------------ Anfragen
const warte = ms => new Promise(r => setTimeout(r, ms));

// Ablehnungen des Regelrechner-Updates (n_regel_api.c); die Texte der Schnittstelle richten sich an Programme
const UPDATE_409 = { nicht_standby: tr("Das Update geht nur im Standby."), arbeitet: tr("Die Maschine arbeitet gerade, bitte erst fertig werden lassen."),
  laeuft: tr("Das Update läuft schon."), keine_daten: tr("Der Regelrechner meldet sich nicht."), kein_abbild: tr("Im ESP liegt kein Update für den Regelrechner."), cnp: tr("Gerade läuft das Aufspielen über CNP. Bitte warten.") };

function fehlerText(e, kontext = {}) {
  const d = e.daten || {}, code = d.code, erg = d.ergebnis;
  if (e.status === 0) return tr("Keine Verbindung zum Gerät.");
  if (e.status === 403 && code === "fern_ein") return tr("Fern-Ein nicht freigegeben");
  if (e.status === 403) return d.fehler || tr("Nicht erlaubt");
  if (e.status === 423) return tr("Bedienung gesperrt (Sperre oder sicherer Modus).");
  if (e.status === 422) {
    if (kontext.grenzen) return tr("Möglich: {grenzen}", { grenzen: kontext.grenzen });
    if (code === "bestaetigung") return tr("Bitte bestätigen.");
    return d.fehler || tr("Wert außerhalb der Grenzen");
  }
  if (e.status === 503) {
    if (erg === "keine Antwort vom Regelrechner") return tr("Der Regelrechner antwortet nicht.");
    if (code === "nicht_verbunden") return tr("Der Regelrechner ist nicht verbunden.");
    if (code === "voll") return tr("Gerade zu viel los, gleich nochmal.");
    return tr("Der Regelrechner antwortet nicht.");
  }
  if (e.status === 409) {
    if (code === "sendefreigabe") return tr("Der ESP darf der Maschine noch nichts senden.");
    if (kontext.zustand409 && erg === "falscher Zustand") return kontext.zustand409;
    if (UPDATE_409[code]) return UPDATE_409[code];
    const t = {
      "abgelehnt": tr("Der Regelrechner lehnt es ab."),
      "falscher Zustand": tr("Geht in diesem Zustand nicht."),
      "Fehler aktiv": tr("Ein Fehler verhindert es, erst quittieren."),
      "Ursache besteht noch": tr("Die Ursache besteht noch."),
      "keine Kennlinie": tr("Erst die Einrichtung der Fühler machen."),
    }[erg];
    return t || d.fehler || tr("Geht gerade nicht.");
  }
  if (e.status === 500) return tr("Speichern im Regelrechner fehlgeschlagen.");
  if (e.status === 404) return erg || d.fehler || tr("Nicht gefunden.");
  return d.fehler || e.message || tr("Geht gerade nicht.");
}

/** Anfrage an /api/v1/regel/…; ein 202 (Auftrag) wird abgefragt, bis der Regelrechner antwortet.
 *  Wirft einen Error mit verständlichem Text in message. */
export async function regelAnfrage(methode, pfad, koerper, kontext = {}) {
  try {
    let r = await api(R + pfad, { methode, koerper });
    if (r && r.job != null && r.ok === null) {   // 202: Auftrag läuft
      for (let i = 0; i < 40; i++) {
        await warte(250);
        r = await api(`${R}/job/${r.job}`);
        if (r.ok !== null && r.ok !== undefined) break;
      }
      if (r.ok === null || r.ok === undefined) throw Object.assign(new Error(tr("Zeit")), { status: 503, daten: { ergebnis: tr("keine Antwort vom Regelrechner") } });
    }
    return r;
  } catch (e) {
    if (e.message && e.daten === undefined && e.status === undefined) throw e;
    throw new Error(fehlerText(e, kontext));
  }
}
/** Befehl senden; bei Fehler kurze Meldung. Gibt die Antwort oder null zurück. */
export async function befehl(koerper, kontext = {}) {
  try { return await regelAnfrage("POST", "/befehl", koerper, kontext); }
  catch (e) { toast(e.message, true); return null; }
}

// ------------------------------------------------------------------ Handbuch (lazy), Verweise
/** Kleines Buch-Zeichen als Verweis auf einen Eintrag im Handbuch (id z. B. einst-soll_kaffee, fehler-F06, schritt-3, stecker-X1, pin-NTC1).
 *  Ein Buch, kein ⓘ: Das ⓘ zeigt überall eine Erklärung im Blatt (ui.js info), das Buch führt ins Handbuch. */
/** Titel mit Handbuch-Zeichen dahinter: Das letzte Wort und das Zeichen brechen nie getrennt um. */
export function mitHilfe(titel, q) {
  if (!q) return esc(titel);
  const i = titel.lastIndexOf(" ");
  return i < 0 ? `<span class="nw">${esc(titel)}${q}</span>` : `${esc(titel.slice(0, i + 1))}<span class="nw">${esc(titel.slice(i + 1))}${q}</span>`;
}
const BUCH = `<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M12 6.5C10.3 5.2 7.8 4.6 4 4.8v13c3.8-.2 6.3.4 8 1.7 1.7-1.3 4.2-1.9 8-1.7v-13c-3.8-.2-6.3.4-8 1.7zM12 6.5v13"/></svg>`;
export function hilfe(id, was = "") {
  was = kernText(was);
  // Auf der Originalplatine führt ein Fehler auf seine eigene Seite. Einrichtung, Stecker und Pins beschreiben die Ersatzplatine.
  const f = originalDa() && /^fehler-F(\d+)$/.exec(id);
  if (!regelDa() || (originalDa() && !f && !id.startsWith("einst-"))) return "";
  const ziel = f ? `#/fehler?nr=${Number(f[1])}` : `#/handbuch?e=${encodeURIComponent(id)}`;
  return `<a class="hilfe" href="${ziel}" aria-label="${tr("Handbuch{a}", { a: was ? ": " + esc(was) : "" })}" title="${tr("Im Handbuch nachlesen")}">${BUCH}</a>`;
}
/** Seite, auf der eine Einstellung bedient wird (für „Zur Einstellung“). Nicht aufgeführt: nur im Handbuch lesbar. */
const SEITE_LISTE = {
  temperaturen: "heiz_summe_prozent soll_kaffee soll_dampf dampf_an eco_an eco_nach_min eco_absenkung auto_standby_min offset_kaffee offset_dampf",
  regler: "kaffee_kp kaffee_ki kaffee_kd dampf_kp dampf_ki dampf_kd vorsteuerung_prozent rate_kaffee_mk_s rate_dampf_mk_s",
  sicherheit: "tmax_kaffee tmax_dampf",
  vorbruehen: "vorbruehen_an vorbruehen_ms vorbruehen_pause_ms",
  wasser: "wasserquelle fuellzeit_max_s fuell_nachlauf_ms fuell_verzoegerung_ms sonde_schwelle bezug_max_s " +
    "pumpe_max_lauf_s pumpe_fenster_s spuel_zyklen spuel_an_s spuel_aus_s entkalk_zyklen entkalk_an_s entkalk_aus_s " +
    "pumpe_pwm_modus pumpe_pwm_hz pumpe_vorbr_prozent pumpe_bezug_prozent pumpe_rampe_ms pumpe_servo_min_us pumpe_servo_max_us pumpe_druck_soll_mbar pumpe_druck_sensor takt_korrektur",
  fuehler: "strom_max_ma i_heiz_kaffee_ma i_heiz_dampf_ma pullup_kaffee pullup_dampf pullup_ntc3 ntc3_an ntc_kaffee_r25 ntc_kaffee_b " +
    "ntc_dampf_r25 ntc_dampf_b ntc3_r25 ntc3_b kennlinie_belegt leck_an leck_trocken druck1_bereich_mbar druck2_bereich_mbar druck3_bereich_mbar " +
    "fluss_impulse_pro_l waage_faktor hoehe_m",
};
export const SEITE_VON = {};
for (const [s, l] of Object.entries(SEITE_LISTE)) for (const n of l.split(" ")) SEITE_VON[n] = s;
// Lecksensor: an der Originalplatine die Tanksonde bei Festwasser, dort auf der Seite „Wasser“
const seiteVon = name => name === "leck_an" && originalDa() ? "wasser" : SEITE_VON[name];
/** Verweis auf die Zeile der Einstellung (Seite + ?e=Name). Gibt "" zurück, wenn es dafür keine Zeile gibt. */
export const einstLink = name => SEITE_VON[name] && !einstFehlt(name) && !(name === "takt_korrektur" && ersatzDa()) && !(name === "eco_absenkung" && originalDa()) ? `#/${seiteVon(name)}?e=${encodeURIComponent(name)}` : "";
let zeileGezeigt = "";
/** Nach dem Zeichnen: zur Zeile aus ?e=Name scrollen und kurz hervorheben (einmal je Verweis). */
export function zurEinstellung() {
  const m = /[?&]e=([^&]+)/.exec(location.hash);
  if (!m) { zeileGezeigt = ""; return; }
  if (zeileGezeigt === m[1]) return;
  let name = "";
  try { name = decodeURIComponent(m[1]); } catch { return; }
  const z = document.getElementById("ez-" + name);   // nur Nachschlagen, nie als HTML ausgeben
  if (!z) return;
  zeileGezeigt = m[1];
  z.scrollIntoView({ block: "center" });
  z.classList.add("markiert");
  setTimeout(() => z.classList.remove("markiert"), 2500);
}

// ------------------------------------------------------------------ Einstellungen
// Anzeige: [Titel, Teiler, Einheit, Nachkommastellen, Schritt, Optionen]. Optionen: a = bool | wahl | lesen,
// s = Hinweis, so = Hinweis und to = Titel auf der Originalplatine, n0 = Text für 0, w = Auswahl [[Text, Wert]…], t = Texte je Wert (nur lesen).
const JN = { a: "lesen", t: { 0: "nein", 1: "ja" } };
const M = {
  heiz_summe_prozent: [tr("Beide Heizungen zusammen"), 1, "%", 0, 1],
  soll_kaffee: [tr("Kaffeekessel"), 100, "°C", 1, .5], soll_dampf: [tr("Dampfkessel"), 100, "°C", 1, .5],
  dampf_an: [tr("Dampfkessel benutzen"), 1, "", 0, 1, { a: "bool" }],
  eco_an: [tr("Eco"), 1, "", 0, 1, { a: "bool", s: tr("Absenkung bei längerer Ruhe"), so: tr("Standby nach längerer Pause") }],
  eco_nach_min: [tr("Eco nach"), 1, "min", 0, 5], eco_absenkung: [tr("Absenkung in Eco"), 100, "°C", 1, .5, { diff: true }],
  auto_standby_min: [tr("Auto-Standby nach"), 1, "min", 0, 10, { s: tr("0 = aus"), n0: tr("aus") }],
  offset_kaffee: [tr("Abgleich Kaffeefühler"), 100, "°C", 2, .05, { diff: true }], offset_dampf: [tr("Abgleich Dampffühler"), 100, "°C", 2, .05, { diff: true }],
  wasserquelle: [tr("Wasserquelle"), 1, "", 0, 1, { a: "wahl", w: [[tr("Festwasser"), 0], [tr("Tank"), 1]] }],
  sprache: [tr("Sprache"), 1, "", 0, 1, { a: "wahl", w: [["Deutsch", 2], ["English", 1], ["Italiano", 0], ["Français", 3], ["Svenska", 4]] }],
  fuellzeit_max_s: [tr("Höchste Füllzeit"), 1, "s", 0, 5], fuell_nachlauf_ms: [tr("Nachlauf beim Füllen"), 1, "ms", 0, 100],
  fuell_verzoegerung_ms: [tr("Verzögerung beim Füllen"), 1, "ms", 0, 100],
  sonde_schwelle: [tr("Schwelle der Füllstandssonde"), 100, "%", 1, 1],
  bezug_max_s: [tr("Höchstdauer eines Bezugs"), 1, "s", 0, 5],
  vorbruehen_an: [tr("Vorbrühen"), 1, "", 0, 1, { a: "bool" }], vorbruehen_ms: [tr("Vorbrühzeit"), 1000, "s", 1, .1],
  vorbruehen_pause_ms: [tr("Pause nach dem Vorbrühen"), 1000, "s", 1, .1],
  pumpe_max_lauf_s: [tr("Pumpe läuft höchstens"), 1, "s", 0, 10, { s: tr("je Fenster") }],
  pumpe_fenster_s: [tr("Fenster der Pumpenschonung"), 1, "s", 0, 10],
  spuel_zyklen: [tr("Zyklen"), 1, "", 0, 1], spuel_an_s: [tr("Pumpe an"), 1, "s", 0, 1], spuel_aus_s: [tr("Pause"), 1, "s", 0, 1],
  entkalk_zyklen: [tr("Zyklen"), 1, "", 0, 1], entkalk_an_s: [tr("Pumpe an"), 1, "s", 0, 5], entkalk_aus_s: [tr("Pause"), 1, "s", 0, 10],
  kaffee_kp: [tr("Kaffeekessel Kp"), 1000, "%/°C", 3, .1], kaffee_ki: [tr("Kaffeekessel Ki"), 1000, "%/(°C·s)", 3, .01],
  kaffee_kd: [tr("Kaffeekessel Kd"), 1000, "%·s/°C", 3, 1],
  dampf_kp: [tr("Dampfkessel Kp"), 1000, "%/°C", 3, .1], dampf_ki: [tr("Dampfkessel Ki"), 1000, "%/(°C·s)", 3, .01],
  dampf_kd: [tr("Dampfkessel Kd"), 1000, "%·s/°C", 3, 1],
  vorsteuerung_prozent: [tr("Vorsteuerung"), 1, "%", 0, 5],
  ntc_kaffee_r25: [tr("Kaffeefühler bei 25 °C"), 1, "Ω", 0, 1, { a: "lesen", n0: tr("nicht erkannt") }],
  ntc_kaffee_b: [tr("Kaffeefühler B-Wert"), 1, "", 0, 1, { a: "lesen", n0: tr("nicht erkannt") }],
  ntc_dampf_r25: [tr("Dampffühler bei 25 °C"), 1, "Ω", 0, 1, { a: "lesen", n0: tr("nicht erkannt") }],
  ntc_dampf_b: [tr("Dampffühler B-Wert"), 1, "", 0, 1, { a: "lesen", n0: tr("nicht erkannt") }],
  ntc3_r25: [tr("Fühler 3 bei 25 °C"), 1, "Ω", 0, 1, { a: "lesen", n0: tr("nicht erkannt") }],
  ntc3_b: [tr("Fühler 3 B-Wert"), 1, "", 0, 1, { a: "lesen", n0: tr("nicht erkannt") }],
  kennlinie_belegt: [tr("Kennlinie bestätigt"), 1, "", 0, 1, { ...JN, to: tr("Einrichtung bestanden") }],
  pullup_kaffee: [tr("Pull-up Kaffeefühler (JP1)"), 1, "Ω", 0, 100], pullup_dampf: [tr("Pull-up Dampffühler (JP2)"), 1, "Ω", 0, 100],
  pullup_ntc3: [tr("Pull-up Fühler 3 (JP3)"), 1, "Ω", 0, 100],
  tmax_kaffee: [tr("Abschaltgrenze Kaffeekessel"), 100, "°C", 1, 1], tmax_dampf: [tr("Abschaltgrenze Dampfkessel"), 100, "°C", 1, 1],
  strom_max_ma: [tr("Stromgrenze"), 1000, "A", 1, .1],
  i_heiz_kaffee_ma: [tr("Heizstrom Kaffeekessel"), 1000, "A", 2, 1, { a: "lesen", n0: tr("noch nicht gemessen") }],
  i_heiz_dampf_ma: [tr("Heizstrom Dampfkessel"), 1000, "A", 2, 1, { a: "lesen", n0: tr("noch nicht gemessen") }],
  rate_kaffee_mk_s: [tr("Aufheizrate Kaffeekessel"), 1000, "°C/s", 2, 1, { a: "lesen" }],
  rate_dampf_mk_s: [tr("Aufheizrate Dampfkessel"), 1000, "°C/s", 2, 1, { a: "lesen" }],
  ntc3_an: [tr("Dritter Fühler"), 1, "", 0, 1, { a: "bool" }], leck_an: [tr("Lecksensor"), 1, "", 0, 1, { a: "bool" }],
  druck1_bereich_mbar: [tr("Drucksensor 1, Messbereich"), 1, "mbar", 0, 500, { n0: tr("nicht angeschlossen") }],
  druck2_bereich_mbar: [tr("Drucksensor 2, Messbereich"), 1, "mbar", 0, 500, { n0: tr("nicht angeschlossen") }],
  druck3_bereich_mbar: [tr("Drucksensor 3, Messbereich"), 1, "mbar", 0, 500, { n0: tr("nicht angeschlossen") }],
  fluss_impulse_pro_l: [tr("Durchflussmesser"), 1, tr("Impulse je Liter"), 0, 10, { n0: tr("keiner"), e: tr("je Liter") }],
  waage_faktor: [tr("Waage"), 1000, tr("Zählwerte je g"), 3, 1, { n0: tr("keine Waage"), e: tr("je g") }],
  hoehe_m: [tr("Höhe über dem Meer"), 1, "m", 0, 10, { s: tr("für den Siedepunkt") }],
  einrichtung_fertig: [tr("Einrichtung abgeschlossen"), 1, "", 0, 1, JN],
  pumpe_pwm_modus: [tr("Pumpenansteuerung (J11)"), 1, "", 0, 1, { a: "wahl", w: [[tr("aus"), 0], ["PWM", 1], ["Servo", 2]] }],
  pumpe_pwm_hz: [tr("PWM-Frequenz"), 1, "Hz", 0, 500, { s: tr("Modus PWM") }],
  pumpe_vorbr_prozent: [tr("Leistung beim Vorbrühen"), 1, "%", 0, 5],
  pumpe_bezug_prozent: [tr("Leistung im Bezug"), 1, "%", 0, 5, { s: tr("gesteuert, ohne Druckregelung") }],
  pumpe_rampe_ms: [tr("Anstieg auf die Bezugsleistung"), 1, "ms", 0, 100, { n0: tr("sofort") }],
  pumpe_servo_min_us: [tr("Servo bei 0 %"), 1, "µs", 0, 10, { s: tr("Modus Servo") }],
  pumpe_servo_max_us: [tr("Servo bei 100 %"), 1, "µs", 0, 10, { s: tr("Modus Servo") }],
  pumpe_druck_soll_mbar: [tr("Solldruck"), 1, "mbar", 0, 100, { n0: tr("gesteuert (keine Druckregelung)") }],
  pumpe_druck_sensor: [tr("Drucksensor für die Regelung"), 1, "", 0, 1, { a: "wahl", w: [["1", 1], ["2", 2], ["3", 3]] }],
  takt_korrektur: [tr("Taktkorrektur"), 10, "%", 1, .1, { s: tr("wirkt nach dem Neustart"), n0: tr("keine") }],
  hebel_oben_pegel: [tr("Pegel bei Hebel oben"), 1, "", 0, 1, { a: "lesen", t: { 0: tr("nicht gelernt"), 1: tr("niedrig"), 2: tr("hoch") } }],
  leck_trocken: [tr("Trockenwert des Lecksensors"), 1, "", 0, 1, { a: "lesen", n0: tr("nicht gelernt") }],
};
export const EINST_NAMEN = Object.keys(M);

/** Name des Einlassventils (ein Relais K3) nach der Einstellung „wasserquelle“: 0 = Festwasser, 1 = Tank. */
export const ventilName = () => EINST.map.wasserquelle?.wert === 1 ? tr("Tankventil") : tr("Festwasserventil");
/** Netzseite aus dem Zustand: Netzschalter, Hauptrelais (Soll/Rücklesen), Lasten frei. */
export function netzText(r = regel()) {
  const n = r?.netz;
  if (!n) return { schalter: "–", relais: "–" };
  const relais = n.hauptrelais_soll ? (n.hauptrelais_ist ? (n.lasten_frei ? tr("zu, Lasten frei") : tr("zu")) : tr("angesteuert, kein Rücklesen"))
    : (n.hauptrelais_ist ? tr("offen, aber Spannung dahinter") : tr("offen"));
  return { schalter: n.schalter ? "ein" : "aus", relais };
}

let holt = false;
/** Nebenbei holen (Reiter „Kaffee“): einmal, sobald ein Regelrechner da ist; frisch auch dann, wenn schon etwas da ist. */
export function einstHolen(nachher, frisch = false) {
  if (holt || !regelDa() || EINST.geladen && !frisch) return;
  holt = true;
  einstLaden().then(ok => { holt = false; if (ok) nachher(); });
}
// Während eines Bezugs hält der ESP manche Werte zurück (202 mit nach_bezug): Bis die Hauptplatine sie nach dem Bezug hat,
// zeigt die App den gewünschten Wert, nicht den noch alten gelesenen
const NACH_BEZUG = new Map();
/** Legt zurückgehaltene Werte über die gelesenen. Nach dem Bezugsende bleiben sie noch 8 s, so lange braucht das Schreiben. */
export function nachBezugAnwenden(m, offen, laeuft, jetzt) {
  for (const [name, x] of offen) {
    x.ruhe = laeuft ? null : x.ruhe ?? jetzt;
    if (!m[name] || m[name].wert === x.wert || x.ruhe !== null && jetzt - x.ruhe > 8000) offen.delete(name);
    else m[name] = { ...m[name], wert: x.wert };
  }
  return m;
}
/** Zwischenspeicher der Einstellungen (GET /regel/einstellungen). */
export const EINST = { map: {}, komplett: false, geladen: 0 };
export async function einstLaden() {
  try {
    const d = await api(R + "/einstellungen");
    const m = {};
    for (const e of d.einstellungen || []) m[e.name] = e;
    EINST.map = nachBezugAnwenden(m, NACH_BEZUG, w("maschine.zustand") === "bezug", Date.now()); EINST.komplett = !!d.komplett; EINST.geladen = Date.now();
    return true;
  } catch { return false; }
}

const num = (v, nk) => Number(v).toLocaleString(locale(), { maximumFractionDigits: nk }).replace("-", "−");   // nur zur Anzeige
// Anzeige nach Region: °C ist absolut, o.diff und °C/s sind Unterschiede, mbar wird bei psi umgerechnet
const gleich = v => v;
function anzeige(name) {
  const m = M[name], o = m[5] || {}, e = m[2];
  if (e === "°C" && !o.diff) return { zu: tWert, von: tZurueck, e: einheit(), nk: tStellen(m[3]) };
  if (e.startsWith("°C")) return { zu: dWert, von: dZurueck, e: e.replace("°C", einheit()), nk: e.includes("/") ? m[3] : dStellen(m[3]) };
  if (e === "mbar" && istPsi()) return { zu: v => pWert(v / 1000), von: v => pZurueck(v) * 1000, e: "psi", nk: 1 };
  return { zu: gleich, von: gleich, e, nk: m[3] };
}
/** Grenzen der Platine (Rohwerte) in der Anzeige, gerundet wie der Wert im Feld. Angenommen werden sie trotzdem (rohAus). */
function grenzen(name, e) {
  const a = anzeige(name), f = 10 ** a.nk, lo = e.min / M[name][1], hi = e.max / M[name][1];
  return a.zu === gleich ? [lo, hi] : [Math.round(a.zu(lo) * f) / f, Math.round(a.zu(hi) * f) / f];
}
function bereichText(name, e) {
  const a = anzeige(name), [lo, hi] = grenzen(name, e);
  return `${tr("{a} bis {b}", { a: num(lo, a.nk), b: num(hi, a.nk) })}${a.e ? " " + a.e : ""}`;
}
/** Eingetippte Zahl → Rohwert. Trifft sie nur durch das Runden der Anzeige knapp neben eine Grenze, gilt die Grenze. */
function rohAus(name, v) {
  const a = anzeige(name), m = M[name], e = EINST.map[name], raw = Math.round(a.von(v) * m[1]);
  if (!e || a.zu === gleich) return raw;
  const spiel = Math.abs(a.von(v + .5 / 10 ** a.nk) - a.von(v)) * m[1] + .5;
  return raw > e.max && raw - e.max <= spiel ? e.max : raw < e.min && e.min - raw <= spiel ? e.min : raw;
}

/** Wert in Anzeigeeinheit als Text („93 °C“, „aus“, „ja“). */
export function einstText(name, raw) {
  const m = M[name], o = m?.[5] || {};
  if (raw == null) return "–";
  if (o.t && o.t[raw] !== undefined) return o.t[raw];
  if (o.a === "bool") return raw ? tr("an") : tr("aus");
  if (o.a === "wahl") return (o.w.find(x => x[1] === raw) || [String(raw)])[0];
  if (raw === 0 && o.n0) return o.n0;
  const a = anzeige(name);
  return `${num(a.zu(raw / m[1]), a.nk)}${a.e ? " " + a.e : ""}`;
}
export const einstTitel = name => kernText(originalDa() && M[name]?.[5]?.to || M[name]?.[0] || name);
const feld = (name, raw) => { const a = anzeige(name); return String(+a.zu(raw / M[name][1]).toFixed(a.nk)); };

/** Die Platine kennt die Einstellung nicht: Sie meldet sie mit min = max (0 bis 0). Solche erscheinen nirgends. */
export const einstFehlt = name => { const e = EINST.map[name]; return !!e && e.min === e.max; };
/** Gelesen und von der Platine gekannt: erst dann zeigt die App eine eigene Bedienung dafür. */
export const einstKennt = name => EINST.map[name]?.wert != null && !einstFehlt(name);
export const vorbruehenKann = () => regelDa() && ["vorbruehen_an", "vorbruehen_ms", "vorbruehen_pause_ms"].every(einstKennt);
/** Wert rechts in der Zeile „Vorbrühen“ im Reiter „Kaffee“; null = die Hauptplatine kann es nicht, keine Zeile. */
export function vorbruehenKurz() {
  if (!vorbruehenKann()) return null;
  const s = n => `${zahl(EINST.map[n].wert / 1000, 1)}\u00a0s`;
  return EINST.map.vorbruehen_an.wert ? `${s("vorbruehen_ms")} · ${tr("Pause {a}", { a: s("vorbruehen_pause_ms") })}` : tr("Aus");
}

/** Eine Zeile je Einstellung: Schalter, Auswahl, Zahlenfeld oder nur Anzeige. titel überschreibt den Standardtitel. */
export function einstZeile(name, titel, sub) {
  const m = M[name], e = EINST.map[name];
  if (!m) return "";
  const o = m[5] || {};
  const t = titel || einstTitel(name);
  const q = hilfe("einst-" + name, t);
  if (originalDa() && EINST.komplett && e?.wert == null) return "";   // kennt die Originalplatine nicht (gelesen = false)
  if (einstFehlt(name)) return "";
  if (!e || e.wert == null) return `<div class="zeile" id="ez-${name}"><span class="links"><span class="titel">${mitHilfe(t, q)}</span></span><span class="r">–</span></div>`;
  const lesen = o.a === "lesen";
  const gesperrt = !lesen && (e.sicher || name === "sprache") && !ruheOk();
  const bereich = bereichText(name, e);
  let unter = sub || originalDa() && o.so || o.s || "";
  if (gesperrt) unter = [unter, tr("nur im Standby änderbar")].filter(Boolean).join(" · ");
  else if (!lesen && !o.a) unter = [unter, bereich].filter(Boolean).join(" · ");
  let rechts;
  if (lesen) rechts = esc(einstText(name, e.wert));
  else if (o.a === "bool") rechts = schalter(!!e.wert, t, `data-einst-an="${name}"`, false).replace("<button", gesperrt ? "<button disabled" : "<button");
  else if (o.a === "wahl") rechts = `<span class="segment${o.w.length > 3 ? " umbruch" : ""}${o.w.length === 5 ? " je3" : ""}" style="margin:0">${o.w.map(([x, v]) => `<button data-einst-wahl="${name}" data-wert="${v}" class="${e.wert === v ? "an" : ""}" ${gesperrt ? "disabled" : ""}>${esc(x)}</button>`).join("")}</span>`;
  else rechts = `<input type="number" class="zahlfeld" ${feldBreite(feld(name, e.min), feld(name, e.max), feld(name, e.wert))} inputmode="decimal" step="any" data-einst="${name}" value="${feld(name, e.wert)}" ${gesperrt ? "disabled" : ""} aria-label="${esc(t)}">
    <span class="einheit-text">${esc(o.e || anzeige(name).e)}</span>`;   // e: kurze Einheit am Feld, die ganze steht beim Bereich
  // Auswahl mit drei und mehr Möglichkeiten oder langen Namen: unter den Titel, sonst wird sie abgeschnitten
  const stapeln = o.a === "wahl" && (o.w.length > 2 || o.w.some(([x]) => x.length > 8));
  return `<div class="zeile${stapeln ? " gestapelt" : ""}" id="ez-${name}"><span class="links"><span class="titel">${mitHilfe(t, q)}</span>${unter ? `<span class="sub">${esc(unter)}</span>` : ""}</span><span class="r">${rechts}</span></div>`;
}
export function einstListe(namen, titel = {}) {
  const zeilen = namen.map(n => einstZeile(n, titel[n])).join("");
  return zeilen && `<div class="liste">${zeilen}</div>`;
}
/** Überschrift mit Liste; kennt die Platine keine der Einstellungen, auch keine Überschrift. */
export function einstAbschnitt(kopf, namen, titel) {
  const liste = einstListe(namen, titel);
  return liste && kopf + liste;
}

/** Wert schreiben (PUT); bei Erfolg Zwischenspeicher aktualisieren. Gibt true/false zurück. */
export async function einstSetzen(name, raw) {
  const m = M[name], e = EINST.map[name];
  if (e && (raw < e.min || raw > e.max)) {
    toast(tr("Möglich: {a}", { a: bereichText(name, e) }), true);
    return false;
  }
  try {
    const bereich = e ? bereichText(name, e) : null;
    const r = await regelAnfrage("PUT", `/einstellungen/${name}`, { wert: raw }, { grenzen: bereich });
    if (r.nach_bezug) { NACH_BEZUG.set(name, { wert: r.wert ?? raw, ruhe: null }); toast(tr("Gilt nach dem Bezug")); }
    else NACH_BEZUG.delete(name);
    if (e) { e.wert = r.wert ?? raw; if (r.min != null) { e.min = r.min; e.max = r.max; } }
    return true;
  } catch (x) { toast(x.message, true); return false; }
}

/** Klicks und Eingaben auf Einstellungszeilen. nachher() zeichnet neu. */
export function einstBinden(el, nachher) {
  el.addEventListener("click", async ev => {
    const a = ev.target.closest("[data-einst-an]");
    if (a && !a.disabled) { const n = a.dataset.einstAn; await einstSetzen(n, EINST.map[n]?.wert ? 0 : 1); nachher(); return; }
    const w = ev.target.closest("[data-einst-wahl]");
    if (w && !w.disabled) {
      const n = w.dataset.einstWahl;
      await einstSetzen(n, Number(w.dataset.wert));
      nachher();
    }
  });
  el.addEventListener("change", async ev => {
    const n = ev.target.dataset?.einst;
    if (!n) return;
    const v = parseFloat(ev.target.value);
    ev.target.blur();
    if (Number.isFinite(v)) await einstSetzen(n, rohAus(n, v));
    // Abgelehnt oder leer: wieder zeigen, was gilt. Das Neuzeichnen lässt unveränderte Seiten stehen und damit auch die Eingabe
    const e = EINST.map[n];
    if (e && M[n]) ev.target.value = feld(n, e.wert);
    nachher();
  });
}
/** Ist gerade ein Zahlenfeld in Bearbeitung? Dann nicht neu zeichnen. */
export const tippt = el => !!el && el.contains(document.activeElement) && document.activeElement.matches?.("input");

// ------------------------------------------------------------------ Texte und Formate
export const ZUSTAND = [tr("Start"), tr("Selbsttest"), tr("Einrichtung"), tr("Standby"), tr("Füllen"), tr("Aufheizen"), tr("Bereit"), tr("Bezug"), tr("Spülen"), tr("Entkalken"), tr("Eco"), tr("Service"), tr("Fehler")];
export const SCHRITT = ["", tr("Anschlüsse prüfen"), tr("Fühler kalt erkennen"), tr("Siedepunkt messen"), tr("Gegenprobe Manometer"), tr("Dampfkessel füllen"),
  tr("Kaffeekessel entlüften"), tr("Heizströme messen"), tr("Erstes Aufheizen"), tr("Regler abstimmen"), tr("Fertig")];
export const fnr = n => "F" + String(n).padStart(2, "0");
const tz = (v, nk = 1) => v == null ? "–" : `${num(tWert(v), tStellen(nk))} ${einheit()}`;
export const grad = tz;
export const amp = ma => ma == null ? "–" : `${num(ma / 1000, 2)} A`;
export function ohm(r) {
  if (r == null) return "–";
  if (r === 0) return "kurzgeschlossen";
  if (r >= 4294967295) return "offen";
  return r >= 1000 ? `${num(r / 1000, 1)} kΩ` : `${r} Ω`;
}
export const zeitMS = ms => { const s = Math.floor(ms / 1000); return `${Math.floor(s / 3600)}:${String(Math.floor(s / 60) % 60).padStart(2, "0")}:${String(s % 60).padStart(2, "0")}`; };
export const hex32 = n => "0x" + (n >>> 0).toString(16).toUpperCase().padStart(8, "0");

/** Ereignis des Regelrechners als Satz. */
export function ereignisText(x) {
  const { art, a, b, c } = x;
  switch (art) {
    case 1: return tr("Zustand: {a} → {b}", { a: ZUSTAND[b] || b, b: ZUSTAND[a] || a });
    case 2: return b ? tr("{a} gemeldet: {b}", { a: fnr(a), b: FEHLER_TEXT[a] || tr("Fehler") }) : tr("{a} quittiert", { a: fnr(a) });
    case 3: return tr("Bezug gestartet");
    case 4: return `${tr("Bezug beendet: {a} s, {b} ml", { a: num(a / 10, 1), b: num(b / 10, 1) })}${c ? `, ${num(c / 100, 1)} g` : ""}`;
    case 5: return tr("Dampfkessel gefüllt in {a} s", { a: num(a / 1000, 1) });
    case 6: return `${SCHRITT[a] || tr("Einrichtung")}: ${b === 0 ? tr("gelungen") : tr("nicht gelungen")}`;
    case 7: return tr("Abstimmung {a}: Kp {b}, Ki {c}", { a: a === 0 ? tr("Kaffeekessel") : tr("Dampfkessel"), b: num(b / 1000, 2), c: num(c / 1000, 3) });
    case 8: return ({ 1: tr("Hebel unten gemerkt"), 2: tr("Hebel oben gelernt"), 3: tr("Hebel oben und unten gleich: Mikroschalter oder Verdrahtung prüfen"),
      4: tr("Trockenwert des Lecksensors gespeichert"), 5: tr("Lecksensor nicht aktiv: Trockenwert fehlt") })[a] || tr("Anschluss");
    default: return tr("Ereignis {art}", { art });
  }
}
export const FEHLER_TEXT = {};   // wird mit den Texten aus dem Zustand gefüllt (siehe fehlerKarte)

/** Zeile mit Titel, Untertitel und einem Wert rechts (nur Anzeige). */
export const leseZeile = (titel, wert, sub) => `<div class="zeile"><span class="links"><span class="titel">${esc(titel)}</span>${sub ? `<span class="sub">${esc(festeEinheit(sub))}</span>` : ""}</span><span class="r" style="color:var(--text)">${esc(festeEinheit(wert))}</span></div>`;

// ------------------------------------------------------------------ Quittieren
export async function quittieren(nr) {
  const r = await befehl(nr ? { befehl: "quittieren", fehler: Number(nr) } : { befehl: "quittieren" });
  return r != null;
}
export function fehlerZeilen(liste) {
  return liste.map(f => { FEHLER_TEXT[f.nr] = kernText(f.text); return f; });
}
/** Fehlerkarte für „Jetzt“ (leer ohne Fehler). Quittieren nur für verriegelte Fehler. */
export function fehlerKarte() {
  const l = regel()?.fehler;
  if (!l?.length) return "";
  fehlerZeilen(l);
  const quitt = l.filter(f => f.verriegelt);
  return `<div class="karte fehlerkarte">${l.map(f => `<div class="regelfehler"><p class="kartentitel">${esc(kernText(f.text))}</p>
    <p class="kartenunter">${fnr(f.nr)}${f.aktiv ? tr(" · besteht noch") : ""} ${hilfe("fehler-" + fnr(f.nr), fnr(f.nr))}</p>
    ${f.verriegelt && darfSenden() ? `<button class="knopf klein" data-r-quittieren="${f.nr}">${tr("Quittieren")}</button>` : ""}</div>`).join("")}
    ${quitt.length > 1 && darfSenden() ? `<div class="knopfreihe"><button class="knopf klein" data-r-quittieren="0">${tr("Alle quittieren")}</button></div>` : ""}</div>`;
}
/** Zeile unter den Kesseln auf „Maschine“: Gesamtstrom und, wenn der Netzschalter aus ist, der Hinweis darauf. Ohne Regelrechner leer. */
export function netzZeile() {
  const r = regel();
  if (!r) return "";
  const aus = ersatzDa() && r.netz && !r.netz.schalter;   // die Originalplatine meldet den Netzschalter nicht
  const strom = r.strom_ma?.maschine;
  // Netzschalter aus ist wichtig (die Maschine kann dann nicht heizen); der Strom nur, wenn wirklich etwas zieht
  if (aus) return `<p class="kartenunter netz-zeile" style="color:var(--kupfer)">${tr("Netzschalter aus: Einschalten nur am Schalter")}</p>`;
  return strom ? `<p class="kartenunter netz-zeile">${tr("Strom gerade {a}", { a: esc(amp(strom)) })}</p>` : "";
}
/** Karte „Einrichtung fortsetzen“ (nur im Zustand Einrichtung). */
export function einrichtungKarte() {
  if (zustandNr() !== 2 || !ersatzDa()) return "";   // die Einrichtung beschreibt die Stecker der Ersatzplatine
  const s = schrittNr();
  return `<div class="liste"><a class="zeile tipp" href="#/einrichtung"><span class="links"><span class="titel">${tr("Einrichtung fortsetzen")}</span>
    <span class="sub">${s ? esc(SCHRITT[s]) + tr(" läuft") : tr("Maschine heizt erst danach")}</span></span><span class="r"><svg class="chev" viewBox="0 0 9 15" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M1.5 1.5l6 6-6 6"/></svg></span></a></div>`;
}
/** Klick auf „Quittieren“ in einer Karte. Gibt true zurück, wenn der Klick behandelt wurde. */
export async function quittierKlick(ev) {
  const q = ev.target.closest("[data-r-quittieren]");
  if (!q || q.disabled) return false;
  q.disabled = true;
  await quittieren(q.dataset.rQuittieren);
  return true;
}
