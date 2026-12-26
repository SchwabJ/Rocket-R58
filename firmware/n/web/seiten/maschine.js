// Reiter „Maschine“ (Konzept §3.1, Entwurf A_app_start.png): großer Zustand mit Punkt, Temperaturkarte (Kaffee und Dampf
// mit Balken bis Soll), je nach Lage Aufheizen oder Shot, Karte „Letzter Shot“ mit Zielband, Zeile „Zeitplan“ und Ein/Standby. Sollwerte werden nur hier bedient: Antippen der Temperaturkarte öffnet das Blatt „Soll ändern“
// (Kaffee und Dampf, Dampfkessel, ECO, Soll des aktiven Rezepts). Die Einrichtung steht oben als Banner, solange sie offen ist.
// Der Temperaturverlauf liegt nur im Reiter „Verlauf“. Fehler: Titel, Text und was zu tun ist, ohne Knopf.
import { einheit } from "../einheiten.js";
import { S, tZahl, tText, sollBereich, esc, setHTML, zahl, uhr, tagText, w, api, absichtSenden, laufendFuer, ausstehend, toast, aussehen, nieVerbunden, darfSenden, ohneDisplay, abfrageTakt } from "../app.js";
import { breiteVon } from "../diagramm.js";
import { fehlerKarte as regelFehlerKarte, einrichtungKarte, quittierKlick, netzZeile, regel as regelBlock, regelDa, originalDa, zustandNr } from "../regel.js";
import { platineSeiten, fehlerHinweis, fehlerLaden, fehlerMarke } from "../platine_fehlerstand.js";
import { takten } from "../platine.js";
import { halteBinden, haltSchritt } from "../stellen.js";
import { urteilJetzt, zielText } from "../ziel.js";
import { durchUhr } from "../durch.js";
import { muehleLaden, muehleZeile, muehleKlick } from "../muehle.js";
import { shotMitWaage, shotWahl, shotWahlKlick, waageZeile, waageKlick, dosisZeile, dosisKlick } from "../waage.js";
import { t as tr, kernText } from "../sprache.js";
import { I, DREH, URTEIL, farbeUrteil, zielJetzt, zielLetzter, regelHinweis, schalter, blatt, info, mitInfo, nurAnzeige,
  rezeptZeile, rezeptName, zustandPunkt, kesselBlock, shotSaeulen, shotLeiste, sollGross, zeitplanZeile as zeitplanBaustein } from "../ui.js";

const erst = t => t ? t[0].toUpperCase() + t.slice(1) : t;

