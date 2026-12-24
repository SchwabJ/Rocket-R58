// Gemeinsame Bausteine für die Seiten des Regelrechners: Erkennung, Anfragen an /api/v1/regel mit Auftragsabfrage (202),
// verständliche Fehlertexte, Einstellungen mit Anzeigeeinheit und Grenzen, Fehler- und Einrichtungskarten für „Jetzt“.
// Regelrechner ist der STM32 der Ersatzplatine oder unsere eigene Software auf der Originalplatine (Trägerplatine). Beide
// liefern den Block „regel“ im Zustand (regelDa); was es nur auf der Ersatzplatine gibt, fragt ersatzDa. Sonst fehlt der Block,
// dann bleibt alles aus. Auf der Trägerplatine kann er im laufenden Betrieb kommen und gehen.
import { einheit, istPsi, tWert, tZurueck, dWert, dZurueck, tStellen, dStellen, pWert, pZurueck, gradText } from "./einheiten.js";
import { S, esc, api, toast, setHTML, darfSenden, zahl } from "./app.js";
import { schalter, feldBreite, nurAnzeige, festeEinheit } from "./ui.js";

const R = "/api/v1/regel";

// ------------------------------------------------------------------ Erkennung
/** Block „regel“ aus dem Zustand von N (nur mit Regelrechner vorhanden). */
export const regel = () => S.zustand?.regel || null;
export const regelDa = () => !!S.zustand?.regel;
/** Regelrechner auf der Ersatzplatine: Licht, Töne, Mini-Display, Strom, Drücke, Waage, Lecksensor, STM32-Update. */
export const ersatzDa = () => regelDa() && (regel().geraet ?? "ersatzplatine") === "ersatzplatine";
/** Unsere eigene Software auf der Originalplatine (geraet = 2). */
export const originalDa = () => regelDa() && !ersatzDa();
/** Helligkeit im Standby und Status-LED kann die eigene Software der Originalplatine ab 1.9 (RR_B_ANZEIGE_LICHT). */
export const lichtDa = () => {
  const [haupt = 0, neben = 0] = String(regel()?.stm32?.firmware ?? "").split(".").map(Number);
  return originalDa() && (haupt > 1 || haupt === 1 && neben >= 9);
};
export const zustandNr = () => regel()?.zustand?.nr ?? null;
export const schrittNr = () => regel()?.schritt?.nr ?? 0;
/** Zustände, in denen „nur im Standby“-Einstellungen änderbar sind (wie im Regelrechner), und kein Einrichtungsschritt läuft. */
export const RUHE = [2, 3, 11, 12];
export const ruheOk = () => RUHE.includes(zustandNr()) && schrittNr() === 0;

/** Ruhiger Hinweis einer Seite, die es mit dieser Platine nicht gibt (da = Bedingung der Seite: regelDa oder ersatzDa). */
export const fehltHier = da => `<div class="karte"><p class="lesetext">Diese Seite gibt es nur ${da === regelDa && S.system?.leitung?.platine ? "mit eigener Software auf der Platine" : "auf der Ersatzplatine"}.</p></div>`;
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
const UPDATE_409 = { nicht_standby: "Das Update geht nur im Standby.", arbeitet: "Die Maschine arbeitet gerade, bitte erst fertig werden lassen.",
  laeuft: "Das Update läuft schon.", keine_daten: "Der Regelrechner meldet sich nicht.", kein_abbild: "Im ESP liegt kein Update für den Regelrechner.", cnp: "Gerade läuft das Aufspielen über CNP. Bitte warten." };

