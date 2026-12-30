// Seiten „Wasser und Bezug“ (Einstellungen) und „Strom und Fühler“ (Technik und Service, nur Ersatzplatine): Einstellungen des
// Regelrechners in Anzeigeeinheit, mit Grenzen aus GET /regel/einstellungen. Eine Datei, zwei Seiten (seite(art)).
// Die frühere Seite „Kessel“ ist aufgeteilt: Temperaturen und Eco (seiten/temperaturen.js), Regler, Sicherheitsgrenzen.
import { mbarText } from "../einheiten.js";
import { esc, setHTML, abfrageTakt } from "../app.js";
import { kopfInfo } from "../ui.js";
import { regelSeite, ersatzDa, regel, leseZeile, befehl, einstLaden, EINST, einstListe, einstAbschnitt, einstZeile, einstBinden, tippt, amp, zurEinstellung } from "../regel.js";
import { t as tr, locale } from "../sprache.js";

const lese = leseZeile;
// Zwei Knöpfe passen nicht neben Titel und Erklärung: dann darunter über die volle Breite
const knopfZeile = (titel, sub, knoepfe) => `<div class="zeile${(knoepfe.match(/<button/g) || []).length > 1 ? " gestapelt" : ""}"><span class="links"><span class="titel">${esc(titel)}</span>${sub ? `<span class="sub">${esc(sub)}</span>` : ""}</span><span class="r">${knoepfe}</span></div>`;
const kn = (text, daten, klasse = "") => `<button class="knopf klein ${klasse}" ${daten}>${esc(text)}</button>`;
const h2 = t => `<h2>${esc(t)}</h2>`;
// Erklärungen stehen hinter dem ⓘ der Überschrift (Konzept §2 Grundsatz 6)
const h2i = kopfInfo;

// Zeilen ohne den umgebenden Kasten, für gemischte Listen (Titel und Untertitel je Zeile)
function einstListeZeilen(namen, t = {}) { return namen.map(n => einstZeile(n, t[n]?.[0], t[n]?.[1])).join(""); }

const pwmText = () => { const v = regel()?.pumpe_pwm; return v == null ? "aus" : `${v} %`; };

function wasser() {
  return `<div class="zwei"><div>
    ${einstAbschnitt(h2(tr("Wasser")), ["wasserquelle", "fuellzeit_max_s", "fuell_nachlauf_ms", "fuell_verzoegerung_ms", "sonde_schwelle"])}
    ${ersatzDa() || EINST.map.wasserquelle?.wert === 1 ? "" : einstAbschnitt(h2i(tr("Lecksensor"), tr("Unter der Maschine liegen zwei blanke Kontakte, die sich nicht berühren: die Tanksonde an CN3 Pol 1 und ein zweiter an CN3 Pol 5 (Masse). Verbindet Wasser beide einige Sekunden lang, schaltet die Maschine Pumpe, Ventile und Heizungen aus und meldet F14. Eine Sonde allein meldet nichts. Nicht in die Tropfschale legen, die ist im Betrieb nass. Trocken und nicht angeschlossen sehen für die Maschine gleich aus: Nach dem Anschließen einmal ein nasses Tuch über beide Kontakte legen.")), ["leck_an"])}
    ${einstAbschnitt(h2(tr("Bezug")), ["bezug_max_s"])}
    ${ersatzDa() ? `${einstAbschnitt(h2i(tr("Pumpensteuerung (Ausgang J11)"), tr("Wirkt nur, solange das Relais K1 die Pumpe schaltet, sonst 0 %. Modus, Frequenz und Servo-Zeiten sind nur im Standby änderbar. Ohne Solldruck gilt die Leistung im Bezug; mit Solldruck regelt der Regelrechner nach dem gewählten Drucksensor.")), ["pumpe_pwm_modus", "pumpe_pwm_hz", "pumpe_vorbr_prozent", "pumpe_bezug_prozent", "pumpe_rampe_ms", "pumpe_servo_min_us", "pumpe_servo_max_us", "pumpe_druck_soll_mbar", "pumpe_druck_sensor"])}
    <div class="liste" style="margin-top:8px">${lese(tr("Ausgang jetzt"), pwmText())}</div>` : ""}
    ${ersatzDa() ? "" : `${einstAbschnitt(h2i(tr("Takt der Hauptplatine"), tr("Gleicht aus, wenn der Chip in der Maschine etwas zu schnell oder zu langsam läuft. Die Diagnose misst die Abweichung und schlägt den Wert vor. Er wirkt nach dem nächsten Neustart der Hauptplatine.")), ["takt_korrektur"])}`}
    ${einstAbschnitt(h2i(tr("Pumpenschonung"), tr("Nach so langer Laufzeit im Fenster macht die Pumpe eine Pause, damit sie nicht überhitzt.")), ["pumpe_max_lauf_s", "pumpe_fenster_s"])}
    </div>${ersatzDa() ? spuelen() : ""}</div>`;
}

