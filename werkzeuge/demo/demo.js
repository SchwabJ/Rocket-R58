/* Demo der Rocket-R58-App: ein kleines Modell der Maschine im Browser. Läuft vor der App, beantwortet ihre Anfragen an
   /api/… und /geraet/… selbst und schickt den Zustand als Ereignisstrom. Ohne Server, ohne fremde Adressen.
   Ausgangswerte: demo-daten.json (aus dem Simulator aufgezeichnet). Gebaut mit werkzeuge/demo/app_bauen.py. */
(() => {
  "use strict";
  const SPEICHER = "r58demo";
  const NICHT = "In der Demo nicht möglich";
  const echtFetch = window.fetch.bind(window);
  const EchteQuelle = window.EventSource;
  const HIER = document.currentScript.src;
  const kopie = x => x === undefined ? x : JSON.parse(JSON.stringify(x));
  const eins = v => Math.round(v * 10) / 10;
  const klemme = (v, lo, hi) => Math.min(hi, Math.max(lo, v));
  const p2 = n => String(n).padStart(2, "0");
  const tagVon = ms => { const d = new Date(ms); return `${d.getFullYear()}-${p2(d.getMonth() + 1)}-${p2(d.getDate())}`; };
  const isoOrt = ms => { const d = new Date(ms); return `${tagVon(ms)}T${p2(d.getHours())}:${p2(d.getMinutes())}:${p2(d.getSeconds())}`; };
  const isoZone = ms => { const o = -new Date(ms).getTimezoneOffset(), a = Math.abs(o); return `${isoOrt(ms)}${o < 0 ? "-" : "+"}${p2(Math.floor(a / 60))}:${p2(a % 60)}`; };
  const app = p => p.startsWith("/api/") || p.startsWith("/geraet/");

  let D = null, S = null, M = null, START = 0;
  const unbekannt = window.__demoUnbekannt = [];

  // ================================================================ Laden
  /** Alle Zeiten der Aufnahme so verschieben, dass sie von jetzt aus gesehen gleich lange her sind. */
  function verschieben(x, ms, tage) {
    if (typeof x === "number") return x > 1.6e12 && x < 2.1e12 ? x + ms : x;
    if (typeof x === "string") {
      if (/^\d{4}-\d\d-\d\dT\d\d:\d\d(:\d\d)?([+-]\d\d:\d\d|Z)?$/.test(x)) {
        const t = Date.parse(x.length === 16 ? x + ":00" : x);
        return Number.isNaN(t) ? x : /[+Z]|-\d\d:\d\d$/.test(x) ? isoZone(t + ms) : isoOrt(t + ms);
      }
      if (/^\d{4}-\d\d-\d\d$/.test(x)) { const d = new Date(x + "T12:00:00"); d.setDate(d.getDate() + tage); return tagVon(d.getTime()); }
      return x;
    }
    if (Array.isArray(x)) return x.map(v => verschieben(v, ms, tage));
    if (x && typeof x === "object") return Object.fromEntries(Object.entries(x).map(([k, v]) => [k, verschieben(v, ms, tage)]));
    return x;
  }

  let geloescht = false;   // nach dem Zurücksetzen schreibt bis zum Neuladen nichts mehr
  function speichern() {
    if (geloescht) return;
    try { localStorage.setItem(SPEICHER, JSON.stringify(S)); } catch { /* ohne Speicher gilt es bis zum Neuladen */ }
  }
  function zuruecksetzen() {
    geloescht = true;
    try {
      for (const k of Object.keys(localStorage)) if (k === SPEICHER || k.startsWith("r58.")) localStorage.removeItem(k);   // nie alles: die Adresse teilen sich mehrere Seiten
    } catch { /* ohne Speicher gibt es nichts zu löschen */ }
    location.hash = "";
    location.reload();
  }

  const bereit = echtFetch(new URL("demo-daten.json", HIER)).then(r => r.json()).then(roh => {
    START = Date.now();
    const ms = START - roh.zustand.ms;
    const tage = Math.round((new Date(tagVon(START)) - new Date(tagVon(roh.zustand.ms))) / 864e5);
    D = verschieben(roh, ms, tage);
    let alt = null;
    try { alt = JSON.parse(localStorage.getItem(SPEICHER)); } catch { /* neu anfangen */ }
    S = alt && alt.v === 1 ? alt : {
      v: 1, regeln: {}, einst: {}, plaene: kopie(D.plaene.plaene), zeitplan: true, abwesend: null, sperre: false,
      rezepte: kopie(D.rezepte.rezepte), aktiv: D.rezepte.aktiv, naechsteId: 1 + Math.max(0, ...D.rezepte.rezepte.map(r => r.id)),
      logbuch: kopie(D.logbuch.eintraege), bezuege: [], naechsteNr: 1 + Math.max(0, ...D.bezuege.bezuege.map(b => b.nr)),
      muehle: kopie(D.muehle), wartung: {}, an: true, pruefen: null,
    };
    // Nach Stunden Pause rücken die gemerkten Bezüge mit, damit sie zu den Ausgangsdaten passen
    if (S.stand && START - S.stand > 6 * 36e5) {
      const d = START - S.stand, t = Math.round(d / 864e5);
      for (const k of ["logbuch", "bezuege", "wartung"]) S[k] = verschieben(S[k], d, t);
      S.stand = START;
    }
    S.stand ||= START;
    S.waage ||= { ...WAAGE };
    speichern();
    maschineStarten();
    setInterval(takt, 250);
  });

  // ================================================================ Einstellungen der Hauptplatine und Regeln
  const EINST = () => Object.fromEntries(D["regel/einstellungen"].einstellungen.map(e => [e.name, e]));
  let einstWerk = null;
  const einst = name => { einstWerk ||= EINST(); return S.einst[name] ?? einstWerk[name]?.wert; };
  const regel = id => id in S.regeln ? S.regeln[id] : D.regeln[id];
  const regeln = () => ({ ...D.regeln, ...S.regeln });
  // Was von außen kommt (Sicherung aus einer Datei, Regeln, Pläne), prüft das Modell wie der ESP: nur bekannte Namen und gültige Werte
  const UHRZEIT = /^([01]\d|2[0-3]):[0-5]\d$/;
  const zoneGut = z => { try { new Intl.DateTimeFormat("de", { timeZone: z }); return /^[\w/+-]{1,40}$/.test(z); } catch { return false; } };
  const regelGut = (id, w) => {
    const r = D.vertrag.regeln.find(x => x.id === id);
    if (!r) return false;
    if (w === null) return r.standard === null || D.regeln[id] === null;
    if (id === "uhr.zone") return typeof w === "string" && zoneGut(w);
    if (r.bereich) return Number.isFinite(w) && w >= r.bereich[0] && w <= r.bereich[1];
    if (r.werte) return r.werte.some(x => (x?.wert ?? x) === w);
    return UHRZEIT.test(w);
  };
  const regelnGut = o => !!o && typeof o === "object" && Object.entries(o).every(([id, w]) => regelGut(id, w));
  const planGut = p => !!p && typeof p === "object" && (p.id == null || p.id === "" || /^[\w-]{1,24}$/.test(p.id)) && typeof p.name === "string" && p.name.length <= 40 && !/[<>]/.test(p.name)
    && Array.isArray(p.tage) && p.tage.every(x => Number.isInteger(x) && x >= 1 && x <= 7) && ["bereit_um", "ein_um"].includes(p.art) && UHRZEIT.test(p.zeit)
    && (p.aus == null || p.aus === "" || UHRZEIT.test(p.aus)) && (p.modus == null || /^[a-z_]{1,16}$/.test(p.modus));
  const FELDER_P = ["id", "name", "tage", "art", "zeit", "aus", "modus", "aktiv"];
  const planRein = (p, i) => ({ ...Object.fromEntries(FELDER_P.filter(f => f in p).map(f => [f, p[f]])), id: p.id || `p${Date.now()}${i}`, aktiv: !!p.aktiv });
  const plaeneGut = l => Array.isArray(l) && l.length <= 32 && l.every(planGut);
  const UNGUELTIG = [400, { fehler: "Ungültiger Wert", code: "ungueltig" }];
  const sollK = () => einst("soll_kaffee") / 100;
  const sollD = () => einst("soll_dampf") / 100;

  // ================================================================ Maschine
  const DURCH_KALT = 20, DURCH_WARM = 10;   // Sekunden Durchwärmen, in der Demo im Zeitraffer
  function maschineStarten() {
    M = {
      nr: S.an ? 5 : 3, k: S.an ? sollK() - 4 : 68, d: S.an ? sollD() - 7 : 80, gruppe: null, gruppeVon: DURCH_WARM, bereitSeit: null,
      einSeit: S.an ? START - 6 * 60000 : null, kalt: false, teil: 0, bezug: null, fehler: {}, verlaufFehler: [], laufend: [], absichtNr: 0,
      aus: {}, lern: null, lernStand: kopie(D["platine/lernen"]), ereignisse: kopie(D["regel/ereignisse"].ereignisse), ereignisNr: D["regel/ereignisse"].anzahl,
      journal: kopie(D.journal.eintraege), rahmen: 360, live: [], liveAb: START, erholt: null, kwh: 0, matterAus: 0,
    };
  }
  const dampfAn = () => einst("dampf_an") === 1;
  const ZUSTAND_NAME = ["Start", "Selbsttest", "Einrichtung", "Standby", "Füllen", "Aufheizen", "Bereit", "Bezug", "Spülen", "Entkalken", "Eco", "Service", "Fehler"];
  const MZ = { 3: "standby", 5: "aufheizen", 6: "bereit", 7: "bezug", 11: "standby", 12: "fehler" };

  function journal(art, text) {
    const e = { id: 1 + (M.journal[0]?.id || 0), ms: Date.now(), art, text };
    M.journal.unshift(e);
    M.journal.length = Math.min(M.journal.length, 200);
    senden("journal", e);
  }
  function ereignis(art, a, b, c) {
    M.ereignisse.push({ nr: ++M.ereignisNr, art, laufzeit_ms: Math.round(performance.now()), a, b, c });
    M.ereignisse.splice(0, M.ereignisse.length - 16);
  }
  function zustandSetzen(nr) {
    if (nr === M.nr) return;
    ereignis(1, nr, M.nr, 0);
    journal("zustand", `Zustand ${ZUSTAND_NAME[M.nr]} → ${ZUSTAND_NAME[nr]}`);
    M.nr = nr;
  }
  function einschalten() {
    if (M.nr !== 3) return;
    M.einSeit = Date.now();
    M.kalt = M.k < sollK() - 15;
    M.gruppe = null;
    M.bereitSeit = null;
    S.an = true;
    speichern();
    zustandSetzen(5);
  }
  function standby() {
    if (M.nr === 12) return;
    bezugEnde();
    M.lern && lernAbbruch("Maschine wurde ausgeschaltet");
    M.aus = {};
    M.einSeit = M.bereitSeit = M.gruppe = M.gewogenG = null;   // die gewogene Dosis gilt nicht über den Standby hinaus
    S.an = false;
    waageAus();
    speichern();
    zustandSetzen(3);
  }

  // ---------------------------------------------------------------- Bezug
  function bezugStarten() {
    if (M.bezug) return true;
    if (M.nr === 12 || M.nr === 11) return false;
    if (M.nr === 3) einschalten();
    const vorbr = einst("vorbruehen_an") === 1;
    // Vorbrühen beim Bezugsstart, wie es das Logbuch des Kerns liefert
    const vb = einst("vorbruehen_ms") == null ? {} : { vorbruehen_an: vorbr, vorbruehen_ms: einst("vorbruehen_ms"), vorbruehen_pause_ms: einst("vorbruehen_pause_ms") };
    M.bezug = { vb, hebel: Date.now(), pumpe: vorbr ? einst("vorbruehen_ms") / 1000 : 0, pause: vorbr ? einst("vorbruehen_pause_ms") / 1000 : 0,
      vorher: M.nr, k0: M.k, d0: M.d, min: M.k, kurve: [], naechste: 0, ende: regel("shot.ziel_bis_s"), wahl: waageWahl(), gewogen: S.waage.eingerichtet && (waageMit() || waageWach()), hand: false };
    M.nach = null;
    waageEin();
    zustandSetzen(7);
    leisteZeichnen();
    return true;
  }
  const vorlauf = b => b.pumpe + b.pause;
  const gezaehlt = b => Math.max(0, (Date.now() - b.hebel) / 1000 - vorlauf(b));
  function ziel(rid) {
    const r = S.rezepte.find(x => x.id === rid);
    const von = r?.ziel_von_s ?? regel("shot.ziel_von_s"), bis = r?.ziel_bis_s ?? regel("shot.ziel_bis_s"), warn = regel("shot.warn_ab_s");
    return von == null || bis == null ? null : { von_s: von, bis_s: bis, zu_lang_ab_s: warn != null && warn > bis ? warn : null, rezept_id: r ? r.id : 0 };
  }
  function urteil(z, s) {
    return !z ? null : s < z.von_s ? "kurz" : s <= z.bis_s ? "ziel" : z.zu_lang_ab_s == null || s < z.zu_lang_ab_s ? "lang" : "warnung";
  }
  function bezugEnde() {
    const b = M.bezug;
    if (!b) return;
    M.bezug = null;
    M.waageFrist = Date.now();
    const s = eins(gezaehlt(b));
    if (M.nr === 7) zustandSetzen(b.vorher === 6 ? 6 : 5);
    leisteZeichnen();
    if (s <= (regel("bezugsklassen.geste_bis_s") ?? 1)) return;
    const klasse = s <= regel("bezugsklassen.spuelen_bis_s") ? "spuelen" : s <= regel("bezugsklassen.bezug_bis_s") ? "bezug" : "wasser";
    const rid = S.aktiv || 0, z = ziel(rid);
    // Wie nrz_vorzeitig im Kern: von Hand weit vor dem Zielgewicht beendet, dann sagt die Zeit nichts über das Ziel
    const hand = b.gewogen && !b.beendet && b.wahl.ziel && menge(gezaehlt(b), FLUSS) >= 2 && menge(gezaehlt(b), FLUSS) < .8 * b.wahl.ziel;
    const u = urteil(z, s), wertung = hand && (u === "kurz" || u === "ziel") ? null : u;
    const e = { nr: S.naechsteNr++, start_ms: Math.round(b.hebel + vorlauf(b) * 1000), dauer_s: s, klasse, kaffee_start: Math.round(b.k0), kaffee_min: Math.round(b.min),
      dampf_start: Math.round(b.d0), bewertung: klasse === "bezug" ? wertung : null, erholung_s: null, unter_soll: true, kurve_kaffee: b.kurve, rezept_id: rid };
    S.bezuege.unshift(e);
    S.bezuege.length = Math.min(S.bezuege.length, 60);
    if (klasse === "bezug") {
      S.logbuch.unshift({ nr: e.nr, rezept_id: rid || null, start_ms: e.start_ms, dauer_s: s, kaffee_soll: Math.round(sollK()), dosis_g: null, ausbeute_g: null, mahlgrad: null, notiz: null, bewertung: null, ...b.vb });
      S.logbuch.length = Math.min(S.logbuch.length, 200);
    }
    if (klasse === "bezug" && b.gewogen) M.nach = { nr: e.nr, start_ms: e.start_ms, dauer_s: s, stopp: gezaehlt(b), ab: Date.now(), wahl: b.wahl, beendet: b.beendet || null };
    if (klasse === "bezug") M.gewogenG = null;      // verbraucht
    M.erholt = { nr: e.nr, ab: Date.now() };
    speichern();
    journal("bezug", `${klasse === "bezug" ? "Bezug" : klasse === "spuelen" ? "Spülen" : "Wasser"} ${String(s).replace(".", ",")} s`);
    senden("bezug", e);
  }
  const alleBezuege = () => [...S.bezuege, ...D.bezuege.bezuege];

  // ---------------------------------------------------------------- Störungen
  const STOERUNGEN = [12, 1, 4];
  let stoerungNr = 0;
  function stoerung(nr = STOERUNGEN[stoerungNr++ % STOERUNGEN.length]) {
    bezugEnde();
    M.lern && lernAbbruch("Ein Fehler ist aufgetreten");
    M.fehler = { [nr]: { aktiv: true, seit: Date.now(), bis: Date.now() + 12000 } };
    if (nr === 4) M.k = 114;   // über der Abschaltgrenze, kühlt dann ab
    M.verlaufFehler.unshift({ zeit: Math.floor(Date.now() / 1000), nr, art: "gekommen" });
    ereignis(2, nr, 1, 0);
    journal("fehler", `F${p2(nr)} ${D["demo/fehlertexte"][nr]}`);
    M.aus = {};
    M.einSeit = M.bereitSeit = M.gruppe = null;
    zustandSetzen(12);
    location.hash = "#/maschine";
    leisteZeichnen();
  }
  function quittieren(nr) {
    const weg = Object.entries(M.fehler).filter(([n, f]) => (!nr || +n === +nr) && !f.aktiv).map(([n]) => +n);
    for (const n of weg) {
      delete M.fehler[n];
      M.verlaufFehler.unshift({ zeit: Math.floor(Date.now() / 1000), nr: n, art: "quittiert" });
      ereignis(2, n, 0, 0);
    }
    if (M.nr === 12 && !Object.keys(M.fehler).length) { S.an = false; speichern(); zustandSetzen(3); }
    leisteZeichnen();
    return { quittiert: !Object.keys(M.fehler).some(n => !nr || +n === +nr), noch_aktiv: Object.keys(M.fehler).map(Number).filter(n => !nr || n === +nr) };
  }

  // ---------------------------------------------------------------- Anlernen (Auto-PID)
  const LERN = [[3, "ruhe"], [13, "messen"], [15, "rechnen"], [17, "eintragen"], [21, "pruefen"]];
  const LERN_NEU = { kaffee: [{ tempo: 0.59, verzug_s: 8, halten_prozent: 10.4 }, [13500, 270, 60000]], dampf: [{ tempo: 0.42, verzug_s: 4, halten_prozent: 6.2 }, [35000, 900, 84000]] };
  function lernAbbruch(grund) {
    for (const id of M.lern.offen) Object.assign(M.lernStand.kessel.find(k => k.id === id), { stand: "abgebrochen", grund });
    M.lern = null;
  }
  function lernTakt(dt) {
    const l = M.lern;
    if (!l) return;
    l.t += dt;
    if (l.t < LERN[LERN.length - 1][0]) return;
    const id = l.offen.shift(), [modell, pid] = LERN_NEU[id], namen = ["kp", "ki", "kd"].map(n => `${id}_${n}`);
    Object.assign(M.lernStand.kessel.find(k => k.id === id), { stand: "fertig", grund: null, modell, alt: namen.map(einst), wartet: null });
    namen.forEach((n, i) => { S.einst[n] = pid[i]; });
    speichern();
    journal("system", `Regler ${id === "kaffee" ? "Kaffeekessel" : "Dampfkessel"} angelernt`);
    l.t = 0;
    if (!l.offen.length) M.lern = null;
  }
  function lernJson() {
    const l = M.lern;
    return { auto: S.lernAuto ?? M.lernStand.auto, laeuft: l ? { kessel: l.offen[0], schritt: LERN.find(([bis]) => l.t < bis)?.[1] || "pruefen",
      prozent: Math.min(99, Math.floor(l.t / LERN[LERN.length - 1][0] * 100)) } : null, kessel: M.lernStand.kessel };
  }

  // ================================================================ Takt
  let letzter = performance.now(), gesendetAm = 0, liveAm = 0;
  function heizeFlags() {
    const an = [5, 6, 7].includes(M.nr);
    const k = an && M.k < sollK() - .4, d = an && dampfAn() && M.d < sollD() - .6;
    return { an, k, d };
  }
  function takt() {
    const jetzt = performance.now(), dt = Math.min(2, (jetzt - letzter) / 1000);
    letzter = jetzt;
    const t = Date.now(), { an, k: hk, d: hd } = heizeFlags();
    const lern = M.lern ? M.lern.offen[0] : null;
    if (an) {
      const zk = sollK(), zd = dampfAn() ? sollD() : 25;
      const lauf = (ist, soll, tempo, ab) => ist < soll ? Math.min(soll, ist + (soll - ist > 3 ? tempo : tempo / 3) * dt) : Math.max(soll, ist - ab * dt);
      if (M.bezug && t - M.bezug.hebel >= M.bezug.pumpe * 1000) {
        M.k = Math.max(zk - 4, M.k - .16 * dt);
        M.bezug.min = Math.min(M.bezug.min, M.k);
      } else M.k = lauf(M.k, lern === "kaffee" ? zk - 4 + 4 * (M.lern.t % 10) / 10 : zk, 1.3, .4);
      M.d = lauf(M.d, lern === "dampf" ? zd - 5 + 5 * (M.lern.t % 10) / 10 : zd, 1.8, dampfAn() ? .5 : .15);
      M.kwh += ((hk ? 1400 : 60) + (hd ? 1400 : 40)) * dt / 3.6e6 * (hk && hd && einst("heiz_summe_prozent") < 200 ? .5 : 1);
    } else {
      M.k = Math.max(62, M.k - (M.fehler[4]?.aktiv ? 1.8 : .12) * dt);
      M.d = Math.max(70, M.d - .2 * dt);
    }
    if (M.nr === 5 && M.k >= sollK() - .5 && (!dampfAn() || M.d >= sollD() - 1.5)) {
      if (M.gruppe === null) { M.gruppeVon = M.kalt ? DURCH_KALT : DURCH_WARM; M.gruppe = M.gruppeVon; }
      M.gruppe -= dt;
      if (M.gruppe <= 0) { M.gruppe = null; M.bereitSeit = t; zustandSetzen(6); journal("aufheizen", "Bereit"); }
    }
    if (M.nr === 6 && M.k < sollK() - 6) { zustandSetzen(5); M.bereitSeit = null; M.kalt = false; }
    if (M.bezug) {
      const s = gezaehlt(M.bezug);
      while (s >= M.bezug.naechste && M.bezug.kurve.length < 61) { M.bezug.kurve.push(Math.round(M.k)); M.bezug.naechste += 1; }
      M.bezug.beendet = waageSchluss(M.bezug, s);
      if (M.bezug.beendet || s >= Math.min(einst("bezug_max_s") || 120, 75)) bezugEnde();
    }
    if (M.nach && t - M.nach.ab > 4000) nachgetropft();
    if (M.waageFrist && !M.bezug && t - M.waageFrist >= (regel("waage.aus_nach_min") || Infinity) * 60000) waageAus();
    if (M.erholt && M.k >= sollK() - .5) {
      const b = S.bezuege.find(x => x.nr === M.erholt.nr);
      if (b) { b.erholung_s = Math.round((t - M.erholt.ab) / 1000); speichern(); }
      M.erholt = null;
    }
    leisteZeichnen();   // zeichnet nur, wenn sich etwas geändert hat
    for (const [n, f] of Object.entries(M.fehler)) if (f.aktiv && t > f.bis) { f.aktiv = false; journal("fehler", `F${p2(+n)} Ursache weg, bitte quittieren`); leisteZeichnen(); }
    for (const [n, bis] of Object.entries(M.aus)) if (t > bis) delete M.aus[n];
    lernTakt(dt);
    for (const a of M.laufend) if (a.zustand === "ausstehend" && t - a.seit_ms >= 500) ausfuehren(a);
    M.laufend = M.laufend.filter(a => a.zustand === "ausstehend" || t - a.seit_ms < 5000);
    if (t - liveAm >= 1000) {
      liveAm = t;
      M.live.push({ t, v: verlaufWerte() });
      if (M.live.length > 3600) M.live.shift();
    }
    M.rahmen += 3;
    if (t - gesendetAm >= 500) { gesendetAm = t; senden("zustand", zustand()); }
  }

  const amSoll = (ist, soll) => ist >= soll - .6;
  function verlaufWerte() {
    const { an, k, d } = heizeFlags();
    return { "kessel.kaffee.ist": M.fehler[1] ? null : eins(M.k), "kessel.dampf.ist": eins(M.d), "kessel.kaffee.soll": sollK(), "kessel.dampf.soll": sollD(),
      "kessel.kaffee.heizt": k, "kessel.dampf.heizt": d, "kessel.kaffee.am_soll": an && amSoll(M.k, sollK()), "kessel.dampf.am_soll": an && amSoll(M.d, sollD()) };
  }

  // ================================================================ Zeitplan, Wartung, Energie
  const WT = ["So", "Mo", "Di", "Mi", "Do", "Fr", "Sa"];
  const um = (tag, hm) => { const [h, m] = String(hm).split(":").map(Number), d = new Date(tag); d.setHours(h, m, 0, 0); return d.getTime(); };
  const hm = ms => `${p2(new Date(ms).getHours())}:${p2(new Date(ms).getMinutes())}`;
  function naechster() {
    if (!S.zeitplan) return null;
    const jetzt = Date.now(), ab = S.abwesend ? um(Date.parse(String(S.abwesend).slice(0, 10) + "T12:00"), "23:59") : 0;
    const alle = [];
    for (let i = 0; i < 40; i++) {
      const tag = new Date(jetzt); tag.setDate(tag.getDate() + i); tag.setHours(12, 0, 0, 0);
      const wt = (tag.getDay() + 6) % 7 + 1;
      for (const p of S.plaene) {
        if (!p.aktiv || !(p.tage || []).includes(wt)) continue;
        const ein = p.art === "bereit_um" ? um(tag, p.zeit) - 32 * 60000 : um(tag, p.zeit);
        if (ein > jetzt && ein > ab) alle.push({ art: "ein", ms: ein, p, bereit: p.art === "bereit_um" ? p.zeit : null });
        if (p.aus) { const aus = um(tag, p.aus); if (aus > jetzt && aus > ab) alle.push({ art: "standby", ms: aus, p, bereit: null }); }
      }
      if (alle.length) break;
    }
    return alle.sort((a, b) => a.ms - b.ms)[0] || null;
  }
  function plaene() {
    const n = naechster();
    return { ...D.plaene, aktiv: S.zeitplan, abwesend_bis: S.abwesend, plaene: S.plaene, naechste: n && { art: n.art, ms: n.ms, plan: n.p.id, aktiv: true, grund: null,
      text: `${WT[new Date(n.ms).getDay()]} ${hm(n.ms)} ${n.art === "ein" ? "ein" : "Standby"}${n.bereit ? ` (bereit ${n.bereit})` : ""}`, modus: n.p.modus, hinweis: null, abwesend_bis: S.abwesend } };
  }
  function wartung() {
    const neu = S.bezuege.filter(b => b.klasse === "bezug").length;
    const l = D.wartung.wartungen.map(w => {
      const intervall = regel(w.regel) ?? null, erledigt = S.wartung[w.art];
      const seit = w.grundlage === "bezuege" ? erledigt ? S.bezuege.filter(b => b.klasse === "bezug" && b.start_ms > erledigt).length : w.seit + neu : erledigt ? 0 : w.seit;
      const faellig = intervall ? seit >= intervall : null;
      return { ...w, intervall, seit, faellig, letzte_ms: erledigt || w.letzte_ms };
    });
    const f = l.filter(w => w.faellig);
    return { faellig: f.length > 0, meldung: f.length ? `${f.map(w => w.label).join(", ")} fällig` : null, wartungen: l };
  }
  function energie() {
    const e = D.energie, preis = regel("energie.preis_ct_kwh") ?? null, { k, d } = heizeFlags();
    const plus = v => v == null ? v : Math.round((v + M.kwh) * 100) / 100;
    const monat = plus(e.monat_kwh);
    return { ...e, leistung_w: k && d && einst("heiz_summe_prozent") >= 200 ? 2800 : k || d ? 1400 : M.nr === 3 ? 4 : 110, heute_kwh: plus(e.heute_kwh),
      woche_kwh: plus(e.woche_kwh), monat_kwh: monat, preis_ct_kwh: preis, kosten_monat_eur: preis == null || monat == null ? null : Math.round(monat * preis) / 100 };
  }
  function tage() {
    const heute = tagVon(Date.now()), l = kopie(D.tage.tage);
    let h = l.find(x => x.datum === heute);
    if (!h) l.unshift(h = { datum: heute, bezuege: 0, spuelen: 0, reinigung: 0, kaffee_g: null, laufzeit_min: 0, bereit_min: 0, aufheizungen: 1, aufwaermzeit_min: 9, energie_kwh: 0 });
    const neu = S.bezuege.filter(b => tagVon(b.start_ms) === heute);
    h.bezuege += neu.filter(b => b.klasse === "bezug").length;
    h.spuelen += neu.filter(b => b.klasse === "spuelen").length;
    h.energie_kwh = Math.round((h.energie_kwh + M.kwh) * 100) / 100;
    return { tage: l };
  }
  function verlauf(bereich) {
    const lang = bereich === "48h", tpl = D[`verlauf/${lang ? "48h" : "1h"}`], schritt = tpl.schritt_ms;
    const namen = Object.keys(tpl.reihen), n = tpl.reihen[namen[0]].length, ende = Date.now(), start = ende - n * schritt;
    const reihen = Object.fromEntries(namen.map(k => [k, new Array(n)]));
    let j = 0;
    for (let i = 0; i < n; i++) {
      const t = start + i * schritt;
      let v = null;
      if (t >= M.liveAb && M.live.length) { while (j < M.live.length - 1 && M.live[j + 1].t <= t) j++; v = M.live[j].v; }
      const a = v ? 0 : klemme(Math.floor((t - tpl.start_ms) / schritt), 0, n - 1);
      for (const k of namen) reihen[k][i] = v ? v[k] ?? null : tpl.reihen[k][a];
    }
    return { ...tpl, start_ms: start, reihen };
  }

  // ================================================================ Zustand
  function regelBlock() {
    const basis = D.zustand.regel, { an, k, d } = heizeFlags(), b = M.bezug, t = Date.now();
    const beide = einst("heiz_summe_prozent") >= 200, wechsel = Math.floor(t / 2000) % 2;
    const ssrK = M.nr === 11 ? !!M.aus.ssr_kaffee : k && (beide || !d || wechsel === 0), ssrD = M.nr === 11 ? !!M.aus.ssr_dampf : d && (beide || !k || wechsel === 1);
    const pumpe = M.nr === 11 ? !!M.aus.pumpe : !!b && ((t - b.hebel) / 1000 < b.pumpe || (t - b.hebel) / 1000 >= vorlauf(b));
    return { ...basis, zustand: { nr: M.nr, text: ZUSTAND_NAME[M.nr] }, flags: { ...basis.flags, service: M.nr === 11 },
      stm32: { ...basis.stm32 }, zaehler: { ...basis.zaehler, rahmen_gut: M.rahmen, status: M.rahmen },
      temperatur: { kaffee: M.fehler[1] ? null : eins(M.k), dampf: eins(M.d), ntc3: null, platine: null },
      soll_wirksam: { kaffee: sollK(), dampf: sollD() },
      stell_prozent: { kaffee: !an ? 0 : k ? 100 : 11 + (t / 3000 % 3 | 0), dampf: !an || !dampfAn() ? 0 : d ? 100 : 7 + (t / 4000 % 2 | 0) },
      ausgaenge: { ...basis.ausgaenge, pumpe, ssr_kaffee: ssrK, ssr_dampf: ssrD, fuellventil: !!M.aus.ventil_kessel, festwasser: !!M.aus.ventil_netz },
      eingaenge: { ...basis.eingaenge, hebel: !!b }, netz: basis.netz,
      bezug: { dauer_s: b ? eins(gezaehlt(b)) : 0, ml: 0, gramm: null }, waage: waageLive(),
      fehler: Object.entries(M.fehler).map(([n, f]) => ({ nr: +n, text: D["demo/fehlertexte"][n], aktiv: f.aktiv, verriegelt: true })) };
  }

  function zustand() {
    const t = Date.now(), z = kopie(D.zustand), { an, k: hk, d: hd } = heizeFlags(), b = M.bezug;
    const mz = MZ[M.nr] || "standby";
    const phase = !an ? "aus" : M.nr === 6 || (M.nr === 7 && M.bezug?.vorher === 6) ? "bereit" : M.gruppe !== null ? "gruppe" : "aufheizen";
    const rest = M.gruppe !== null ? Math.ceil(M.gruppe) : phase === "aufheizen" ? Math.ceil(Math.max(sollK() - M.k, 0) / 1.3 + DURCH_WARM) : 0;
    const fortschritt = !an ? null : phase === "bereit" ? 1 : M.gruppe !== null ? .6 + .4 * (1 - M.gruppe / M.gruppeVon) : .6 * klemme((M.k - 25) / (sollK() - 25), 0, 1);
    const liste = alleBezuege(), letzte = liste[0], shots = liste.filter(x => x.klasse === "bezug"), heute = tagVon(t);
    const neu = S.bezuege.filter(x => x.klasse === "bezug"), basis = z.werte;
    const n = naechster(), fnr = Object.keys(M.fehler).map(Number)[0] || 0;
    const w = (id, wert) => { z.werte[id] = { ...(z.werte[id] || { herkunft: "abgeleitet" }), wert, status: "belegt", ms: t }; };
    w("maschine.zustand", mz); w("maschine.standby", mz === "standby"); w("maschine.laufzeit_s", M.einSeit ? Math.round((t - M.einSeit) / 1000) : null);
    w("maschine.wasser_niedrig", !!M.fehler[12]);
    for (const [art, ist, soll, heizt] of [["kaffee", M.k, sollK(), hk], ["dampf", M.d, sollD(), hd]]) {
      w(`kessel.${art}.ist`, M.fehler[1] && art === "kaffee" ? null : eins(ist)); w(`kessel.${art}.soll`, soll); w(`kessel.${art}.heizt`, heizt);
      w(`kessel.${art}.am_soll`, an && amSoll(ist, soll)); w(`kessel.${art}.am_soll_seit`, an && amSoll(ist, soll) ? isoOrt(M.bereitSeit || t) : null);
    }
    w("kessel.dampf.an", dampfAn());
    w("eco.einstellung", einst("eco_an") === 1); w("eco.an", einst("eco_an") === 1);
    w("bezug.laeuft", !!b); w("bezug.dauer_s", b ? eins(gezaehlt(b)) : 0);
    w("bezug.heute", (D.tage.tage.find(x => x.datum === heute)?.bezuege || 0) + neu.filter(x => tagVon(x.start_ms) === heute).length);
    w("bezug.woche", (basis["bezug.woche"]?.wert || 0) + neu.length); w("bezug.gesamt", (basis["bezug.gesamt"]?.wert || 0) + neu.length);
    w("bezug.letzter", letzte ? { nr: letzte.nr, start_ms: letzte.start_ms, dauer_s: letzte.dauer_s, klasse: letzte.klasse, kaffee_start: letzte.kaffee_start,
      kaffee_min: letzte.kaffee_min, bewertung: letzte.bewertung, erholung_s: letzte.erholung_s, unter_soll: letzte.unter_soll } : null);
    w("bezug.letzter.urteil", letzte?.bewertung ?? null); w("bezug.letzter.erholung_s", letzte?.erholung_s ?? null);
    w("bezug.letzte", shots.slice(0, 5).reverse().map(x => ({ dauer_s: x.dauer_s, urteil: x.bewertung })));
    w("bezug.schnitt_s", shots.length ? eins(shots.slice(0, 10).reduce((a, x) => a + x.dauer_s, 0) / Math.min(10, shots.length)) : null);
    w("bereitschaft.phase", phase); w("bereitschaft.rest_s", an ? rest : null); w("bereitschaft.noch_min", phase === "aufheizen" ? Math.max(1, Math.round(rest / 60)) : null);
    w("bereitschaft.fortschritt", fortschritt); w("bereitschaft.teilung", .6); w("bereitschaft.bereit_seit", M.bereitSeit ? isoOrt(M.bereitSeit) : null);
    w("plan.naechster", n && { ms: n.ms, art: n.art, zeit: hm(n.ms), bereit_um: n.bereit, plan: n.p.id, name: n.p.name });
    w("fehler.nummer", fnr); w("fehler.seit", fnr ? isoOrt(M.fehler[fnr].seit) : null); w("fehler.text", fnr ? D["demo/fehlertexte"][fnr] : null);
    w("netz.leistung_w", energie().leistung_w); w("netz.energie_heute_kwh", energie().heute_kwh);
    w("box.gesperrt", S.sperre);
    const wa = wartung();
    w("wartung.faellig", wa.faellig); w("wartung.rueckspuelen.seit", wa.wartungen.find(x => x.art === "rueckspuelen")?.seit ?? null);
    z.ms = t; z.zeit = isoZone(t); z.laufend = M.laufend; z.meldungen = [];
    z.shot_ziel = { jetzt: ziel(S.aktiv || 0), letzter: letzte ? ziel(letzte.rezept_id ?? S.aktiv ?? 0) : null };
    z.matter = { gekoppelt: false, controller: 0 };
    z.regel = regelBlock();
    const a = z.absichten;
    Object.assign(a.ein, { verfuegbar: M.nr === 3, grund: M.nr === 3 ? null : M.nr === 12 ? "Fehler aktiv" : "läuft schon" });
    Object.assign(a.standby, { verfuegbar: M.nr !== 3 && M.nr !== 12, grund: M.nr === 3 ? "Maschine aus" : null });
    a.sperre.aktuell = S.sperre; a.abwesend_bis.aktuell = S.abwesend; a.zeitplan_aktiv.aktuell = S.zeitplan;
    return z;
  }

  // ================================================================ Absichten
  function ausfuehren(a) {
    const w = a.wert;
    a.zustand = "erledigt";
    a.seit_ms = Date.now();
    switch (a.art) {
      case "ein": einschalten(); break;
      case "standby": standby(); break;
      case "soll_kaffee": case "soll_dampf": S.einst[a.art] = Math.round(w * 100); break;
      case "dampfkessel": S.einst.dampf_an = w ? 1 : 0; break;
      case "eco": S.einst.eco_an = w ? 1 : 0; break;
      case "sperre": S.sperre = !!w; break;
      case "zeitplan_aktiv": S.zeitplan = !!w; break;
      case "abwesend_bis": S.abwesend = w || null; break;
      case "wartung_erledigt": S.wartung[w] = Date.now(); break;
    }
    speichern();
    senden("absicht", a);
    gesendetAm = 0;
  }
  function absicht(k) {
    const art = k?.art, def = D.vertrag.absichten.find(x => x.art === art);
    if (!def) return [400, { fehler: "unbekannte Absicht", code: "unbekannt" }];
    if (["freigabe", "bootschutz_zuruecksetzen"].includes(art)) return nicht();
    if (art === "ein" && M.nr === 12) return [409, { fehler: "Fehler aktiv", code: "nicht_moeglich" }];
    if (art === "soll_kaffee" || art === "soll_dampf") {
      const b = D.zustand.absichten[art].bereich;
      if (!(k.wert >= b[0] && k.wert <= b[1])) return [422, { fehler: "außerhalb der Grenzen", code: "wert_ungueltig" }];
    }
    const a = { id: ++M.absichtNr, art, wert: k.wert ?? null, quelle: "web", zustand: "ausstehend", seit_ms: Date.now(), grund: null };
    M.laufend.push(a);
    gesendetAm = 0;
    return [202, a];
  }

  // ================================================================ Hauptplatine: /regel und /platine
  const nicht = () => [409, { fehler: NICHT, code: "demo" }];
  const GESPERRT = /^(wlan|matter|mqtt|zugang|sim|admin\/(neustart|ota)|platine\/(software|cnp|einrichtung|mini))(\/|$)/;
  const fehlt = was => { unbekannt.push(was); return nicht(); };
  const gut = o => [200, o];
  function regelWeg(m, p, k) {
    if (m === "GET") {
      if (p === "") return gut(regelBlock());
      if (p === "einstellungen") return gut({ ...D["regel/einstellungen"], einstellungen: D["regel/einstellungen"].einstellungen.map(e => e.gelesen ? { ...e, wert: einst(e.name) } : e) });
      if (p === "roh") {
        const { k: hk, d: hd } = heizeFlags(), lern = M.lern?.offen[0];
        const pid = (name, ist, soll, an, t) => ({ p: eins(klemme((soll - ist) * einst(`${name}_kp`) / 1000, -100, 100)), i: an ? (name === "kaffee" ? 9.8 : 6.4) : 0,
          d: eins(an ? Math.sin(t) * (lern === name ? 8 : 1.2) - (ist < soll - 1 ? 9 : 0) : 0), vor: M.bezug && name === "kaffee" ? einst("vorsteuerung_prozent") : 0 });
        const an = heizeFlags().an, t = Date.now() / 2500;
        const ohm = g => Math.round(47000 * Math.exp(3950 * (1 / (g + 273.15) - 1 / 298.15)));
        return gut({ ...D["regel/roh"], r_ntc_ohm: [ohm(M.k), ohm(M.d), 4294967295], hebel_roh: M.bezug ? 1 : 0, strom_ma: hk || hd ? 5600 : 400,
          pid: { kaffee: pid("kaffee", M.k, sollK(), an, t), dampf: pid("dampf", M.d, sollD(), an && dampfAn(), t + 2) } });
      }
      if (p === "diagnose") return gut(D["regel/diagnose"]);
      if (p === "ereignisse") return gut({ anzahl: M.ereignisNr, ereignisse: M.ereignisse });
      if (p === "bezug_plus") return gut(D["regel/bezug_plus"]);
      return [404, { fehler: "keine Ersatzplatine", code: "pfad" }];
    }
    if (m === "PUT" && p.startsWith("einstellungen/")) {
      const name = p.slice(14), e = D["regel/einstellungen"].einstellungen.find(x => x.name === name), v = k?.wert;
      if (!e) return [404, { fehler: "Einstellung unbekannt", code: "nicht_gefunden" }];
      if (!(Number.isInteger(v) && v >= e.min && v <= e.max)) return [422, { fehler: "Wert außerhalb der Grenzen", code: "grenze" }];
      if (e.sicher && M.nr !== 3) return [409, { fehler: "Nur im Standby änderbar", code: "nicht_standby" }];
      S.einst[name] = v;
      speichern();
      return gut({ ok: true, name, wert: v, min: e.min, max: e.max, einheit: e.einheit });
    }
    if (m === "POST" && p === "befehl") {
      const b = k?.befehl;
      if (b === "ein") einschalten();
      else if (b === "standby") standby();
      else if (b === "eco") S.einst.eco_an = k.an === false ? 0 : 1;
      else if (b === "quittieren") { if (!quittieren(k.fehler).quittiert) return [409, { fehler: "Die Ursache besteht noch.", ergebnis: "Ursache besteht noch" }]; }
      else if (b === "abbruch") M.lern && lernAbbruch("Abgebrochen");
      else if (b === "bezug_stop") bezugEnde();
      else if (b === "neustart") { if (M.nr !== 3) return [409, { fehler: "Nur im Standby", ergebnis: "falscher Zustand" }]; ereignis(1, 3, 0, 0); }
      else if (b === "werkseinstellung") return nicht();
      else return fehlt(`befehl ${b}`);
      gesendetAm = 0;
      return gut({ ok: true });
    }
    return fehlt(`${m} regel/${p}`);
  }

  function platineWeg(m, p, k) {
    if (p === "fehler" && m === "GET") {
      return gut({ verlauf: M.verlaufFehler, fehler: D["platine/fehler"].fehler.map(f => {
        const x = M.fehler[f.nr], v = M.verlaufFehler.filter(e => e.nr === f.nr && e.art === "gekommen");
        return { ...f, zustand: x ? x.aktiv ? "aktiv" : "verriegelt" : "frei", zuletzt: v[0]?.zeit ?? null, anzahl: v.length };
      }) });
    }
    if (p === "fehler/quittieren") return gut(quittieren(k?.nr));
    if (p === "diagnose") {
      const r = regelBlock(), d = D["platine/diagnose"];
      return gut({ ...d, laufzeit_s: d.laufzeit_s + Math.round((Date.now() - START) / 1000), esp: { ...d.esp, rahmen: M.rahmen }, display: { ...d.display, rahmen: d.display.rahmen + M.rahmen },
        fuehler: d.fuehler.map((f, i) => ({ ...f, grad: M.fehler[1] && i === 0 ? null : eins(i ? M.d : M.k), text: M.fehler[1] && i === 0 ? "offen oder Kurzschluss" : "in Ordnung" })),
        hebel: !!M.bezug, sonde: M.fehler[12] ? { zustand: "trocken", roh: [3890, 3902] } : d.sonde, ausgaenge: { ssr_kaffee: r.ausgaenge.ssr_kaffee, ssr_dampf: r.ausgaenge.ssr_dampf, pumpe: r.ausgaenge.pumpe, ventil_kessel: r.ausgaenge.fuellventil, ventil_netz: r.ausgaenge.festwasser } });
    }
    if (p === "lernen") {
      if (m === "POST") {
        const { aktion, kessel } = k || {};
        if (aktion === "abbrechen") M.lern && lernAbbruch("Abgebrochen");
        else if (aktion === "auto") { S.lernAuto = !!k.an; speichern(); }
        else if (aktion === "starten") {
          if (M.lern) return [409, { fehler: "Das Anlernen läuft schon", code: "laeuft" }];
          if (![5, 6].includes(M.nr)) return [409, { fehler: "Erst die Maschine einschalten", code: "nicht_ein" }];
          M.lern = { offen: kessel === "beide" ? ["kaffee", "dampf"] : [kessel], t: 0 };
        } else if (aktion === "zurueck") {
          for (const x of M.lernStand.kessel.filter(x => (kessel === "beide" || x.id === kessel) && x.alt)) {
            ["kp", "ki", "kd"].forEach((n, i) => { S.einst[`${x.id}_${n}`] = x.alt[i]; });
            Object.assign(x, { stand: "keine", modell: null, alt: null });
          }
          speichern();
        }
      }
      return gut(lernJson());
    }
    if (p === "service" && m === "POST") {
      if (k?.an) { if (M.nr !== 3 && M.nr !== 11) return [409, { fehler: "Nur im Standby", code: "nicht_standby" }]; zustandSetzen(11); }
      else if (M.nr === 11) { M.aus = {}; zustandSetzen(3); }
      gesendetAm = 0;
      return gut({ an: !!k?.an });
    }
    if (p === "service/ausgang" && m === "POST") {
      if (M.nr !== 11) return [409, { fehler: "Erst den Service einschalten", code: "kein_service" }];
      const name = k?.ausgang, heiz = String(name).startsWith("ssr");
      if (k.an && heiz && Math.max(M.k, M.d) >= 90) return [409, { fehler: "Die Kessel sind noch zu heiß, erst unter 90 °C", code: "abgelehnt" }];
      const rest = heiz ? 2000 : 5000;
      if (k.an) M.aus = { [name]: Date.now() + rest }; else delete M.aus[name];
      return gut({ ausgang: name, an: !!k.an, rest_ms: k.an ? rest : 0 });
    }
    if (p === "takt" && m === "POST") return gut({ korrektur: einst("takt_korrektur"), neustart_noetig: false });
    if (m === "GET") {
      const d = D["platine/" + p];
      if (!d) return [404, { fehler: "unbekannter Pfad", code: "pfad" }];
      if (p === "software") return gut({ ...d, update: { moeglich: false, grund: NICHT }, cnp: { eingebaut: true, moeglich: false, grund: NICHT } });
      return gut(d);
    }
    return fehlt(`${m} platine/${p}`);
  }

  // ================================================================ Rezepte und Logbuch
  const FELDER_R = ["kurzname", "bohne", "roester", "roestdatum", "getraenk", "mahlgrad", "notiz", "dosis_g", "ausbeute_g", "ziel_von_s", "ziel_bis_s", "kaffee_soll", "dampf_soll", "ende_art", "ende_s", "siebtraeger"];
  function rezeptPruefen(r) {
    const f = {};
    if (!String(r.kurzname || "").trim()) f.kurzname = "Pflichtfeld";
    if ((r.ziel_von_s == null) !== (r.ziel_bis_s == null)) f.ziel_bis_s = "von und bis gemeinsam angeben";
    else if (r.ziel_von_s != null && r.ziel_von_s >= r.ziel_bis_s) f.ziel_von_s = "„von“ muss kleiner sein als „bis“";
    return f;
  }
  function rezeptListe() {
    return { ...D.rezepte, rezepte: S.rezepte, aktiv: S.aktiv || null, standard: S.standard || null, eintraege_belegt: S.logbuch.length };
  }
  function rezeptWeg(m, p, k) {
    if (p === "" && m === "GET") return gut(rezeptListe());
    if (p === "aktiv" && m === "PUT") { S.aktiv = k?.id || null; speichern(); gesendetAm = 0; return gut({ aktiv: S.aktiv }); }
    if (p === "standard" && m === "PUT") { S.standard = k?.id || null; speichern(); return gut({ standard: S.standard }); }
    const [id, was] = p.split("/");
    if (was === "loeschen") { S.rezepte = S.rezepte.filter(r => r.id !== +id); if (S.aktiv === +id) S.aktiv = null; if (S.standard === +id) S.standard = null; speichern(); return gut({ ok: true }); }
    const alt = id ? S.rezepte.find(r => r.id === +id) : Object.fromEntries([...FELDER_R.map(f => [f, null]), ["bestes_nr", null]]);
    if (!alt) return [404, { fehler: "Rezept nicht gefunden", code: "nicht_gefunden" }];
    const r = { ...alt, ...k };
    const f = rezeptPruefen(r);
    if (Object.keys(f).length) return [400, { fehler: "Rezept ungültig", code: "ungueltig", felder: f }];
    if (!id) { if (S.rezepte.length >= 20) return [409, { fehler: "Höchstens 20 Rezepte", code: "voll" }]; r.id = S.naechsteId++; S.rezepte.push(r); }
    else Object.assign(alt, r);
    speichern();
    return [id ? 200 : 201, r];
  }
  function logbuchWeg(m, p, k, q) {
    if (p === "" && m === "GET") {
      const rz = Number(q.get("rezept")), n = klemme(Number(q.get("anzahl")) || 20, 1, 200);
      return gut({ eintraege: S.logbuch.filter(e => !rz || e.rezept_id === rz).slice(0, n) });
    }
    const [nr, was] = p.split("/"), e = S.logbuch.find(x => x.nr === +nr);
    if (!e) return [404, { fehler: "Eintrag nicht gefunden", code: "nicht_gefunden" }];
    if (was === "bestes") {
      const r = S.rezepte.find(x => x.id === e.rezept_id);
      if (!r) return [409, { fehler: "Eintrag gehört zu keinem Rezept", code: "kein_rezept" }];
      Object.assign(r, { bestes_nr: e.nr, ...Object.fromEntries(["dosis_g", "ausbeute_g", "mahlgrad", "kaffee_soll"].filter(f => e[f] != null).map(f => [f, e[f]])) });
      speichern();
      return gut(r);
    }
    if (was === "kurve") return e.waage?.kurve ? gut(waageKurve(e)) : [404, { fehler: "Keine Kurve", code: "nicht_gefunden" }];
    Object.assign(e, k);
    speichern();
    return gut(e);
  }

  // ================================================================ Waage: eingerichtet, der Kaffee ist ausgedacht
  const WAAGE = { eingerichtet: true, name: "Kaffeewaage", adresse: "192.0.2.30", port: 80, art: "waage", fest: false };   // Beispieladresse (RFC 5737)
  const TROPFEN = 6, ANLAUF = 3, NACH = 1.8;   // Sekunden bis zum ersten Tropfen, bis zum vollen Fluss, Gramm nach dem Stopp
  let waageSuche = 0, waageGefunden = false;
  // Endet der Bezug nach Gewicht, schaltet der Hebel sie ein, das erste Gewicht kommt 1,5 s später. Aus geht sie nach waage.aus_nach_min und mit dem Standby
  const NACH_GEWICHT = ["gewicht", "zuerst", "verhaeltnis"];
  const waageMit = () => NACH_GEWICHT.includes(waageWahl().art);
  const waageEin = () => { if (!waageMit()) return; if (M.waageAus) { M.waageAus = false; M.waageAb = Date.now() + 1500; } M.waageFrist = null; };
  const waageAus = () => { M.waageAus = true; M.waageFrist = null; };
  const waageWach = () => S.waage.eingerichtet && !M.waageAus && Date.now() >= (M.waageAb || 0);
  /** Gramm nach s Sekunden bei vollem Fluss f in g/s */
  const menge = (s, f) => { const t = Math.max(0, s - TROPFEN); return t < ANLAUF ? f * t * t / (2 * ANLAUF) : f * (t - ANLAUF / 2); };
  const nachMenge = (s, stopp, f) => menge(Math.min(s, stopp), f) + (s > stopp ? Math.min(NACH, menge(stopp, f) / 4) * (1 - Math.exp((stopp - s) / .9)) : 0);
  const FLUSS = 1.75;
  /** Was für diesen Bezug gilt: Rezept vor Regel, wie im Kern. Steht beim Hebel fest. */
  /** Gewogene Dosis für den nächsten Kaffee: M.gewogenG, höchstens 30 % neben der eingestellten (dosis_passt in n_waage_kern.c) */
  const dosisSoll = () => S.rezepte.find(x => x.id === S.aktiv)?.dosis_g ?? regel("shot.dosis_doppelt_g");
  const dosisPasst = g => { const s = dosisSoll(); return s ? Math.abs(g - s) <= s * .3 : g >= 5 && g <= 40; };
  function waageWahl() {
    const r = S.rezepte.find(x => x.id === S.aktiv);
    const soll = dosisSoll(), aus = r?.ausbeute_g ?? regel("shot.ausbeute_g"), g = M.gewogenG != null && dosisPasst(M.gewogenG) ? M.gewogenG : null;
    const art = r?.ende_art ?? regel("shot.ende_art");
    return { ...(art === "verhaeltnis" && g != null && aus && soll ? { ziel: eins(aus * g / soll), quelle: "dosis" } : { ziel: aus, quelle: r?.ausbeute_g != null ? "rezept" : "regel" }), dosis: g ?? soll, gemessen: g != null,
      art, artQuelle: r?.ende_art ? "rezept" : "regel", zeit: r?.ende_s ?? r?.ziel_bis_s ?? regel("shot.ende_s"),
      grenze: regel("shot.ende_notgrenze_s") || 0, tropfen: regel("shot.ende_ab") === "tropfen" };
  }
  function waageSchluss(b, s) {
    const w = b.wahl, zeit = w.tropfen && w.grenze && b.gewogen ? s - TROPFEN : s;
    if (b.hand || w.art === "aus") return null;
    if (NACH_GEWICHT.includes(w.art) && b.gewogen && w.ziel && menge(s, FLUSS) + NACH >= w.ziel) return "gewicht";
    if (["zeit", "zuerst"].includes(w.art) && zeit >= w.zeit) return "zeit";
    return w.grenze && s >= w.grenze ? "notgrenze" : null;
  }
  /** Nach dem Nachtropfen kommt das Gewicht an den Eintrag im Logbuch. */
  function nachgetropft() {
    const n = M.nach, e = S.logbuch.find(x => x.nr === n.nr), w = n.wahl, g = eins(nachMenge(n.stopp + 4, n.stopp, FLUSS));
    M.nach = null;
    M.gewogen = { start_ms: n.start_ms, nr: n.nr, dauer_s: n.dauer_s, energie_wh: null, kosten_ct: null, ml: null, netto_g: g, ziel_g: w.ziel, ziel_quelle: w.quelle, stopp: !!n.beendet, ziel_erreicht: !!w.ziel && g >= w.ziel };
    if (!e) return;
    e.waage = { gewicht_g: g, ziel_g: w.ziel, dosis_g: w.dosis, dosis_gewogen: !!w.dosis && !!w.gemessen, verhaeltnis: w.dosis ? Math.round(g / w.dosis * 100) / 100 : null, ende_art: w.art, beendet: n.beendet,
      hinweis: n.beendet === "zeit" && w.ziel && g < w.ziel * .9 ? "groeber" : null, gewicht_zaehlt_nicht: null, fluss_gs: FLUSS, bezug_s: n.dauer_s, tropfen_s: TROPFEN, hebel_s: null, kurve: true };
    if (n.beendet) S.waage.gelernt = (S.waage.gelernt || 0) + 1;
    speichern();
  }
  function waageKurve(e) {
    const vor = e.vorbruehen_an ? (e.vorbruehen_ms + e.vorbruehen_pause_ms) / 1000 : 0, s = e.dauer_s, ziel = e.waage.gewicht_g - NACH;
    const f = Math.max(0, ziel) / (menge(s, 1) || 1);
    return { nr: e.nr, abstand_s: .5, gewicht_g: Array.from({ length: Math.round((vor + s + 4) * 2) }, (_, i) => eins(nachMenge(i / 2 - vor, s, f))) };
  }
  function waageLive() {
    const b = M.bezug, n = M.nach, w = b?.wahl || n?.wahl || waageWahl(), da = waageWach();
    const g = !da ? null : b?.gewogen ? menge(gezaehlt(b), FLUSS) : n ? nachMenge(n.stopp + (Date.now() - n.ab) / 1000, n.stopp, FLUSS) : null;
    const verh = x => x != null && w.dosis ? Math.round(x / w.dosis * 100) / 100 : null, zwei = x => x == null ? null : Math.round(x * 100) / 100;
    const fluss = b && g != null ? FLUSS * klemme((gezaehlt(b) - TROPFEN) / ANLAUF, 0, 1) : null;
    return { quelle: S.waage.eingerichtet ? "funk" : null, beim_bezug: waageMit(), stand: da ? "an" : S.waage.eingerichtet ? "aus" : null, da, gewicht_g: da ? zwei(g ?? 0) : null, bezug: !!b, netto_g: zwei(g), ziel_g: w.ziel, ziel_quelle: w.ziel ? w.quelle : null,
      dosis_g: w.dosis, dosis_gemessen: w.gemessen, verhaeltnis: verh(g), ziel_verhaeltnis: verh(w.ziel), fluss_gs: fluss == null ? null : eins(fluss), stopp_in_s: null,
      ende: { art: w.art, quelle: w.artQuelle, zeit_s: w.zeit, ab: w.tropfen && w.grenze ? "tropfen" : "hebel", tropfen_braucht_notgrenze: w.tropfen && !w.grenze, notgrenze_s: w.grenze || null },
      beenden: w.art !== "aus", von_hand: !!b?.hand, gewicht_zaehlt_nicht: null, vorlauf_g: NACH, gelernt_aus: S.waage.gelernt || 0, stopp_gesendet: false, stopp_abgelehnt: false,
      ziel_erreicht: !!w.ziel && g != null && g >= w.ziel, energie_wh: null, letzter: M.gewogen || null };
  }
  /** Nur im laufenden Bezug: Ziel und Automatik. Immer: Gelerntes löschen. */
  function waageBezug(m, k) {
    if (m === "POST") {
      if (k?.aktion === "lernen_loeschen") { S.waage.gelernt = 0; speichern(); }
      else if (k?.aktion === "dosis") {
        if (M.bezug) return [400, { ok: false, fehler: "Nicht während eines Bezugs" }];
        if (k.g !== null && !dosisPasst(k.g)) return [400, { ok: false, fehler: "Passt nicht zur eingestellten Kaffeemenge" }];
        M.gewogenG = k.g;
      }
      else if (!M.bezug) return [409, { fehler: "Es läuft kein Bezug", code: "kein_bezug" }];
      else if (k?.aktion === "ziel" && k.ziel_g >= 10 && k.ziel_g <= 200) Object.assign(M.bezug.wahl, { ziel: k.ziel_g, quelle: "bezug" });
      else if (k?.aktion === "von_hand") M.bezug.hand = !!k.an;
      else return UNGUELTIG;
      gesendetAm = 0;
    }
    return gut(waageLive());
  }
  function waageStand() {
    const x = S.waage, sucht = Date.now() - waageSuche < 2000;
    const { gelernt, ...rest } = x;
    return { ...rest, verbunden: x.eingerichtet, zustand: x.eingerichtet ? "verbunden" : "aus", modell: x.eingerichtet ? "Demo" : null, fassung: x.eingerichtet ? "1.0" : null, rssi: x.eingerichtet ? -58 : null,
      werte: 0, verworfen: 0, abbrueche: 0, sucht, gefunden: !sucht && waageGefunden ? [WAAGE, { name: "hds", adresse: "192.0.2.31", port: 80, art: "hds" }].map(({ name, adresse, port, art }) => ({ name, adresse, port, art })) : [] };
  }
  function waageWeg(m, k) {
    if (m !== "POST") return gut(waageStand());
    const x = S.waage, a = k?.aktion;
    if (a === "suchen") { waageSuche = Date.now(); waageGefunden = true; return [202, { ok: true }]; }
    if (a === "tara" || a === "an" || a === "aus") {
      if (!x.eingerichtet) return [409, { fehler: "Die Waage ist nicht verbunden", code: "getrennt" }];
      if (a === "aus") waageAus();
      else { if (a === "an") M.waageAus = false; if (a === "an" || M.waageFrist) M.waageFrist = Date.now(); }
      gesendetAm = 0;
      return [202, { ok: true }];
    }
    if (a === "einrichten") {
      const f = [WAAGE, { name: "hds", adresse: "192.0.2.31", art: "hds" }].find(y => y.name === k.name);
      if (!f) return [422, { fehler: "Keine Adresse im eigenen Netz", code: "adresse" }];
      Object.assign(x, WAAGE, { name: f.name, adresse: f.adresse, art: f.art });
      M.waageAus = false;
    } else if (a === "entfernen") Object.assign(x, { eingerichtet: false, name: null, adresse: null, port: null, art: null });
    else return fehlt(`waage ${a}`);
    speichern(); gesendetAm = 0;
    return gut(waageStand());
  }

  // ================================================================ Mühle
  let suche = 0, anlernen = 0, uebernommen = 0;
  function muehleWeg(m, k) {
    const x = S.muehle;
    if (m === "POST") {
      if (k?.aktion === "schalten") { x.an = !!k.an; speichern(); }
      else if (k?.aktion === "suchen") { suche = Date.now(); }
      else if (k?.aktion === "einrichten") { Object.assign(x, { typ: k.typ || x.typ, adresse: k.adresse ?? x.adresse }); x.eingerichtet = !!x.adresse; x.erreichbar = x.eingerichtet; speichern(); }
      else if (k?.aktion === "entfernen") { Object.assign(x, { adresse: "", eingerichtet: false, erreichbar: false, an: false }); speichern(); }
      else if (k?.aktion === "koppeln") return nicht();
      else if (k?.aktion === "anlernen" || k?.aktion === "anlernen_suchen") { anlernen = Date.now(); }
      else if (k?.aktion === "anlernen_abbrechen") { if (anlernStand().zustand !== "findet") anlernen = 0; }
      else if (k?.aktion !== "koppeln_abbrechen") return fehlt(`muehle ${k?.aktion}`);
      return [k.aktion === "einrichten" ? 200 : 202, muehleStand()];
    }
    return gut(muehleStand());
  }
  // Steckdose anlernen: dieselben Schritte wie am Gerät, in ein paar Sekunden
  function anlernStand() {
    const s = (Date.now() - anlernen) / 1000;
    const zustand = !anlernen ? "aus" : s < 2 ? "sucht" : s < 6 ? "gleich" : s < 9 ? "findet" : "fertig";
    return { zustand, fehler: null, rest_s: { sucht: 20, gleich: Math.round(95 - s), findet: Math.round(150 - s) }[zustand] || 0, vorgemerkt: zustand === "findet", art: "", netze: [] };
  }
  function muehleStand() {
    const a = anlernStand();
    if (a.zustand === "fertig" && uebernommen !== anlernen) { Object.assign(S.muehle, { typ: "meross", adresse: "meross.local", schluessel_da: true, eingerichtet: true, erreichbar: true }); uebernommen = anlernen; speichern(); }
    const x = S.muehle, sucht = Date.now() - suche < 2000;
    return { ...x, an: x.eingerichtet ? !!x.an : null, anzeige: !x.eingerichtet ? 0 : x.an ? 2 : 1, sucht,
      gefunden: !sucht && suche ? [{ typ: "shelly", adresse: "muehle.local", kennung: "DEMO01", name: "Mühle" }] : [], anlernen: a };
  }

  // Uhr wie n_uhr.c: aus dem Internet oder von Hand. Gestellt wird nur diese Anzeige (Versatz), nie die Uhr des Browsers
  const uhrzeit = () => {
    const f = Object.fromEntries(new Intl.DateTimeFormat("en-GB", { timeZone: regel("uhr.zone"), hourCycle: "h23", year: "numeric", month: "2-digit", day: "2-digit", hour: "2-digit", minute: "2-digit" })
      .formatToParts(Date.now() + (S.uhr || 0)).map(x => [x.type, x.value]));
    return `${f.year}-${f.month}-${f.day}T${f.hour}:${f.minute}`;
  };
  function uhrWeg(m, k) {
    const manuell = regel("uhr.quelle") === "manuell";
    if (!manuell) S.uhr = 0;
    if (m === "POST") {
      if (!manuell) return [409, { fehler: "Die Uhr kommt aus dem Internet", code: "quelle" }];
      const neu = Date.parse(`${k?.zeit}:00Z`);
      if (!/^20(2[6-9]|3[0-7])-\d\d-\d\dT\d\d:\d\d$/.test(k?.zeit) || !Number.isFinite(neu) || new Date(neu).toISOString().slice(0, 16) !== k.zeit) return [400, { fehler: "Ungültige Zeit (2026 bis 2037)", code: "ungueltig" }];
      S.uhr = (S.uhr || 0) + neu - Date.parse(`${uhrzeit()}:00Z`);
      speichern(); journal("system", "Uhr von Hand gestellt");
    }
    return gut({ quelle: regel("uhr.quelle"), zone: regel("uhr.zone"), gueltig: true, zeit: uhrzeit() });
  }

  // ================================================================ Weiche
  function api(m, pfad, q, k) {
    if (pfad.startsWith("/geraet/")) return nicht();
    const r = pfad.replace(/^\/api\/v1\//, "").replace(/\/$/, "");
    const rest = a => r.slice(a.length).replace(/^\//, "");
    if (r === "wlan/netze") return gut(D["wlan/netze"]);   // POST stößt nur die Suche an, ändert nichts
    if (m !== "GET" && GESPERRT.test(r)) return nicht();
    if (r === "regel/waage") return waageBezug(m, k);
    if (r === "regel" || r.startsWith("regel/")) return regelWeg(m, rest("regel"), k);
    if (r.startsWith("platine/")) return platineWeg(m, rest("platine"), k);
    if (r === "rezepte" || r.startsWith("rezepte/")) return rezeptWeg(m, rest("rezepte"), k);
    if (r === "logbuch" || r.startsWith("logbuch/")) return logbuchWeg(m, rest("logbuch"), k, q);
    if (r === "muehle") return muehleWeg(m, k);
    if (r === "waage") return waageWeg(m, k);
    if (r === "waage/dosis") {            // keine zweite Waage: ohne „gefunden“ blendet die Oberfläche sie aus. Die Siebträger gehen
      const l = S.waage.siebe ||= [], alt = l.find(s => s.id === k?.id);
      if (m === "POST" && k?.aktion === "siebtraeger") {
        const name = k.name ?? alt?.name, g = k.g ?? alt?.leer_g;
        if (!String(name ?? "").trim() || [...name].length > 16) return [422, { fehler: "Name mit 1 bis 16 Zeichen", code: "name" }];
        if (!(g >= 50 && g <= 2000)) return [422, { fehler: "Leergewicht zwischen 50 und 2000 g", code: "g" }];
        if (alt) Object.assign(alt, { name, leer_g: g });
        else if (l.length >= 6) return [409, { fehler: "Mehr Siebträger passen nicht", code: "voll" }];
        else l.push({ id: Math.max(0, ...l.map(s => s.id)) + 1, name, leer_g: g });
        speichern();
      } else if (m === "POST" && k?.aktion === "siebtraeger_loeschen" && alt) { l.splice(l.indexOf(alt), 1); speichern(); }
      else if (m !== "GET") return nicht();
      return gut({ eingerichtet: false, leer_g: l[0]?.leer_g ?? null, sieb: l[0]?.id ?? null, siebtraeger: l });
    }
    if (r === "uhr" && (m === "GET" || m === "POST")) return uhrWeg(m, k);
    if (r === "absicht" && m === "POST") return absicht(k);
    if (r === "marke" && m === "POST") { journal("marke", String(k?.text || "Marke").slice(0, 120)); return gut({ ok: true, ms: Date.now() }); }
    if (r === "regeln" && m === "PUT") { if (!regelnGut(k)) return UNGUELTIG; Object.assign(S.regeln, k); speichern(); journal("regeln", "Regeln geändert"); gesendetAm = 0; return gut(regeln()); }
    if (r === "plaene" && m === "PUT") {
      if (!plaeneGut(k?.plaene)) return UNGUELTIG;
      S.plaene = k.plaene.map(planRein);
      speichern();
      return gut(plaene());
    }
    if (r === "admin/sicherung" && m === "POST") {
      if ((k?.regeln && !regelnGut(k.regeln)) || (k?.plaene?.plaene && !plaeneGut(k.plaene.plaene))) return UNGUELTIG;
      Object.assign(S.regeln, k?.regeln || {});
      if (k?.plaene?.plaene) S.plaene = k.plaene.plaene.map(planRein);
      speichern();
      return gut({ ok: true });
    }
    if (r === "zugang") return gut({ kennwort: false, angemeldet: true });
    if (m !== "GET") return fehlt(`${m} ${r}`);
    switch (r) {
      case "zustand": return gut(zustand());
      case "regeln": return gut(regeln());
      case "vertrag": return gut(D.vertrag);
      case "system": return gut({ ...D.system, n: { ...D.system.n, laufzeit_s: 5400 + Math.round((Date.now() - START) / 1000) } });
      case "bezuege": return gut({ ...D.bezuege, bezuege: alleBezuege().slice(0, Number(q.get("anzahl")) || 50) });
      case "aufheizungen": return gut(D.aufheizungen);
      case "tage": return gut(tage());
      case "energie": return gut(energie());
      case "verlauf": return gut(verlauf(q.get("bereich")));
      case "plaene": return gut(plaene());
      case "wartung": return gut(wartung());
      case "matter": return gut(D.matter);
      case "mqtt": return gut(D.mqtt);
      case "wlan/netze": return gut(D["wlan/netze"]);
      case "journal": return gut({ eintraege: M.journal.slice(0, Number(q.get("anzahl")) || 200) });
      case "admin/sicherung": return gut({ schema: 1, erstellt: isoZone(Date.now()), fw: D.system.n.fw, regeln: regeln(), plaene: { aktiv: S.zeitplan, abwesend_bis: S.abwesend, plaene: S.plaene } });
    }
    return fehlt(`${m} ${r}`);
  }

  window.fetch = async (eingabe, init = {}) => {
    const roh = typeof eingabe === "string" ? eingabe : eingabe.url || String(eingabe);
    const url = new URL(roh, location.href);
    // Die App ruft ihr Gerät mit „/api/…“ auf, nach dem WLAN-Wechsel auch mit voller Adresse
    const pfad = roh.startsWith("/") ? url.pathname : url.pathname.match(/\/(api\/v1|geraet)\/.*/)?.[0];
    if (!pfad || !app(pfad)) return echtFetch(eingabe, init);
    await bereit;
    let k;
    if (typeof init.body === "string") { try { k = JSON.parse(init.body); } catch { k = undefined; } }
    const [status, o] = api((init.method || "GET").toUpperCase(), pfad, url.searchParams, k);
    return new Response(JSON.stringify(o), { status, headers: { "Content-Type": "application/json" } });
  };

  // ================================================================ Ereignisstrom
  const stroeme = new Set();
  function senden(art, d) {
    if (!stroeme.size) return;
    const data = JSON.stringify(d);
    for (const s of stroeme) s.dispatchEvent(new MessageEvent(art, { data }));
  }
  class Strom extends EventTarget {
    constructor(url) {
      super();
      if (!String(url).startsWith("/api/")) return new EchteQuelle(url);
      this.url = url; this.readyState = 0; this.onerror = this.onopen = null;
      bereit.then(() => {
        if (this.readyState === 2) return;
        this.readyState = 1;
        stroeme.add(this);
        this.dispatchEvent(new MessageEvent("zustand", { data: JSON.stringify(zustand()) }));
      });
    }
    close() { this.readyState = 2; stroeme.delete(this); }
  }
  Strom.CONNECTING = 0; Strom.OPEN = 1; Strom.CLOSED = 2;
  window.EventSource = Strom;

  // ================================================================ Schwebende Leiste (gehört nicht zur App)
  const CSS = `
    :host{position:fixed;z-index:15;right:12px;left:12px;bottom:calc(var(--pille-abstand,12px) + var(--pille-hoehe,64px) + 8px);display:flex;justify-content:center;pointer-events:none;
      font:600 14px/1 -apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif}
    .l{pointer-events:auto;display:flex;align-items:center;gap:6px;padding:5px;border-radius:99px;max-width:100%;
      background:color-mix(in srgb,var(--flaeche2,#2c2c2e) 92%,transparent);border:1px solid color-mix(in srgb,var(--text,#fff) 14%,transparent);
      -webkit-backdrop-filter:blur(14px);backdrop-filter:blur(14px);box-shadow:0 8px 24px #0007;color:var(--text,#f5f5f7)}
    button{all:unset;cursor:pointer;box-sizing:border-box;min-height:36px;display:inline-flex;align-items:center;justify-content:center;gap:6px;border-radius:99px;padding:0 13px;
      white-space:nowrap;-webkit-tap-highlight-color:transparent;font:inherit;color:inherit}
    button:focus-visible{outline:2px solid var(--kupfer,#e0a868);outline-offset:1px}
    button:active{transform:scale(.96)}
    .marke{text-transform:uppercase;letter-spacing:.08em;font-size:11px;color:var(--kupfer,#e0a868);padding:0 8px 0 10px;min-width:44px}
    .marke::before{flex:none;content:"";width:7px;height:7px;border-radius:50%;background:currentColor}
    button:disabled{opacity:.4;cursor:default}
    .haupt{background:var(--kupfer,#e0a868);color:var(--grund,#000)}
    .zweit{background:color-mix(in srgb,var(--text,#fff) 10%,transparent)}
    .rund{width:36px;padding:0}
    svg{width:18px;height:18px;fill:none;stroke:currentColor;stroke-width:1.9;stroke-linecap:round;stroke-linejoin:round}
    .zu .b{display:none}
    @media (min-width:900px){:host{left:auto;bottom:20px;right:20px}}
    @media (max-width:419px){:host{left:8px;right:8px}.l{gap:3px;padding:4px}button{padding:0 9px;font-size:13px}.rund{padding:0;width:32px}.marke{min-width:0;padding:0 3px 0 6px;font-size:10px;letter-spacing:.04em;gap:3px}.marke::before{width:6px;height:6px}}
    @media (max-width:359px){.marke{font-size:0;padding:0 3px}button{padding:0 6px;font-size:12px}.rund{width:28px}}
    @media print{:host{display:none}}`;
  let host = null, wurzel = null, offen = true, bild = "";
  function leisteZeichnen() {
    if (!wurzel || !M) return;
    const b = M.bezug, s = b ? (Date.now() - b.hebel) / 1000 : 0;
    const kaffee = !b ? "Kaffee beziehen" : s < vorlauf(b) ? "Vorbrühen …" : `Hebel runter · ${Math.floor(gezaehlt(b))} s`;
    const fehler = Object.values(M.fehler);
    const stoer = !fehler.length ? "Störung zeigen" : fehler.some(f => f.aktiv) ? "Störung läuft …" : "Quittieren";
    const html = `<div class="l${offen ? "" : " zu"}" role="toolbar" aria-label="Demo">
      <button class="marke" data-a="klapp" aria-expanded="${offen}" aria-label="Demo-Leiste ein- oder ausklappen">Demo</button>
      <button class="b haupt" data-a="kaffee"${!b && (M.nr === 11 || M.nr === 12) ? " disabled" : ""}>${kaffee}</button><button class="b zweit" data-a="stoer">${stoer}</button>
      <button class="b zweit rund" data-a="neu" aria-label="Demo zurücksetzen" title="Zurücksetzen"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M4 12a8 8 0 1 0 2.6-5.9"/><path d="M4 4v4.5h4.5"/></svg></button></div>`;
    if (html === bild) return;
    bild = html;
    const vorher = wurzel.activeElement?.dataset.a;
    wurzel.querySelector("div.h").innerHTML = html;
    if (vorher) wurzel.querySelector(`[data-a="${vorher}"]`)?.focus();
  }
  function leiste() {
    // Platz unter dem Inhalt und Meldungen über der Leiste, damit nichts verdeckt bleibt
    const s = document.createElement("style");
    s.textContent = `main#inhalt{padding-bottom:calc(var(--pille-abstand) + var(--pille-hoehe) + 84px)}#toast{bottom:calc(var(--pille-abstand) + var(--pille-hoehe) + 66px)}
      @media (min-width:900px){main#inhalt{padding-bottom:90px}#toast{bottom:80px}}`;
    document.head.appendChild(s);
    host = document.createElement("demo-leiste");
    wurzel = host.attachShadow({ mode: "open" });
    wurzel.innerHTML = `<style>${CSS}</style><div class="h" style="display:contents"></div>`;
    wurzel.addEventListener("click", e => {
      const a = e.target.closest("[data-a]")?.dataset.a;
      if (a === "klapp") offen = !offen;
      else if (a === "kaffee") {
        if (M.bezug) bezugEnde();
        else if (bezugStarten()) location.hash = "#/maschine";
      } else if (a === "stoer") {
        const f = Object.values(M.fehler);
        if (!f.length) stoerung(); else if (f.every(x => !x.aktiv)) quittieren(0); else location.hash = `#/fehler?nr=${Object.keys(M.fehler)[0]}`;
      } else if (a === "neu") { zuruecksetzen(); return; }
      gesendetAm = 0;
      leisteZeichnen();
    });
    document.body.appendChild(host);
    bereit.then(leisteZeichnen);
  }
  document.addEventListener("DOMContentLoaded", leiste);
})();