export default function seite() {
  let el, muehle = null, bezuege = [], rz = null, zielStand, sollBl = null, halteEnde = null, sollArt = "soll_kaffee";
  const stellen = {};                        // „auf Z °C stellen“: art → { id } oder { fehler } (Antwort von POST absicht)
  const aktiv = () => rz?.rezepte?.find(x => x.id === rz.aktiv) || null;
  const timer = [];
  const ziel = {}, entprell = {};          // Sollwert-Ziel während der Eingabe (wird nie als Ist gezeigt)
  let bezugStart = null, bezugKaffeeStart = null;
  let fehlerTakt = null, fehlerStand = "";

  const ms = () => S.zustand?.ms ?? Date.now();
  // Originalplatine: „Fehler“ gilt, sobald die Hauptplatine es meldet, auch wenn der abgeleitete Zustand noch nachhängt
  const zs = () => originalDa() && zustandNr() === 12 ? "fehler" : w("maschine.zustand");
  /** Ohne frischen Stand (ESP schweigt, oder die Hauptplatine liefert keinen STATUS) zeigt die Seite weder „Bereit“ noch alte Messwerte. */
  function keinStand() {
    if (!S.schlaeft && S.empfangen && Date.now() - S.empfangen > 3000) return { titel: tr("Getrennt"), unter: tr("der ESP antwortet nicht") };
    const l = originalDa() ? regelBlock().leitung : null;
    const unter = { still: tr("die Hauptplatine meldet sich nicht"), lader: tr("die Hauptplatine wartet auf Software"),
      update: tr("die Hauptplatine wird aktualisiert"), version: tr("Software von ESP und Hauptplatine passt nicht") }[l];
    return unter ? { titel: tr("Keine Daten"), unter } : null;
  }
  const breit = () => window.innerWidth >= 900;
  function spalte(seite) {
    const b = breiteVon(el);
    if (!breit()) return b - 32;
    return Math.floor((b - 28) * (seite === "l" ? 1.25 : 1) / 2.25) - 32;
  }

  // ---------------------------------------------------------------- Titel
  function naechsterText() {
    const p = w("plan.naechster");
    if (!p) return "";
    const tag = tagText(p.ms, ms());
    if (p.art === "ein") return p.bereit_um ? tr("{a} etwa {b} bereit, schaltet um {c} ein", { a: erst(tag), b: uhr(p.bereit_um), c: uhr(p.zeit) }) : `${erst(tag)} ${tr("{a} ein", { a: uhr(p.zeit) })}`;
    return `${erst(tag)} ${tr("{a} Standby", { a: uhr(p.zeit) })}`;
  }
  /** Unterzeile aus Teilen, die je für sich nie umbrechen (Zahl und Einheit bleiben zusammen); getrennt wird nur an „·“. */
  const teile = l => l.filter(Boolean).map(t => `<span class="nw">${esc(t)}</span>`).join(" · ");
  const durchRest = durchUhr();
  const kuehlt = () => w("bereitschaft.phase") === "kuehlt";   // Soll gesenkt: in Betrieb, aber es wird nicht geheizt
  // Standby in Stufen: Kessel gewollt kühler, „Aufwärmen“ holt die volle Temperatur zurück
  const abgesenkt = () => ["aufheizen", "bereit"].includes(w("maschine.zustand")) && w("leerlauf.phase") === "abgesenkt";
  // Restzeit nur, solange der Timer läuft (Phase „gruppe“); sonst null, damit die Uhr neu ansetzt
  // Heizung pausiert zur Fühlerkontrolle (n_eingriff.c): Dann darf nichts behaupten, dieser Kessel heize
  const pausiert = art => regelBlock()?.eingriffe?.pause?.[art] === true;
  const vorbrueht = () => regelBlock()?.bezug?.vorbrueht === true;   // die Zeit beginnt erst danach (entscheidet N)
  const durchwaermt = () => ["aufheizen", "bereit"].includes(w("maschine.zustand")) && w("bereitschaft.phase") === "gruppe";
  const durchText = () => durchRest(durchwaermt() ? w("bereitschaft.rest_s") ?? null : null, ms());
  function kopf() {
    if (!S.zustand) return `<div class="held"><p class="held-titel">${tr("Verbinde …")}</p></div>`;
    // Keine Karte mit Erklärung (Konzept §2 Grundsatz 6): der Satz, wo der ESP hingehört, steht hinter dem ⓘ der Unterzeile
    if (nieVerbunden()) return `<div class="held"><p class="held-titel" data-z="getrennt">${tr("{a}Getrennt", { a: zustandPunkt("var(--leise)") })}</p><p class="held-unter">${tr("noch keine Daten von der Maschine")}${info(
      tr("Der ESP hat von der Maschine noch nichts gehört. {a} Sobald er dort steckt, stehen hier Temperaturen, Shots und Einschalten.", { a: ohneDisplay() ? tr("Er gehört an CN4 der Hauptplatine.") : tr("Er gehört zwischen Display und Hauptplatine.") }), tr("Getrennt"))}</p></div>`;
    // Nur Startrahmen und N darf nicht antworten: Die Maschine wartet, Werte kommen so nie (leitung.c ohne Sendefreigabe)
    if (wartet()) return `<div class="held"><p class="held-titel" data-z="getrennt">${tr("{a}Wartet", { a: zustandPunkt("var(--leise)") })}</p><p class="held-unter">${tr("die Maschine bekommt keine Antwort")}${info(
      tr("Die Maschine meldet sich und wartet auf eine Antwort vom Display. Der ESP hört sie, darf ihr aber noch nichts senden (keine Sendefreigabe). Temperaturen kommen erst nach der Antwort."), tr("Wartet"))}</p></div>`;
    const ks = keinStand();
    if (ks) return `<div class="held"><p class="held-titel" data-z="getrennt">${zustandPunkt("var(--leise)")}${ks.titel}</p><p class="held-unter">${ks.unter}</p></div>`;
    const z = zs(), lauf = w("maschine.laufzeit_s"), n = w("bezug.heute");
    // Glimmlicht (C) zeigt die Bezüge von heute groß neben dem Dampf (Entwurf C_app_start.png), nicht noch einmal hier
    const heute = n != null && aussehen() !== "C" ? `${tr("heute {n}", { n })} ${n === 1 ? tr("Bezug") : tr("Bezüge")}` : "";
    // Farbe des Zustands (Konzept §4): bereit grün, heizt warm, Fehler rot, Shot Kaffee, Standby und aus gedämpft
    let t, u = "", farbe = "var(--leise)", zk = z || "aus";
    switch (z) {
      case "standby": t = tr("Standby"); u = naechsterText(); break;
      case "eco": t = "ECO"; u = naechsterText(); break;
      case "start": t = tr("Startet"); farbe = "var(--heizt)"; break;
      case "aufheizen": {
        const seitEin = lauf != null ? tr("ein seit {a}", { a: uhr(ms() - lauf * 1000) }) : "";
        if (kuehlt()) { t = tr("Kühlt ab"); farbe = "var(--leise)"; zk = "kuehlt"; u = teile([seitEin]); break; }
        const min = w("bereitschaft.noch_min");   // dieselbe ruhige Zahl wie am Display
        t = tr("Heizt auf"); farbe = "var(--heizt)";
        u = teile([min != null ? tr("Noch etwa {min} min", { min }) : "", lauf != null ? tr("ein seit {a}", { a: uhr(ms() - lauf * 1000) }) : ""]);
        break;
      }
      case "bereit": {
        const seit = w("bereitschaft.bereit_seit");
        t = tr("Bereit"); farbe = "var(--bereit)";
        // Ohne gemeldetes Dampf-Soll zählt für „Bereit“ nur der Kaffeekessel. Misst die Maschine am Dampfkessel noch
        // einen Wert unter dem Soll (am_soll false), heizt er noch; im Band um das Soll meldet sie nur das Soll.
        // Eigene Software misst immer: Bis 1,5 K darunter ist der Kessel auf Temperatur, wie auf der Platine (BEREIT_BAND)
        const di = w("kessel.dampf.ist"), ds = w("kessel.dampf.soll"), misst = S.zustand?.regel?.geraet === "originalplatine";
        const dampfHeizt = w("kessel.dampf.an") === true && !pausiert("dampf") && (misst ? di != null && ds != null && di < ds - 1.5 : w("kessel.dampf.am_soll") === false);
        const warm = w("bereitschaft.phase") === "bereit" ? tr("Durchgewärmt") : "";
        u = teile(dampfHeizt ? [tr("Dampf heizt noch"), seit ? tr("seit {a}", { a: uhr(seit) }) : heute] : [warm, seit ? tr("seit {a}", { a: uhr(seit) }) : "", heute]);
        break;
      }
      case "bezug": t = w("bezug.laeuft") ? tr("Shot läuft") : tr("Bezug"); farbe = "var(--kupfer)"; u = teile([uhr(ms())]); break;
      case "fehler": t = tr("Fehler"); farbe = "var(--rot)"; u = w("fehler.seit") ? teile([tr("seit {a}", { a: uhr(w("fehler.seit")) })]) : ""; break;
      default: t = tr("Aus"); u = naechsterText();
    }
    if (abgesenkt()) { t = tr("Abgesenkt"); farbe = "var(--leise)"; zk = "abgesenkt"; u = lauf != null ? tr("ein seit {a}", { a: uhr(ms() - lauf * 1000) }) : ""; }
    const noch = durchText();
    if (durchwaermt() && !abgesenkt()) { t = tr("Durchwärmen"); farbe = "var(--heizt)"; u = teile([noch || "", lauf != null ? tr("ein seit {a}", { a: uhr(ms() - lauf * 1000) }) : ""]); }
    if (shotFertig() && z !== "fehler") { t = tr("Shot fertig"); farbe = "var(--kupfer)"; zk = "fertig"; u = teile([uhr(shotFertig().start_ms + shotFertig().dauer_s * 1000), heute]); }
    if (u && !u.includes("<span")) u = esc(u);
    return `<div class="held"><p class="held-titel" data-z="${esc(zk)}"${z === "fehler" ? ' style="color:var(--rot)"' : ""}>${zustandPunkt(farbe)}${esc(t)}</p>${u ? `<p class="held-unter">${u}</p>` : ""}</div>`;
  }

  // ---------------------------------------------------------------- Karten
  function fehlerKarte() {
    const nr = w("fehler.nummer");
    const d = (S.vertrag?.fehler || []).find(f => f.nummer === nr) || {};
    const titel = kernText(d.titel || w("fehler.text") || d.text || tr("Fehler {nr}", { nr }));
    const text = kernText(d.titel ? d.text : "");
    const tun = kernText(d.tun || d.hinweis || "");
    // Sichtbar: Titel und was zu tun ist; die Erklärung des Fehlers hinter dem ⓘ am Titel
    return `<div class="karte fehlerkarte"><p class="kartentitel">${text ? mitInfo(titel, text) : esc(titel)}</p>${tun ? `<p class="tun">${esc(tun)}</p>` : ""}</div>`;
  }

  function tempsKarte() {
    // Je Kessel: große Zahl, darunter das Soll und ein dünner Balken bis zum Soll (macht „74 von 93“ sichtbar).
    // Am Soll meldet die Maschine den Sollwert, keine Messung: dann das Soll groß, darunter „am Soll“, Balken voll.
    // Ohne gemeldetes Soll gibt es keinen Balken (kein Ersatzwert).
    const block = (art, name, farbe) => {
      const ist = w(`kessel.${art}.ist`), soll = w(`kessel.${art}.soll`), heizt = w(`kessel.${art}.heizt`) === true && !pausiert(art);
      const heute = art === "dampf" ? w("bezug.heute") : null;   // nur Glimmlicht (C) zeigt das neben dem Dampf
      if (art === "dampf" && w("kessel.dampf.an") === false) return kesselBlock({ art, name, farbe, aus: true, unter: tr("nur Kaffee heizt"), heute });
      const amSoll = w(`kessel.${art}.am_soll`) === true && soll != null;
      const wert = amSoll ? soll : ist;
      const unter = amSoll ? tr("am Soll") : soll != null ? `${tr("Soll")} <b class="nw">${tText(soll)}</b>` : "";
      const a = amSoll ? 1 : soll != null && ist != null ? (ist - 20) / Math.max(1, soll - 20) : null;
      return kesselBlock({ art, name, farbe, heizt, wert, unter, anteil: a, heute });
    };
    const tippbar = darfSenden() ? ` tipp" data-soll-blatt role="button" tabindex="0" aria-haspopup="dialog" aria-label="${tr("Soll ändern")}"` : `"`;
    return `<div class="karte temps${tippbar}>${block("kaffee", tr("Kaffee"), "var(--kupfer)")}${block("dampf", tr("Dampf"), "var(--dampf)")}</div>${netzZeile()}`;
  }

  function aufheizKarte() {
    const ph = w("bereitschaft.phase");
    const f = Math.max(0, Math.min(1, w("bereitschaft.fortschritt") ?? 0));
    let t = w("bereitschaft.teilung");
    if (t == null) t = 0.6;
    t = Math.max(0, Math.min(1, t));
    const titel = ph === "gruppe" ? tr("Aufheizen") : tr("Kessel heizen auf");
    let h = `<div class="karte"><p class="kartentitel">${esc(titel)}</p>`;
    if (t < 0.999) {
      const fk = Math.min(1, f / Math.max(t, 1e-6)), fg = Math.max(0, Math.min(1, (f - t) / Math.max(1 - t, 1e-6)));
      h += `<div class="balken2"><div style="flex:${t.toFixed(3)}"><i style="width:${(fk * 100).toFixed(1)}%;background:var(--heizt)"></i></div><div style="flex:${(1 - t).toFixed(3)}"><i style="width:${(fg * 100).toFixed(1)}%;background:var(--heizt)"></i></div></div>
        <div class="balken2-text"><span style="flex:${t.toFixed(3)}">${tr("Kessel")}</span><span style="flex:${(1 - t).toFixed(3)}">${tr("Durchwärmen")}</span></div>`;
    } else {
      h += `<div class="balken2"><div style="flex:1"><i style="width:${(f * 100).toFixed(1)}%;background:var(--heizt)"></i></div></div>`;
    }
    return h + `</div>`;
  }
  function shotFertig() {
    // Nach dem Shot bleibt das Ergebnis für anzeige.bezug_rueckkehr_s stehen (wie das Shot-Vollbild am Display)
    const b = w("bezug.letzter");
    if (!b || b.klasse !== "bezug" || w("bezug.laeuft") === true) return null;
    const rueck = (S.regeln?.["anzeige.bezug_rueckkehr_s"] ?? 30) * 1000;
    const ende = b.start_ms + b.dauer_s * 1000;
    return ms() - ende < rueck ? b : null;
  }
  function shotKarte() {
    const laeuft = w("bezug.laeuft") === true;
    const b = laeuft ? null : shotFertig();
    let s = laeuft ? (w("bezug.dauer_s") ?? (bezugStart ? (ms() - bezugStart) / 1000 : 0)) : b.dauer_s;
    s = Math.max(0, s);
    // Ohne Ziel: Sekunden ja (gemessen), aber keine Wertung, keine Farbe, kein Zielband. Das Ziel rechnet N (Rezept vor Regel);
    // vor dem Ziel ist ein laufender Shot noch nicht „zu kurz“, die Zahl bleibt dann neutral
    const z = laeuft ? zielJetzt() : zielLetzter(), ziel = !!z, { von_s: von, bis_s: bis, zu_lang_ab_s: warn } = z || {};
    const u = laeuft ? urteilJetzt(s, z) : ziel ? w("bezug.letzter.urteil") : null;
    const farbe = !u || (laeuft && u === "kurz") ? "var(--text)" : farbeUrteil(u);
    const max = Math.max(45, ziel ? (warn ?? bis) + 10 : 0), W = spalte("l") - 32;
    const vor = laeuft && vorbrueht();   // statt „0 Sekunden“
    const unter = laeuft ? "" : `<div class="urteil" style="color:${farbe}">${ziel ? esc(URTEIL[u] || "") : regelHinweis(tr("Shot-Ziel"))}</div>`;
    let h = `<div class="karte"><div class="timer${vor ? " wort" : ""}" style="color:${farbe}">${vor ? tr("Vorbrühen") : zahl(Math.floor(s))}</div>
      <div class="urteil" style="color:${laeuft ? "var(--leise)" : farbe}">${vor ? "&nbsp;" : laeuft ? tr("Sekunden") : ziel ? esc(URTEIL[u] || "") : regelHinweis(tr("Shot-Ziel"))}</div>
      ${shotLeiste({ s, max, W, von, bis, ziel, farbe })}`;
    const schnitt = w("bezug.schnitt_s");
    // Temperatur nur, wo die Maschine misst: Am Soll meldet sie den Sollwert
    let temp;
    if (laeuft) {
      const ks = bezugKaffeeStart ?? null, ist = w("kessel.kaffee.ist"), soll = w("kessel.kaffee.soll");
      temp = w("kessel.kaffee.am_soll") === true && soll != null
        ? `<div><b>${tZahl(soll)}<small> ${einheit()}</small></b><span>${tr("Kaffeekessel am Soll")}</span></div>`
        : `<div><b>${ks != null && ks !== ist ? tZahl(ks) + " → " : ""}${tZahl(ist)}<small> ${einheit()}</small></b><span>${tr("Kaffeekessel")}</span></div>`;
    } else if (b.unter_soll) {
      const erh = b.erholung_s ?? w("bezug.letzter.erholung_s");
      temp = `<div><b>${b.kaffee_start != null ? tZahl(b.kaffee_start) + " → " : ""}${tZahl(b.kaffee_min)}<small> ${einheit()}</small></b><span>${tr("Kaffeekessel")}</span></div>
        <div><b>${erh != null ? zahl(erh) + "<small> s</small>" : DREH}</b><span>${erh != null ? tr("bis der Kessel wieder warm war") : tr("Kessel holt auf")}</span></div>`;
    } else temp = `<div style="grid-column:1/-1"><span>${tr("Temperatur nicht sichtbar")}${info(tr("Die Maschine meldete während des Bezugs nur ihr Soll, keine Messung. Die Temperatur beim Bezug ist deshalb nicht sichtbar."), tr("Temperatur beim Bezug"))}</span></div>`;
    const mitWaage = shotMitWaage({ laeuft, bezug: b, sekunden: zahl(Math.floor(s)), wort: vor ? tr("Vorbrühen") : "", farbe, urteil: unter, ziel: z, breite: spalte("l"),
      temp: laeuft ? `<div><b>${tZahl(w("kessel.kaffee.ist") ?? w("kessel.kaffee.soll"))}<small> ${einheit()}</small></b><span>${tr("Kaffeekessel")}</span></div>` : temp });
    if (mitWaage) return mitWaage;
    h += `<div class="kennzahlen zwei-sp" style="margin-top:16px">${temp}
      ${laeuft ? `<div><b>${schnitt != null ? zahl(schnitt, 0) : "–"}<small> s</small></b><span>${tr("Schnitt")}</span></div>` : ""}</div>`;
    return h + `</div>`;
  }

  /** Karte „Letzter Shot“ (Entwurf A_app_start.png): Dauer, Wertung, Shot-Ziel und die Säulen der letzten sechs Shots. */
  function letzterKarte() {
    const lz = w("bezug.letzter");
    const shots = bezuege.filter(b => b.klasse === "bezug");
    const l = lz?.klasse === "bezug" ? lz : shots[shots.length - 1];
    if (!l) return `<div class="karte letzter"><div class="zeile2"><span class="leise">${tr("Letzter Shot")}</span></div><p class="lesetext" style="margin:8px 0 0">${tr("Noch kein Shot.")}</p></div>`;
    const z = zielLetzter(), u = z ? (l === lz ? w("bezug.letzter.urteil") : l.bewertung) : null;
    const d = l.dauer_s;
    const rechtsOben = u ? `<span class="urteil-klein" style="color:${farbeUrteil(u)}">${esc(URTEIL[u] || "")}</span>` : "";
    const rechtsUnten = z ? `<span class="leise nw">${tr("Shot-Ziel {a}", { a: zielText(z) })}</span>` : regelHinweis(tr("Shot-Ziel"));
    // Säulen: die letzten sechs Shots aus der Liste; der letzte in Kaffeefarbe
    const reihe = shots.slice(-6);
    if (!reihe.length || reihe[reihe.length - 1].start_ms !== l.start_ms) reihe.push(l), reihe.splice(0, Math.max(0, reihe.length - 6));
    const max = Math.max(40, ...reihe.map(x => x.dauer_s), z ? z.bis_s + 5 : 0);
    const saeulen = shotSaeulen({ max, urteil: u, band: z ? [z.von_s, z.bis_s] : null, titel: reihe.length === 1 ? tr("Letzter Shot") : tr("Letzte {length} Shots", { length: reihe.length }),
      // Immer sechs Plätze, der neueste rechts: ein einzelner Shot füllte sonst die ganze Breite
      werte: [...Array(6 - reihe.length).fill({ v: null }), ...reihe.map((x, i) => ({ v: x.dauer_s, letzt: i === reihe.length - 1 }))] });
    return `<div class="karte letzter"><div class="zeile2"><span class="leise">${tr("Letzter Shot")}</span>${rechtsOben}</div>
      <div class="zeile2"><b class="shot-zahl nw">${zahl(d, d % 1 ? 1 : 0)}\u00a0s</b>${rechtsUnten}</div>${saeulen}</div>`;
  }

  /** Die Hauptplatine lässt eine Heizung gerade aus, um den Fühler zu prüfen (n_eingriff.c): ein ruhiger Satz, kein Fehler. */
  function pauseZeile() {
    const p = { kaffee: pausiert("kaffee"), dampf: pausiert("dampf") };
    if (!p.kaffee && !p.dampf) return "";
    const was = p.kaffee && p.dampf ? tr("Heizungen") : p.dampf ? tr("Dampfheizung") : tr("Kaffeeheizung");
    return `<p class="kartenunter netz-zeile pause-zeile">${mitInfo(tr("{was} pausiert, Fühlerkontrolle", { was }),
      tr("Die Hauptplatine lässt die Heizung kurz aus und sieht nach, ob der Fühler noch am Kessel sitzt: Dann kühlt er mit ab. Danach heizt sie von selbst weiter. Das ist kein Fehler, es ist nichts zu tun. Dauer und Temperatur stehen danach im Journal."), tr("Fühlerkontrolle"))}</p>`;
  }

  // ---------------------------------------------------------------- Aktives Rezept
  // Sendet nur auf Tipp, über die Absicht soll_kaffee/soll_dampf. Der Ausgang steht darunter: läuft, bestätigt oder
  // gescheitert mit Grund; ohne Verbindung der Grund, warum nichts gesendet wurde.
  function stellZeile(art, z, wid, name) {
    const ist = w(wid), st = stellen[art];
    const l = st?.id != null ? (S.zustand?.laufend || []).find(a => a.id === st.id) : null;
    let aus = "";
    if (st?.fehler && !l) aus = `<p class="kartenunter rot" style="margin:6px 0 0">${tr("Nicht gesendet: {a}", { a: esc(kernText(st.fehler)) })}</p>`;
    else if (l?.zustand === "ausstehend") aus = `<p class="kartenunter" style="margin:6px 0 0">${DREH}${tr("wird auf {a} gestellt …", { a: tText(z) })}</p>`;
    else if (l?.zustand === "erledigt") aus = `<p class="kartenunter zielf" style="margin:6px 0 0">${tr("Maschine hat {a} bestätigt", { a: tText(z) })}</p>`;
    else if (l?.zustand === "gescheitert") aus = `<p class="kartenunter rot" style="margin:6px 0 0">${tr("Hat nicht geklappt")}${l.grund ? `: ${esc(kernText(l.grund))}` : ""}</p>`;
    // Ohne Daten von der Maschine ist auch ihr Soll nicht aktuell: dann nichts „steht auf“ behaupten
    const steht = still() ? tr("{name}: Maschine meldet sich nicht", { name }) : ist == null ? tr("{name}: Soll der Maschine unbekannt", { name }) : tr("{name}: Maschine steht auf {b}", { name, b: tText(ist) });
    const b = sollBereich(art), nimmt = !b || (z >= b[0] && z <= b[1]);   // was die Maschine nicht annimmt, wird nicht angeboten
    const knopf = !nimmt || (ist === z && !still()) || l?.zustand === "ausstehend" ? "" : `<button class="knopf klein haupt" data-stellen="${art}" data-wert="${z}">${tr("{a}auf {b} stellen", { a: art === "soll_dampf" ? tr("Dampf ") : "", b: tText(z) })}</button>`;
    return { text: `<p class="lesetext" style="margin:10px 0 0">${esc(steht)}</p>${aus}`, knopf };
  }
  const still = () => S.zustand?.verbindung?.maschine === "still";
  const wartet = () => !darfSenden() && S.zustand?.verbindung?.maschine === "start";
  /** Abschnitt „Aktives Rezept“ im Blatt „Soll ändern“: stellt die Sollwerte des Rezepts auf Tipp ein. */
  function rezeptAbschnitt() {
    const a = aktiv();
    if (!a) return "";
    const zeile = rezeptZeile(a);
    const z = [];
    if (a.kaffee_soll != null) z.push(stellZeile("soll_kaffee", a.kaffee_soll, "kessel.kaffee.soll", tr("Kaffee")));
    if (a.dampf_soll != null) z.push(stellZeile("soll_dampf", a.dampf_soll, "kessel.dampf.soll", tr("Dampf")));
    if (!z.length) return "";
    const knoepfe = z.map(x => x.knopf).join("");
    return `<h2>${tr("Aktives Rezept")}</h2><div class="karte"><p class="kartentitel" style="font-size:17px">${esc(rezeptName(a))}</p>${zeile ? `<p class="kartenunter" style="margin-bottom:0">${esc(zeile)}</p>` : ""}
      ${z.map(x => x.text).join("")}${knoepfe ? `<div class="knopfreihe">${knoepfe}</div>` : ""}</div>`;
  }
  async function rezeptStellen(art, wert) {
    // Meldet sich die Maschine nicht, geht nichts hinaus: der Hinweis steht sofort da
    if (still()) { stellen[art] = { fehler: tr("Maschine meldet sich nicht") }; zeichnen(); return; }
    try {
      const r = await api("/api/v1/absicht", { methode: "POST", koerper: { art, wert } });
      stellen[art] = { id: r?.id };   // ersetzt einen früheren Fehler
      if (r?.id != null) S.gesendet.set(r.id, art);
    } catch (e) {
      stellen[art] = { fehler: !e.status ? tr("keine Verbindung zum Gerät") : still() ? tr("Maschine meldet sich nicht") : (kernText(e.daten?.fehler) || tr("geht gerade nicht")) };
    }
    zeichnen();
  }

  /** Inhalt des Blatts „Soll ändern“ (wie das Soll am Display, A_display_soll.png): Kessel wählen, großes Soll, − und +,
   *  darunter Dampfkessel, ECO und das Soll des aktiven Rezepts. */
  function sollInhalt() {
    const dampfAn = w("kessel.dampf.an"), eco = w("eco.einstellung"), art = sollArt;
    const kessel = art === "soll_kaffee" ? "kaffee" : "dampf", name = art === "soll_kaffee" ? tr("Kaffee") : tr("Dampf");
    const seg = (a, t) => `<button class="${a === art ? "an" : ""}" data-soll-art="${a}" aria-pressed="${a === art}">${t}</button>`;
    return `<div class="blatt-kopf"><span class="blatt-platz"></span><span class="blatt-titel">${tr("Soll ändern")}</span><button data-b="zu" style="font-weight:600">${tr("Fertig")}</button></div>
      <div class="segment soll-wahl ${kessel}">${seg("soll_kaffee", tr("Kaffee"))}${seg("soll_dampf", tr("Dampf"))}</div>
      ${sollZahl()}
      <div class="soll-tasten ${kessel}"><button data-soll="${art}" data-r="-1" aria-label="${tr("{name}-Soll weniger", { name })}">${I.minus}</button><button data-soll="${art}" data-r="1" aria-label="${tr("{name}-Soll mehr", { name })}">${I.plus}</button></div>
      <div class="liste" style="margin-top:24px">
      <div class="zeile"><span class="links"><span class="titel">${tr("Dampfkessel")}</span><span class="sub">${tr("aus: nur der Kaffeekessel heizt")}</span></span><span class="r">${schalter(dampfAn, tr("Dampfkessel"), `data-schalter="dampfkessel" data-wert="${dampfAn === true ? "false" : "true"}"`, ausstehend("dampfkessel"))}</span></div>
      <div class="zeile"><span class="links"><span class="titel">ECO</span><span class="sub">${tr("schaltet nach langer Pause ab")}</span></span><span class="r">${schalter(eco, "ECO", `data-schalter="eco" data-wert="${eco === true ? "false" : "true"}"`, ausstehend("eco"))}</span></div>
      </div>${rezeptAbschnitt()}`;
  }
  /** Name, große Zahl und Skala des gewählten Kessels. Beim Halten von − und + wird nur das neu gezeichnet. */
  function sollZahl() {
    const dampfAn = w("kessel.dampf.an");
    const art = sollArt, wid = art === "soll_kaffee" ? "kessel.kaffee.soll" : "kessel.dampf.soll";
    const kessel = art === "soll_kaffee" ? "kaffee" : "dampf", name = art === "soll_kaffee" ? tr("Kaffee") : tr("Dampf");
    const ist = w(wid), z = ziel[art], l = laufendFuer(art), laeuft = l?.zustand === "ausstehend";
    const zeigen = z ?? (laeuft && l.wert != null ? l.wert : ist);
    const b = sollBereich(art);
    const istT = w(`kessel.${kessel}.am_soll`) === true ? tr("am Soll") : w(`kessel.${kessel}.ist`) != null ? `${tr("Ist")} ${tText(w(`kessel.${kessel}.ist`))}` : "";
    const info = [art === "soll_dampf" && dampfAn === false ? tr("Kessel aus") : istT, b ? tr("Bereich {a}–{b}", { a: tZahl(b[0]), b: tText(b[1]) }) : ""].filter(Boolean)
      .map(t => `<span class="nw">${esc(t)}</span>`).join(" · ");
    return sollGross({ name, kessel, laeuft: laeuft || z != null, infoHTML: info, bereich: b, wert: zeigen,
      mitte: [art === "soll_dampf" && dampfAn === false ? tr("Kessel aus") : istT].filter(Boolean).map(t => `<span class="nw">${esc(t)}</span>`).join(""),
      zahlHTML: `<p class="soll-zahl${(z != null || laeuft) && zeigen !== ist ? " leise" : ""}">${zeigen == null ? "–" : tZahl(zeigen)}${zeigen == null ? "" : `<small>${einheit()}</small>`}</p>` });
  }
  function sollBlattZeichnen() {
    const innen = sollBl?.querySelector(".blatt");
    if (!innen || !sollBl.isConnected) { sollBl = null; return; }
    setHTML(innen, sollInhalt());
  }
  function sollBlattOeffnen() {
    if (sollBl?.isConnected || !darfSenden()) return;
    sollBl = blatt("", async aktion => aktion !== "zu");
    halteEnde?.();
    halteEnde = halteBinden(sollBl, "[data-soll]", (taste, n) => sollStellen(taste.dataset.soll, Number(taste.dataset.r), n));   // vor klick: sein Klick zählt nicht
    sollBl.addEventListener("click", klick);   // −/+, Schalter und Rezept-Knöpfe sind keine data-b-Elemente
    sollBlattZeichnen();
  }
  function bedienung() {
    const z = zs();
    if (!darfSenden()) return nurAnzeige();
    if (z === "fehler") return "";
    const aus = ["standby", "aus", "eco", null, undefined, "unbekannt"].includes(z);
    if (aus) return ausstehend("ein") ? `<button class="knopf haupt" disabled>${DREH}${tr("Schaltet ein …")}</button>` : `<button class="knopf haupt" data-knopf="ein">${I.power}${tr("Einschalten")}</button>`;
    if (abgesenkt() && !ausstehend("standby")) return `<div class="tasten-paar">${ausstehend("ein") ? `<button class="knopf haupt" disabled>${DREH}${tr("Aufwärmen")}</button>` : `<button class="knopf haupt" data-knopf="ein">${I.power}${tr("Aufwärmen")}</button>`}<button class="knopf" data-knopf="standby">${I.mond}${tr("Standby")}</button></div>`;
    return ausstehend("standby") ? `<button class="knopf" disabled>${DREH}${tr("Geht in Standby …")}</button>` : `<button class="knopf" data-knopf="standby">${I.mond}${tr("Standby")}</button>`;
  }
  function zeitplanZeile() {
    const p = w("plan.naechster"), aktivPl = S.zustand?.absichten?.zeitplan_aktiv?.aktuell;
    const ab = S.zustand?.absichten?.abwesend_bis?.aktuell;
    const r = ab ? "pausiert" : aktivPl === false ? "aus" : p ? `${erst(tagText(p.ms, ms()))} ${uhr(p.zeit)}` : S.zustand ? tr("kein Plan") : "";
    // Kurzform für die Pille in Crema (B): der Termin, sonst der Stand in einem Wort
    const kurz = ab ? tr("Pausiert") : aktivPl === false ? tr("Plan aus") : p ? r : S.zustand ? tr("Kein Plan") : "";
    return zeitplanBaustein({ text: r, kurz, href: "#/zeitplan" });   // Ziel steht hier, die Seite verlinkt ihre Unterseite
  }

  // ---------------------------------------------------------------- Zusammensetzen
  // Teile getrennt zeichnen: Bedienung ändert sich selten, die Temperaturen jede Sekunde.
  // So ersetzt ein neuer Zustand nie einen Knopf, den man gerade drückt.
  function zeichnen() {
    if (!el) return;
    if (!el.firstChild) el.innerHTML = `<div data-teil="banner"></div><div class="zwei"><div><div data-teil="kopf"></div><div data-teil="karten"></div></div>
      <div><div data-teil="shot-wahl"></div><div data-teil="muehle"></div><div data-teil="heute"></div><div data-teil="zeitplan"></div><div data-teil="bedienung" class="bedienung"></div></div></div>`;
    const teil = n => el.querySelector(`[data-teil="${n}"]`);
    const z = zs();
    let karten = "";
    // Originalplatine mit eigener Software: Fehler der Hauptplatine und des ESP, ein Tipp führt zur Hilfe. Ersatzplatine: Fehler und
    // Einrichtung vom Regelrechner. Sonst leer
    const hp = platineSeiten(), hf = hp ? fehlerHinweis() : "", rf = hp ? "" : regelFehlerKarte(), re = einrichtungKarte();
    const nie = nieVerbunden() || wartet() || !!keinStand();
    if (nie) karten = "";
    else if (z === "fehler") karten = (hf ? "" : rf || fehlerKarte()) + tempsKarte();
    else if (w("bezug.laeuft") === true || shotFertig()) karten = shotKarte();
    else if (z === "aufheizen" && !kuehlt()) karten = tempsKarte() + aufheizKarte();
    else karten = tempsKarte();
    if (!nie && z !== "fehler") karten += pauseZeile();
    if (z !== "fehler" && rf) karten = rf + karten;
    karten = hf + karten;   // auch ohne Verbindung zur Hauptplatine: Gerade dann sagt der ESP, was los ist
    setHTML(teil("banner"), hf || nie ? "" : z !== "fehler" && re ? `<div class="banner">${re}</div>` : "");
    setHTML(teil("kopf"), kopf());
    setHTML(teil("karten"), karten);
    setHTML(teil("shot-wahl"), nie || z === "fehler" ? "" : shotWahl());   // eigener Teil: Die Karte darüber zeichnet sich zweimal je Sekunde neu
    setHTML(teil("heute"), nie || z === "fehler" || z === "aufheizen" || w("bezug.laeuft") === true || shotFertig() ? "" : letzterKarte());
    const dazu = nie ? muehle?.eingerichtet ? muehleZeile(muehle) : "" : waageZeile() + (muehle?.eingerichtet ? muehleZeile(muehle) : "") + dosisZeile();
    setHTML(teil("muehle"), dazu ? `<div class="liste" style="margin-bottom:12px">${dazu}</div>` : "");   // nur, was eingerichtet ist
    setHTML(teil("zeitplan"), darfSenden() ? zeitplanZeile() : "");
    setHTML(teil("bedienung"), nie ? "" : bedienung());   // „Wartet“ nennt den Grund schon selbst
    sollBlattZeichnen();
  }

  // ---------------------------------------------------------------- Daten
  async function bezuegeLaden() {
    try { bezuege = ((await api("/api/v1/bezuege?anzahl=40")).bezuege || []).slice().sort((a, b) => a.start_ms - b.start_ms); zeichnen(); } catch { /* egal */ }
  }
  async function muehleHolen() {
    muehle = await muehleLaden() || muehle;   // eine verlorene Antwort nimmt den Schalter nicht weg
    zeichnen();
  }
  async function langsamLaden() {
    try { rz = await api("/api/v1/rezepte"); } catch { /* bleibt */ }
    zeichnen();
  }

  /** − oder + (d = −1 oder 1): ein Grad, beim Halten der n-te Schritt. false: Die Grenze ist erreicht. */
  function sollStellen(art, d, n = 0) {
    const wid = art === "soll_kaffee" ? "kessel.kaffee.soll" : "kessel.dampf.soll";
    const b = sollBereich(art), ganz = S.adef[art]?.bereich;
    const basis = ziel[art] ?? w(wid) ?? b?.[0];
    if (basis == null) return false;
    const [lo, hi] = b || [0, 999];
    // Steht das Soll schon außerhalb, führt nur die andere Taste zurück in den Bereich
    if (d < 0 ? basis <= lo : basis >= hi) {
      const enger = ganz && (d < 0 ? lo > ganz[0] : hi < ganz[1]);
      toast(enger ? tr("{a} nimmt {b} bis {c} an.", { a: regelDa() ? tr("Die Hauptplatine") : tr("Rockets Software"), b: tZahl(lo), c: tText(hi) }) : tr("{a}-Soll: {b} bis {c}", { a: art === "soll_kaffee" ? tr("Kaffee") : tr("Dampf"), b: tZahl(lo), c: tText(hi) }));
      return false;
    }
    const neu = Math.min(hi, Math.max(lo, haltSchritt(n, basis, d)));
    ziel[art] = neu;
    zeichnen();
    const g = sollBl?.querySelector(".soll-gross");   // solange die Taste gedrückt ist, zeichnet setHTML das Blatt nicht neu
    if (g) g.outerHTML = sollZahl();
    clearTimeout(entprell[art]);
    entprell[art] = setTimeout(async () => {
      const wert = ziel[art];
      delete ziel[art];
      if (wert !== w(wid)) await absichtSenden(art, wert);
      zeichnen();
    }, 900);
    return true;
  }

  // Klicks auf der Seite und im Blatt „Soll ändern“
  async function klick(ev) {
    if (await quittierKlick(ev)) return;
    if (await shotWahlKlick(ev, zeichnen) || await waageKlick(ev, zeichnen) || dosisKlick(ev, zeichnen)) return;
    if (await muehleKlick(ev, muehle)) { await muehleHolen(); return; }
    const k = ev.target.closest("[data-knopf]");
    if (k && !k.disabled) { await absichtSenden(k.dataset.knopf, null); zeichnen(); return; }
    const s = ev.target.closest("[data-schalter]");
    if (s && !s.disabled) { await absichtSenden(s.dataset.schalter, s.dataset.wert === "true"); zeichnen(); return; }
    const st = ev.target.closest("[data-stellen]");
    if (st && !st.disabled) { st.disabled = true; await rezeptStellen(st.dataset.stellen, Number(st.dataset.wert)); return; }
    const sa = ev.target.closest("[data-soll-art]");
    if (sa) { sollArt = sa.dataset.sollArt; sollBlattZeichnen(); return; }
    const so = ev.target.closest("[data-soll]");
    if (so) { sollStellen(so.dataset.soll, Number(so.dataset.r)); return; }
    if (ev.target.closest("[data-soll-blatt]")) sollBlattOeffnen();
  }

  return {
    async aufbauen(e) {
      el = e;
      el.addEventListener("click", klick);
      el.addEventListener("keydown", ev => {
        if ((ev.key === "Enter" || ev.key === " ") && ev.target.matches?.("[data-soll-blatt]")) { ev.preventDefault(); sollBlattOeffnen(); }
      });
      zeichnen();
      // Was nur der ESP sieht (Leitung, Display, Takt), steht nicht im Zustand: alle 15 s nachsehen, bei einem neuen Fehler sofort
      fehlerTakt = takten(async () => { if (platineSeiten()) { await fehlerLaden(); zeichnen(); } }, 15000);
      await Promise.all([langsamLaden(), bezuegeLaden(), muehleHolen()]);
      timer.push(abfrageTakt(muehleHolen, 4000), abfrageTakt(bezuegeLaden, 60000), abfrageTakt(langsamLaden, 60000));
      let standZuletzt = "";   // schweigt der ESP, kommt kein neuer Zustand: die Seite merkt es selbst
      timer.push(setInterval(() => { const k = keinStand()?.titel || ""; if (k !== standZuletzt || w("bereitschaft.phase") === "gruppe") { standZuletzt = k; zeichnen(); } }, 1000));
      this._resize = () => { el.querySelectorAll("[data-teil]").forEach(t => { t._html = null; }); zeichnen(); };
      window.addEventListener("resize", this._resize);
      // Adresse #/maschine?blatt=soll öffnet das Blatt gleich (Lesezeichen, Bildschirmfotos); nur verglichen, nie ausgegeben
      if (/[?&]blatt=soll(&|$)/.test(location.hash)) sollBlattOeffnen();
    },
    zustand() {
      // Neues Ziel: N hat die fertigen Bezüge neu bewertet
      const stand = JSON.stringify(S.zustand?.shot_ziel ?? null);
      if (zielStand !== undefined && stand !== zielStand) bezuegeLaden();
      zielStand = stand;
      const marke = platineSeiten() ? fehlerMarke() : "";
      if (marke !== fehlerStand) { fehlerStand = marke; fehlerTakt?.gleich(); }
      zeichnen();
    },
    beiEreignis(art, d) {
      if (art !== "bezug") return;
      if (d.phase === "start") { bezugStart = d.bezug?.start_ms ?? null; bezugKaffeeStart = d.bezug?.kaffee_start ?? w("kessel.kaffee.ist"); }
      else { bezugStart = null; setTimeout(bezuegeLaden, 500); }
      zeichnen();
    },
    abbauen() {
      timer.splice(0).forEach(clearInterval); fehlerTakt?.aus(); window.removeEventListener("resize", this._resize); for (const k in entprell) clearTimeout(entprell[k]); halteEnde?.(); sollBl?.remove();
      // Die Seite bleibt erhalten (halter.js): Halbfertige Eingaben und Meldungen gelten beim Wiederkommen nicht mehr
      for (const o of [ziel, entprell, stellen]) for (const k in o) delete o[k];
      fehlerTakt = halteEnde = sollBl = bezugStart = bezugKaffeeStart = null; fehlerStand = "";
    },
  };
}
