// Demo des großen Displays der Rocket R58: ein kleines Modell der Maschine und darüber die Oberfläche.
// Das Modell folgt firmware/original/kern/or_anzeige.c (Seiten und Tasten der Hauptplatine) und
// firmware/n/components/n_kern/src/n_anzeige*.c (Seiten des WLAN-Moduls). Es spricht wie diese in „VPs“: Jedes
// Anzeigeelement aus dem Display-Satz zeigt das Bild zum Wert seiner VP. Kein DOM im Modell, damit node es prüfen kann.
(function () {
'use strict';

// ------------------------------------------------------------------ Seiten
const S = {STANDBY: 1, HAUPT: 2, BEZUG: 3, MENUE: 4, KAFFEE: 5, OHNE_DAMPF: 6, DAMPF: 7, KOPIERT: 8, KOPIEREN: 9, KAL_EIN1: 10,
  SPRACHE: 11, DATUM: 12, WASSER: 13, KAL_AUS1: 18, KAL_EIN2: 19, KAL_AUS2: 20, KAL_LEER: 21, HINWEIS: 24, WLAN: 25, ZUSTAND: 26,
  EINRICHTEN: 27, MUEHLE: 29, ANZEIGEN: 31, GROSS: 32, KLEIN: 33, LED: 34, WARTUNG: 35, SPUELEN: 36, INFO: 37, SPERRE: 38,
  VORBRUEHEN: 50, FUELLZEIT: 54, EINRICHTUNG: 60, ZIEL: 99};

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
const espSeite = s => (s >= 8 && s <= 10) || (s >= 18 && s <= 21) || (s >= 24 && s <= 38) || s === 4;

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
    this.bezug = false; this.bezug_ds = 0; this.shot_ds = 0; this.vorbr_phase = ''; 
    this.bohne = false; this.heiz_s = -99; this.esp_im_bezug = false; this.esp_bezug_ende = -99; this.dauer_ds = 0;
    // Gedächtnis des kleinen Displays (firmware/shot_timer/kern/st_logik.c), Zeiten in s
    this.st = {lage: 'bereit', laeuft: 0, halten_s: 20, im_bezug: false, haelt: false, seit: 0, letzte: 0, logo: 0, kaffee: 0, dampf: 0};
    this.vps = {0x1100: 2, 0x1106: 1, 0x6000: 0, 0x6001: 0};
    this.uhr_versatz = 0;                // ms gegen die Uhr des Browsers
    this.stell = [1, 1, 26, 0, 0];
    this.kalender = false;
    this.esp = {muehle: 1, muehle_ein: 3, muehle_min: 10, muehle_standby: 1, muehle_heiss: false, koppelt: false, gesperrt: false,
      tipps: 0, tipp_s: 0, frage: 0, frage_s: 0, sp: 0, sp_n: 0, sp_zug: false, sp_seit: 0, sp_ende: -99, wechsel: false,
      wartung: [{seit: 23, iv: 50}, {seit: 7, iv: 6}, {seit: 14, iv: 36}]};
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
    if (this.esp.muehle_standby) this.esp.muehle = 1;
    this.folgen();
  }

  // -------------------------------------------------------------- Bedienung von außen
  hebel(oben) {
    if (oben && !this.bezug && this.betrieb() && !this.verriegelt) {
      this.bezug = true;
      this.bezug_ds = this.shot_ds = 0;
      this.vorbr_phase = this.einst.vorbr_an ? 'pumpe' : '';
      this.folgen();
    } else if (!oben && this.bezug) {
      this.bezug = false;
      this.dauer_ds = this.shot_ds;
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
    if (c >= 14 && c <= 23) {             // Datum und Uhrzeit: je Feld + und −, mit Überlauf
      const i = (c - 14) >> 1, min = [1, 1, 0, 0, 0][i], max = [31, 12, 99, 23, 59][i];
      let v = this.stell[i];
      v = c & 1 ? (v > min ? v - 1 : max) : (v < max ? v + 1 : min);
      this.stell[i] = v;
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
      case 13: {
        const u = this.uhr();
        this.stell = [u.getDate(), u.getMonth() + 1, u.getFullYear() % 100, u.getHours(), u.getMinutes()];
        this.gehe(S.DATUM); break;
      }
      case 25: {
        if (this.seite < S.DATUM || this.seite > 17) break;
        const [t, m, j, h, min] = this.stell;
        const neu = new Date(2000 + j, m - 1, Math.min(t, new Date(2000 + j, m, 0).getDate()), h, min);
        this.uhr_versatz = neu - this.jetzt();
        this.gehe(S.MENUE); break;
      }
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
    if (!this.esp) return;
    const e = this.esp;
    const sprache = this.von_gross && vorher === S.SPRACHE && s === S.MENUE;
    this.von_gross = vorher === S.GROSS && s === S.SPRACHE;
    if (!kalSeite(s)) this.kal = null;
    if (s !== S.WARTUNG) e.frage = 0;
    if (sprache) { this.wunsch(S.GROSS); return; }
    if (e.sp) {
      if (s === S.HAUPT) { if (e.sp === 1 || this.zeit - e.sp_ende < 10) this.wunsch(S.SPUELEN); }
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

    if (c >= 150 && c <= 158) { this.wartungTaste(seite, c); return; }
    if (c === 100) { const z = e.wechsel || this.einrichtung ? S.EINRICHTEN : S.WLAN; if (z !== seite) this.wunsch(z); return; }
    if (c === 101) { this.wunsch(seite === S.MENUE ? S.INFO : S.ZUSTAND); return; }
    if (c === 103) { if (seite === S.HAUPT || seite === S.MUEHLE) e.muehle = e.muehle === 2 ? 1 : 2; return; }
    if (c === 102) {
      if (seite >= S.WLAN && seite <= S.ANZEIGEN) this.wunsch(S.MENUE);
      else if (seite >= S.GROSS && seite <= S.LED) this.wunsch(S.ANZEIGEN);
      return;
    }
    if (seite === S.MENUE && c === 111) { this.wunsch(S.ANZEIGEN); return; }
    if (seite === S.ANZEIGEN && c >= 112 && c <= 114) { this.wunsch(S.GROSS + c - 112); return; }
    if (seite >= S.ANZEIGEN && seite <= S.LED && c > 114) { this.anzeigenTaste(seite, c); return; }
    if (seite === S.MENUE && c === 104) { this.wunsch(S.MUEHLE); return; }
    if (seite === S.MUEHLE && c >= 105 && c <= 110) { this.muehleTaste(c); return; }
    if (seite === S.VORBRUEHEN && c >= 160 && c <= 164) { this.vorbrTaste(c); return; }
    if (seite === S.MENUE && c === 26) {
      this.kal = {entwurf: this.woche.map(t => t.map(z => ({an: z.an, t: z.t.slice()}))), tag: 0, feld: 0, ansicht: 'tag'};
      this.feldWaehlen(false); this.kalZeigen(); return;
    }
    if (seite === S.MENUE && c === 44) { if (this.kalender) this.kalender = false; else this.wunsch(S.HINWEIS); return; }
    if (seite === S.HINWEIS && c === 27) { this.kalender = true; this.wunsch(S.MENUE); return; }
    if (kalSeite(seite) && this.kal) { this.kalTaste(seite, c); return; }
    this.unbekannt.push([seite, c]);
  }

  muehleTaste(c) {
    const e = this.esp;
    if (c === 110) e.muehle_standby = e.muehle_standby ? 0 : 1;
    else if (c === 108 || c === 109) {
      const m = e.muehle_min;
      e.muehle_min = Math.min(60, c === 109 ? (Math.floor(m / 5) + 1) * 5 : m > 0 ? Math.floor((m - 1) / 5) * 5 : 0);
    } else e.muehle_ein = c - 104;
  }
  vorbrTaste(c) {
    const E = this.einst;
    if (c === 160) { E.vorbr_an = E.vorbr_an ? 0 : 1; return; }
    const ms = c <= 162, plus = c === 162 || c === 164, k = ms ? 'vorbr_ms' : 'vorbr_pause', ist = E[k];
    const neu = plus ? (Math.floor(ist / 500) + 1) * 500 : Math.floor((ist - 1) / 500) * 500;
    E[k] = Math.max(500, Math.min(ms ? 8000 : 10000, neu));
  }
  anzeigenTaste(seite, c) {
    const R = this.regel;
    const stufen = {115: ['nacht_von', 31, -1], 116: ['nacht_von', 31, 1], 117: ['nacht_bis', 31, -1], 118: ['nacht_bis', 31, 1],
      119: ['hell_tag', 32, -1, 5], 120: ['hell_tag', 32, 1, 5], 121: ['hell_nacht', 32, -1, 5], 122: ['hell_nacht', 32, 1, 5],
      123: ['hell_standby', 32, -1, 5], 124: ['hell_standby', 32, 1, 5], 130: ['mini_halten', 33, -1, 0], 131: ['mini_halten', 33, 1, 0],
      132: ['mini_tag', 33, -1, 0], 133: ['mini_tag', 33, 1, 0], 134: ['mini_nacht', 33, -1, 0], 135: ['mini_nacht', 33, 1, 0]};
    const schalter = {125: ['mini_an', 33], 126: ['mini_timer', 33], 127: ['mini_heizen', 33], 128: ['mini_pumpe', 33],
      129: ['mini_bereit', 33], 136: ['led_an', 34], 140: ['led_aufheizen', 34], 141: ['led_fehler', 34]};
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
        Object.assign(e, {frage: 0, sp: 1, sp_n: 0, sp_zug: false, sp_seit: this.zeit, sp_ende: -99, sp_bewegt: this.zeit});
        this.wunsch(S.SPUELEN);
      } else if (c === 158) { e.frage = 0; this.wunsch(S.MENUE); }
    } else if (seite === S.SPUELEN && c === 158) { e.sp = 0; this.wunsch(S.WARTUNG); }
  }
  spuelZug() {      // Hebel wieder unten
    const e = this.esp;
    if (e.sp !== 1 || !e.sp_zug) return;
    const dauer = this.zeit - e.sp_seit;
    e.sp_zug = false; e.sp_ende = e.sp_bewegt = this.zeit;
    if (dauer > 20) e.sp = 0;
    else if (dauer >= 5 && ++e.sp_n >= 10) { e.sp = 2; e.wartung[0].seit = 0; }
  }

  // -------------------------------------------------------------- Zeit
  takt(dt) {
    this.zeit += dt;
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
      if (E.vorbr_an && this.bezug_ds < 200) {
        const t = this.bezug_ds * 100 - E.vorbr_ms;       // ms seit Ende des Anpumpens
        if (t < 0) { this.vorbr_phase = 'pumpe'; this.shot_ds = 0; }
        else if (t < E.vorbr_pause) { this.vorbr_phase = 'pause'; this.shot_ds = 0; }
      }
      if (this.shot_ds >= 990) { this.shot_ds = 990; this.hebel(false); }
      if (e.sp === 1 && !e.sp_zug) { e.sp_zug = true; e.sp_seit = e.sp_bewegt = this.zeit; }
    }
    if (this.nach_bezug > 0 && !this.bezug) { this.nach_bezug = Math.max(0, this.nach_bezug - dt); if (!this.nach_bezug) this.folgen(); }
    this.miniTakt(dt);
    this.ruhe += dt;
    this.tipp_alter = (this.tipp_alter || 0) + dt;
    if (this.tipp_alter > 1.5) this.tipp = 0;
    if (e.frage && (e.frage_s += dt) >= 6) e.frage = 0;
    if (this.kal && this.kal.ansicht === 'kopiert' && (this.kal.kopiert_s += dt) >= 6) {
      this.kal.ansicht = 'tag'; this.feldWaehlen(false); this.kalZeigen();
    }
    if (e.sp && !e.sp_zug && this.zeit - e.sp_bewegt > 180) e.sp = 0;
    if (e.sp === 2 && this.bezug) e.sp = 0;
    // Tastensperre: zurückholen, sobald Haupt- oder Menüseite steht
    if (e.gesperrt && this.zeigt !== S.SPERRE && this.seiteZumZustand() === S.HAUPT) this.wunsch(S.SPERRE);
    // Zurück zur Seite des Zustands nach 60 s ohne Taste
    const gehalten = e.gesperrt || e.sp || (this.zeigt === S.INFO && e.koppelt) || this.zeigt === S.EINRICHTEN;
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
    [this.stell[0] + 100, this.stell[1] + 100, this.stell[2], this.stell[3] + 100, this.stell[4] + 100]
      .forEach((w, i) => { v[0x1200 + i] = w; });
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
    // Wartung
    const ziffer = z => 1 + z % 10;
    e.wartung.forEach((w, z) => {
      const o = 0x3100 + 10 * z;
      for (let i = 0; i < 10; i++) v[o + i] = 0;
      [...String(w.seit)].reverse().forEach((c, i) => { v[o + i] = ziffer(Number(c)); });
      [...String(w.iv)].forEach((c, i) => { v[o + 3 + i] = ziffer(Number(c)); });
      v[o + 7] = w.seit >= w.iv ? 1 : 0;
      v[o + 8] = e.frage === z + 1 ? 2 : 1;
      v[o + 9] = 2;
    });
    // Rückspülen (Seiten 3 und 36)
    for (let i = 0; i < 10; i++) v[0x3120 + i] = 0;
    if (e.sp) {
      const seit = this.zeit - (e.sp_zug ? e.sp_seit : e.sp_ende);
      const rest = seit < 10 ? Math.ceil(10 - seit) : 0;
      const pause = !e.sp_zug && rest > 0;
      const zwei = (vp, n) => { v[vp] = n >= 10 ? ziffer(Math.floor(n / 10)) : 0; v[vp + 1] = ziffer(n); };
      if (e.sp === 1 && (e.sp_zug || pause)) { v[0x3120] = 2; zwei(0x3121, rest); }
      const rein = Math.min(e.sp_n, 5);
      v[0x3126] = ziffer(rein);
      v[0x3128] = ziffer(e.sp_n - rein);
      v[0x3127] = e.sp_n === 5 && !e.sp_zug ? 1 : 2;
      if (e.sp === 2) v[0x3129] = 3;
      else {
        v[0x3123] = e.sp_zug ? (rest ? 1 : 2) : pause && e.sp_n ? 3 : 1;
        if (pause && e.sp_n) zwei(0x3124, rest);
      }
    }
    // Vorbrühen
    v[0x312A] = E.vorbr_an;
    v[0x312B] = Math.round(E.vorbr_ms / 500);
    v[0x312C] = Math.round(E.vorbr_pause / 500);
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
  // 3. Name des Bildes, das der Chip zeichnet (st_logik_bild)
  mini() {
    this.rahmen();
    const l = this.st, heizt = (l.kaffee ? 4 : 0) | (l.dampf ? 8 : 0), sek = Math.min(99, Math.floor(l.letzte / 10));
    if (l.lage === 'dunkel') return 'aus';
    if (l.lage === 'fehler') return 'fehler';
    if (l.lage === 'vorbruehen') return l.laeuft & 1 ? 'vorbruehen_pumpe' : 'vorbruehen_pause';
    if (l.im_bezug) return `bezug${(l.laeuft & 1) | heizt}_${sek}`;
    if (l.haelt && l.halten_s) return `ende_${sek}`;
    if (l.logo) return 'logo';
    const symbole = (l.laeuft & 1) | heizt;
    if (l.lage === 'service') return 'service';
    if (l.laeuft & 1) return `pumpe${symbole}`;
    return (l.lage === 'heizt' ? 'heizt' : 'bereit') + symbole;
  }
}

if (typeof module !== 'undefined' && module.exports) module.exports = {Maschine, S, STOERUNGEN};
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
  const [daten, seiten, icons, mini] = await Promise.all([
    fetch('daten.json').then(r => { if (!r.ok) throw new Error('daten.json ' + r.status); return r.json(); }),
    bildLaden('seiten.webp'), bildLaden('icons.webp'), bildLaden('mini.png')]);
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
    const teile = seite.el.map(([vp, min, max, x, y, liste]) => {
      const wert = w[vp] !== undefined ? w[vp] : (daten.anfang[vp] || 0);
      return wert >= min && wert <= max ? [daten.listen[liste][wert - min], x, y] : null;
    }).filter(Boolean);
    seite.qr.forEach(q => teile.push([q[3], q[0], q[1]]));
    const stand = nr + ':' + teile.join(';');
    if (stand === bildAlt) return;
    bildAlt = stand;
    const b = seite.bild, W = daten.breite, H = daten.hoehe;
    g.drawImage(seiten, (b % daten.spalten) * W, Math.floor(b / daten.spalten) * H, W, H, 0, 0, W, H);
    for (const [n, x, y] of teile) {
      const [sx, sy, sw, sh] = daten.sprites.slice(4 * n, 4 * n + 4);
      g.drawImage(icons, sx, sy, sw, sh, x, y, sw, sh);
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
    const name = m.mini(), d = daten.mini;
    if (name === miniAlt) return;
    miniAlt = name;
    oled.dataset.bild = name;
    const n = d.bilder[name], B = oled.width, r = B / 2;
    og.clearRect(0, 0, B, B);
    og.save();
    og.beginPath(); og.arc(r, r, r - 1, 0, 2 * Math.PI); og.clip();
    og.fillStyle = '#18191d'; og.fillRect(0, 0, B, B);
    // Glas: 128 × 64 Punkte hinter der runden Öffnung (Radius 42,4 Punkte)
    const s = r / 42.4, x0 = r - 64 * s, y0 = r - 32 * s;
    og.fillStyle = '#090a0d'; og.fillRect(x0, y0, 128 * s, 64 * s);
    og.fillStyle = '#ecf4ff';
    const ox = (n % d.spalten) * d.breite, oy = Math.floor(n / d.spalten) * d.hoehe;
    for (let y = 0; y < d.hoehe; y++)
      for (let x = 0; x < d.breite; x++)
        if (punkte[4 * ((oy + y) * roh.width + ox + x)] > 127) og.fillRect(x0 + (d.links + x) * s, y0 + y * s, s * 0.88, s * 0.88);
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