function fehlerText(e, kontext = {}) {
  const d = e.daten || {}, code = d.code, erg = d.ergebnis;
  if (e.status === 0) return "Keine Verbindung zum Gerät.";
  if (e.status === 403 && code === "fern_ein") return "Fern-Ein nicht freigegeben";
  if (e.status === 403) return d.fehler || "Nicht erlaubt";
  if (e.status === 423) return "Bedienung gesperrt (Sperre oder sicherer Modus).";
  if (e.status === 422) {
    if (kontext.grenzen) return `Möglich: ${kontext.grenzen}`;
    if (code === "bestaetigung") return "Bitte bestätigen.";
    return d.fehler || "Wert außerhalb der Grenzen";
  }
  if (e.status === 503) {
    if (erg === "keine Antwort vom Regelrechner") return "Der Regelrechner antwortet nicht.";
    if (code === "nicht_verbunden") return "Der Regelrechner ist nicht verbunden.";
    if (code === "voll") return "Gerade zu viel los, gleich nochmal.";
    return "Der Regelrechner antwortet nicht.";
  }
  if (e.status === 409) {
    if (code === "sendefreigabe") return "Der ESP darf der Maschine noch nichts senden.";
    if (kontext.zustand409 && erg === "falscher Zustand") return kontext.zustand409;
    if (UPDATE_409[code]) return UPDATE_409[code];
    const t = {
      "abgelehnt": "Der Regelrechner lehnt es ab.",
      "falscher Zustand": "Geht in diesem Zustand nicht.",
      "Fehler aktiv": "Ein Fehler verhindert es, erst quittieren.",
      "Ursache besteht noch": "Die Ursache besteht noch.",
      "keine Kennlinie": "Erst die Einrichtung der Fühler machen.",
    }[erg];
    return t || d.fehler || "Geht gerade nicht.";
  }
  if (e.status === 500) return "Speichern im Regelrechner fehlgeschlagen.";
  if (e.status === 404) return erg || d.fehler || "Nicht gefunden.";
  return d.fehler || e.message || "Geht gerade nicht.";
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
      if (r.ok === null || r.ok === undefined) throw Object.assign(new Error("Zeit"), { status: 503, daten: { ergebnis: "keine Antwort vom Regelrechner" } });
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
  was = gradText(was);
  // Auf der Originalplatine führt ein Fehler auf seine eigene Seite. Einrichtung, Stecker und Pins beschreiben die Ersatzplatine.
  const f = originalDa() && /^fehler-F(\d+)$/.exec(id);
  if (!regelDa() || (originalDa() && !f && !id.startsWith("einst-"))) return "";
  const ziel = f ? `#/fehler?nr=${Number(f[1])}` : `#/handbuch?e=${encodeURIComponent(id)}`;
  return `<a class="hilfe" href="${ziel}" aria-label="Handbuch${was ? ": " + esc(was) : ""}" title="Im Handbuch nachlesen">${BUCH}</a>`;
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
/** Verweis auf die Zeile der Einstellung (Seite + ?e=Name). Gibt "" zurück, wenn es dafür keine Zeile gibt. */
export const einstLink = name => SEITE_VON[name] && !einstFehlt(name) && !(name === "takt_korrektur" && ersatzDa()) && !(name === "eco_absenkung" && originalDa()) ? `#/${SEITE_VON[name]}?e=${encodeURIComponent(name)}` : "";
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
  heiz_summe_prozent: ["Beide Heizungen zusammen", 1, "%", 0, 1],
  soll_kaffee: ["Kaffeekessel", 100, "°C", 1, .5], soll_dampf: ["Dampfkessel", 100, "°C", 1, .5],
  dampf_an: ["Dampfkessel benutzen", 1, "", 0, 1, { a: "bool" }],
  eco_an: ["Eco", 1, "", 0, 1, { a: "bool", s: "Absenkung bei längerer Ruhe", so: "Standby nach längerer Pause" }],
  eco_nach_min: ["Eco nach", 1, "min", 0, 5], eco_absenkung: ["Absenkung in Eco", 100, "°C", 1, .5, { diff: true }],
  auto_standby_min: ["Auto-Standby nach", 1, "min", 0, 10, { s: "0 = aus", n0: "aus" }],
  offset_kaffee: ["Abgleich Kaffeefühler", 100, "°C", 2, .05, { diff: true }], offset_dampf: ["Abgleich Dampffühler", 100, "°C", 2, .05, { diff: true }],
  wasserquelle: ["Wasserquelle", 1, "", 0, 1, { a: "wahl", w: [["Festwasser", 0], ["Tank", 1]] }],
  fuellzeit_max_s: ["Höchste Füllzeit", 1, "s", 0, 5], fuell_nachlauf_ms: ["Nachlauf beim Füllen", 1, "ms", 0, 100],
  fuell_verzoegerung_ms: ["Verzögerung beim Füllen", 1, "ms", 0, 100],
  sonde_schwelle: ["Schwelle der Füllstandssonde", 100, "%", 1, 1],
  bezug_max_s: ["Höchstdauer eines Bezugs", 1, "s", 0, 5],
  vorbruehen_an: ["Vorbrühen", 1, "", 0, 1, { a: "bool" }], vorbruehen_ms: ["Vorbrühzeit", 1000, "s", 1, .1],
  vorbruehen_pause_ms: ["Pause nach dem Vorbrühen", 1000, "s", 1, .1],
  pumpe_max_lauf_s: ["Pumpe läuft höchstens", 1, "s", 0, 10, { s: "je Fenster" }],
  pumpe_fenster_s: ["Fenster der Pumpenschonung", 1, "s", 0, 10],
  spuel_zyklen: ["Zyklen", 1, "", 0, 1], spuel_an_s: ["Pumpe an", 1, "s", 0, 1], spuel_aus_s: ["Pause", 1, "s", 0, 1],
  entkalk_zyklen: ["Zyklen", 1, "", 0, 1], entkalk_an_s: ["Pumpe an", 1, "s", 0, 5], entkalk_aus_s: ["Pause", 1, "s", 0, 10],
  kaffee_kp: ["Kaffeekessel Kp", 1000, "%/°C", 3, .1], kaffee_ki: ["Kaffeekessel Ki", 1000, "%/(°C·s)", 3, .01],
  kaffee_kd: ["Kaffeekessel Kd", 1000, "%·s/°C", 3, 1],
  dampf_kp: ["Dampfkessel Kp", 1000, "%/°C", 3, .1], dampf_ki: ["Dampfkessel Ki", 1000, "%/(°C·s)", 3, .01],
  dampf_kd: ["Dampfkessel Kd", 1000, "%·s/°C", 3, 1],
  vorsteuerung_prozent: ["Vorsteuerung", 1, "%", 0, 5],
  ntc_kaffee_r25: ["Kaffeefühler bei 25 °C", 1, "Ω", 0, 1, { a: "lesen", n0: "nicht erkannt" }],
  ntc_kaffee_b: ["Kaffeefühler B-Wert", 1, "", 0, 1, { a: "lesen", n0: "nicht erkannt" }],
  ntc_dampf_r25: ["Dampffühler bei 25 °C", 1, "Ω", 0, 1, { a: "lesen", n0: "nicht erkannt" }],
  ntc_dampf_b: ["Dampffühler B-Wert", 1, "", 0, 1, { a: "lesen", n0: "nicht erkannt" }],
  ntc3_r25: ["Fühler 3 bei 25 °C", 1, "Ω", 0, 1, { a: "lesen", n0: "nicht erkannt" }],
  ntc3_b: ["Fühler 3 B-Wert", 1, "", 0, 1, { a: "lesen", n0: "nicht erkannt" }],
  kennlinie_belegt: ["Kennlinie bestätigt", 1, "", 0, 1, { ...JN, to: "Einrichtung bestanden" }],
  pullup_kaffee: ["Pull-up Kaffeefühler (JP1)", 1, "Ω", 0, 100], pullup_dampf: ["Pull-up Dampffühler (JP2)", 1, "Ω", 0, 100],
  pullup_ntc3: ["Pull-up Fühler 3 (JP3)", 1, "Ω", 0, 100],
  tmax_kaffee: ["Abschaltgrenze Kaffeekessel", 100, "°C", 1, 1], tmax_dampf: ["Abschaltgrenze Dampfkessel", 100, "°C", 1, 1],
  strom_max_ma: ["Stromgrenze", 1000, "A", 1, .1],
  i_heiz_kaffee_ma: ["Heizstrom Kaffeekessel", 1000, "A", 2, 1, { a: "lesen", n0: "noch nicht gemessen" }],
  i_heiz_dampf_ma: ["Heizstrom Dampfkessel", 1000, "A", 2, 1, { a: "lesen", n0: "noch nicht gemessen" }],
  rate_kaffee_mk_s: ["Aufheizrate Kaffeekessel", 1000, "°C/s", 2, 1, { a: "lesen" }],
  rate_dampf_mk_s: ["Aufheizrate Dampfkessel", 1000, "°C/s", 2, 1, { a: "lesen" }],
  ntc3_an: ["Dritter Fühler", 1, "", 0, 1, { a: "bool" }], leck_an: ["Lecksensor", 1, "", 0, 1, { a: "bool" }],
  druck1_bereich_mbar: ["Drucksensor 1, Messbereich", 1, "mbar", 0, 500, { n0: "nicht angeschlossen" }],
  druck2_bereich_mbar: ["Drucksensor 2, Messbereich", 1, "mbar", 0, 500, { n0: "nicht angeschlossen" }],
  druck3_bereich_mbar: ["Drucksensor 3, Messbereich", 1, "mbar", 0, 500, { n0: "nicht angeschlossen" }],
  fluss_impulse_pro_l: ["Durchflussmesser", 1, "Impulse je Liter", 0, 10, { n0: "keiner", e: "je Liter" }],
  waage_faktor: ["Waage", 1000, "Zählwerte je g", 3, 1, { n0: "keine Waage", e: "je g" }],
  hoehe_m: ["Höhe über dem Meer", 1, "m", 0, 10, { s: "für den Siedepunkt" }],
  einrichtung_fertig: ["Einrichtung abgeschlossen", 1, "", 0, 1, JN],
  pumpe_pwm_modus: ["Pumpenansteuerung (J11)", 1, "", 0, 1, { a: "wahl", w: [["aus", 0], ["PWM", 1], ["Servo", 2]] }],
  pumpe_pwm_hz: ["PWM-Frequenz", 1, "Hz", 0, 500, { s: "Modus PWM" }],
  pumpe_vorbr_prozent: ["Leistung beim Vorbrühen", 1, "%", 0, 5],
  pumpe_bezug_prozent: ["Leistung im Bezug", 1, "%", 0, 5, { s: "gesteuert, ohne Druckregelung" }],
  pumpe_rampe_ms: ["Anstieg auf die Bezugsleistung", 1, "ms", 0, 100, { n0: "sofort" }],
  pumpe_servo_min_us: ["Servo bei 0 %", 1, "µs", 0, 10, { s: "Modus Servo" }],
  pumpe_servo_max_us: ["Servo bei 100 %", 1, "µs", 0, 10, { s: "Modus Servo" }],
  pumpe_druck_soll_mbar: ["Solldruck", 1, "mbar", 0, 100, { n0: "gesteuert (keine Druckregelung)" }],
  pumpe_druck_sensor: ["Drucksensor für die Regelung", 1, "", 0, 1, { a: "wahl", w: [["1", 1], ["2", 2], ["3", 3]] }],
  takt_korrektur: ["Taktkorrektur", 10, "%", 1, .1, { s: "wirkt nach dem Neustart", n0: "keine" }],
  hebel_oben_pegel: ["Pegel bei Hebel oben", 1, "", 0, 1, { a: "lesen", t: { 0: "nicht gelernt", 1: "niedrig", 2: "hoch" } }],
  leck_trocken: ["Trockenwert des Lecksensors", 1, "", 0, 1, { a: "lesen", n0: "nicht gelernt" }],
};
export const EINST_NAMEN = Object.keys(M);

