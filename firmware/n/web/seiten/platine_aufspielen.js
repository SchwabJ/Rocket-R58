// Seite „Erstes Aufspielen“ (Software der Hauptplatine): eigene Software am Tisch über CNP in den Originalchip bringen.
// Handgriffe mit Bild (fünfmal messen, erst dann Brücke und USB) → Brücke ziehen, wenn der ESP es sagt → Chip ansehen → getippte
// Bestätigung → Aufspielen → Kontrolle nach dem Ausschalten → Zurückbauen.
// API: docs/plans/2026-12-22-api-platine.json.
// Beim Ansehen und Aufspielen schweigt der ESP im WLAN, bei den Handgriffen ist er stromlos. Darum:
//   · Alles, was die Seite dafür braucht, ist mit ihr geladen; wo sie steht, merkt sich sessionStorage (auch über ein Neuladen).
//   · Ein Ausfall ist nie ein Fehler. Ob es geklappt hat, sagt allein die Antwort danach (platine_stand.js cnpAnsicht).
//   · Beide Aufträge gehen nur nach einem Tipp hinaus, nie noch einmal von selbst. Abbrechen gibt es hier nicht.
import { esc, setHTML, toast } from "../app.js";
import { platineApi, platineLaden, P, takten } from "../platine.js";
import { ausgeglichen, BESTAETIGUNG, bestaetigt, cnpAnsicht, darfAufspielen, schutzFehlt, verlust, CHIP_SOFTWARE, CNP_SCHRITTE,
  abgehakt, handSchritt, MESSEN, MESSUNGEN } from "../platine_stand.js";
import { ablauf, kopf, leiste, meldung, pille, ring, HAKEN } from "../platine_teile.js";
import { brett, messpunkte, netzstecker, z1Unten, zero } from "../platine_bilder.js";
import { t as tr, kernText } from "../sprache.js";

export const info = tr("Rockets Software im Chip lässt sich nicht auslesen. Beim ersten Aufspielen wird sie gelöscht und ist danach endgültig weg.\n")
  + tr("Das geht nur am Tisch: Die Platine ist ausgebaut, der Chip bekommt 3,3 V vom ESP. Spätere Versionen kommen im eingebauten Zustand über CN4.\n")
  + tr("Während der ESP mit dem Chip spricht, ist sein WLAN aus. Die Seite wartet und zeigt danach das Ergebnis.");

