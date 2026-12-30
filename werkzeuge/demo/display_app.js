// Demo des großen Displays der Rocket R58: ein kleines Modell der Maschine und darüber die Oberfläche.
// Das Modell folgt firmware/original/kern/or_anzeige.c (Seiten und Tasten der Hauptplatine) und
// firmware/n/components/n_kern/src/n_anzeige*.c (Seiten des WLAN-Moduls). Es spricht wie diese in „VPs“: Jedes
// Anzeigeelement aus dem Display-Satz zeigt das Bild zum Wert seiner VP. Kein DOM im Modell, damit node es prüfen kann.
(function () {
'use strict';

// ------------------------------------------------------------------ Seiten
const S = {STANDBY: 1, HAUPT: 2, BEZUG: 3, MENUE: 4, KAFFEE: 5, OHNE_DAMPF: 6, DAMPF: 7, KOPIERT: 8, KOPIEREN: 9, KAL_EIN1: 10,
  SPRACHE: 11, WASSER: 13, KAL_AUS1: 18, KAL_EIN2: 19, KAL_AUS2: 20, KAL_LEER: 21, HINWEIS: 24, WLAN: 25, ZUSTAND: 53, SHOTS: 26, REZEPT: 31, SHOT: 33, REGION: 34,
  EINRICHTEN: 27, MUEHLE: 29, AUFHEIZEN: 30, GERAETE: 55, GROSS: 32, KLEIN: 52, LED: 51, WARTUNG: 35, SPUELEN: 36, INFO: 37, SPERRE: 38,
  FUELLZEIT: 54, UHR: 57, ENDE: 58, DOSIS: 59, EINRICHTUNG: 60, ZIEL: 99};

// Störungen, die „Störung zeigen“ reihum meldet. art: fehler (verriegelt), hinweis (meldet sich nur), einrichtung
const STOERUNGEN = [
  {nr: 19, art: 'hinweis'}, {nr: 12, art: 'fehler'}, {nr: 1, art: 'fehler'}, {nr: 2, art: 'fehler'}, {nr: 4, art: 'fehler'},
  {nr: 5, art: 'fehler'}, {nr: 6, art: 'fehler'}, {nr: 7, art: 'fehler'}, {nr: 8, art: 'fehler'}, {nr: 9, art: 'fehler'},
  {nr: 13, art: 'fehler'}, {nr: 25, art: 'hinweis'}, {nr: 20, art: 'fehler'}, {nr: 22, art: 'fehler'},
  {nr: 0, art: 'einrichtung'}, {nr: 10, art: 'fehler'}, {nr: 11, art: 'fehler'}];
const KLEBT = [10, 11];
const fehlerSeite = nr => nr === 12 ? S.FUELLZEIT : S.EINRICHTUNG + nr;

const SOLL_MIN = 40, KAFFEE_MAX = 100, DAMPF_MAX = 126, RUHE_S = 60, NACH_BEZUG_S = 5;
const AUFHEIZ_S = 18, DURCH_ZEITRAFFER = 60;     // Aufheizen in gut 18 s, das Durchwärmen läuft 60-mal so schnell
const kalSeite = s => (s >= 8 && s <= 10) || (s >= 18 && s <= 21);
const espTaste = c => (c >= 26 && c <= 46) || c >= 100;
const espSeite = s => (s >= 8 && s <= 10) || (s >= 18 && s <= 21) || (s >= 24 && s <= 38) || [50, 51, 52, 53, 55, 57, 58, 59, 99].includes(s) || s === 4;

// ------------------------------------------------------------------ „Shots“ (firmware/n/components/n_kern/src/n_shots.c)
const OHNE_REZEPT = 0xFFFFFFFF;                 // oberste Zeile der Liste, solange kein Rezept aktiv ist
const HINWEIS_ZEICHEN = 17;                     // n_shots.c
const ZEILEN = 5, NEU_S = 600, REZEPTE_MAX = 20, VERLAUF_MAX = 10;
const KNOPF = {aktiv: 0, wartet: 1, standard: 2};     // n_glyphen.h › nsh_knopf_t
const WORT = {               // Reihenfolge der Sprachen wie im Display: it en de fr sv
  keine_rezepte: ['Nessuna ricetta', 'No recipes yet', 'Noch keine Rezepte', 'Aucune recette', 'Inga recept än'],
  keine_shots: ['Nessuno shot', 'No shots yet', 'Noch keine Shots', 'Aucun shot', 'Inga shots än'],
  aktiv: ['Attiva', 'Active', 'Aktiv', 'Active', 'Aktiv'],
  gespeichert: ['Salvata come', 'Saved as', 'Gespeichert als', 'Enregistrée :', 'Sparat som'],
  voll: ['Memoria piena', 'Memory full', 'Speicher voll', 'Mémoire pleine', 'Minnet är fullt'],
  rezept: ['Ricetta', 'Recipe', 'Rezept', 'Recette', 'Recept'],
  wirklich: ['Sicuro?', 'Sure?', 'Wirklich?', 'Vraiment ?', 'Säkert?'],
  aus: ['Spenta', 'Off', 'Aus', 'Arrêt', 'Av'],
  ende: [['Manualmente', 'Manually', 'Von Hand', 'À la main', 'Manuellt'], ['Peso', 'Weight', 'Gewicht', 'Poids', 'Vikt'],   // je Art (ART)
    ['Tempo', 'Time', 'Zeit', 'Temps', 'Tid'], ['Peso / Tempo', 'Weight / Time', 'Gewicht / Zeit', 'Poids / Temps', 'Vikt / Tid'],
    ['Brew ratio', 'Brew ratio', 'Brew Ratio', 'Brew ratio', 'Brew ratio']],
  ziel: ['Obiettivo', 'Target', 'Ziel', 'Cible', 'Mål'],
  // Seite „Dosis“. Die nachgemachte Waage ist eingerichtet, an und erreichbar: Die Gründe dafür kommen hier nicht vor
  verbindet: ['Connessione...', 'Connecting...', 'Verbindet...', 'Connexion...', 'Ansluter...'],
  aufstellen: ['Appoggia il portafiltro', 'Put the portafilter on', 'Siebträger daraufstellen', 'Posez le porte-filtre', 'Ställ på portafiltern'],
  fuellen: ['Riempi il portafiltro', 'Fill the portafilter', 'Siebträger füllen', 'Remplissez-le de café', 'Fyll portafiltern'],
  passt_nicht: ['Non adatta alla ricetta', 'Does not fit the recipe', 'Passt nicht zum Rezept', 'Hors de la recette', 'Passar inte receptet'],
  unruhig: ['Non ancora stabile', 'Not steady yet', 'Noch nicht ruhig', 'Pas encore stable', 'Inte stilla än'],
  erst_verwenden: ['Prima usa la ricetta', 'Use the recipe first', 'Erst Rezept verwenden', "Activez la recette d'abord", 'Använd receptet först'],
  uebernommen: ['Applicata', 'Applied', 'Übernommen', 'Appliquée', 'Sparad'],
  gewogen: ['pesata', 'weighed', 'gewogen', 'pesée', 'vägd'],
  laut_rezept: ['da ricetta', 'from recipe', 'laut Rezept', 'de la recette', 'från recept'],
  // Geführter Kaffee nach Brew Ratio, die kleine Zeile je Stand (BRAU)
  brau: [null, ['Lasciarla vuota', 'Leave it empty', 'Bitte leer lassen', 'La laisser vide', 'Lämna den tom'],
    ['Il portafiltro vuoto', 'The empty portafilter', 'Leeren Siebträger', 'Le porte-filtre vide', 'Den tomma portafiltern'],
    ['Poi riappoggiarlo', 'Then put it back on', 'Danach wieder auflegen', 'Puis le reposer', 'Ställ sedan tillbaka'], null,
    ['Pressare e agganciare', 'Tamp and lock in', 'Tampern und einspannen', 'Tasser et verrouiller', 'Tampa och sätt i']],
  // Nach dem Bezug, was beim nächsten zu ändern ist (n_waage.c › empfehlung): 1 feiner, 2 gröber, 3 mehr, 4 weniger Kaffeemehl
  hinweis: [null, ['Macina più fine', 'Grind finer', 'Feiner mahlen', 'Moudre plus fin', 'Mal finare'],
    ['Macina più grosso', 'Grind coarser', 'Gröber mahlen', 'Moudre plus gros', 'Mal grövre'],
    ['Più caffè', 'More coffee', 'Mehr Kaffeemehl', 'Plus de café', 'Mer kaffe'],
    ['Meno caffè', 'Less coffee', 'Weniger Kaffeemehl', 'Moins de café', 'Mindre kaffe']],
  kaffee: ['Caffè', 'Coffee', 'Kaffee', 'Café', 'Kaffe'],
  in_tasse: ['In tazza', 'In the cup', 'In der Tasse', 'Dans la tasse', 'I koppen'],
  ohne_rezept: ['Senza ricetta', 'No recipe', 'Ohne Rezept', 'Sans recette', 'Utan recept']};
const REZEPTE = [            // erfunden, dieselben wie in der Demo der App
  {id: 1, name: 'Haus-Espresso', k: 93, vorbr: [1, 3000, 5000], ziel: [25, 30], dosis: 180, ausbeute: 360, bestes: 0, ende: 4},
  {id: 2, name: 'Äthiopien hell', k: 95, vorbr: [1, 4000, 6000], ziel: [28, 34], dosis: 180, ausbeute: 450, bestes: 0},
  {id: 3, name: 'Koffeinfrei', k: 92, vorbr: [0, 2000, 3000], ziel: [24, 29], dosis: 170, ausbeute: 340, bestes: 0}];
const SHOTS = [[1, 25, 28, 4, 361], [2, 25, 41, 5, 358], [23, 26, 5, 0, 366], [26, 27, 30, 4, 360], [48, 29, 12, 3, 0], [50, 28, 44, 0, 0], [73, 24, 9, 2, 341]];
// Nachgemachte Waage: geht mit dem Hebel an, erster Wert nach 2 s; 5 s bis zum ersten Tropfen, dann 1,7 g/s; nach dem Bezug tropfen noch 1,5 g nach
const WAAGE_NACH_S = 120, WAAGE_AN_S = 2, TROPFEN_S = 5, FLUSS_DG = 17, NACHLAUF_DG = 15, GRAMM_MAX = 194, ENDE_G = [10, 200], ENDE_S = [5, 60];
// Zweite Waage für das Kaffeemehl: leerer Siebträger 410 g, wer „Dosis“ öffnet, stellt nach 2 s einen mit 18,5 g darauf
const LEER_DG = 4100, KAFFEE_DG = 185, DOSIS_PASST = 0.3;
const WERTE_AB = [0, 6, 12, 15, 18, 23, 29, 33], NAME_AB = 45, WERTE_N = 70;   // Seite „Rezept“: erstes Zeichen je Zeile, „Ende“, danach der Name
const ziffer = z => 1 + z % 10;                               // 0 = leer
const SPUEL = {AUS: 0, AN: 1, SIEB: 2, FERTIG: 3};             // geführtes Rückspülen, n_anzeige.h › nanz_spuelen_t
const ART = {AUS: 0, GEWICHT: 1, ZEIT: 2, ZUERST: 3, VERHAELTNIS: 4};       // n_waage.h › nwg_art_t
const BRAU = {AUS: 0, WAAGE: 1, LEER: 2, MAHLEN: 3, WIEGEN: 4, HEBEL: 5};    // n_brauen.h › nbr_stand_t
const BRAU_S = [0, 2, 3, 4, 2.5], BRAU_ENDE_S = 600;          // so lange steht jeder Schritt der nachgemachten Waage, dann ist Schluss
const p2 = n => String(n).padStart(2, '0');

// ------------------------------------------------------------------ Text als „Basisgrafik“, Regeln wie n_shots.c › setzen
// Je Zeichen ein Paket (x, y, Icon) für ein Bildchen aus 23_glyphen.BIN. Die Maße (n_glyphen.h) stehen in daten.json und
// werden vor dem ersten werte() an Maschine.glyphen gehängt.
const NSH_G_BEFEHL = 0x1707, NSH_G_KOPIE = 6, ZEICHEN_MAX = 48, VOLL = 0x81, STERNE_AB = 0x83;
const TEXT = 0, GOLD = 1, GRAU = 2, LINKS = 0, MITTE = 1, RECHTS = 2;
const RAND_L = 20, RAND_R = 300, MARKE_R = 278, WERT_X = 156, DAUER_X = 126, GRAMM_X = 170;
const zeile_y = i => 148 + 52 * i, wert_y = i => 136 + 33 * i;
const glyphe = c => Maschine.glyphen.tafel[c - 32];        // [Breite, dx, dy, Vorschub in 1/8 px]
function kodiert(text) {                                    // je Zeichen die Codes der Schrift
  return [...text].map(z => {
    const c = z.codePointAt(0);
    if (c === 0x2026) return [46, 46, 46];
    if (c === 0x2013 || c === 0x2014) return [0x80];
    if (c === 0x2605) return [VOLL];
    if (c === 0x2019) return [39];
    return [c < 0x20 || (c >= 0x7F && c < 0xA0) || c > 0xFF || c === 0xAD ? 63 : c];
  });
}
const breite8 = text => kodiert(text).flat().reduce((n, c) => n + glyphe(c)[3], 0);
function blatt(pakete) {                                    // immer alle Pakete: Übrige sind Null und damit unsichtbar
  const w = new Array(2 + 3 * pakete).fill(0);
  w[0] = NSH_G_BEFEHL; w[1] = pakete;
  return {w, n: 0, max: pakete};
}
function paket(b, x, y, stil, c) {
  if (b.n >= b.max) return;
  const i = 2 + 3 * b.n++;
  b.w[i] = x & 0xFFFF; b.w[i + 1] = y & 0xFFFF; b.w[i + 2] = 1 + 224 * stil + c - 32;
}
// Text auf Schriftlinie y; ist er breiter als breite Pixel, endet er mit „...“
function setzen(b, stil, anker, x, y, breite, text) {
  const t = [];
  let weit = 0, zu_lang = false;
  for (const codes of kodiert(text)) {
    for (const c of codes) {
      if (t.length === ZEICHEN_MAX || weit + glyphe(c)[3] > 8 * breite) zu_lang = true;
      else { t.push(c); weit += glyphe(c)[3]; }
    }
    if (zu_lang) break;
  }
  if (zu_lang) {
    const punkt = glyphe(46)[3];
    while (t.length && (t.length + 3 > ZEICHEN_MAX || weit + 3 * punkt > 8 * breite || t[t.length - 1] === 32)) weit -= glyphe(t.pop())[3];
    for (let i = 0; i < 3; i++) { t.push(46); weit += punkt; }
  }
  let x8 = 8 * x - (anker === RECHTS ? weit : anker === MITTE ? Math.trunc(weit / 2) : 0), frei = 0;
  for (const c of t) {
    const [w, dx, dy, vor] = glyphe(c);
    if (w && b.n < b.max) {
      let links = Math.trunc((x8 + 4) / 8) + dx;
      if (links < frei) { links = frei; if (anker === LINKS) x8 = 8 * (links - dx); }   // nie auf den Vorgänger, der Rest rückt mit
      paket(b, links, y + dy, stil, c);
      frei = links + w;
    }
    x8 += vor;
  }
}
// Zeichen einer eigenen Größe ab x8 (1/8 px), n_shots.c › satz_setzen
const satzBreite8 = (z, t) => [...t].reduce((n, c) => n + z.tafel[z.zeichen.indexOf(c)][3], 0);
function satzSetzen(b, z, x8, y, t) {
  for (const c of t) {
    if (b.n >= b.max) return;
    const n = z.zeichen.indexOf(c), [, dx, dy, vor] = z.tafel[n], i = 2 + 3 * b.n++;
    b.w[i] = Math.trunc((x8 + 4) / 8) + dx & 0xFFFF; b.w[i + 1] = y + dy & 0xFFFF; b.w[i + 2] = z.ab + n;
    x8 += vor;
  }
}
const stern = (b, rechts, y, c) => paket(b, rechts - glyphe(c)[0], y + glyphe(c)[2], GOLD, c);

class Maschine {
  constructor(jetzt = () => new Date()) {
    this.jetzt = jetzt;
    this.einst = {soll_k: 93, soll_d: 122, dampf_an: 1, eco: 0, sprache: 2, wasser: 1, vorbr_an: 0, vorbr_ms: 2000, vorbr_pause: 3000};
    this.regel = {nacht_von: 1320, nacht_bis: 360, hell_tag: 100, hell_nacht: 40, hell_standby: 15, mini_an: 1, mini_timer: 1,
      mini_heizen: 1, mini_pumpe: 1, mini_bereit: 1, mini_halten: 20, mini_tag: 100, mini_nacht: 30, led_an: 0, led_standby: 1,
      led_aufheizen: 1, led_fehler: 1};
    this.zustand = 'betrieb';            // 'betrieb' | 'standby'
    this.verriegelt = 0;                 // Fehlernummer
    this.hinweis = 0;                    // anstehender Hinweis (19 oder 25)
    this.gesehen = false;
    this.einrichtung = false;
    this.weiter = false;
    this.fahrenheit = false;
    this.t = {k: 71.0, d: 84.0};
    this.aufheiz = 0.3;                  // Fortschritt 0 … 1
    this.durch_s = null;                 // Restzeit des Durchwärmens
    this.warm = false;
    this.seite = S.HAUPT;                // so sieht es die Hauptplatine
    this.zeigt = S.HAUPT;                // so zeigt es das Display (weicht nur beim Selbstwechsel ab)
    this.soll_alt = S.HAUPT;
    this.herkunft = S.HAUPT;
    this.ziel = S.KAFFEE;
    this.ruhe = 0;
    this.tipp = 0; this.tipp_n = 0;
    this.nach_bezug = 0;
    this.wg = {dg: 0, ziel: 0, art: 0, hand: false, dosis: 0, gilt: false, seit: 0};      // Waage und Ende des laufenden oder letzten Bezugs
    this.gewogen = 0;                    // Kaffeemehl für den nächsten Kaffee, 0 = laut Rezept
    this.zwei = null;                    // was auf der zweiten Waage steht, seit „Dosis“ offen ist
    this.brau = null;                    // geführter Kaffee nach Brew Ratio: {stand, ab}
    this.bezug = false; this.bezug_ds = 0; this.shot_ds = 0; this.vorbr_phase = ''; 
    this.bohne = false; this.heiz_s = -99; this.esp_im_bezug = false; this.esp_bezug_ende = -99; this.dauer_ds = 0;
    // Gedächtnis des kleinen Displays (firmware/shot_timer/kern/st_logik.c), Zeiten in s
    this.st = {lage: 'bereit', laeuft: 0, halten_s: 20, im_bezug: false, haelt: false, seit: 0, letzte: 0, logo: 0, kaffee: 0, dampf: 0};
    this.vps = {0x1100: 2, 0x1106: 1, 0x6000: 0, 0x6001: 0};
    this.uhr_versatz = 0;                // ms gegen die Uhr des Browsers
    this.uhr_manuell = false;            // Seite 57: Internet oder von Hand
    this.kalender = false;
    this.esp = {muehle: 1, muehle_ein: 3, muehle_min: 10, muehle_standby: 1, muehle_heiss: false, koppelt: false, gesperrt: false,
      shots_taste: true, empfehlung: true, ziel: [25, 30], waage: true, waage_an: false, waage_s: 0, ende: {art: ART.GEWICHT, g: 36, s: 35},
      tipps: 0, tipp_s: 0, frage: 0, frage_s: 0, sp: 0, sp_n: 0, sp_zug: false, sp_seit: 0, sp_ende: -99, wechsel: false,
      wartung: [{seit: 23, iv: 50}, {seit: 7, iv: 6}, {seit: 14, iv: 36}]};
    // Rezepte und Verlauf. Die Shots liegen Stunden zurück, neueste zuerst: [vor h, Dauer, Minute, Sterne]
    const t0 = jetzt().getTime();
    this.sh = {rezepte: REZEPTE.map(r => ({...r, vorbr: r.vorbr.slice(), ziel: r.ziel.slice()})), aktiv: 1, standard: 1,
      shots: SHOTS.map(([h, s, min, sterne, dg], i) => ({nr: SHOTS.length - i, ms: Math.floor(t0 / 36e5 - h) * 36e5 + min * 6e4, s, k: 93, sterne, dg, dosis: dg ? 180 : 0})),
      verlauf: false, blatt: 0, rezept: 0, shot: 0, meldung: '', frage: 0, gesehen: 0, neu_s: -NEU_S};
    const tag = an => [{an, t: [6, 30, 9, 0]}, {an: false, t: [16, 0, 18, 0]}];
    this.woche = [1, 1, 1, 1, 1, 0, 0].map(a => tag(!!a));
    this.kal = null;                     // {entwurf, tag, feld, ansicht, kopiert_s}
    this.zeit = 0;                       // s seit dem Start
    this.stoer_i = 0;
    this.unbekannt = [];                 // Tasten ohne Wirkung im Modell, für die Prüfung
  }

  // -------------------------------------------------------------- Zustand → Seite
  betrieb() { return this.zustand === 'betrieb' && !this.einrichtung; }
  seiteZumZustand() {
    if (this.verriegelt) return fehlerSeite(this.verriegelt);
    if (this.einrichtung) return S.EINRICHTUNG;
    if (this.zustand === 'standby') return S.STANDBY;
    if (this.bezug || this.nach_bezug > 0) return S.BEZUG;
    if (this.hinweis && !this.gesehen) return fehlerSeite(this.hinweis);
    return S.HAUPT;
  }
  gehe(s) {
    if (this.seite === S.SPRACHE) this.einst.sprache = this.vps[0x1100];
    if (this.seite === S.WASSER) this.einst.wasser = this.vps[0x1106];
    const vorher = this.zeigt;
    this.seite = this.zeigt = s;
    this.ruhe = 0;
    this.gemeldet(s, vorher);
  }
  zurueck() { this.gehe(this.betrieb() ? S.MENUE : this.soll_alt); }
  folgen() {
    const s = this.seiteZumZustand();
    if (s === this.soll_alt) return;
    const alt = this.soll_alt;
    this.soll_alt = s;
    // Nach dem Bezug nur von der Bezugsseite zurück: Wer schon weitergeblättert hat, bleibt dort
    if (!(alt === S.BEZUG && s === S.HAUPT && this.seite !== S.BEZUG)) this.gehe(s);
  }
  zeigeFehler() { if (this.verriegelt) this.gehe(this.seiteZumZustand()); }

  einschalten() {
    if (this.verriegelt) { this.zeigeFehler(); return; }
    if (this.einrichtung) { this.gehe(S.EINRICHTUNG); return; }
    if (this.zustand === 'standby') {
      this.zustand = 'betrieb';
      this.aufheiz = this.warm ? 0.7 : 0.3;
      this.durch_s = null; this.warm = false;
      if (this.esp.muehle_ein === 2) this.esp.muehle = 2;
    }
    this.folgen();
  }
  standby() {
    if (this.verriegelt) { this.zeigeFehler(); return; }
    this.hebel(false);
    this.zustand = 'standby';
    this.nach_bezug = 0;
    this.durch_s = null;
    this.esp.waage_an = false;
    if (this.esp.muehle_standby) this.esp.muehle = 1;
    this.folgen();
  }

  // -------------------------------------------------------------- Bedienung von außen
  hebel(oben) {
    if (oben && !this.bezug && this.betrieb() && !this.verriegelt) {
      this.bezug = true;
      this.bezug_ds = this.shot_ds = 0;
      this.vorbr_phase = this.einst.vorbr_an && !this.gefuehrt ? 'pumpe' : '';
      const e = this.esp, r = this.aktives(), ende = this.ende(r);
      if (e.waage && !this.gefuehrt) e.waage_an = true;           // geht mit dem Hebel an
      this.wg = {dg: 0, ziel: this.dosis(r).ziel, art: ende.art, zeit: ende.s, hand: false, dosis: this.dosis(r).dosis, gewogen: this.dosis(r).gewogen, gilt: e.waage && !this.gefuehrt, seit: 0, hinweis: 0};
      this.folgen();
    } else if (!oben && this.bezug) {
      this.bezug = false;
      this.dauer_ds = this.shot_ds;
      this.wg.rest = this.wg.dg ? NACHLAUF_DG : 0;
      this.shotMerken();
      this.vorbr_phase = '';
      this.nach_bezug = NACH_BEZUG_S;
      this.spuelZug();
      this.folgen();
    }
  }
  stoerung() {
    const s = STOERUNGEN[this.stoer_i++ % STOERUNGEN.length];
    this.stoerungWeg();
    this.hebel(false);
    this.nach_bezug = 0;                  // die Störung soll sofort zu sehen sein
    if (s.art === 'einrichtung') { this.einrichtung = true; this.zustand = 'standby'; }
    else if (s.art === 'hinweis') { this.zustand = 'betrieb'; this.hinweis = s.nr; this.gesehen = false; }
    else this.verriegelt = s.nr;
    this.kal = null;
    this.folgen();
    this.gehe(this.seiteZumZustand());
  }
  stoerungWeg() { this.verriegelt = 0; this.hinweis = 0; this.einrichtung = false; this.gesehen = false; }

  // Tipp auf eine Tastfläche aus dem Display-Satz
  tippe(t) {
    if (t.schritt !== undefined) {        // − und + rechnet das Display selbst (Shot-Ziel)
      let v = this.vps[t.vp] > 32767 ? this.vps[t.vp] - 65536 : this.vps[t.vp];
      v = Math.max(t.min, Math.min(t.max, v + t.schritt));
      this.vps[t.vp] = v & 0xFFFF;
      this.ruhe = 0;
    } else if (t.wert !== undefined) {    // Auswahl: Das Display schreibt die VP, übernommen wird beim Verlassen
      this.vps[t.vp] = t.wert;
      this.ruhe = 0;
    } else if (t.nach !== undefined) {    // das Display wechselt selbst und meldet eine Seite
      if (this.seite === S.SPRACHE) this.einst.sprache = this.vps[0x1100];
      const vorher = this.zeigt;
      this.zeigt = t.nach;
      this.seite = t.meldet;
      this.ruhe = 0;
      this.gemeldet(t.meldet, vorher);
    } else {
      this.taste(t.code);
    }
  }

  // -------------------------------------------------------------- Hauptplatine
  taste(c) {
    this.ruhe = 0;
    if (c >= 216 && c <= 218) { if (this.seite === S.BEZUG && this.bezug) this.bezugTaste(c); return; }
    if (espTaste(c)) {
      if (this.betrieb() ? this.seiteZumZustand() === S.HAUPT : this.einrichtung && !this.verriegelt) this.espTaste(this.seite, c);
      return;
    }
    if (c === 11) { if (this.zustand === 'standby') this.einschalten(); return; }
    if (c === 10) { this.standby(); return; }
    if (c === 49) { if (this.seite === S.FUELLZEIT) { this.zustand = 'standby'; this.gehe(S.STANDBY); } return; }
    if (c === 48) {
      if (this.seite === S.EINRICHTUNG && this.einrichtung) { this.einrichtung = false; this.folgen(); }
      else if (this.verriegelt) {
        const nr = this.verriegelt;
        if (KLEBT.includes(nr)) return;     // verklebtes Relais: nur Netzstecker ziehen hilft
        this.verriegelt = 0;
        this.zustand = 'standby';
        if (nr === 12) this.einschalten(); else this.folgen();
      } else if (this.hinweis) {
        this.gesehen = true;
        this.folgen();
        if (this.seite !== S.HAUPT && this.betrieb()) this.gehe(S.HAUPT);
      }
      return;
    }
    const soll = () => this.gehe(this.einst.dampf_an ? this.ziel : S.OHNE_DAMPF);
    switch (c) {
      case 8: this.einst.dampf_an = this.einst.dampf_an ? 0 : 1; soll(); break;
      case 1: case 2:
        this.ziel = c === 1 ? S.KAFFEE : S.DAMPF;
        if (this.seite < S.KAFFEE || this.seite > S.DAMPF) this.herkunft = this.seite === S.HAUPT ? S.HAUPT : S.MENUE;
        soll(); break;
      case 3: case 4: case 5: case 6: this.sollAendern(c); break;
      case 7: this.fahrenheit = !this.fahrenheit; break;
      case 9: this.einst.eco = this.einst.eco ? 0 : 1; break;
      case 12: this.gehe(S.MENUE); break;
      case 47: this.gehe(this.herkunft); break;
      default: this.unbekannt.push([this.seite, c]);
    }
  }
  sollAendern(c) {
    const k = c < 5 ? 'soll_k' : 'soll_d', max = c < 5 ? KAFFEE_MAX : DAMPF_MAX;
    let g = this.einst[k];
    if (c !== this.tipp) this.tipp_n = 0;
    this.tipp = c; this.tipp_n++; this.tipp_alter = 0;
    do { g += c & 1 ? 1 : -1; } while (this.tipp_n > 5 && g % 5);
    this.einst[k] = Math.max(SOLL_MIN, Math.min(max, g));
  }

  // -------------------------------------------------------------- WLAN-Modul
  wunsch(s) { if (s === S.MENUE) this.zurueck(); else this.gehe(s); }
  // Das Display meldet eine Seite (Befehl oder Selbstwechsel)
  gemeldet(s, vorher) {
    if (s !== S.REZEPT) this.sh.frage = 0;
    if (!this.esp) return;
    const e = this.esp;
    const sprache = this.von_region && vorher === S.SPRACHE && s === S.MENUE;
    this.von_region = vorher === S.REGION && s === S.SPRACHE;
    if (!kalSeite(s)) this.kal = null;
    if (![S.SHOTS, S.REZEPT, S.SHOT, S.ZIEL, S.ENDE, S.DOSIS].includes(s)) this.sh.rezept = 0;    // die Wahl gilt nur unterwegs
    if (s !== S.SHOTS) this.brau = null;
    if (s === S.DOSIS) this.zwei = {ab: this.zeit, leer: false};
    if (s !== S.WARTUNG) e.frage = 0;
    if (sprache) { this.wunsch(S.REGION); return; }
    if (e.sp) {
      if (s === S.HAUPT) { if (this.gefuehrt || this.zeit - e.sp_ende < 10) this.wunsch(S.SPUELEN); }
      else if (s !== S.BEZUG && s !== S.SPUELEN) e.sp = 0;
    }
  }

  espTaste(seite, c) {
    const e = this.esp;
    if (e.gesperrt || seite === S.SPERRE) {
      if (c !== 170) { e.tipps = 0; return; }
      if (!e.tipps || this.zeit - e.tipp_s > 3) { e.tipps = 0; e.tipp_s = this.zeit; }
      if (++e.tipps >= 3) { e.gesperrt = false; e.tipps = 0; this.wunsch(S.MENUE); }
      return;
    }
    if (seite === S.GROSS && c === 174) { e.gesperrt = true; e.tipps = 0; this.wunsch(S.SPERRE); return; }
    if (seite === S.INFO && c === 172) { e.wechsel = true; this.wunsch(S.EINRICHTEN); return; }
    if (seite === S.INFO && c === 173) { e.koppelt = true; return; }
    if (seite === S.INFO && c === 102) { this.wunsch(S.MENUE); return; }
    if (seite === S.ZUSTAND && c === 102) { this.wunsch(S.INFO); return; }
    if (seite === S.EINRICHTEN && c === 102) e.wechsel = false;

    if ((c >= 150 && c <= 158) || c === 227) { this.wartungTaste(seite, c); return; }
    if (c === 100) { const z = e.wechsel || this.einrichtung ? S.EINRICHTEN : S.WLAN; if (z !== seite) this.wunsch(z); return; }
    if (c === 101) { this.wunsch(seite === S.MENUE ? S.INFO : S.ZUSTAND); return; }
    if (c === 103) { if ([S.HAUPT, S.GERAETE, S.MUEHLE].includes(seite)) e.muehle = e.muehle === 2 ? 1 : 2; return; }
    if ((seite === S.HAUPT || seite === S.GERAETE) && c === 144) {
      if (!this.bezug) e.waage_an = !e.waage_an, e.waage_s = 0, e.waage = e.waage || e.waage_an;     // ein und aus, wie an der Waage selbst
      return;
    }
    if (seite === S.HAUPT && c === 242) {
      if (!this.brauLage().start) { this.taste(10); return; }          // ohne „Start“ liegt „Ein/Aus“ in der Mitte
      this.wunsch(S.SHOTS); this.gewogen = 0; this.brau = {stand: BRAU.WAAGE, ab: this.zeit};
      return;
    }
    if (seite === S.SHOTS && this.brau) {          // darüber liegt der Ablauf: „Weiter“, − und +
      const x = this.brauLage(), b = this.brau;
      if (!x.frei) return;
      if (c === 179) { b.stand = BRAU.HEBEL; b.ab = this.zeit; b.weiter = true; if (e.muehle_ein === 4) e.muehle = 1; }
      if (c === 187 || c === 188) {
        const neu = (b.hand ?? x.soll) + (c === 188 ? 1 : -1);
        if (Math.abs(neu - x.soll) <= DOSIS_PASST * x.soll) this.gewogen = b.hand = neu;
      }
      return;
    }
    if (seite === S.HAUPT && c === 145) return;     // „Aufwärmen“: Die Demo senkt die Kessel nie ab
    if (c === 102) { this.wunsch(S.MENUE); return; }
    // „Geräte“ und seine Unterseiten wechselt das Display selbst, hier kommen nur ihre Werte und Schalter an
    if ([S.GERAETE, S.GROSS, S.KLEIN, S.LED].includes(seite) && c >= 115 && c <= 141) { this.anzeigenTaste(seite, c); return; }
    if (seite === S.REGION && (c === 142 || c === 143)) { this.fahrenheit = c === 143; return; }
    if (seite === S.GROSS && c === 197) { e.shots_taste = !e.shots_taste; return; }
    if (seite === S.MUEHLE && c === 200) { e.empfehlung = !e.empfehlung; return; }
    if ((c === 160 || (c >= 176 && c <= 199)) && this.shotsTaste(seite, c)) return;
    if (c >= 228 && c <= 241 && seite === S.ZIEL) { this.wertTaste((c - 228) >> 1, c % 2 ? 1 : -1); return; }
    if (seite === S.ENDE && (c === 161 || (c >= 219 && c <= 226))) { this.endeTaste(c); return; }
    if (seite === S.DOSIS && ((c >= 162 && c <= 164) || c === 228 || c === 229)) { this.dosisTaste(c); return; }
    if (seite === S.UHR && c >= 204 && c <= 215) { this.uhrTaste(c); return; }
    if ((seite === S.MENUE || seite === S.HAUPT) && c === 104) { this.wunsch(S.AUFHEIZEN); return; }
    if ((seite === S.MUEHLE || seite === S.AUFHEIZEN) && c >= 105 && c <= 111) { this.muehleTaste(c); return; }
    if (seite === S.MENUE && c === 26) {
      this.kal = {entwurf: this.woche.map(t => t.map(z => ({an: z.an, t: z.t.slice()}))), tag: 0, feld: 0, ansicht: 'tag'};
      this.feldWaehlen(false); this.kalZeigen(); return;
    }
    if (seite === S.MENUE && c === 44) { if (this.kalender) this.kalender = false; else this.wunsch(S.HINWEIS); return; }
    if (seite === S.HINWEIS && c === 27) { this.kalender = true; this.wunsch(S.MENUE); return; }
    if (kalSeite(seite) && this.kal) { this.kalTaste(seite, c); return; }
    this.unbekannt.push([seite, c]);
  }

  // -------------------------------------------------------------- „Shots“
  shotMerken() {
    const s = Math.floor(this.shot_ds / 10), h = this.sh;
    this.gewogen = 0;                             // gilt für einen Kaffee
    if (s < 3 || this.esp.sp) return;             // zu kurz für einen Shot, oder Rückspülen
    this.wg.hinweis = this.empfehlung(s);
    h.shots.unshift({nr: 1 + (h.shots[0] ? h.shots[0].nr : 0), ms: this.uhr().getTime(), s, k: this.einst.soll_k, sterne: 0,
      dg: this.wg.gilt ? Math.round(this.wg.dg) + (this.wg.dg ? NACHLAUF_DG : 0) : 0, dosis: this.wg.gilt ? this.wg.dosis : 0, hinweis: this.wg.hinweis});
    h.shots.length = Math.min(h.shots.length, 40);
    h.neu_s = this.zeit;
  }
  // n_waage.c › empfehlung mit den Schwellen ab Werk: 3 % beim Kaffeemehl, 15 % bei der Zeit. Immer nur eine, die Dosis zuerst
  empfehlung(s) {
    const w = this.wg, r = this.aktives();
    if (!this.esp.empfehlung || !w.gilt || !w.art || w.hand || !w.dg) return 0;
    const d = w.gewogen && r ? w.dosis - r.dosis : 0;
    if (Math.abs(d) >= 3 && Math.abs(d) * 100 >= r.dosis * 3) return d < 0 ? 3 : 4;
    const [von, bis] = this.esp.ziel;
    if (w.dg < 0.9 * w.ziel || s * 100 > bis * 115) return 2;
    return w.dg >= w.ziel && s < von ? 1 : 0;
  }
  neuerShot() { const h = this.sh; return !!h.shots[0] && h.shots[0].nr !== h.gesehen && this.zeit - h.neu_s < NEU_S; }
  aktives() { return this.sh.rezepte.find(x => x.id === this.sh.aktiv); }
  gewaehltes() { return this.sh.rezept ? this.sh.rezepte.find(x => x.id === this.sh.rezept) : this.aktives(); }   // dem gelten 31, 99 und 58
  // Womit der Bezug endet: Das Rezept geht vor, seine Zeitgrenze ist sein „bis“
  ende(r) {
    const e = this.esp.ende;
    return {art: (r && r.ende) ?? e.art, g: (r && r.ausbeute ? r.ausbeute : e.g * 10) / 10, s: (r && r.ziel[1]) || e.s};
  }
  shotsListe() {
    if (this.sh.verlauf) return this.sh.shots.slice(0, VERLAUF_MAX);
    return this.aktives() ? this.sh.rezepte : [{id: OHNE_REZEPT, name: WORT.ohne_rezept[this.einst.sprache]}, ...this.sh.rezepte];
  }
  shotsTaste(seite, c) {
    const h = this.sh, E = this.einst, r = this.gewaehltes(), x = h.shots.find(y => y.nr === h.shot);
    const frage = h.frage;
    h.meldung = ''; h.frage = 0;
    if ((seite === S.HAUPT && c === 180 && this.esp.shots_taste) || (seite === S.MENUE && c === 178)) {
      h.verlauf = c === 180 && this.neuerShot(); h.blatt = 0;  // die Leiste zeigt nach einem neuen Shot gleich den Verlauf
      this.wunsch(S.SHOTS);
    } else if (seite === S.SHOTS && (c === 176 || c === 177)) { h.verlauf = c === 177; h.blatt = 0; }
    else if (seite === S.SHOTS && c === 187) h.blatt = Math.max(0, h.blatt - 1);
    else if (seite === S.SHOTS && c === 188) { if ((h.blatt + 1) * ZEILEN < this.shotsListe().length) h.blatt++; }
    else if (seite === S.SHOTS && c >= 182 && c <= 186) {
      const z = this.shotsListe()[h.blatt * ZEILEN + c - 182];
      if (!z) return true;                         // leere Zeile: nichts öffnen
      if (h.verlauf) { h.shot = z.nr; this.wunsch(S.SHOT); } else { h.rezept = z.id === OHNE_REZEPT ? 0 : z.id; this.wunsch(S.REZEPT); }
    } else if (seite === S.SHOTS && c === 179) {
      if (!h.verlauf && h.rezepte.length < REZEPTE_MAX) { this.rezeptNeu(); this.wunsch(S.REZEPT); }
    } else if (seite === S.REZEPT && c === 160) {
      if (!r) return true;                         // „Ohne Rezept“
      if (!frage || this.zeit - frage < 0.8) { h.frage = this.zeit || 1e-9; return true; }     // die Taste fragt erst: „Wirklich?“
      h.rezepte = h.rezepte.filter(y => y !== r);
      if (h.aktiv === r.id) h.aktiv = 0;
      if (h.standard === r.id) h.standard = 0;
      h.rezept = 0; h.blatt = 0; this.wunsch(S.SHOTS);
    } else if (seite === S.REZEPT && r && c === 198) {
      h.aktiv = r.id;
      E.soll_k = r.k;
      if (r.vorbr) [E.vorbr_an, E.vorbr_ms, E.vorbr_pause] = r.vorbr;
      this.esp.ziel = r.ziel.slice();
    } else if (seite === S.REZEPT && r && c === 199) h.standard = r.id;
    else if (seite === S.REZEPT && (c === 198 || c === 199)) return true;      // „Ohne Rezept“
    else if (seite === S.SHOT && x && c >= 190 && c <= 194) x.sterne = c - 189;
    else if (seite === S.SHOT && x && c === 196) {
      if (h.rezepte.some(y => y.bestes === x.nr)) return true;     // schon gespeichert
      if (h.rezepte.length >= REZEPTE_MAX) { h.meldung = 'voll'; return true; }
      const d = new Date(x.ms);
      h.rezepte.push({id: 1 + Math.max(...h.rezepte.map(y => y.id)), bestes: x.nr, k: x.k, vorbr: null, dosis: 0, ausbeute: 0,
        name: `Shot ${p2(d.getDate())}.${p2(d.getMonth() + 1)} ${p2(d.getHours())}:${p2(d.getMinutes())}`,
        ziel: [Math.max(10, x.s - 2), Math.min(60, Math.max(10, x.s - 2) + 4)]});
    } else return false;
    return true;
  }
  // Ein Rezept mit allem, was gerade gilt (n_anzeige_kern.c › cb_sh_neu); noch einmal getippt, ohne dass sich etwas geändert hat, dasselbe
  rezeptNeu() {
    const h = this.sh, wort = WORT.rezept[this.einst.sprache];
    h.rezept = 0;
    const {w: [dosis, ausbeute, von, bis, k, ms, pause], art} = this.stellen();
    const r = {bestes: 0, k, vorbr: [ms ? 1 : 0, ms || this.einst.vorbr_ms, pause], ziel: [von, bis], dosis, ausbeute, ende: art};
    const wie = JSON.stringify(r), alt = h.neu && h.rezepte.find(y => y.id === h.neu.id);
    if (alt && h.neu.wie === wie && h.neu.stand === JSON.stringify(alt)) { h.rezept = alt.id; return; }
    let nr = 1;
    while (h.rezepte.some(y => y.name === `${wort} ${nr}`)) nr++;
    r.id = 1 + Math.max(0, ...h.rezepte.map(y => y.id)); r.name = `${wort} ${nr}`;
    h.rezepte.push(r);
    h.neu = {id: r.id, wie, stand: JSON.stringify(r)};
    h.rezept = r.id;
  }
  endeText(da, r, spr) {
    const art = this.ende(da).art, name = WORT.ende[art][spr], mit = `${WORT.ende[ART.VERHAELTNIS][spr]} ${this.verhaeltnis(r.ausbeute, r.dosis)}`;
    return art === ART.VERHAELTNIS && r.ausbeute && this.verhaeltnis(r.ausbeute, r.dosis) && breite8(mit) <= 8 * (RAND_R - WERT_X) ? mit : name;
  }

  // -------------------------------------------------------------- „Dosis“ (n_shots.c › bau_dosis, n_anzeige_kern.c › dosis_lage)
  dosis(r = this.gewaehltes()) {
    const a = this.aktives(), aktiv = r === a, soll = r ? r.dosis : 0, fest = r && r.ausbeute ? r.ausbeute : this.esp.ende.g * 10;
    const gewogen = aktiv && this.gewogen ? this.gewogen : 0;
    const ziel = gewogen && soll && this.ende(r).art === ART.VERHAELTNIS ? Math.round(fest * gewogen / soll) : fest;
    const z = this.zwei, t = z ? this.zeit - z.ab : 0, wert = !!z && t >= 1, ruhig = wert && !(t >= 3 && t < 4);
    const brutto = !wert ? 0 : t >= 3 ? LEER_DG + KAFFEE_DG : z.leer ? LEER_DG : 0, netto = brutto ? brutto - LEER_DG : 0;
    const passt = !!soll && Math.abs(netto - soll) <= DOSIS_PASST * soll;
    return {aktiv, wert, ruhig, passt, brutto, netto, gewogen: !!gewogen, dosis: gewogen || soll, ziel, steht: !!gewogen && wert && Math.abs(gewogen - netto) <= 1};
  }
  dosisStatus(d) {
    if (!d.wert) return 'verbindet';
    if (!d.aktiv) return 'erst_verwenden';
    if (d.steht) return 'uebernommen';
    if (d.netto < 20) return d.brutto ? 'fuellen' : 'aufstellen';
    return !d.passt ? 'passt_nicht' : d.ruhig ? '' : 'unruhig';
  }
  dosisTaste(c) {
    const d = this.dosis();
    if (c === 162) { if (!this.dosisStatus(d)) this.gewogen = d.netto; }
    else if (c === 163) this.zwei = {ab: this.zeit - 1, leer: true};       // der leere kommt darauf, danach der volle
    else if (c >= 228 && d.aktiv && d.dosis) {
      const soll = this.aktives() ? this.aktives().dosis : 0, neu = d.dosis + (c === 229 ? 1 : -1);
      if (Math.abs(neu - soll) <= DOSIS_PASST * soll) this.gewogen = neu;
    }
  }
  // -------------------------------------------------------------- Geführter Kaffee nach Brew Ratio (n_brauen.c, n_shots.c › nsh_brauen)
  brauLage() {
    const r = this.aktives(), ratio = !!r && this.ende(r).art === ART.VERHAELTNIS, soll = r ? r.dosis : 0, raus = r ? r.ausbeute : 0;
    const b = this.brau || {stand: BRAU.AUS}, t = this.zeit - b.ab, voll = soll + KAFFEE_DG - 180;
    const netto = b.stand === BRAU.WIEGEN ? Math.min(voll, Math.round(voll * t)) : 0, hand = b.hand != null, gewogen = !hand && !b.weiter && b.stand === BRAU.HEBEL || netto === voll && !!netto;
    return {stand: b.stand, zu: 0, gewogen, hand, frei: b.stand > BRAU.AUS && b.stand < BRAU.WIEGEN, passt: !!netto && Math.abs(netto - soll) <= DOSIS_PASST * soll, start: ratio && this.betrieb() && this.warm && !this.esp.sp && !this.brau,
      soll, raus, netto, dosis: hand ? b.hand : gewogen ? voll : 0, ziel: gewogen || hand ? this.dosis(r).ziel : 0, name: b.stand >= BRAU.MAHLEN ? 'Bodenlos' : ''};
  }
  brauTakt() {
    const b = this.brau;
    if (!b) return;
    if (this.bezug) { this.brau = null; return; }
    const t = this.zeit - b.ab;
    if (b.stand < BRAU.WIEGEN && b.hand != null && t >= BRAU_S[b.stand]) return;     // wer von Hand einstellt, tippt selbst weiter
    if (b.stand < BRAU.HEBEL) {
      if (t < BRAU_S[b.stand]) return;
      b.stand++; b.ab = this.zeit;
      if (b.stand === BRAU.MAHLEN) this.esp.muehle = 2;
      if (b.stand === BRAU.HEBEL && this.esp.muehle_ein === 4) this.esp.muehle = 1;      // nur zum Mahlen
      if (b.stand === BRAU.HEBEL) this.gewogen = this.aktives().dosis + KAFFEE_DG - 180;
    } else if (t > BRAU_ENDE_S) this.gehe(S.HAUPT);
  }
  brauWerte(v) {
    const x = this.brauLage(), G = Maschine.glyphen, B = G.brau, P = G.spuel, spr = this.einst.sprache;
    const kopien = (vp, l) => { for (let i = 0; i < 31; i++) v[vp + i] = l.length ? [NSH_G_KOPIE, l.length, ...l.flat(), 0xFF00][i] || 0 : 0; };
    if (x.start) {                       // „Ein/Aus“ und „Start“ kommen hinter die Leiste
      const n = v[0x3D00] === NSH_G_KOPIE ? 1 : 0, R = G.haupt, [seite, y] = R.ort[spr];
      v[0x3D00] = NSH_G_KOPIE; v[0x3D01] = n + 1;
      [seite, R.x, y, R.x + R.b - 1, y + R.h - 1, R.x, R.y, 0xFF00].forEach((w, i) => { v[0x3D02 + 7 * n + i] = w; });
    }
    kopien(0x3150, []);
    if (!x.stand) return;
    const b = blatt(90), wiegt = x.stand === BRAU.WIEGEN, bilder = [[B.seite, 0, 0, 319, 479, 0, 0]];
    if (!wiegt) {
      const [seite, i] = x.stand === BRAU.LEER ? [P.seite + Math.floor(P.sieb / 3), P.sieb % 3] : x.stand === BRAU.HEBEL ? [P.seite + Math.floor(P.hoch / 3), P.hoch % 3]
        : [B.bild, x.stand === BRAU.MAHLEN ? 1 : 0];
      bilder.push([seite, 0, P.b * i, 319, P.b * i + P.b - 1, 0, 56]);
    }
    const s = x.stand === BRAU.HEBEL ? P.n * spr + P.hoch : B.n * spr + [0, B.waage, B.auflegen, B.mahlen, B.wiegen][x.stand];
    bilder.push(x.stand === BRAU.HEBEL ? [P.text + Math.floor(s / 10), 0, s % 10 * P.h + 6, 319, s % 10 * P.h + 5 + B.h, 0, 239]
      : [B.texte[Math.floor(s / B.je)], 0, s % B.je * B.h, 319, s % B.je * B.h + B.h - 1, 0, 239]);
    const wahl = [G.waage.seite + 2, 156, 0, 299, 43, 88, 374];
    if (x.frei) bilder.push([P.knopf, 0, P.h * (2 * spr + 1), 319, P.h * (2 * spr + 1) + P.h - 1, 0, 424]);
    kopien(0x3130, bilder);
    if (x.frei) kopien(0x3150, [wahl]);
    if (wiegt) {                         // jede Stelle an ihrem festen Platz, dahinter „g“
      const dg = Math.min(x.netto, 999), leer = B.zeichen.length, zahl = [];
      for (const [i, x0, platz] of [[dg % 10, 179, 62], [Math.floor(dg / 10) % 10, 96, 62], [dg < 100 ? leer : Math.floor(dg / 100), 34, 62], [B.zeichen.indexOf(spr === 1 ? '.' : ','), 158, 21]]) {
        const [w, dx, , vor] = i < leer ? B.tafel[i] : [62, 0, 0, 8 * platz], q = i % B.zahl_je * B.zahl_b, y = Math.floor(i / B.zahl_je) * B.zahl_h;
        zahl.push([B.zahl, q, y, q + w - 1, y + B.zahl_h - 1, x0 + (i < leer ? Math.trunc((8 * platz - vor + 8) / 16) + dx : 0), 176 - B.zahl_linie]);
      }
      kopien(0x3150, zahl);
      satzSetzen(b, G.einheit, 8 * 245, 176, 'g');
    }
    const klein = WORT.brau[x.gewogen ? BRAU.HEBEL : x.stand];
    if (klein) setzen(b, GRAU, MITTE, 160, 224, RAND_R - RAND_L, klein[spr]);
    const jetzt = wiegt && x.passt, fest = x.gewogen || x.hand, dosis = wiegt || !fest ? x.soll : x.dosis;
    const raus = jetzt ? Math.floor((x.netto * x.raus + Math.floor(x.soll / 2)) / x.soll) : fest ? x.ziel : x.raus;
    const oben = WORT.kaffee[spr] + (wiegt ? ` ${WORT.laut_rezept[spr]}` : x.name ? ` · ${x.name}` : '');
    [[dosis, 330, oben, !wiegt && fest], [raus, 368, WORT.in_tasse[spr], jetzt || fest]].forEach(([dg, y, text, gold]) => {
      const t = dg ? `${this.gramm(dg, false)} g` : '–';
      setzen(b, gold ? GOLD : GRAU, RECHTS, 299, y, 80, t);
      setzen(b, TEXT, LINKS, 20, y, 279 - Math.trunc((breite8(t) + 7) / 8) - 12, text);
    });
    if (x.frei) setzen(b, GRAU, MITTE, 160, 404, 68, WORT.kaffee[spr]);
    b.w.forEach((wort, i) => { v[0x3A00 + i] = wort; });
  }
  dosisWerte(v) {
    const spr = this.einst.sprache, d = this.dosis(), G = Maschine.glyphen, b = blatt(60), w = k => WORT[k][spr];
    const t = d.wert ? this.gramm(d.netto, true) : '–', breit = satzBreite8(G.gross, t), einheit = satzBreite8(G.einheit, 'g');
    const ab = 8 * 160 - Math.trunc((breit + 24 + einheit) / 2);
    satzSetzen(b, G.gross, ab, 143, t);
    b.n = 4; satzSetzen(b, G.einheit, ab + breit + (d.wert ? 24 : 88), 143, 'g');
    b.n = 5; setzen(b, d.gewogen ? GOLD : TEXT, MITTE, 228, 322, 70, d.dosis ? `${this.gramm(d.dosis, false)} g` : '–');
    b.n = 10; if (d.ziel && this.verhaeltnis(d.ziel, d.dosis)) setzen(b, GRAU, LINKS, 156, 370, 70, this.verhaeltnis(d.ziel, d.dosis));
    b.n = 16; setzen(b, TEXT, RECHTS, RAND_R, 370, 70, d.ziel ? `${this.gramm(d.ziel, false)} g` : '–');
    b.n = 21; if (d.dosis) setzen(b, d.gewogen ? GOLD : GRAU, RECHTS, RAND_R, 284, 130, w(d.gewogen ? 'gewogen' : 'laut_rezept'));
    b.n = 32; setzen(b, GRAU, LINKS, RAND_L, 450, 100, `${this.gramm(LEER_DG, false)} g`);
    b.n = 37;
    const st = this.dosisStatus(d);
    if (st) setzen(b, st === 'uebernommen' ? GOLD : GRAU, MITTE, 160, 226, RAND_R - RAND_L, w(st));
    if ((!st || st === 'uebernommen') && d.brutto > d.netto) {
      const komma = z => (z / 10).toString().replace('.', spr === 1 ? '.' : ',');
      setzen(b, GRAU, MITTE, 160, 176, RAND_R - RAND_L, `${komma(d.brutto)} – ${komma(LEER_DG)} g`);
    }
    b.w.forEach((wort, i) => { v[0x3C40 + i] = wort; });
    const deck = st ? [NSH_G_KOPIE, 1, G.waage.seite + 1, 0, 0, 319, 55, 0, 192, 0xFF00] : new Array(10).fill(0);
    deck.forEach((wort, i) => { v[0x3D90 + i] = wort; });
  }
  // Die Worte wie vom Modul (n_shots.c: bau_liste, bau_rezept, bau_shot, nsh_werte)
  shotsWerte(v) {
    const h = this.sh, spr = this.einst.sprache, w = k => WORT[k][spr];
    const komma = z => (z / 10).toString().replace('.', spr === 1 ? '.' : ',');
    const grad = c => c ? `${this.grad(c)} °${this.fahrenheit ? 'F' : 'C'}` : '–';
    const wann = x => { const d = new Date(x.ms); return `${p2(d.getDate())}.${p2(d.getMonth() + 1)}. ${p2(d.getHours())}:${p2(d.getMinutes())}`; };
    const lege = (vp, b) => b.w.forEach((wort, i) => { v[vp + i] = wort; });

    const liste = this.shotsListe(), blaetter = Math.max(1, Math.ceil(liste.length / ZEILEN)), nr = Math.min(h.blatt, blaetter - 1);
    const l = blatt(100), voll = h.rezepte.length >= REZEPTE_MAX;
    // „Neues Rezept“ steht im Seitenbild: im Verlauf und bei vollem Speicher liegt leere Fläche darüber
    if (!h.verlauf && voll) setzen(l, GRAU, MITTE, 160, 461, RAND_R - RAND_L, w('voll'));
    lege(0x3D80, {w: Array.from({length: 10}, (_, i) => h.verlauf || voll ? [NSH_G_KOPIE, 1, Maschine.glyphen.waage.seite + 1, 0, 0, 319, 45, 0, 434, 0xFF00][i] : 0)});
    if (!liste.length) setzen(l, TEXT, LINKS, RAND_L, zeile_y(0), RAND_R - RAND_L, w(h.verlauf ? 'keine_shots' : 'keine_rezepte'));
    liste.slice(nr * ZEILEN, (nr + 1) * ZEILEN).forEach((z, i) => {
      const y = zeile_y(i);
      if (h.verlauf) {
        const s = `${z.s} s`;
        setzen(l, TEXT, LINKS, RAND_L, y, DAUER_X - RAND_L, wann(z));
        setzen(l, TEXT, LINKS, DAUER_X, y, 60, s);
        if (z.dg) setzen(l, TEXT, LINKS, Math.max(GRAMM_X, DAUER_X + Math.trunc((breite8(s) + 7) / 8) + 6), y, 60, `${Math.floor((z.dg + 5) / 10)} g`);
        if (z.sterne >= 1 && z.sterne <= 5) stern(l, RAND_R, y, STERNE_AB + z.sterne - 1);
        return;
      }
      // Der Name hat Platz bis zur Marke; sie bleibt immer ganz
      const marke = z.id === h.aktiv || z.id === OHNE_REZEPT ? w('aktiv') : '', standard = z.id === h.standard;
      const bis = marke ? MARKE_R - Math.trunc((breite8(marke) + 7) / 8) - 10 : standard ? MARKE_R : RAND_R;
      setzen(l, TEXT, LINKS, RAND_L, y, bis - RAND_L, z.name);
      setzen(l, GOLD, RECHTS, MARKE_R, y, MARKE_R - RAND_L, marke);
      if (standard) stern(l, RAND_R, y, VOLL);
    });
    if (blaetter > 1) setzen(l, GRAU, MITTE, 160, 415, 80, `${nr + 1} / ${blaetter}`);
    lege(0x3A00, l);
    v[0x3954] = h.verlauf ? 2 : 1;
    v[0x3955] = (nr > 0 ? 1 : 0) | (nr + 1 < blaetter ? 2 : 0);

    const rz = blatt(80), da = this.gewaehltes(), r = da || (h.rezept ? null : this.ohneRezept());
    if (r) {
      setzen(rz, da ? TEXT : GRAU, LINKS, RAND_L, 96, RAND_R - RAND_L, da ? r.name : w('ohne_rezept'));
      const werte = [grad(r.k), !r.vorbr ? '–' : r.vorbr[0] ? `${komma(Math.floor(r.vorbr[1] / 100))} s + ${komma(Math.floor(r.vorbr[2] / 100))} s` : w('aus'),
        r.ziel[0] ? `${r.ziel[0]}–${r.ziel[1]} s` : '–',
        r.dosis || r.ausbeute ? `${r.dosis ? komma(r.dosis) : '–'} / ${r.ausbeute ? komma(r.ausbeute) : '–'} g` : '–', this.endeText(da, r, spr)];
      werte.forEach((s, i) => setzen(rz, TEXT, LINKS, WERT_X, wert_y(i), RAND_R - WERT_X, s));
    }
    const frage = da && h.frage;
    if (frage) setzen(rz, GOLD, MITTE, 232, 446, 108, w('wirklich'));
    lege(0x3B40, rz);
    // Was gilt, steht auf der Taste, die man drückt: je Zustand eine Kopie; ohne Zustand alles Null
    const kn = Maschine.glyphen.knopf, zeigt = !r ? [] : !da ? [KNOPF.aktiv, 'standard', 'loeschen'] : [r.id === h.aktiv && KNOPF.aktiv, r.id === h.standard && KNOPF.standard].filter(z => z !== false);
    if (frage) zeigt.push('frage');
    // Leere Fläche: Ohne Rezept gibt es „Als Standard“ und „Löschen“ nicht, beim Nachfragen weicht die Schrift auf „Löschen“
    const LEER = {standard: [319, kn.h - 1, 0, 362], loeschen: [159, 47, 160, 416], frage: [107, 27, 178, 425]};
    const kw = zeigt.flatMap(z => LEER[z] ? [Maschine.glyphen.waage.seite + 1, 0, 0, ...LEER[z]]
      : [kn.seite + z, 0, kn.h * spr, 319, kn.h * spr + kn.h - 1, 0, kn.y[z]]);
    lege(0x3D60, {w: Array.from({length: 24}, (_, i) => !zeigt.length ? 0 : [NSH_G_KOPIE, zeigt.length, ...kw, 0xFF00][i] || 0)});

    const sh = blatt(60), x = h.shots.find(y => y.nr === h.shot);
    for (let i = 0; i < 5; i++) v[0x39B0 + i] = x ? (i < x.sterne ? 1 : 2) : 0;
    if (x) {
      const g = h.rezepte.find(y => y.bestes === x.nr);
      setzen(sh, GRAU, LINKS, 36, 110, 248, wann(x));
      setzen(sh, TEXT, LINKS, 36, 144, 248, x.k ? `${x.s} s · ${grad(x.k)}` : `${x.s} s`);
      if (x.dg) setzen(sh, TEXT, RECHTS, 284, 144, 100, `${this.gramm(x.dg, true)} g`);
      const fehler = h.meldung === 'voll' ? w('voll') : '';
      if (!fehler && g) setzen(sh, GRAU, LINKS, RAND_L, 402, RAND_R - RAND_L, w('gespeichert'));
      setzen(sh, TEXT, LINKS, RAND_L, 434, RAND_R - RAND_L, fehler || (g ? g.name : ''));
      if (x.hinweis && sh.n + HINWEIS_ZEICHEN <= sh.max) setzen(sh, GOLD, MITTE, 160, 280, 248, WORT.hinweis[x.hinweis][spr]);
      const v = this.verhaeltnis(x.dg, x.dosis);
      if (x.dg && v && sh.n + 6 <= sh.max) setzen(sh, GRAU, RECHTS, 284, 110, 100, v);
    }
    lege(0x3C40, sh);
    if (this.zeigt === S.DOSIS || this.zeigt === S.REZEPT) this.dosisWerte(v);      // dieselben Worte, beide stehen nie zugleich

    // Leiste der Hauptseite mit „Shots“: der Streifen der Sprache, kopiert von einer anderen Seite; alles Null = eingebaute Leiste
    const {seite, y, h: hoch} = Maschine.glyphen.leiste;
    const le = this.esp.shots_taste ? [NSH_G_KOPIE, 1, seite, 0, hoch * spr, 319, hoch * spr + hoch - 1, 0, y, 0xFF00] : new Array(10).fill(0);
    lege(0x3D00, {w: le});
  }

  // Bezug mit Waage auf Seite 3 und Seite 58 „Ende des Bezugs“ (n_shots.c › bau_waage, bau_ende)
  gramm(dg, fest) {
    if (dg >= 1000) return String(Math.floor((dg + 5) / 10));
    return (fest ? (dg / 10).toFixed(1) : String(dg / 10)).replace('.', this.einst.sprache === 1 ? '.' : ',');
  }
  verhaeltnis(dg, dosis) {
    const v = dosis ? Math.floor((dg * 10 + Math.floor(dosis / 2)) / dosis) : 1000;
    return v < 1000 ? `1 : ${(v / 10).toFixed(1).replace('.', this.einst.sprache === 1 ? '.' : ',')}` : '';
  }
  waageWerte(v) {
    const spr = this.einst.sprache, e = this.esp, x = this.wg, G = Maschine.glyphen, W = G.waage;
    const lege = (vp, w) => w.forEach((wort, i) => { v[vp + i] = wort; });
    const kopien = [], b = blatt(40), lief = this.zeigt === S.BEZUG && x.gilt, wert = lief && x.seit >= WAAGE_AN_S;
    if (e.waage && !this.gefuehrt && (this.zeigt !== S.BEZUG || x.gilt)) {
      const netto = lief ? Math.round(x.dg) : 0, zeit = lief ? Math.floor(this.shot_ds / 10) : 0;
      const r = this.aktives(), ende = this.ende(r), nun = this.dosis(r), ziel = lief ? x.ziel : nun.ziel, art = lief ? x.art : ende.art;
      const dosis = lief ? x.dosis : nun.dosis;
      const kopie = (seite, x0, y0, x1, y1, nach) => kopien.push(seite, x0, y0, x1, y1, x0, nach);
      const unten = W.glas_y + W.glas_h - 2;
      const hoch = Math.min(unten - W.glas_y - 2, Math.floor((netto * (unten - W.glas_linie) + Math.floor(ziel / 2)) / ziel));
      kopie(W.seite, 0, W.ab, 319, 479, W.ab);
      if (hoch) kopie(W.seite + 1, W.glas_x, unten - hoch, W.glas_x + W.glas_b - 1, W.glas_y + W.glas_h - 1, unten - hoch);
      const oben = W.reihe_h * (2 * spr + (lief && x.hand ? 1 : 0)), bis = oben + W.reihe_h - 1;
      if (art) kopie(W.seite + 2, 0, oben, W.reihe_teilung - 1, bis, W.reihe_y);
      kopie(W.seite + 2, W.reihe_teilung, oben, 319, bis, W.reihe_y);
      const zt = String(zeit), nt = wert ? this.gramm(netto, true) : '–', vt = wert && this.verhaeltnis(netto, dosis), gt = this.gramm(ziel, false);
      const hin = lief && !this.bezug && x.hinweis ? WORT.hinweis[x.hinweis][spr] : '', platz = n => { if (!hin) b.n = n; };
      satzSetzen(b, G.gross, 8 * RAND_L, 143, zt);
      platz(3); satzSetzen(b, G.einheit, 8 * RAND_L + satzBreite8(G.gross, zt) + 24, 143, 's');
      const g8 = 8 * RAND_R - satzBreite8(G.einheit, 'g');
      platz(4); satzSetzen(b, G.gross, g8 - (wert ? 24 : 88) - satzBreite8(G.gross, nt), 143, nt);
      platz(8); satzSetzen(b, G.einheit, g8, 143, 'g');
      platz(9); if (vt) setzen(b, GRAU, RECHTS, RAND_R, 173, 100, vt);
      platz(15); satzSetzen(b, G.marke, 8 * (W.glas_x + W.glas_b + 3), W.glas_linie + 6, gt);
      platz(19); setzen(b, TEXT, MITTE, 228, W.reihe_y + 30, 70, `${gt} g`);
      if (hin) setzen(b, GOLD, LINKS, RAND_L, 173, 200, hin);
      else { b.n = 24; setzen(b, GRAU, LINKS, RAND_L, 173, 180, `${WORT.ziel[spr]} ${e.ziel[0]}–${e.ziel[1]} s`); }
    } else b.w.fill(0);
    const k = kopien.length ? [NSH_G_KOPIE, kopien.length / 7, ...kopien, 0xFF00] : [];
    lege(0x3E00, Array.from({length: 31}, (_, i) => k[i] || 0));
    lege(0x3E40, b.w);
    const en = blatt(9), z = this.ende(this.gewaehltes());
    const r = this.gewaehltes(), ratio = z.art === ART.VERHAELTNIS;
    setzen(en, TEXT, MITTE, 228, 388, 70, ratio ? this.verhaeltnis(z.g * 10, r ? r.dosis : 0) || '–' : `${this.gramm(z.g * 10, false)} g`);
    setzen(en, TEXT, MITTE, 228, 440, 70, `${z.s} s`);
    lege(0x3F00, [...en.w, z.art + 1]);
    const wort = blatt(10);
    setzen(wort, TEXT, LINKS, RAND_L, 388, 130, WORT.ende[ratio ? ART.VERHAELTNIS : ART.GEWICHT][spr]);
    lege(0x3EC0, wort.w);
  }
  // Seite „Rezept“ (n_shots.c › bau_werte, n_anzeige_kern.c › cb_sh_wert)
  stellen() {
    const r = this.gewaehltes(), E = this.einst, e = this.esp;
    const [an, ms, pause] = r && r.vorbr ? r.vorbr : [E.vorbr_an, E.vorbr_ms, E.vorbr_pause];
    return {name: r ? r.name : '', art: this.ende(r).art, w: [(r && r.dosis) || 180, (r && r.ausbeute) || e.ende.g * 10, ...(r && r.ziel[0] ? r.ziel : e.ziel), (r && r.k) || E.soll_k, an ? ms : 0, pause]};
  }
  ohneRezept() {
    const [dosis, ausbeute, von, bis, k, ms, pause] = this.stellen().w;
    return {id: 0, k, vorbr: [ms ? 1 : 0, ms, pause], ziel: [von, bis], dosis, ausbeute};
  }
  rezeptWerte(v) {
    const {w, name, art} = this.stellen(), spr = this.einst.sprache, b = blatt(WERTE_N);
    const sek = ms => `${String(Math.floor(ms / 100) / 10).replace('.', spr === 1 ? '.' : ',')} s`;
    const texte = [`${this.gramm(w[0], false)} g`, `${this.gramm(w[1], false)} g`, `${w[2]} s`, `${w[3]} s`, `${this.grad(w[4])} °${this.fahrenheit ? 'F' : 'C'}`,
      w[5] ? sek(w[5]) : WORT.aus[spr], w[5] ? sek(w[6]) : '–'];
    texte.forEach((t, i) => { b.n = WERTE_AB[i]; b.max = WERTE_AB[i + 1]; setzen(b, TEXT, MITTE, 228, 126 + 48 * i, 70, t); });
    b.n = WERTE_AB[7]; b.max = NAME_AB;
    setzen(b, GRAU, RECHTS, 276, 126 + 48 * 7, 130, WORT.ende[art][spr]);
    b.n = NAME_AB; b.max = WERTE_N;
    setzen(b, name ? GOLD : GRAU, MITTE, 160, 86, RAND_R - RAND_L, name || WORT.ohne_rezept[spr]);
    b.w.forEach((wort, i) => { v[0x3F20 + i] = wort; });
  }
  wertTaste(was, richtung) {
    const {w} = this.stellen(), E = this.einst, e = this.esp, r = this.gewaehltes();
    const raster = (x, s, lo, hi) => Math.max(lo, Math.min(hi, richtung > 0 ? (Math.floor(x / s) + 1) * s : (Math.ceil(x / s) - 1) * s));
    if (was === 0) {
      // Brew Ratio: Das Verhältnis bleibt. Gerechnet ab dem ersten Tipp wie cb_sh_wert, sonst summieren sich die Rundungen
      let f = this.fest;
      if (!f || f.r !== r || f.jetzt !== w[1]) f = this.fest = {r, dosis: w[0], ausbeute: w[1]};
      w[0] = raster(w[0], 5, 50, 300);
      if (r && r.ende === ART.VERHAELTNIS) w[1] = Math.max(100, Math.min(2000, Math.round(f.ausbeute * w[0] / f.dosis)));
      f.jetzt = w[1];
    }
    else if (was === 1) w[1] = raster(w[1], 10, 100, 2000);
    else if (was === 2) w[2] = Math.max(10, Math.min(w[3] - 1, w[2] + richtung));
    else if (was === 3) w[3] = Math.max(w[2] + 1, Math.min(60, w[3] + richtung));
    else if (was === 4) w[4] = raster(w[4], 1, SOLL_MIN, KAFFEE_MAX);
    else if (was === 5) w[5] = richtung < 0 && w[5] <= 500 ? 0 : raster(w[5], 500, 500, 8000);
    else if (w[5]) w[6] = raster(w[6], 500, 500, 10000);
    const vorbr = [w[5] ? 1 : 0, w[5] || E.vorbr_ms, w[6]];
    if (!r) e.ende.g = Math.round(w[1] / 10);
    if (r === this.aktives()) e.ziel = [w[2], w[3]];
    if (was >= 4 && r === this.aktives()) { E.soll_k = w[4]; [E.vorbr_an, E.vorbr_ms, E.vorbr_pause] = vorbr; }     // gilt sofort auch an der Maschine
    if (r) Object.assign(r, {dosis: w[0], ausbeute: w[1], ziel: [w[2], w[3]], k: w[4], vorbr});
  }
  // „Automatik“ und − + gelten nur für den laufenden Bezug und nur, wenn sie zu sehen sind
  bezugTaste(c) {
    const x = this.wg;
    if (!x.gilt) return;
    if (c === 216) { if (x.art) x.hand = !x.hand; } else x.ziel = Math.max(50, x.ziel + (c === 218 ? 10 : -10));
  }
  endeTaste(c) {
    const z = this.esp.ende, r = this.gewaehltes();
    if (c <= 222) {
      const art = c === 161 ? ART.VERHAELTNIS : c - 219;
      if (r) r.ende = art; else z.art = art;
      if (r && art === ART.VERHAELTNIS) { r.dosis ||= 180; r.ausbeute ||= 2 * r.dosis; }     // ohne beides gibt es kein Verhältnis
      return;
    }
    if (c <= 224 && r && r.dosis && this.ende(r).art === ART.VERHAELTNIS) {      // Brew Ratio: je Tipp 0,1
      const v = Math.floor((r.ausbeute * 10 + Math.floor(r.dosis / 2)) / r.dosis) + (c === 224 ? 1 : -1), g = Math.floor((v * r.dosis + 5) / 10);
      if (v >= 10 && g >= 10 * ENDE_G[0] && g <= 10 * ENDE_G[1]) r.ausbeute = g;
      return;
    }
    const [k, [min, max]] = c <= 224 ? ['g', ENDE_G] : ['s', ENDE_S], ist = this.ende(r)[k];
    const neu = Math.max(min, Math.min(max, c % 2 ? Math.ceil(ist) - 1 : Math.floor(ist) + 1));
    if (!r) z[k] = neu;
    else if (k === 'g') r.ausbeute = 10 * neu;
    else { r.ziel[1] = Math.max(r.ziel[0] + 1, neu); if (r === this.aktives()) this.esp.ziel = r.ziel.slice(); }
  }

  // Seite 57 „Uhrzeit“ (n_shots.c › nsh_uhr): Ziffern von Hand weiß und mittig zwischen − und +, sonst grau und rechtsbündig
  uhrWerte(v) {
    const u = this.uhr(), hand = this.uhr_manuell, b = blatt(12);
    [u.getHours(), u.getMinutes(), u.getDate(), u.getMonth() + 1, u.getFullYear()].forEach((f, i) => {
      setzen(b, hand ? TEXT : GRAU, hand ? MITTE : RECHTS, hand ? 228 : 299, 206 + 48 * i, 80, i === 4 ? String(f).padStart(4, '0') : p2(f));
    });
    b.w.forEach((wort, i) => { v[0x3D20 + i] = wort; });
    v[0x3D46] = hand ? 2 : 1;
    v[0x3D47] = hand ? 1 : 0;
  }
  // 204 Internet, 205 manuell, 206–215 − und + für Stunde, Minute, Tag, Monat, Jahr mit Umlauf (n_uhr.c › n_uhr_aendern)
  uhrTaste(c) {
    if (c < 206) {
      this.uhr_manuell = c === 205;
      if (!this.uhr_manuell) this.uhr_versatz = 0;
      return;
    }
    if (!this.uhr_manuell) return;
    const u = this.uhr(), feld = (c - 206) >> 1, um = (w, von, bis) => w < von ? bis : w > bis ? von : w;
    const f = [u.getHours(), u.getMinutes(), u.getDate(), u.getMonth() + 1, u.getFullYear()];
    const tage = () => new Date(f[4], f[3], 0).getDate();
    const [von, bis] = [[0, 23], [0, 59], [1, tage()], [1, 12], [2026, 2037]][feld];
    f[feld] = um(f[feld] + (c % 2 ? 1 : -1), von, bis);
    f[2] = Math.min(f[2], tage());
    this.uhr_versatz = new Date(f[4], f[3] - 1, f[2], f[0], f[1]) - this.jetzt();
  }

  muehleTaste(c) {
    const e = this.esp;
    if (c === 110) e.muehle_standby = e.muehle_standby ? 0 : 1;
    else if (c === 108 || c === 109) {
      const m = e.muehle_min;
      e.muehle_min = Math.min(60, c === 109 ? (Math.floor(m / 5) + 1) * 5 : m > 0 ? Math.floor((m - 1) / 5) * 5 : 0);
    } else e.muehle_ein = c === 111 ? 4 : c - 104;
  }
  anzeigenTaste(seite, c) {
    const R = this.regel;
    const stufen = {115: ['nacht_von', 55, -1], 116: ['nacht_von', 55, 1], 117: ['nacht_bis', 55, -1], 118: ['nacht_bis', 55, 1],
      119: ['hell_tag', 32, -1, 5], 120: ['hell_tag', 32, 1, 5], 121: ['hell_nacht', 32, -1, 5], 122: ['hell_nacht', 32, 1, 5],
      123: ['hell_standby', 32, -1, 5], 124: ['hell_standby', 32, 1, 5], 130: ['mini_halten', 52, -1, 0], 131: ['mini_halten', 52, 1, 0],
      132: ['mini_tag', 52, -1, 0], 133: ['mini_tag', 52, 1, 0], 134: ['mini_nacht', 52, -1, 0], 135: ['mini_nacht', 52, 1, 0]};
    const schalter = {125: ['mini_an', 52], 126: ['mini_timer', 52], 127: ['mini_heizen', 52], 128: ['mini_pumpe', 52],
      129: ['mini_bereit', 52], 136: ['led_an', 51], 140: ['led_aufheizen', 51], 141: ['led_fehler', 51]};
    if (stufen[c] && stufen[c][1] === seite) {
      const [k, , r, min] = stufen[c], v = R[k];
      if (k.startsWith('nacht')) R[k] = (r > 0 ? (Math.floor(v / 30) + 1) * 30 : Math.floor((v + 1439) / 30) * 30) % 1440;
      else {
        const max = k === 'mini_halten' ? 60 : 100;
        const s = k === 'mini_halten' || v < 20 || (r < 0 && v === 20) ? 5 : 10;
        const neu = r > 0 ? (Math.floor(v / s) + 1) * s : v > 0 ? Math.floor((v - 1) / s) * s : 0;
        R[k] = Math.max(min, Math.min(max, neu));
      }
    } else if (schalter[c] && schalter[c][1] === seite) R[schalter[c][0]] = R[schalter[c][0]] ? 0 : 1;
    else if (seite === S.LED && c >= 137 && c <= 139) R.led_standby = c - 136;
    else this.unbekannt.push([seite, c]);
  }

  // Kalender
  feldWaehlen(behalten) {
    const k = this.kal, z = k.entwurf[k.tag];
    if (behalten && z[k.feld >> 2].an) return;
    if (z[0].an) k.feld = 0; else if (z[1].an) k.feld = 4;
  }
  kalZeigen() {
    const k = this.kal, z = k.entwurf[k.tag];
    const s = k.ansicht === 'kopieren' ? S.KOPIEREN : k.ansicht === 'kopiert' ? S.KOPIERT
      : z[0].an || z[1].an ? [S.KAL_EIN1, S.KAL_AUS1, S.KAL_EIN2, S.KAL_AUS2][k.feld >> 1] : S.KAL_LEER;
    if (s !== this.zeigt) this.gehe(s);
  }
  kalTaste(seite, c) {
    const k = this.kal;
    if (k.ansicht === 'kopieren' && seite === S.KOPIEREN) {
      if (c === 46) {
        k.entwurf = k.entwurf.map(() => k.entwurf[k.tag].map(z => ({an: z.an, t: z.t.slice()})));
        k.ansicht = 'kopiert'; k.kopiert_s = 0; k.feld = 0;
      } else if (c === 43) k.ansicht = 'tag';
    } else if (k.ansicht === 'tag') {
      const z = k.entwurf[k.tag], an = z[k.feld >> 2].an;
      if (c === 28) { k.tag = (k.tag + 1) % 7; this.feldWaehlen(false); }
      else if (c === 30 || c === 31) {
        const u = c - 30;
        z[u].an = !z[u].an;
        if (z[u].an) k.feld = 4 * u; else this.feldWaehlen(true);
      } else if (c >= 32 && c < 40) { if (z[(c - 32) >> 2].an) k.feld = c - 32; }
      else if ((c === 40 || c === 41) && an) {
        const t = z[k.feld >> 2].t, i = k.feld % 4, max = k.feld % 2 ? 60 : 24;
        t[i] = (t[i] + (c === 41 ? 1 : max - 1)) % max;
      } else if (c === 42 && (z[0].an || z[1].an)) k.ansicht = 'kopieren';
      else if (c === 43) { this.woche = k.entwurf; this.kal = null; this.wunsch(S.MENUE); return; }
    }
    this.kalZeigen();
  }

  // Wartung und geführtes Rückspülen
  wartungTaste(seite, c) {
    const e = this.esp;
    if (seite === S.MENUE && c === 150) { e.frage = 0; this.wunsch(S.WARTUNG); }
    else if (seite === S.WARTUNG) {
      if (c >= 151 && c <= 153) { e.frage = c - 150; e.frage_s = 0; }
      else if (c >= 154 && c <= 156) { if (e.frage === c - 153) e.wartung[c - 154].seit = 0; e.frage = 0; }
      else if (c === 157) {
        Object.assign(e, {frage: 0, sp: SPUEL.AUS, sp_n: 0});
        this.wunsch(S.SPUELEN);
      } else if (c === 158) { e.frage = 0; this.wunsch(S.MENUE); }
    } else if (seite === S.SPUELEN && c === 158) { e.sp = SPUEL.AUS; this.wunsch(S.WARTUNG); }
    else if (seite === S.SPUELEN && c === 227 && e.sp === SPUEL.SIEB) Object.assign(e, {sp: SPUEL.AN, sp_ende: -99, sp_bewegt: this.zeit});
    else if (seite === S.SPUELEN && c === 227 && e.sp === SPUEL.AUS && !this.bezug) {
      Object.assign(e, {sp: SPUEL.AN, sp_n: 0, sp_zug: false, sp_seit: this.zeit, sp_ende: -99, sp_bewegt: this.zeit});
    }
  }
  // Solange gilt: kein Vorbrühen, kein Stopp nach Gewicht oder Zeit, kein Shot
  get gefuehrt() { return this.esp.sp === SPUEL.AN || this.esp.sp === SPUEL.SIEB; }
  // Rückspülen (Seiten 3 und 36, n_anzeige_wartung.c)
  spuelWerte(v) {
    const e = this.esp, G = Maschine.glyphen, P = G.spuel, spr = this.einst.sprache;
    const lege = (vp, w, n) => { for (let i = 0; i < n; i++) v[vp + i] = w[i] || 0; };
    lege(0x3120, [], 10); lege(0x3130, [], 24);
    if (!e.sp && this.zeigt !== S.SPUELEN) return;
    const seit = this.zeit - (e.sp_zug ? e.sp_seit : e.sp_ende), rest = seit < 10 ? Math.ceil(10 - seit) : 0;
    const was = e.sp === SPUEL.FERTIG ? P.fertig : !this.gefuehrt ? -1 : e.sp_zug ? (rest ? P.spuelen : P.runter)
      : e.sp === SPUEL.SIEB ? P.sieb : rest ? P.pause : P.hoch;
    const kopien = [], kopie = (seite, x, y, b, h, nach_x, nach_y) => kopien.push(seite, x, y, x + b - 1, y + h - 1, nach_x, nach_y);
    // Bild oder große Zahl, darunter der Text: auf jeder Seite am selben Ort (anweisung_kopieren)
    const anweisung = (art, zahl) => {
      if (zahl) kopie(P.zahl, (zahl - 1) % 2 * P.zahl_b, Math.floor((zahl - 1) / 2) * P.zahl_h, P.zahl_b, P.zahl_h, 160 - P.zahl_b / 2, 64 + (P.b - P.zahl_h) / 2);
      else kopie(P.seite + Math.floor(art / 3), 0, art % 3 * P.b, 320, P.b, 0, 64);
      const i = P.n * spr + art;
      kopie(P.text + Math.floor(i / 10), 0, i % 10 * P.h, 320, P.h, 0, 64 + P.b);
    };
    const fertig = e.sp ? e.sp_n : 0, rein = Math.min(fertig, 5), zaehlt = was === P.spuelen || was === P.pause;
    v[0x3126] = ziffer(rein);
    v[0x3128] = ziffer(fertig - rein);
    if (this.zeigt === S.BEZUG) {                 // dieselbe Ansicht wie auf 36, als Kopie über der ganzen Seite (nanz_w_tafel)
      if (!this.gefuehrt && !(e.sp === SPUEL.FERTIG && seit < 10)) return;
      kopie(S.SPUELEN, 0, 0, 320, 480, 0, 0);
      anweisung(was, zaehlt ? rest : 0);
      kopie(P.seite + 1, e.sp_n * P.stand_b, P.stand_ab, P.stand_b, P.stand_h, P.stand_x, P.stand_y);
      lege(0x3E00, [NSH_G_KOPIE, kopien.length / 7, ...kopien, 0xFF00], 31);
      return;
    }
    if (was >= 0) anweisung(was, zaehlt ? rest : 0);
    if (e.sp === SPUEL.AUS || was === P.sieb) kopie(P.knopf, 0, P.h * (2 * spr + (was === P.sieb)), 320, P.h, 0, 410);
    lege(0x3130, [NSH_G_KOPIE, kopien.length / 7, ...kopien, 0xFF00], 24);
  }
  spuelZug() {      // Hebel wieder unten
    const e = this.esp;
    if (!this.gefuehrt || !e.sp_zug) return;
    const dauer = this.zeit - e.sp_seit;
    e.sp_zug = false; e.sp_ende = e.sp_bewegt = this.zeit;
    if (dauer > 20) e.sp = SPUEL.AUS;
    else if (dauer >= 5 && e.sp === SPUEL.AN) {
      if (++e.sp_n === 5) e.sp = SPUEL.SIEB;
      else if (e.sp_n >= 10) { e.sp = SPUEL.FERTIG; e.wartung[0].seit = 0; }
    }
  }

  // -------------------------------------------------------------- Zeit
  takt(dt) {
    this.zeit += dt;
    if (this.sh.frage && this.zeit - this.sh.frage > 5) this.sh.frage = 0;
    const E = this.einst, e = this.esp;
    const an = this.betrieb() && !this.verriegelt;
    // Temperaturen
    const ziel = {k: E.soll_k, d: E.dampf_an ? E.soll_d : 25};
    for (const i of ['k', 'd']) {
      const soll = an ? ziel[i] : 25;
      const heizt = soll > this.t[i];
      let rate = heizt ? 3 : an ? 1.2 : 0.3;
      if (an && heizt && this.aufheiz < 1) rate = (soll - this.t[i]) / Math.max(0.5, (1 - this.aufheiz) * AUFHEIZ_S);
      const d = soll - this.t[i];
      this.t[i] += Math.sign(d) * Math.min(Math.abs(d), rate * dt);
    }
    if (an) {
      if (this.aufheiz < 1) this.aufheiz = Math.min(1, this.aufheiz + dt / AUFHEIZ_S);
      else if (!this.warm) {
        if (this.durch_s === null) this.durch_s = e.muehle_min * 60;
        this.durch_s -= dt * DURCH_ZEITRAFFER;
        if (this.durch_s <= 0) {
          this.durch_s = 0; this.warm = true;
          if (e.muehle_ein === 3) e.muehle = 2;
        }
      }
    }
    // Bezug
    if (this.bezug) {
      this.bezug_ds += dt * 10;
      this.shot_ds += dt * 10;
      this.vorbr_phase = '';
      if (E.vorbr_an && !this.gefuehrt && this.bezug_ds < 200) {
        const t = this.bezug_ds * 100 - E.vorbr_ms;       // ms seit Ende des Anpumpens
        if (t < 0) { this.vorbr_phase = 'pumpe'; this.shot_ds = 0; }
        else if (t < E.vorbr_pause) { this.vorbr_phase = 'pause'; this.shot_ds = 0; }
      }
      const w = this.wg;
      if (w.gilt && this.shot_ds > 10 * TROPFEN_S) w.dg += FLUSS_DG * dt;
      const nachGewicht = w.gilt && [ART.GEWICHT, ART.ZUERST, ART.VERHAELTNIS].includes(w.art) && w.dg + NACHLAUF_DG >= w.ziel;
      const nachZeit = (w.art === ART.ZEIT || w.art === ART.ZUERST) && this.shot_ds >= 10 * w.zeit;
      if (this.shot_ds >= 990) { this.shot_ds = 990; this.hebel(false); }
      else if (!this.gefuehrt && !w.hand && (nachGewicht || nachZeit)) this.hebel(false);
      if (this.gefuehrt && !e.sp_zug) { e.sp_zug = true; e.sp_seit = e.sp_bewegt = this.zeit; }
    }
    if (this.bezug) { this.wg.seit += dt; e.waage_s = 0; }
    else if (e.waage_an && (e.waage_s += dt) >= WAAGE_NACH_S) e.waage_an = false;
    if (!this.bezug && this.wg.rest > 0) { const n = Math.min(this.wg.rest, 10 * dt); this.wg.dg += n; this.wg.rest -= n; }
    if (this.nach_bezug > 0 && !this.bezug) { this.nach_bezug = Math.max(0, this.nach_bezug - dt); if (!this.nach_bezug) this.folgen(); }
    this.miniTakt(dt);
    this.ruhe += dt;
    this.tipp_alter = (this.tipp_alter || 0) + dt;
    if (this.tipp_alter > 1.5) this.tipp = 0;
    if (e.frage && (e.frage_s += dt) >= 6) e.frage = 0;
    const h = this.sh;
    if (h.verlauf && this.zeigt === S.SHOTS && !h.blatt && h.shots[0]) h.gesehen = h.shots[0].nr;
    if (this.kal && this.kal.ansicht === 'kopiert' && (this.kal.kopiert_s += dt) >= 6) {
      this.kal.ansicht = 'tag'; this.feldWaehlen(false); this.kalZeigen();
    }
    this.brauTakt();
    if (this.gefuehrt && !e.sp_zug && this.zeit - e.sp_bewegt > 180) e.sp = SPUEL.AUS;
    if (e.sp === SPUEL.FERTIG && this.bezug) e.sp = SPUEL.AUS;
    // Tastensperre: zurückholen, sobald Haupt- oder Menüseite steht
    if (e.gesperrt && this.zeigt !== S.SPERRE && this.seiteZumZustand() === S.HAUPT) this.wunsch(S.SPERRE);
    // Zurück zur Seite des Zustands nach 60 s ohne Taste
    const gehalten = e.gesperrt || this.gefuehrt || this.brau || (this.zeigt === S.INFO && e.koppelt) || this.zeigt === S.EINRICHTEN;
    if (this.ruhe >= RUHE_S && this.zeigt !== this.soll_alt && !gehalten &&
        !(this.seite === S.STANDBY && this.soll_alt === S.FUELLZEIT)) this.gehe(this.soll_alt);
  }

  // -------------------------------------------------------------- Werte fürs Display
  uhr() { return new Date(this.jetzt().getTime() + this.uhr_versatz); }
  grad(c) { return this.fahrenheit ? Math.round(c * 9 / 5 + 32) : Math.round(c); }
  temperatur(c) { return this.fahrenheit ? this.grad(c) : 1000 + Math.round(c); }
  heizt() { return this.betrieb() && !this.verriegelt && this.aufheiz < 1; }

  werte() {
    const v = Object.assign({}, this.vps), E = this.einst, e = this.esp, R = this.regel;
    const u = this.uhr();
    v[0x1010] = this.fahrenheit ? 1 : 0;
    v[0x1011] = this.temperatur(this.t.k);
    v[0x1012] = this.temperatur(this.t.d);
    v[0x1015] = this.verriegelt || this.hinweis;
    v[0x1016] = this.heizt() ? 1 : 0;
    v[0x1019] = 100 + u.getMinutes();
    v[0x101A] = 100 + u.getHours();
    v[0x101E] = 1000 + Math.floor(this.shot_ds / 10);
    v[0x1101] = E.eco;
    v[0x1102] = this.kalender ? 1 : 0;
    v[0x1103] = this.grad(E.soll_k);
    v[0x1104] = E.dampf_an ? this.grad(E.soll_d) : 0;
    v[0x1105] = E.dampf_an;
    // Kalender
    const k = this.kal;
    if (k) {
      const z = k.entwurf[k.tag];
      v[0x1110] = 10 * k.tag + 2; v[0x1111] = k.tag + 1; v[0x1112] = k.feld;
      for (let i = 0; i < 4; i++) { v[0x1113 + i] = 100 + z[0].t[i]; v[0x1117 + i] = 100 + z[1].t[i]; }
      v[0x111B] = z[0].an ? 1 : 0; v[0x111C] = z[1].an ? 1 : 0;
    }
    // WLAN, Zustand, Einrichten, Info: erkennbare Platzhalter, keine echten Daten
    const zeichen = c => c === '.' ? 11 : c === ':' ? 12 : 1 + Number(c);
    const rechts = (vp, t) => {
      let punkte = 0;
      [...t].reverse().forEach((c, i) => { v[vp + i] = zeichen(c) + 16 * punkte; if (c === '.') punkte++; });
    };
    rechts(0x3000, '0.0.0.0');
    for (let i = 0; i < 4; i++) v[0x3010 + i] = 1;
    v[0x3014] = 3;
    rechts(0x3020, '1.0');
    rechts(0x3028, '0.1.0');
    v[0x3030] = 0; v[0x303C] = 0;
    for (let i = 0; i < 12; i++) v[0x3818 + i] = 1;
    [...'00000000000'].forEach((c, i) => { v[0x383D + i] = zeichen(c); });
    v[0x3848] = e.koppelt ? 1 : 0;
    // Mühle und Durchwärmen
    v[0x303D] = e.muehle; v[0x303E] = e.muehle_ein; v[0x303F] = 100 + e.muehle_min; v[0x3040] = e.muehle_standby;
    let durch = 1;
    if (this.betrieb() && !this.verriegelt) durch = this.aufheiz < 1 ? 4 : this.warm ? 3 : 2;
    v[0x3041] = durch;
    v[0x305A] = e.waage_an ? 2 : 1;         // Taste der Waage: gefüllt nur, solange sie wirklich an ist
    for (let i = 0; i < 5; i++) v[0x3042 + i] = 0;
    if (durch === 4) {
      const min = Math.max(1, Math.ceil((1 - this.aufheiz) * 14));
      v[0x3042] = min >= 10 ? zeichen(String(Math.floor(min / 10))) : 0;
      v[0x3043] = zeichen(String(min % 10));
    } else if (durch === 2) {
      const s = Math.ceil(this.durch_s === null ? e.muehle_min * 60 : this.durch_s);
      const t = String(Math.floor(s / 60)).padStart(2, ' ') + ':' + String(s % 60).padStart(2, '0');
      [...t].forEach((c, i) => { v[0x3042 + i] = c === ' ' ? 0 : zeichen(c); });
    }
    // Anzeigen (Seiten 31–34)
    const halbe = m => 100 + Math.floor(m / 30), fuenf = p => 100 + Math.floor((p + 2) / 5);
    [halbe(R.nacht_von), halbe(R.nacht_bis), fuenf(R.hell_tag), fuenf(R.hell_nacht), fuenf(R.hell_standby), R.mini_an, R.mini_timer,
      R.mini_heizen, R.mini_pumpe, R.mini_bereit, fuenf(R.mini_halten), fuenf(R.mini_tag), fuenf(R.mini_nacht), R.led_an,
      R.led_standby, R.led_aufheizen, R.led_fehler].forEach((w, i) => { v[0x3047 + i] = w; });
    // „Shots“ und das Shot-Ziel: Texte, Leiste, Reiter, Ziffern und Linien wie vom Modul (n_shots.c)
    const [von, bis] = e.ziel, linien = von >= 15 && von <= 27 && bis >= 28 && bis <= 45;
    v[0x3059] = e.shots_taste ? 1 : 0;
    v[0x305B] = e.empfehlung ? 1 : 0;
    this.shotsWerte(v);
    this.waageWerte(v);
    this.rezeptWerte(v);
    this.uhrWerte(v);
    v[0x3058] = this.fahrenheit ? 2 : 1;
    [linien ? von - 25 : 100, linien ? bis - 30 : 100, Math.floor(von / 10) + 1, von % 10 + 1, Math.floor(bis / 10) + 1, bis % 10 + 1]
      .forEach((w, i) => { v[0x39F0 + i] = w & 0xFFFF; });
    // Wartung
    e.wartung.forEach((w, z) => {
      const o = 0x3100 + 10 * z;
      for (let i = 0; i < 10; i++) v[o + i] = 0;
      [...String(w.seit)].reverse().forEach((c, i) => { v[o + i] = ziffer(Number(c)); });
      [...String(w.iv)].forEach((c, i) => { v[o + 3 + i] = ziffer(Number(c)); });
      v[o + 7] = w.seit >= w.iv ? 1 : 0;
      v[o + 8] = e.frage === z + 1 ? 2 : 1;
      v[o + 9] = 2;
    });
    this.spuelWerte(v);
    this.brauWerte(v);
    return v;
  }

  // anzeige.nacht_von/bis, auch über Mitternacht
  nacht() {
    const u = this.uhr(), jetzt = u.getHours() * 60 + u.getMinutes(), {nacht_von: von, nacht_bis: bis} = this.regel;
    return von === bis ? false : von < bis ? jetzt >= von && jetzt < bis : jetzt >= von || jetzt < bis;
  }
  // Helligkeit, 0 … 1: großes Display nach Standby, Nacht oder Tag; kleines Display nach Nacht oder Tag
  helligkeit() {
    const R = this.regel;
    return (this.zeigt === S.STANDBY ? R.hell_standby : this.nacht() ? R.hell_nacht : R.hell_tag) / 100;
  }
  miniHelligkeit() { return (this.nacht() ? this.regel.mini_nacht : this.regel.mini_tag) / 100; }

  // -------------------------------------------------------------- Kleines Display
  // 1. Das WLAN-Modul bildet Lage und Symbole (n_mini.c, stand()) und schickt sie
  rahmen() {
    const R = this.regel, E = this.einst;
    const an = this.betrieb() && !this.verriegelt;
    let lage = this.verriegelt ? 'fehler' : this.einrichtung ? 'service' : !an ? 'dunkel' : this.bezug ? 'bezug'
      : this.aufheiz < 1 ? 'heizt' : 'bereit';
    if (this.bezug && this.vorbr_phase) lage = 'vorbruehen';
    if (this.bezug && this.gefuehrt) lage = 'spuelt';     // das große Display zählt herunter, dagegen zählt hier nichts
    let laeuft = 0;                       // 1 Pumpe, 4 Kaffee, 8 Dampf
    if (this.bezug && this.vorbr_phase !== 'pause') laeuft |= 1;
    if (an && (this.bezug || this.t.k < E.soll_k - 1)) laeuft |= 4;
    if (an && !this.bezug && E.dampf_an && this.t.d < E.soll_d - 1) laeuft |= 8;
    if (!R.mini_heizen) laeuft &= ~12;
    if (!R.mini_pumpe) laeuft &= ~1;
    if ((lage === 'bezug' || lage === 'vorbruehen') && !R.mini_timer) lage = 'bereit';
    if (lage === 'vorbruehen') { this.esp_im_bezug = false; this.esp_bezug_ende = -99; }
    else if (lage === 'bezug') this.esp_im_bezug = true;
    else if (this.esp_im_bezug) { this.esp_im_bezug = false; this.esp_bezug_ende = this.zeit; }
    const haelt = this.zeit - this.esp_bezug_ende < R.mini_halten;
    // Die Bohne heißt durchgewärmt und kommt erst, wenn das letzte Heizsymbol vom Glas ist
    if (!this.warm) this.bohne = false;
    if (lage === 'bereit' && !this.bohne) {
      if (!this.warm || laeuft & 12 || this.zeit - this.heiz_s < 5.5) lage = 'heizt';
      else this.bohne = true;
    }
    if (laeuft & 12) this.heiz_s = this.zeit;
    if (!haelt && ((lage === 'bereit' && !R.mini_bereit && !(laeuft & 1)) || (lage === 'heizt' && !R.mini_heizen && !laeuft))) lage = 'dunkel';
    if (!R.mini_an) lage = 'dunkel';
    // 2. Der Chip im kleinen Display nimmt den Rahmen an (st_logik_rahmen)
    const l = this.st, dauer = Math.floor((this.bezug ? this.shot_ds : this.dauer_ds));
    if (lage === 'bezug') { l.im_bezug = true; l.haelt = false; l.letzte = dauer; }
    else if (lage === 'vorbruehen') l.im_bezug = l.haelt = false;
    else {
      if (l.im_bezug) { l.haelt = true; l.seit = 0; l.letzte = Math.max(l.letzte, dauer); }
      l.im_bezug = false;
      if (lage === 'dunkel' || lage === 'fehler') l.haelt = false;
    }
    if (lage === 'dunkel') l.logo = l.kaffee = l.dampf = 0;
    else if (l.lage === 'dunkel') l.logo = 2;        // Maschine geht an
    if (laeuft & 4) l.kaffee = 5;                    // Heizungen takten: So lange gilt eine als laufend
    if (laeuft & 8) l.dampf = 5;
    Object.assign(l, {lage, laeuft, halten_s: R.mini_halten});
  }
  miniTakt(dt) {
    this.rahmen();
    const l = this.st;
    for (const k of ['logo', 'kaffee', 'dampf']) l[k] = Math.max(0, l[k] - dt);
    if (l.haelt && (l.seit += dt) >= l.halten_s) l.haelt = false;
  }
  // Mit Waage stehen unter der Zeit ganze Gramm statt der Symbole; -1 = keine (n_mini.c)
  miniGramm() {
    const g = Math.floor((this.wg.dg + 5) / 10);
    return this.st.im_bezug && this.wg.gilt && this.wg.seit >= WAAGE_AN_S && g <= GRAMM_MAX ? g : -1;
  }
  // 3. Name des Bildes, das der Chip zeichnet (st_logik_bild)
  mini() {
    this.rahmen();
    const l = this.st, heizt = (l.kaffee ? 4 : 0) | (l.dampf ? 8 : 0), sek = Math.min(99, Math.floor(l.letzte / 10));
    if (l.lage === 'dunkel') return 'aus';
    if (l.lage === 'fehler') return 'fehler';
    if (l.lage === 'vorbruehen') return l.laeuft & 1 ? 'vorbruehen_pumpe' : 'vorbruehen_pause';
    if (l.im_bezug) return `bezug${this.miniGramm() < 0 ? (l.laeuft & 1) | heizt : 0}_${sek}`;
    if (l.haelt && l.halten_s) return `ende_${sek}`;
    if (l.logo) return 'logo';
    const symbole = (l.laeuft & 1) | heizt;
    if (l.lage === 'service') return 'service';
    if (l.lage === 'spuelt') return `spuelt${symbole}`;
    if (l.laeuft & 1) return `pumpe${symbole}`;
    return (l.lage === 'heizt' ? 'heizt' : 'bereit') + symbole;
  }
}

// Bild einer Seite, von der das Display kopiert: eine der reinen Vorlagen oder eine Seite, die es auch zeigt (36 beim Rückspülen)
const kopierbild = (daten, seite) => daten.kopie[seite] ?? daten.seiten[seite]?.bild;

if (typeof module !== 'undefined' && module.exports) module.exports = {Maschine, S, STOERUNGEN, kopierbild};
if (typeof document === 'undefined') return;

// ==================================================================== Oberfläche
const $ = id => document.getElementById(id);
const bildLaden = src => new Promise((gut, schlecht) => {
  const b = new Image();
  b.onload = () => gut(b);
  b.onerror = () => schlecht(new Error('Bild fehlt: ' + src));
  b.src = src;
});

async function start() {
  const [daten, seiten, icons, mini, glyphen] = await Promise.all([
    fetch('daten.json').then(r => { if (!r.ok) throw new Error('daten.json ' + r.status); return r.json(); }),
    bildLaden('seiten.webp'), bildLaden('icons.webp'), bildLaden('mini.png'), bildLaden('glyphen.webp')]);
  Maschine.glyphen = daten.glyphen;
  let m = new Maschine();
  const lcd = $('lcd'), g = lcd.getContext('2d'), oled = $('oled'), og = oled.getContext('2d');
  lcd.width = daten.breite; lcd.height = daten.hoehe;

  // 1-Bit-Bilder des kleinen Displays einmal einlesen
  const roh = document.createElement('canvas');
  roh.width = mini.width; roh.height = mini.height;
  const rg = roh.getContext('2d', {willReadFrequently: true});
  rg.drawImage(mini, 0, 0);
  const punkte = rg.getImageData(0, 0, roh.width, roh.height).data;

  let bildAlt = '', miniAlt = '';
  // Seite nr mit den Werten w: Seitenbild, darüber je Element das Bild zum Wert seiner VP, wie es das Display tut
  function male(nr, w) {
    const seite = daten.seiten[nr];
    const wort = vp => w[vp] !== undefined ? w[vp] : (daten.anfang[vp] || 0);
    // [Bogen, Ausschnitte, Nummer, x, y] in der Reihenfolge der Elemente
    const teile = [];
    for (const [vp, min, max, x, y, liste] of seite.el) {
      if (min === undefined && wort(vp) === NSH_G_KOPIE) {       // deckend: Seite, x0, y0, x1, y1 (einschließlich), x, y
        for (let i = 0, p = vp + 2; i < wort(vp + 1) && wort(p) < 0xFF00; i++, p += 7) {
          const b = kopierbild(daten, wort(p));
          teile.push([seiten, [(b % daten.spalten) * daten.breite + wort(p + 1), Math.floor(b / daten.spalten) * daten.hoehe + wort(p + 2),
            wort(p + 3) - wort(p + 1) + 1, wort(p + 4) - wort(p + 2) + 1], 0, wort(p + 5), wort(p + 6), b, wort(p + 2)]);
        }
      } else if (min === undefined) {     // Basisgrafik ab vp: Befehl, Anzahl, dann x, y, Icon
        if (wort(vp) !== NSH_G_BEFEHL) continue;
        for (let i = 0; i < wort(vp + 1); i++) teile.push([glyphen, daten.glyphen.bilder, wort(vp + 4 + 3 * i), wort(vp + 2 + 3 * i), wort(vp + 3 + 3 * i)]);
      } else if (wort(vp) >= min && wort(vp) <= max) teile.push([icons, daten.sprites, daten.listen[liste][wort(vp) - min], x, y]);
    }
    seite.qr.forEach(q => teile.push([icons, daten.sprites, q[3], q[0], q[1]]));
    const stand = nr + ':' + teile.map(t => t.slice(2).join()).join(';');
    if (stand === bildAlt) return;
    bildAlt = stand;
    const b = seite.bild, W = daten.breite, H = daten.hoehe;
    g.drawImage(seiten, (b % daten.spalten) * W, Math.floor(b / daten.spalten) * H, W, H, 0, 0, W, H);
    for (const [bogen, ausschnitte, n, x, y] of teile) {
      const [sx, sy, sw, sh] = ausschnitte.slice(4 * n, 4 * n + 4);
      g.drawImage(bogen, sx, sy, sw, sh, x, y, sw, sh);
    }
    lcd.dataset.seite = nr;
  }
  function zeichne() {
    male(m.zeigt, m.werte());
    lcd.style.opacity = 0.45 + 0.55 * m.helligkeit();
    zeichneMini();
    oled.style.opacity = 0.35 + 0.65 * m.miniHelligkeit();
    const knopf = $('kaffee');
    knopf.disabled = !m.bezug && (!m.betrieb() || !!m.verriegelt);
    knopf.querySelector('span').textContent = m.bezug ? 'Hebel runter' : 'Kaffee beziehen';
    knopf.classList.toggle('laeuft', m.bezug);
  }

  function zeichneMini() {
    const name = m.mini(), gramm = m.miniGramm(), d = daten.mini;
    if (name + gramm === miniAlt) return;
    miniAlt = name + gramm;
    oled.dataset.bild = name;
    const B = oled.width, r = B / 2;
    og.clearRect(0, 0, B, B);
    og.save();
    og.beginPath(); og.arc(r, r, r - 1, 0, 2 * Math.PI); og.clip();
    og.fillStyle = '#18191d'; og.fillRect(0, 0, B, B);
    // Glas: 128 × 64 Punkte hinter der runden Öffnung (Radius 42,4 Punkte)
    const s = r / 42.4, x0 = r - 64 * s, y0 = r - 32 * s;
    og.fillStyle = '#090a0d'; og.fillRect(x0, y0, 128 * s, 64 * s);
    og.fillStyle = '#ecf4ff';
    for (const n of [d.bilder[name], ...(gramm < 0 ? [] : [d.bilder['gramm_' + gramm]])]) {
      const ox = (n % d.spalten) * d.breite, oy = Math.floor(n / d.spalten) * d.hoehe;
      for (let y = 0; y < d.hoehe; y++)
        for (let x = 0; x < d.breite; x++)
          if (punkte[4 * ((oy + y) * roh.width + ox + x)] > 127) og.fillRect(x0 + (d.links + x) * s, y0 + y * s, s * 0.88, s * 0.88);
    }
    og.restore();
  }

  // Tippen
  const flaeche = $('flaeche'), hinweis = $('hinweis');
  const treffer = e => {
    const r = lcd.getBoundingClientRect();
    const x = (e.clientX - r.left) * daten.breite / r.width, y = (e.clientY - r.top) * daten.hoehe / r.height;
    const t = daten.seiten[m.zeigt].tasten.find(t => x >= t.r[0] && x <= t.r[2] + 1 && y >= t.r[1] && y <= t.r[3] + 1);
    return {t, x, y};
  };
  function welle(x, y) {
    const w = document.createElement('i');
    w.className = 'welle';
    w.style.left = 100 * x / daten.breite + '%';
    w.style.top = 100 * y / daten.hoehe + '%';
    flaeche.appendChild(w);
    setTimeout(() => w.remove(), 450);
  }
  function hinweisWeg() { hinweis.classList.add('weg'); }
  lcd.addEventListener('pointerdown', e => {
    if (e.button) return;
    const {x, y} = treffer(e);
    welle(x, y);
  });
  // Gehandelt wird erst beim Klick: Wer über das Display wischt, um zu blättern, drückt nichts
  lcd.addEventListener('click', e => {
    hinweisWeg();
    const {t} = treffer(e);
    if (t) { m.tippe(t); zeichne(); }
  });
  lcd.addEventListener('pointermove', e => { lcd.style.cursor = treffer(e).t ? 'pointer' : 'default'; });

  $('kaffee').addEventListener('click', () => { hinweisWeg(); m.hebel(!m.bezug); zeichne(); });
  $('stoerung').addEventListener('click', () => { hinweisWeg(); m.stoerung(); zeichne(); });
  $('zurueck').addEventListener('click', () => { m = new Maschine(); window.demo.maschine = m; bildAlt = miniAlt = ''; zeichne(); });

  let zuletzt = performance.now();
  setInterval(() => {
    const t = performance.now();
    m.takt(Math.min(1, (t - zuletzt) / 1000));
    zuletzt = t;
    zeichne();
  }, 100);

  // Für die Prüfung im Browser
  window.demo = {maschine: m, daten, zeichne, male};
  zeichne();
  document.body.classList.add('bereit');
}

start().catch(e => { console.error(e); document.body.classList.add('fehlt'); });
})();