/** Name des Einlassventils (ein Relais K3) nach der Einstellung „wasserquelle“: 0 = Festwasser, 1 = Tank. */
export const ventilName = () => EINST.map.wasserquelle?.wert === 1 ? "Tankventil" : "Festwasserventil";
/** Netzseite aus dem Zustand: Netzschalter, Hauptrelais (Soll/Rücklesen), Lasten frei. */
export function netzText(r = regel()) {
  const n = r?.netz;
  if (!n) return { schalter: "–", relais: "–" };
  const relais = n.hauptrelais_soll ? (n.hauptrelais_ist ? (n.lasten_frei ? "zu, Lasten frei" : "zu") : "angesteuert, kein Rücklesen")
    : (n.hauptrelais_ist ? "offen, aber Spannung dahinter" : "offen");
  return { schalter: n.schalter ? "ein" : "aus", relais };
}

let holt = false;
/** Nebenbei holen (Reiter „Kaffee“): einmal, sobald ein Regelrechner da ist; frisch auch dann, wenn schon etwas da ist. */
export function einstHolen(nachher, frisch = false) {
  if (holt || !regelDa() || EINST.geladen && !frisch) return;
  holt = true;
  einstLaden().then(ok => { holt = false; if (ok) nachher(); });
}
/** Zwischenspeicher der Einstellungen (GET /regel/einstellungen). */
export const EINST = { map: {}, komplett: false, geladen: 0 };
export async function einstLaden() {
  try {
    const d = await api(R + "/einstellungen");
    const m = {};
    for (const e of d.einstellungen || []) m[e.name] = e;
    EINST.map = m; EINST.komplett = !!d.komplett; EINST.geladen = Date.now();
    return true;
  } catch { return false; }
}