// Spülen und Entkalken mit Programm kann nur die Ersatzplatine
function spuelen() {
  return `<div>
    ${einstAbschnitt(h2i(tr("Spülen"), tr("Hebel runter bricht das Spülen ab.")), ["spuel_zyklen", "spuel_an_s", "spuel_aus_s"])}
    <div class="liste" style="margin-top:8px">${knopfZeile(tr("Spülen"), tr("Hebel muss oben sein"), kn(tr("Starten"), 'data-befehl="spuelen"', "haupt") + kn(tr("Abbrechen"), 'data-befehl="abbruch"'))}</div>
    ${einstAbschnitt(h2i(tr("Entkalken"), tr("Beim Entkalken bleibt der Kaffeekessel unter 60 °C. Hebel runter bricht das Entkalken ab.")), ["entkalk_zyklen", "entkalk_an_s", "entkalk_aus_s"])}
    <div class="liste" style="margin-top:8px">${knopfZeile(tr("Entkalken"), tr("Hebel oben lassen"), kn(tr("Starten"), 'data-befehl="entkalken"', "haupt") + kn(tr("Abbrechen"), 'data-befehl="abbruch"'))}</div>
    </div>`;
}

function fuehler() {
  const r = regel();
  const druck = [0, 1, 2].filter(i => r?.druck_mbar?.[i] != null);   // nur angeschlossene Sensoren
  const g = r?.bezug?.gramm, waage = g != null || EINST.map.waage_faktor?.wert > 0;
  return `<div class="zwei"><div>
    ${h2i(tr("Strom"), tr("Der Gesamtstrom gilt für die ganze Maschine ohne Netzteil, gemessen hinter der Hauptsicherung F3.\nDie Stromgrenze ist höchstens 8,6 A: Hauptsicherung F3 (T 12 A) dauerhaft zu höchstens 75 %, bei 70 °C im Gehäuse 95,5 %. Liegt der Strom trotz Drosselung länger als 2 s darüber, schaltet der Dampfkessel ab (F23)."))}<div class="liste">${lese(tr("Gesamtstrom jetzt"), amp(r?.strom_ma?.maschine))}${einstListeZeilen(["strom_max_ma"])}</div>
    ${einstAbschnitt(h2i(tr("Gelernte Heizströme"), tr("Die Heizströme misst die Einrichtung. Liegen sie mit der Grundlast über der Stromgrenze, heizen die Kessel nacheinander.")), ["i_heiz_kaffee_ma", "i_heiz_dampf_ma"])}
    ${einstAbschnitt(h2(tr("Fühler")), ["pullup_kaffee", "pullup_dampf", "pullup_ntc3", "ntc3_an"])}
    ${einstAbschnitt(h2i(tr("Kennlinien"), tr("Die Kennlinien entstehen in der Einrichtung und lassen sich hier nur ansehen.")), ["ntc_kaffee_r25", "ntc_kaffee_b", "ntc_dampf_r25", "ntc_dampf_b", "ntc3_r25", "ntc3_b", "kennlinie_belegt"])}
    </div><div>
    ${einstAbschnitt(h2i(tr("Lecksensor"), tr("Den Trockenwert lernt die Einrichtung im Schritt „Anschlüsse prüfen“. Ohne ihn ist die Überwachung nicht aktiv.")), ["leck_an", "leck_trocken"])}
    ${h2(tr("Drücke"))}${druck.length ? `<div class="liste">${druck.map(i => lese(tr("Druck {a}", { a: i + 1 }), mbarText(r.druck_mbar[i]))).join("")}</div><div style="height:8px"></div>` : ""}
    ${einstListe(["druck1_bereich_mbar", "druck2_bereich_mbar", "druck3_bereich_mbar"])}
    ${einstAbschnitt(h2(tr("Durchfluss")), ["fluss_impulse_pro_l"])}
    ${h2(tr("Waage"))}<div class="liste">${!waage ? "" : lese(tr("Gewicht"), g == null ? "–" : `${g.toLocaleString(locale(), { maximumFractionDigits: 2 }).replace("-", "−")} g`)}${einstListeZeilen(["waage_faktor"])}
      ${waage ? knopfZeile(tr("Tara"), tr("Waage auf null setzen"), kn(tr("Tarieren"), 'data-befehl="tara"')) : ""}</div>
    ${einstAbschnitt(h2(tr("Aufstellort")), ["hoehe_m"])}
    </div></div>`;
}

const SEITEN = { wasser, fuehler };

export function seite(art) {
  return regelSeite(() => {
    let el;
    const timer = [];
    function zeichnen() {
      if (!el || tippt(el)) return;
      setHTML(el, SEITEN[art]());
      zurEinstellung();
    }
    return {
      async aufbauen(e) {
        el = e;
        einstBinden(el, zeichnen);
        el.addEventListener("click", async ev => {
          const b = ev.target.closest("[data-befehl]");
          if (b && !b.disabled) { b.disabled = true; await befehl({ befehl: b.dataset.befehl }); zeichnen(); return; }
        });
        await einstLaden();
        zeichnen();
        timer.push(abfrageTakt(async () => { if (await einstLaden()) zeichnen(); }, 6000));
      },
      zustand() { zeichnen(); },
      abbauen() { timer.forEach(clearInterval); el = null; },
    };
  }, art === "fuehler" ? ersatzDa : undefined, { senden: true });
}