const ALLE = ["Z3", "CN1", "CN2", "CN3", "CN4", "CN5", "CN7", "CN8", "CN9"];
const alle = z => Object.fromEntries(ALLE.map(n => [n, z]));
// esp: was der Handgriff voraussetzt. "aus" = USB muss ab sein (gesteckt wird nur stromlos), "an" = weiter erst, wenn der ESP antwortet
// messen: Zeilen zum Abhaken, ohne alle Haken geht es nicht weiter
const HAND = [
  { titel: tr("Netzstecker ziehen"), unter: tr("Dann 5 Minuten warten"), bild: t => netzstecker(false, t) },
  { titel: tr("Alle Stecker abziehen"), unter: tr("Auch das Display und CN4"), bild: t => brett(alle("hier"), t), erkl: tr("Jeder Stecker bekommt vorher ein Schild. CN1 und CN2 sowie CN7 und CN8 sind baugleich und lassen sich vertauschen.\nDie Platine liegt danach frei auf dem Tisch.") },
  { titel: tr("Drei Drähte an CNP"), unter: tr("USB muss dabei ab sein"), esp: "aus", bild: t => zero({ draehte: true, usb: "ab" }, t),
    erkl: tr("CNP 1 bekommt 3,3 V, nie 5 V. Pin 1 liegt oben, auf der Seite der Knopfzelle. Pin 2 bleibt frei.\nDie Drähte sind kürzer als 15 cm.") },
  { titel: tr("Fünfmal messen"), unter: tr("Stifte am ESP, Brücke noch ab"), esp: "aus", messen: MESSUNGEN, bild: messpunkte,
    erkl: tr("Piepser an die beschrifteten Stifte des ESP, nicht ans Kabelende. Nur ein Dauerton zählt, ein kurzes Anpiepen nicht.\nCN3 liegt oben. CN4 ist das Feld am Platinenrand: Pin 1 rechts, Pin 4 links. Chip-Pin 44 liegt an der oberen Kante des Chips ganz links.\nSteht einer nicht: kein USB, Drähte prüfen.") },
  { titel: tr("Brücke von GND auf 10"), unter: tr("USB bleibt ab"), esp: "aus", bild: t => zero({ bruecke: "steckt", usb: "ab" }, t),
    erkl: tr("Mit der Brücke bleibt der Chip beim Einschalten stehen, statt Rockets Software zu starten. Ohne Brücke darf CNP keine Spannung bekommen.") },
  { titel: tr("Piept es?"), unter: tr("Stift 10 gegen Stift GND"), esp: "aus", knopf: tr("Ja, es piept"), bild: t => zero({ bruecke: "steckt", usb: "ab" }, t),
    erkl: tr("Die sechste Messung zeigt, dass die Brücke richtig steckt. Bleibt es still: kein USB, Brücke prüfen.") },
  { titel: tr("USB einstecken"), unter: tr("Die Brücke bleibt stecken"), esp: "an", bild: t => zero({ bruecke: "steckt", usb: "an" }, t) },
];
// Kontrolle nach dem Ausschalten (Ablauf 4.8): stromlos, dann dieselben Handgriffe wieder und den Chip noch einmal ansehen
const KONTROLLE = [
  { titel: tr("USB ab, 10 Sekunden warten"), unter: tr("Das Kabel bleibt an CNP"), esp: "aus", knopf: tr("10 Sekunden sind um"), bild: t => zero({ draehte: true, usb: "ab" }, t),
    erkl: tr("Kontrolle nach dem Ausschalten: Erst nach einem Neustart zeigt ein zweiter Blick, ob der Chip offen ist und unsere Software trägt.") },
  ...HAND.slice(MESSEN),
];
const ABBAU = [
  { titel: tr("CNP leer machen"), unter: tr("USB ab, Brücke ab, dann das Kabel"), esp: "aus", knopf: tr("CNP ist leer"), bild: t => zero({ draehte: true, usb: "ab" }, t),
    erkl: tr("Gleich kommen 5 V auf die Platine. CNP verträgt am ESP nur 3,3 V, deshalb muss dort vorher das ganze Kabel ab sein. Danach hinsehen: vier Stifte, kein Kabel.") },
  { titel: tr("Litzen an CN4 und Z1"), unter: tr("Vier Adern, nach Aufschrift"), esp: "aus", knopf: tr("Gelötet und gemessen"), bild: t => brett({ CN4: "hier", CNP: "ab" }, t),
    erkl: tr("Vier Litzen von CN4 zum Feld MASCHINE der Z1, der ESP sitzt auf der Z1. Die Reihenfolge ist auf beiden Seiten verschieden.\nMit dem Piepser prüfen: vier Adern piepen, Nachbarn an CN4 bleiben still.") },
  { titel: tr("Litze für 5 V"), unter: tr("Unter der Z1, USB bleibt ab"), esp: "aus", bild: z1Unten,
    messen: [[tr("5V am Zero ↔ CN4 Pin 1"), tr("piept")], [tr("CN4 Pin 1 ↔ Pin 4"), tr("bleibt still")]],
    erkl: tr("Eine Litze vom 5V-Lötpunkt des Zero zu J1 „5V“, gleich daneben. Erst messen, dann USB. CN4 Pin 1 gegen Pin 4 darf kurz anpiepen.\nStimmt eine Zeile nicht: kein USB.") },
  { titel: tr("Probe am Tisch"), unter: tr("Display an CN5, USB ans Netzteil"), esp: "programm", knopf: tr("Drei Haken, weiter"), bild: t => brett({ CN4: "an", CN5: "hier", CN7: "ab", CN8: "ab", CNP: "ab" }, t),
    erkl: tr("Die 5 V kommen aus dem Zero: sein USB-C an ein Netzteil ab 1 A. Der Netzstecker der Maschine bleibt gezogen.\nIn der Einrichtung müssen Verbindung, Takt und Display einen Haken bekommen. Dass das Display einen Fühler als defekt meldet, ist am Tisch richtig: Es steckt keiner.") },
  { titel: tr("5-V-Litze wieder ab"), unter: tr("Erst USB ab, dann ablöten"), esp: "aus", bild: t => z1Unten(t, true),
    messen: [[tr("5V am Zero ↔ CN4 Pin 1"), tr("bleibt still")]],
    erkl: tr("Rote Spitze an den 5V-Punkt des Zero, schwarze an CN4 Pin 1. Mit der Litze würde bei USB und Netz zugleich die Maschine den Rechner speisen.") },
  { titel: tr("Platine einbauen"), unter: tr("CN7 und CN8 bleiben ab"), esp: "aus", bild: t => brett({ ...alle("an"), CN7: "ab", CN8: "ab", CNP: "ab" }, t),
    erkl: tr("CN7 und CN8 schalten die Heizungen. Sie kommen erst dran, wenn die Einrichtung es sagt. Bis dahin jeden der beiden Stecker einzeln mit Klebeband umwickeln.\nDer ESP hängt an CN4, sein USB bleibt ab.") },
  { titel: tr("Maschine einschalten"), unter: tr("Deckel drauf, Wasserhahn auf"), esp: "programm", bild: t => netzstecker(true, t) },
];
const LAGER = "r58.cnp";
const lesen = () => { try { return JSON.parse(sessionStorage.getItem(LAGER)) || {}; } catch { return {}; } };
const GEDULD = 12000;   // ms: Der ESP antwortet wieder, meldet aber weder einen Lauf noch ein Ergebnis