const num = (v, nk) => Number(v).toLocaleString("de-DE", { maximumFractionDigits: nk }).replace("-", "−");   // nur zur Anzeige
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
  return `${num(lo, a.nk)} bis ${num(hi, a.nk)}${a.e ? " " + a.e : ""}`;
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
  if (o.a === "bool") return raw ? "an" : "aus";
  if (o.a === "wahl") return (o.w.find(x => x[1] === raw) || [String(raw)])[0];
  if (raw === 0 && o.n0) return o.n0;
  const a = anzeige(name);
  return `${num(a.zu(raw / m[1]), a.nk)}${a.e ? " " + a.e : ""}`;
}
export const einstTitel = name => gradText(originalDa() && M[name]?.[5]?.to || M[name]?.[0] || name);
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
  return EINST.map.vorbruehen_an.wert ? `${s("vorbruehen_ms")} · Pause ${s("vorbruehen_pause_ms")}` : "Aus";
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
  const gesperrt = !lesen && e.sicher && !ruheOk();
  const bereich = bereichText(name, e);
  let unter = sub || originalDa() && o.so || o.s || "";
  if (gesperrt) unter = [unter, "nur im Standby änderbar"].filter(Boolean).join(" · ");
  else if (!lesen && !o.a) unter = [unter, bereich].filter(Boolean).join(" · ");
  let rechts;
  if (lesen) rechts = esc(einstText(name, e.wert));
  else if (o.a === "bool") rechts = schalter(!!e.wert, t, `data-einst-an="${name}"`, false).replace("<button", gesperrt ? "<button disabled" : "<button");
  else if (o.a === "wahl") rechts = `<span class="segment" style="margin:0">${o.w.map(([x, v]) => `<button data-einst-wahl="${name}" data-wert="${v}" class="${e.wert === v ? "an" : ""}" ${gesperrt ? "disabled" : ""}>${esc(x)}</button>`).join("")}</span>`;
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
    toast(`Möglich: ${bereichText(name, e)}`, true);
    return false;
  }
  try {
    const bereich = e ? bereichText(name, e) : null;
    const r = await regelAnfrage("PUT", `/einstellungen/${name}`, { wert: raw }, { grenzen: bereich });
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
    if (w && !w.disabled) { await einstSetzen(w.dataset.einstWahl, Number(w.dataset.wert)); nachher(); }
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
export const ZUSTAND = ["Start", "Selbsttest", "Einrichtung", "Standby", "Füllen", "Aufheizen", "Bereit", "Bezug", "Spülen", "Entkalken", "Eco", "Service", "Fehler"];
export const SCHRITT = ["", "Anschlüsse prüfen", "Fühler kalt erkennen", "Siedepunkt messen", "Gegenprobe Manometer", "Dampfkessel füllen",
  "Kaffeekessel entlüften", "Heizströme messen", "Erstes Aufheizen", "Regler abstimmen", "Fertig"];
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
    case 1: return `Zustand: ${ZUSTAND[b] || b} → ${ZUSTAND[a] || a}`;
    case 2: return b ? `${fnr(a)} gemeldet: ${FEHLER_TEXT[a] || "Fehler"}` : `${fnr(a)} quittiert`;
    case 3: return "Bezug gestartet";
    case 4: return `Bezug beendet: ${num(a / 10, 1)} s, ${num(b / 10, 1)} ml${c ? `, ${num(c / 100, 1)} g` : ""}`;
    case 5: return `Dampfkessel gefüllt in ${num(a / 1000, 1)} s`;
    case 6: return `${SCHRITT[a] || "Einrichtung"}: ${b === 0 ? "gelungen" : "nicht gelungen"}`;
    case 7: return `Abstimmung ${a === 0 ? "Kaffeekessel" : "Dampfkessel"}: Kp ${num(b / 1000, 2)}, Ki ${num(c / 1000, 3)}`;
    case 8: return ({ 1: "Hebel unten gemerkt", 2: "Hebel oben gelernt", 3: "Hebel oben und unten gleich: Mikroschalter oder Verdrahtung prüfen",
      4: "Trockenwert des Lecksensors gespeichert", 5: "Lecksensor nicht aktiv: Trockenwert fehlt" })[a] || "Anschluss";
    default: return `Ereignis ${art}`;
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
  return liste.map(f => { FEHLER_TEXT[f.nr] = f.text; return f; });
}
/** Fehlerkarte für „Jetzt“ (leer ohne Fehler). Quittieren nur für verriegelte Fehler. */
export function fehlerKarte() {
  const l = regel()?.fehler;
  if (!l?.length) return "";
  fehlerZeilen(l);
  const quitt = l.filter(f => f.verriegelt);
  return `<div class="karte fehlerkarte">${l.map(f => `<div class="regelfehler"><p class="kartentitel">${esc(gradText(f.text))}</p>
    <p class="kartenunter">${fnr(f.nr)}${f.aktiv ? " · besteht noch" : ""} ${hilfe("fehler-" + fnr(f.nr), fnr(f.nr))}</p>
    ${f.verriegelt && darfSenden() ? `<button class="knopf klein" data-r-quittieren="${f.nr}">Quittieren</button>` : ""}</div>`).join("")}
    ${quitt.length > 1 && darfSenden() ? `<div class="knopfreihe"><button class="knopf klein" data-r-quittieren="0">Alle quittieren</button></div>` : ""}</div>`;
}
/** Zeile unter den Kesseln auf „Maschine“: Gesamtstrom und, wenn der Netzschalter aus ist, der Hinweis darauf. Ohne Regelrechner leer. */
export function netzZeile() {
  const r = regel();
  if (!r) return "";
  const aus = ersatzDa() && r.netz && !r.netz.schalter;   // die Originalplatine meldet den Netzschalter nicht
  const strom = r.strom_ma?.maschine;
  // Netzschalter aus ist wichtig (die Maschine kann dann nicht heizen); der Strom nur, wenn wirklich etwas zieht
  if (aus) return `<p class="kartenunter netz-zeile" style="color:var(--kupfer)">Netzschalter aus: Einschalten nur am Schalter</p>`;
  return strom ? `<p class="kartenunter netz-zeile">Strom gerade ${esc(amp(strom))}</p>` : "";
}
/** Kennzahlen zur Waage im Shot-Vollbild: Gewicht, Ziel, Verhältnis, g/s. waage = regel.waage; leer ohne Waage. */
export function waageKennzahlen(wg, laeuft) {
  if (!wg || !wg.da) return "";
  const z = (v, nk) => v == null ? "–" : Number(v).toLocaleString("de-DE", { minimumFractionDigits: nk, maximumFractionDigits: nk }).replace("-", "−");
  if (laeuft) {
    const kachel = (b, u, t) => `<div><b>${b}<small>${u ? " " + u : ""}</small></b><span>${esc(t)}</span></div>`;
    const ziel = wg.ziel_g != null ? `von ${z(wg.ziel_g, 0)} g${wg.ziel_quelle === "rezept" ? " (Rezept)" : ""}` : "kein Zielgewicht";
    const verh = wg.verhaeltnis != null ? `1 : ${z(wg.verhaeltnis, 1)}` : "–";
    let t = `<div class="kennzahlen zwei-sp" style="margin-top:12px">${kachel(z(wg.netto_g, 1), "g", ziel)}${kachel(z(wg.fluss_gs, 1), "g/s", "Fluss")}
      ${kachel(verh, "", wg.ziel_verhaeltnis != null ? `Ziel 1 : ${z(wg.ziel_verhaeltnis, 1)}` : "Verhältnis zur Dosis")}</div>`;
    if (wg.ziel_erreicht) t += `<p class="kartenunter" style="margin:8px 0 0">Zielgewicht erreicht${wg.stopp_gesendet ? ", Pumpe aus" : ""}</p>`;
    else if (wg.beenden && wg.ziel_g != null) t += `<p class="kartenunter" style="margin:8px 0 0">Pumpe aus ${wg.vorlauf_g ? z(wg.vorlauf_g, 1) + " g " : ""}vor dem Ziel</p>`;
    return t;
  }
  const l = wg.letzter;
  if (!l || l.netto_g == null) return "";
  return `<p class="kartenunter" style="margin:12px 0 0">${z(l.netto_g, 1)} g im Becher${l.ziel_g != null ? ` (Ziel ${z(l.ziel_g, 0)} g)` : ""}${l.stopp ? ", automatisch beendet" : ""}${l.energie_wh != null ? ` · ${z(l.energie_wh, 1)} Wh` : ""}</p>`;
}
/** Karte „Einrichtung fortsetzen“ (nur im Zustand Einrichtung). */
export function einrichtungKarte() {
  if (zustandNr() !== 2 || !ersatzDa()) return "";   // die Einrichtung beschreibt die Stecker der Ersatzplatine
  const s = schrittNr();
  return `<div class="liste"><a class="zeile tipp" href="#/einrichtung"><span class="links"><span class="titel">Einrichtung fortsetzen</span>
    <span class="sub">${s ? esc(SCHRITT[s]) + " läuft" : "Maschine heizt erst danach"}</span></span><span class="r"><svg class="chev" viewBox="0 0 9 15" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M1.5 1.5l6 6-6 6"/></svg></span></a></div>`;
}
/** Klick auf „Quittieren“ in einer Karte. Gibt true zurück, wenn der Klick behandelt wurde. */
export async function quittierKlick(ev) {
  const q = ev.target.closest("[data-r-quittieren]");
  if (!q || q.disabled) return false;
  q.disabled = true;
  await quittieren(q.dataset.rQuittieren);
  return true;
}