export default function seite() {
  let el, takt, uhr, C = null, merk = lesen(), getippt = "", schickt = null, ruhigSeit = 0, zuletzt = null;

  function merke(m) {
    merk = m; ruhigSeit = 0;
    try { sessionStorage.setItem(LAGER, JSON.stringify(m)); } catch { /* ohne Speicher gilt es, bis die Seite zu ist */ }
  }
  function ansicht() {
    if (schickt) return { v: "lauf", art: schickt, ruht: false };
    return cnpAnsicht({ sw: P.software, cnp: C, fehlt: P.fehlt, getrennt: P.getrennt, merk, geduld_um: !!ruhigSeit && Date.now() - ruhigSeit > GEDULD });
  }
  async function stand() {
    await platineLaden();
    if (!P.getrennt && !P.fehlt && P.software?.cnp?.eingebaut) {
      try { C = await platineApi("GET", "cnp", undefined, { timeout: 2500 }); } catch (e) { if (e.status === 0) P.getrennt = true; }
    }
  }
  async function laden() {
    await stand();
    if (schickt) return;
    const l = P.software?.lauf;
    if (merk.wo === "auftrag" && !P.getrennt && (!l?.art || ["fertig", "fehler"].includes(l.schritt))) ruhigSeit ||= Date.now(); else ruhigSeit = 0;
    zeichnen();
  }

  // ---- Handgriffe
  const listeJetzt = () => merk.wo === "abbau" ? ABBAU : merk.kontrolle ? KONTROLLE : HAND;
  const nJetzt = () => merk.wo === "hand" ? handSchritt(merk) : merk.n || 0;
  const zeilen = (h, da) => `<h2 class="pd-h2"><span>${tr("Messen")}</span><span>${tr("{a} von {length}", { a: h.messen.filter((_, i) => merk.haken?.includes(i)).length, length: h.messen.length })}</span></h2>
    <div class="liste pd-schritte">${h.messen.map(([wo, soll], i) => `<button class="zeile tipp" role="checkbox" aria-checked="${!!merk.haken?.includes(i)}" data-t="haken" data-i="${i}" ${da ? "disabled" : ""}><i class="pd-haken" aria-hidden="true">${HAKEN}</i><span class="links">${esc(wo)}</span><span class="r hp-soll${soll === "piept" ? "" : " still"}">${soll}</span></button>`).join("")}</div>`;
  function handgriff(liste, n) {
    const h = liste[n], da = !P.getrennt;
    let frei = true, p = "", text = h.knopf || tr("Weiter");
    if (h.esp === "aus") { frei = !da; p = da ? pille("achtung", tr("USB steckt noch")) : pille("gut", tr("ESP ist stromlos")); }
    if (h.esp === "an") { frei = da; p = da ? pille("gut", tr("ESP ist da")) : pille("warte", tr("Wartet auf den ESP")); }
    if (h.esp === "programm") { frei = da && P.software?.modus === "programm"; p = frei ? pille("gut", tr("Hauptplatine meldet sich")) : pille("warte", da ? tr("Wartet auf die Hauptplatine") : tr("Wartet auf den ESP")); }
    if (h.messen) frei &&= abgehakt(merk.haken, h.messen);
    const letzter = liste === ABBAU && n === liste.length - 1;
    if (letzter) text = tr("Einrichtung starten");
    return `${leiste(n, liste.length, tr("Handgriff"))}${kopf(h.titel, h.unter, h.erkl)}<div class="karte hp-bild">${h.bild(h.titel)}</div>${h.messen ? zeilen(h, da) : ""}${p}
      <div class="hp-knoepfe">${letzter && frei ? `<a class="knopf haupt" href="#/platine-einrichtung" data-t="ende">${text}</a>` : `<button class="knopf haupt" data-t="weiter" ${frei ? "" : "disabled"}>${text}</button>`}
      ${liste === ABBAU && h.esp === "programm" && !letzter && frei ? `<a class="knopf" href="#/platine-einrichtung">${tr("Einrichtung ansehen")}</a>` : ""}
      <button class="knopf" data-t="zurueck">${tr("Zurück")}</button></div>`;
  }

  // ---- Ansichten
  const cnpGrund = () => P.software?.cnp?.moeglich ? "" : `<p class="hp-grund">${esc(kernText(P.software?.cnp?.grund) || tr("Geht gerade nicht"))}</p>`;
  const ansehenKnopf = (text = tr("Chip ansehen")) => `<button class="knopf haupt" data-t="ansehen" ${P.software?.cnp?.moeglich && !P.getrennt ? "" : "disabled"}>${text}</button>${cnpGrund()}`;
  const vonVorn = `<button class="knopf" data-t="anleitung">${tr("Drähte neu stecken")}</button>`;
  const zeile = (t, w) => `<div class="zeile"><span class="links"><span class="titel">${t}</span></span><span class="r">${esc(w)}</span></div>`;
  const ANSICHT = {
    laden: () => meldung("warte", tr("Wird geladen")),
    getrennt: () => meldung("stumm", tr("Keine Verbindung"), tr("Der ESP antwortet nicht")),
    fehlt: () => `<div class="karte"><p class="lesetext">${tr("Diese Seite gibt es nur mit der Originalplatine.")}</p></div>`,
    start: () => {
      const eigene = ["programm", "lader"].includes(P.software.modus);
      return meldung("chip", eigene ? tr("Eigene Software ist schon da") : tr("Eigene Software aufspielen"), eigene ? tr("Neue Versionen kommen über CN4") : tr("Rockets Software geht dabei endgültig verloren"))
        + `<h2>${tr("Bereitlegen")}</h2><div class="liste">${zeile(tr("ESP mit USB-Kabel"), "1")}${zeile(tr("Drähte zu CNP"), "3")}${zeile(tr("Drahtbrücke"), "1")}${zeile(tr("Messgerät mit Piepser"), "1")}</div>
        <div class="hp-knoepfe">${eigene ? `<a class="knopf haupt" href="#/platine-software">${tr("Zum Update über CN4")}</a>` : ""}<button class="knopf ${eigene ? "" : "haupt"}" data-t="anleitung-start">${tr("Anleitung starten")}</button>
        <button class="knopf" data-t="bereit">${tr("Drähte stecken schon")}</button></div>`;
    },
    hand: a => handgriff(listeJetzt(), a.n),
    abbau: a => handgriff(ABBAU, a.n),
    bruecke: a => a.ziehen
      ? kopf(tr("Jetzt die Brücke herausziehen"), tr("Nur am Stift 10. Drähte bleiben.")) + `<div class="karte hp-bild hp-jetzt">${zero({ bruecke: "weg", usb: "steckt" }, tr("Brücke an Stift 10 herausziehen"))}</div>`
        + (a.text ? `<p class="hp-grund">${esc(kernText(a.text))}</p>` : "")
        + `<div class="hp-knoepfe"><button class="knopf haupt" data-t="ansehen" ${a.knopf ? "" : "disabled"}>${tr("Brücke ist weg, Chip ansehen")}</button>${a.text ? vonVorn : ""}</div>`
      : kopf(tr("Brücke noch stecken lassen"), tr("Der ESP bereitet sich vor")) + `<div class="karte hp-bild">${zero({ bruecke: "steckt", usb: "steckt" }, tr("Die Brücke steckt"))}</div>${pille("warte", P.getrennt ? tr("Wartet auf den ESP") : tr("Wartet auf den Chip"))}
        <div class="hp-knoepfe">${vonVorn}</div>`,
    bereit: () => meldung("chip", tr("Chip ansehen"), tr("Dabei wird nur gelesen")) + `<div class="hp-knoepfe">${ansehenKnopf()}${vonVorn}</div>`,
    lauf: a => {
      const l = P.software?.lauf, live = !schickt && !a.ruht && l?.art === a.art, lang = a.art === "cnp_aufspielen";
      return kopf(lang ? tr("Software wird aufgespielt") : tr("Chip wird angesehen"), lang ? tr("Meist anderthalb bis zwei Minuten") : tr("Dauert wenige Sekunden"))
        + `<div class="hp-lauf">${ring(live && l.prozent != null ? l.prozent : null)}${live ? ablauf(CNP_SCHRITTE.filter(([id]) => lang || !["loeschen", "schreiben"].includes(id)), l.schritt) : ""}</div>
        ${pille("achtung", tr("USB nicht abziehen"))}${a.ruht ? pille("warte", tr("WLAN ruht, kommt von selbst wieder")) : ""}`;
    },
    chip: () => {
      const v = P.software?.mitgeliefert?.version, gut = darfAufspielen(C);
      const fremd = C.software === "fremd", fehlt = fremd ? "" : schutzFehlt(C);
      // Nach dem Ausschalten: Besteht nur, wenn der Chip offen ist und unsere Software trägt (Ablauf 4.8)
      const k = !!merk.kontrolle, offen = C.software === "eigene" && !C.gesperrt, besteht = k && offen;
      // Ohne Kontrolle (neuer Tab, Neustart) führt von eigener Software der Weg zu ihr, nicht zum erneuten Löschen
      const weiter = besteht ? ["abbau", tr("Weiter zum Einbauen")] : offen ? ["kontrolle", tr("Weiter zur Kontrolle")] : null;
      return (k ? meldung(besteht ? "gut" : "achtung", besteht ? tr("Kontrolle gut") : tr("Kontrolle nicht bestanden"), besteht ? tr("Offen, mit eigener Software") : tr("Nicht einbauen"), C.text || undefined)
        : meldung(gut || offen ? "gut" : "achtung", fremd ? tr("Fremde Software auf dem Chip") : (!offen && fehlt) || tr("Chip gefunden"), fremd ? tr("Erst auslesen und sichern") : !offen && fehlt ? tr("Aufspielen ist noch gesperrt") : "", C.text || undefined))
        + `<div class="liste">${zeile(tr("Darauf ist"), CHIP_SOFTWARE[C.software] || tr("Unbekannte Software"))}${zeile(tr("Auslesen"), C.gesperrt ? "gesperrt" : tr("möglich"))}${zeile(tr("Chipnummer"), `… ${String(C.chip).slice(-6)}`)}${v && !fremd ? zeile(tr("Neu kommt"), tr("Version {v}", { v })) : ""}</div>
        <div class="hp-knoepfe">${weiter ? `<button class="knopf haupt" data-t="${weiter[0]}">${weiter[1]}</button>` : ""}${gut ? `<button class="knopf ${weiter ? "" : "haupt"}" data-t="loeschen">${weiter ? tr("Noch einmal aufspielen") : tr("Weiter zum Aufspielen")}</button>` : ""}<button class="knopf" data-t="ansehen">${tr("Nochmal ansehen")}</button></div>${cnpGrund()}`;
    },
    loeschen: () => {
      const v = verlust(C.software);
      return meldung("achtung", v.titel, v.unter) + `<div class="karte hp-tippen"><label for="hp-ja">${tr("Zum Bestätigen eintippen")}</label><p class="hp-wort">${BESTAETIGUNG}</p>
        <input id="hp-ja" type="text" autocomplete="off" autocapitalize="characters" autocorrect="off" spellcheck="false" enterkeyhint="done"></div>
        <div class="hp-knoepfe"><button class="knopf hp-endgueltig" data-t="aufspielen" disabled>${tr("Löschen und aufspielen")}</button><button class="knopf" data-t="chip">${tr("Zurück")}</button></div>`;
    },
    fehler: a => meldung("fehler", a.art === "cnp_aufspielen" ? tr("Aufspielen nicht fertig") : tr("Chip nicht bereit"))
      + `<div class="karte"><p class="lesetext">${esc(kernText(a.text) || tr("Der ESP nennt keinen Grund."))}</p></div><div class="hp-knoepfe">${ansehenKnopf(tr("Chip neu ansehen"))}${vonVorn}</div>`,
    offen: () => meldung("achtung", tr("Nicht gestartet"), tr("Der Auftrag kam nicht an")) + `<div class="hp-knoepfe">${ansehenKnopf()}</div>`,
    neustart: a => meldung("achtung", tr("Der ESP hat neu begonnen"), a.art === "cnp_aufspielen" ? tr("Ergebnis offen, bitte Chip ansehen") : tr("Bitte noch einmal ansehen"),
      tr("Ob das Aufspielen fertig wurde, weiß der ESP nach einem Neustart nicht mehr. Ein Blick auf den Chip zeigt es.\nSchlägt das Ansehen fehl: USB ab, zehn Sekunden warten, die fünf Messungen wiederholen, Brücke stecken, USB wieder ein.")) + `<div class="hp-knoepfe">${ansehenKnopf()}${vonVorn}</div>`,
    fertig: a => ausgeglichen(a.text) ? meldung("achtung", tr("Noch einmal aufspielen"), tr("Der Chip musste ein Bit ausgleichen"), kernText(a.text)) + `<div class="hp-knoepfe">${ansehenKnopf()}<button class="knopf" data-t="kontrolle">${tr("Trotzdem weiter zur Kontrolle")}</button></div>`
      : meldung("gut", tr("Aufgespielt und geprüft"), "", kernText(a.text) || undefined) + `<div class="hp-knoepfe"><button class="knopf haupt" data-t="kontrolle">${tr("Weiter zur Kontrolle")}</button></div>`,
  };
  function zeichnen() {
    if (!el) return;
    const a = ansicht();
    // Ohne WLAN weiterzumachen gehört hier dazu: kein rotes Band, keine blasse Seite
    document.body.classList.toggle("hp-still", ["hand", "abbau", "bruecke", "lauf"].includes(a.v));
    setHTML(el, ANSICHT[a.v](a));
    if (a.v === "loeschen") { const f = el.querySelector("#hp-ja"); if (f.value !== getippt) f.value = getippt; pruefen(); }
    const stelle = a.v + (a.n ?? "") + (a.ziehen ?? "");
    if (zuletzt !== null && zuletzt !== stelle) window.scrollTo(0, 0);
    zuletzt = stelle;
    uhrStellen();
  }
  /** Zeit seit dem Start im Ring. Eigener Schreibweg, damit der Ring nicht jede Sekunde neu beginnt. */
  function uhrStellen() {
    const m = el?.querySelector(".hp-ring.kreist .hp-ring-mitte"), t0 = merk.auftrag?.start;
    if (!m || !t0) return;
    const s = Math.max(0, Math.round((Date.now() - t0) / 1000)), t = `${Math.floor(s / 60)}:${String(s % 60).padStart(2, "0")}`;
    if (m.textContent !== t) m.textContent = t;
  }
  const pruefen = () => { const b = el.querySelector("[data-t=aufspielen]"); if (b) b.disabled = !bestaetigt(getippt); };

  // ---- Aufträge
  async function auftrag(art, senden) {
    if (schickt) return;
    const vorher = merk;
    // Nach jedem Schreiben gilt die Kontrolle neu: nur das Ansehen behält sie
    merke({ wo: "auftrag", kontrolle: art === "cnp_ansehen" ? merk.kontrolle : undefined, auftrag: { art, start: Date.now(), vorher: { cnp: C?.zeit ?? null, letztes: P.software?.letztes?.zeit ?? null }, antwort: null } });
    schickt = art; getippt = ""; zeichnen();
    try {
      await senden();
      merke({ ...merk, auftrag: { ...merk.auftrag, antwort: true } });
    } catch (e) {
      if (e.status !== 0) { merke(vorher); toast(e.message, true); }   // abgelehnt: nichts gestartet. Status 0: offen, das klärt der Stand
    }
    // Ein Stand, der schon vor dem Auftrag unterwegs war, zählt nicht: erst der zweite ist sicher frisch
    await platineLaden(); await stand();
    schickt = null;
    zeichnen(); takt?.gleich();
  }
  const ansehen = () => auftrag("cnp_ansehen", () => platineApi("POST", "cnp/ansehen", {}, { timeout: 6000 }));
  function aufspielen() {
    if (!bestaetigt(getippt) || !darfAufspielen(C)) return;
    const chip = C.chip;
    auftrag("cnp_aufspielen", () => platineApi("POST", "cnp/aufspielen", { chip, bestaetigung: BESTAETIGUNG }, { timeout: 6000 }));
  }

  const TUN = {
    ansehen, aufspielen,
    "anleitung-start": () => merke({ wo: "hand", n: 0 }),
    anleitung: () => merke({ wo: "hand", n: 2 }),
    bereit: () => merke({ wo: "hand", n: MESSEN }),   // auch wer die Drähte schon gesteckt hat, misst sie
    loeschen: () => { getippt = ""; merke({ wo: "loeschen", kontrolle: merk.kontrolle }); },
    chip: () => { getippt = ""; merke({ wo: "chip", kontrolle: merk.kontrolle }); },
    kontrolle: () => merke({ wo: "hand", n: 0, kontrolle: { ...merk, kontrolle: undefined } }),
    abbau: () => merke({ wo: "abbau", n: 0 }),
    ende: () => merke({}),
    haken: b => {
      const i = Number(b.dataset.i), h = new Set(merk.haken);
      if (!h.delete(i)) h.add(i);
      merke({ ...merk, n: nJetzt(), haken: [...h] });
    },
    weiter: () => {
      const liste = listeJetzt(), jetzt = nJetzt(), n = jetzt + 1;
      if (liste[jetzt].messen && !abgehakt(merk.haken, liste[jetzt].messen)) return;
      if (merk.wo === "hand" && n >= liste.length) { C = null; merke({ wo: "bruecke", kontrolle: merk.kontrolle }); takt.gleich(); }
      else merke({ wo: merk.wo, n, kontrolle: merk.kontrolle, haken: merk.wo === "hand" ? merk.haken : undefined });
    },
    // Zurück heißt: Es kann umgesteckt worden sein. Die Haken verfallen
    zurueck: () => {
      const n = nJetzt();
      merke(n ? { wo: merk.wo, n: n - 1, kontrolle: merk.kontrolle } : merk.wo === "abbau" ? { wo: "abbau", n: 0 } : merk.kontrolle || {});
    },
  };

  return {
    aufbauen(e) {
      el = e;
      el.addEventListener("click", ev => {
        const b = ev.target.closest("[data-t]");
        if (!b || b.disabled) return;
        TUN[b.dataset.t]?.(b);
        if (el) zeichnen();
        if (b.dataset.t === "haken") el?.querySelector(`[data-i="${b.dataset.i}"]`)?.focus({ preventScroll: true });
      });
      el.addEventListener("input", ev => { if (ev.target.id === "hp-ja") { getippt = ev.target.value; pruefen(); } });
      zeichnen();
      takt = takten(laden, () => 1000);
      uhr = setInterval(uhrStellen, 500);
    },
    zustand() {},
    abbauen() { takt?.aus(); clearInterval(uhr); document.body.classList.remove("hp-still"); el = null; },
  };
}
