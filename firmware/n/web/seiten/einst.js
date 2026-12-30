// Unterseiten der Einstellungen (wie die Gruppen der iPhone-Einstellungen): shot (Kaffee › Shot-Ziel),
// erinnerungen (je Wartung Stand, Intervall und „Erledigt“), aussehen (App und Display, Einstellungen › Aussehen), anzeige, status-led, licht, toene, mini
// (Einstellungen › Geräte).
// Alles sind Regeln (PUT /api/v1/regeln); ein ab Werk nicht gesetzter Wert wird in seiner Zeile festgelegt.
import { verlaufReihenfolge, verlaufErstSetzen } from "../reihenfolge.js";
import { S, esc, setHTML, zahl, w, api, absichtSenden, laufendFuer, toast, AUSSEHEN, ohneDisplay, abfrageTakt } from "../app.js";
import { ZIEL_REGELN, ZIEL_NAMEN, zielSchritt, zielText } from "../ziel.js";
import { ersatzDa, originalDa, regelDa, regelSeite, zustandNr, lichtDa, schonerDa, einstHolen, einstBinden, einstKennt, einstZeile } from "../regel.js";
import { geraeteAbschnitt, geraeteBinden, miniSoftware, wahlZeile, schalterZeile } from "../geraete.js";
import { regelZeile, regelKlick } from "../komma.js";
import { I, DREH, schalter, regelFehler, rezeptName, zielJetzt, laeuftNoch, kopfInfo, blatt } from "../ui.js";
import { t as tr, locale } from "../sprache.js";

// Shot-Ziel: drei Regeln, die zusammenpassen müssen (Ziel von < Ziel bis < Zu lang ab). − und + ziehen den Nachbarn mit
// (zielKlick), er leuchtet dann kurz auf. Bringt das aktive Rezept sein eigenes Ziel mit, steht das oben: Es gilt zuerst.
const ziel = { mit: [], kette: Promise.resolve(), abbruch: 0 };
function shot(r, { rezepte }) {
  const z = zielJetzt(), rz = z?.rezept_id != null ? rezepte?.find(x => x.id === z.rezept_id) : null;
  const vorrang = z?.rezept_id != null ? `<div class="liste"><a class="zeile tipp" href="#/rezepte"><span class="links"><span class="titel">${tr("Aktives Rezept")}</span>${rz ? `<span class="sub">${esc(rezeptName(rz))}</span>` : ""}</span>
      <span class="r"><span class="nw">${zielText(z)}</span>${I.chev}</span></a></div><h2>${tr("Ohne Rezept")}</h2>` : "";
  return `${kopfInfo(tr("Shot-Ziel"), tr("Mit einem Shot-Ziel bewertet die Maschine jeden Shot: zu kurz, im Ziel, zu lang. „Zu lang ab“ ist freiwillig und färbt sehr lange Shots rot.\nEin aktives Rezept mit eigenem Shot-Ziel gilt zuerst, die Werte ohne Rezept danach.\nStößt ein Wert an seinen Nachbarn, rückt dieser mit."))}${vorrang}<div class="liste">
      ${ZIEL_REGELN.map((id, i) => regelZeile(r, id, ZIEL_NAMEN[i], "", ziel.mit.includes(i))).join("")}</div>
    <h2>${tr("Bezug")}</h2><div class="liste">
      ${regelZeile(r, "shot.dosis_doppelt_g", tr("Kaffee je Bezug"))}</div>
    ${ersatzDa() ? `<div class="abstand"></div><div class="liste"><a class="zeile tipp" href="#/waage"><span class="links"><span class="titel">${tr("Waage unter der Tasse")}</span></span><span class="r">${I.chev}</span></a></div>` : ""}`;
}
// Wartungen (GET /api/v1/wartung): je Wartung Stand, Intervall und „Erledigt“, jederzeit, nicht erst wenn fällig
const WARTUNGEN = [["rueckspuelen", tr("Rückspülen"), "wartung.rueckspuelen_bezuege"], ["filter", tr("Wasserfilter"), "wartung.filter_monate"], ["entkalken", tr("Entkalken"), "wartung.entkalken_monate"]];
/** Wie lange oder wie viele Bezüge das letzte Mal her ist. */
function pflegeHer(x) {
  if (!x || !x.verwertbar || x.seit == null) return tr("Noch keine Daten");
  if (x.grundlage === "bezuege") return x.seit === 0 ? tr("Seither kein Bezug") : `${tr("Vor {a}", { a: zahl(x.seit) })} ${x.seit === 1 ? tr("Bezug") : tr("Bezügen")}`;
  const monate = Math.round(x.seit / 30.44);   // Eine Kesselmaschine entkalkt man alle zwei bis drei Jahre: ab zwei Monaten sagen Tage nichts mehr
  return x.seit === 0 ? tr("Heute") : monate >= 2 ? tr("Vor {a} Monaten", { a: zahl(monate) }) : `${tr("Vor {a}", { a: zahl(x.seit) })} ${x.seit === 1 ? tr("Tag") : tr("Tagen")}`;
}
/** Wann die Wartung wieder dran ist. */
function pflegeFaellig(x) {
  if (!x || !x.verwertbar || x.intervall == null) return "";   // ohne Intervall sagt das „Festlegen“ darunter alles
  if (x.faellig) return tr("Jetzt fällig");
  if (!x.intervall) return tr("Erinnerung aus");
  if (x.grundlage === "bezuege") { const n = Math.max(0, x.intervall - x.seit); return `${tr("Fällig in {a}", { a: zahl(n) })} ${n === 1 ? tr("Bezug") : tr("Bezügen")}`; }
  return x.faellig_ab ? tr("Fällig ab {a}", { a: new Date(x.faellig_ab + "T12:00").toLocaleDateString(locale(), { day: "numeric", month: "long", year: "numeric" }) }) : "";
}
/** Unterzeile bei „Erinnern alle“, wenn die Wasserhärte den Abstand kürzt. */
function haerteSub(r, x) {
  const gesetzt = r["wartung.entkalken_monate"], wirksam = x?.intervall;
  if (gesetzt == null || wirksam == null || wirksam === gesetzt) return "";
  return wirksam === 1 ? tr("Wegen der Wasserhärte jeden Monat") : tr("Wegen der Wasserhärte alle {a} Monate", { a: zahl(wirksam) });
}
function erinnerungen(r, { wartung }) {
  const laeuft = laufendFuer("wartung_erledigt");
  return `${kopfInfo(tr("Wasser"), tr("Gemeint ist das Wasser, das in der Maschine ankommt, also nach einem Filter.\nHartes Wasser verkürzt den Abstand fürs Entkalken."))}<div class="liste">
      ${regelZeile(r, "wartung.haerte_dh", tr("Wasserhärte"))}</div>
    ${WARTUNGEN.map(([art, name, regel]) => {
    const x = wartung?.wartungen?.find(w => w.art === art), wann = pflegeFaellig(x);
    const erklaerung = tr("{a}Gezählt wird ab dem letzten „Erledigt“, anfangs ab Inbetriebnahme.", { a: x?.text ? x.text + ".\n" : "" });
    return `${kopfInfo(name, erklaerung)}<div class="liste">
      <div class="zeile"><span class="links"><span class="titel">${esc(pflegeHer(x))}</span>${wann ? `<span class="sub"><span${x.faellig ? ' class="kupfer"' : ""}>${esc(wann)}</span></span>` : ""}</span>
      <span class="r">${laeuft?.zustand === "ausstehend" && laeuft.wert === art ? DREH
        : `<button class="knopf klein${x?.faellig ? " haupt" : ""}" data-erledigt="${art}" data-name="${esc(name)}" aria-label="${tr("{a} erledigt", { a: esc(name) })}">${tr("Erledigt")}</button>`}</span></div>
      ${regelZeile(r, regel, tr("Erinnern alle"), art === "entkalken" ? haerteSub(r, x) : "")}</div>`;
  }).join("")}
    ${ersatzDa() ? `${kopfInfo(tr("Erinnern nach Litern"), tr("Die Liter zählt der Durchflusszähler; ohne ihn bleibt diese Erinnerung stumm. Den Stand zeigt Technik und Service › Diagnose."))}<div class="liste">
      ${regelZeile(r, "wartung.entkalken_liter", tr("Entkalken"), tr("Liter seit dem letzten Entkalken"))}${regelZeile(r, "wartung.filter_liter", tr("Wasserfilter"), tr("Liter seit dem letzten Wechsel"))}</div>` : ""}`;
}
/** Kurze Rückfrage, dann die Absicht wartung_erledigt; danach den neuen Stand holen. */
function erledigtFragen(art, name, laden) {
  blatt(`<div class="blatt-kopf"><button data-b="zu">${tr("Abbrechen")}</button><span class="blatt-titel">${esc(name)}</span><span class="blatt-platz"></span></div>
    <button class="knopf haupt" data-b="ja">${tr("Als erledigt markieren")}</button>`, b => {
    if (b === "ja") absichtSenden("wartung_erledigt", art).then(r => { if (r) laden(); });
    return false;
  });
}
// Auswahl des Aussehens: je eine Miniatur in CSS, keine Bilder. Gespeichert in N wie jede Regel.
const MINI = {
  A: '<i class="mv-karte"><b>93</b><i class="mv-balken"><i></i></i></i>',
  B: '<i class="mv-glas"><i></i></i><b>93</b>',
  C: '<b>93</b><i class="mv-led">' + "<i></i>".repeat(8) + "</i>",
};
function aussehenWahl(r, id, titel, erklaerung) {
  if (!S.rdef[id]) return "";
  return `${erklaerung ? kopfInfo(titel, erklaerung) : `<h2>${esc(titel)}</h2>`}<div class="aussehen-wahl" role="radiogroup" aria-label="${esc(titel)}">${Object.entries(AUSSEHEN).map(([v, name]) =>
    `<button class="aussehen-knopf${r[id] === v ? " an" : ""}" role="radio" aria-checked="${r[id] === v}" data-aussehen-regel="${esc(id)}" data-wert="${v}">
      <span class="mini" data-v="${v}" aria-hidden="true">${MINI[v]}</span><span class="aussehen-name">${esc(name)}</span></button>`).join("")}</div>`;
}
/** Geräte › Status-LED: LED an der Hauptplatine; die übrigen Zeilen nur, wenn sie an ist (wie beim kleinen Display). */
function statusLed(r) {
  if (!lichtDa() || !S.rdef["led.an"]) return "";
  const an = (r["led.an"] ?? S.rdef["led.an"].standard) === "an";
  return `${kopfInfo(tr("Status-LED"), tr("Die LED an der Klemme LAMP der Hauptplatine.\nBeim Aufheizen blinkt sie im Sekundentakt, bei Fehlern schnell. Im Standby heißt „blinkt“: alle 4 Sekunden kurz."))}<div class="liste">
      ${schalterZeile(r, "led.an", tr("Status-LED"))}${an ? wahlZeile(r, "led.standby", tr("Im Standby"), "", { aus: tr("aus"), an: tr("leuchtet"), blinkt: tr("blinkt") })
      + schalterZeile(r, "led.aufheizen", tr("Beim Aufheizen blinken")) + schalterZeile(r, "led.fehler", tr("Bei Fehlern blinken")) : ""}</div>`;
}
function anzeige(r) {
  const zeit = (id, titel) => S.rdef[id] ? `<div class="zeile"><span class="titel">${esc(titel)}</span><span class="r"><input type="time" data-zeit-regel="${esc(id)}" value="${esc(r[id] || "")}" aria-label="${esc(titel)}"></span></div>` : "";
  const gesperrt = w("box.gesperrt") ?? S.zustand?.absichten?.sperre?.aktuell ?? false;
  return `<h2>${tr("Helligkeit")}</h2><div class="liste">
      ${regelZeile(r, "anzeige.helligkeit_tag", tr("Tagsüber"))}${regelZeile(r, "anzeige.helligkeit_nacht", tr("Nachts"))}
      ${lichtDa() ? regelZeile(r, "anzeige.helligkeit_standby", tr("Im Standby")) : ""}
      ${zeit("anzeige.nacht_von", tr("Nachts ab"))}${zeit("anzeige.nacht_bis", tr("Nachts bis"))}</div>
    <h2>${tr("Anzeige")}</h2><div class="liste">
      ${ohneDisplay() && !schonerDa() ? "" : regelZeile(r, "anzeige.schoner_min", tr("Bildschirmschoner"), tr("startet nach"))}
      ${regelZeile(r, "anzeige.bezug_rueckkehr_s", tr("Shot-Anzeige"), tr("bleibt stehen"))}
      ${ohneDisplay() ? "" : schalterZeile(r, "anzeige.shots_taste", tr("Taste „Shots“"))}</div>
    ${ohneDisplay() ? "" : `<h2>${tr("Putzen")}</h2><div class="liste">
      <div class="zeile"><span class="links"><span class="titel">${tr("Bedienung sperren")}</span><span class="sub">${tr("Tasten am Display gesperrt")}</span></span><span class="r">${schalter(!!gesperrt, tr("Bedienung sperren"), `data-sperre="${!gesperrt}"`, laeuftNoch("sperre"))}</span></div></div>`}`;
}
// Die erste Überschrift eines Geräte-Abschnitts wiederholt nur den Seitentitel: weglassen
const ohneKopf = h => h.replace(/^<h2>[^<]*<\/h2>/, "");
// Einstellungen › Region: Einheiten, unabhängig von der Sprache; eine Regel im ESP, gespeichert und gesendet wird immer °C und bar
function region(r, { uhr, uhrEntwurf }) {
  const wahl = (id, titel, werte) => {
    if (!S.rdef[id]) return "";
    const an = r[id] ?? S.rdef[id].standard;
    return `<div class="karte zuerst"><span class="titel">${titel}</span><div class="segment eng einheit-wahl" role="group" aria-label="${titel}">${werte.map(([v, t]) =>
      `<button data-einheit="${id}" data-wert="${v}" class="${an === v ? "an" : ""}" aria-pressed="${an === v}">${t}</button>`).join("")}</div></div>`;
  };
  // Das große Display stellt der ESP selbst um; bis es fertig ist, steht hier still, woran es liegt
  const display = { wartet: tr("Das große Display folgt im nächsten Standby"), laeuft: tr("Das große Display wird umgestellt"), satz_anders: tr("Für das große Display ist ein Display-Update nötig") }[S.zustand?.sprache_display];
  const unter = display && !ohneDisplay() ? `<p class="kartenunter" role="status">${display}</p>` : "";
  const sprache = originalDa() && regelDa() && einstKennt("sprache")
    ? `${kopfInfo(tr("Sprache"), tr("Gilt für die ganze Maschine: App, großes und kleines Display. Umstellen geht hier oder am großen Display."))}<div class="liste">${einstZeile("sprache")}</div>${unter}` : "";
  return `${sprache}${kopfInfo(tr("Einheiten"), tr("Die Temperatur gilt für die ganze Maschine: App, großes und kleines Display. Der Druck gilt nur für die App."))}${wahl("anzeige.temperatur", tr("Temperatur"), [["C", "°C"], ["F", "°F"]])}${wahl("anzeige.druck", tr("Druck"), [["bar", "bar"], ["psi", "psi"]])}${uhrzeit(r, wahl, uhr, uhrEntwurf)}`;
}
/** Uhrzeit: aus dem Internet oder von Hand. Datum und Zeit sind die des ESP (seine Zeitzone), nicht die des Handys. */
function uhrzeit(r, wahl, uhr, entwurf) {
  if (!S.rdef["uhr.quelle"]) return "";
  const feld = (art, typ, titel, wert, mehr = "") => `<div class="zeile"><span class="titel">${titel}</span><span class="r"><input type="${typ}" data-uhr="${art}" value="${esc(entwurf[art] ?? wert)}" aria-label="${titel}"${mehr}></span></div>`;
  const hand = r["uhr.quelle"] !== "manuell" ? "" : `<div class="liste" style="margin-top:12px">
      ${feld("datum", "date", tr("Datum"), uhr?.zeit?.slice(0, 10) ?? "", ' min="2026-01-01" max="2037-12-31"')}${feld("zeit", "time", tr("Uhrzeit"), uhr?.zeit?.slice(11, 16) ?? "")}
      <div class="zeile"><span class="links"><button class="knopf voll" data-uhr-stellen>${tr("Uhr stellen")}</button></span></div></div>`;
  return `${kopfInfo(tr("Uhrzeit"), tr("Internet: Die Uhr stellt sich selbst, passend zur Zeitzone dieses Handys.\nManuell: Die hier gestellte Zeit gilt für die ganze Maschine. Nach einem Stromausfall muss sie neu gestellt werden."))}${wahl("uhr.quelle", tr("Quelle"), [["internet", tr("Internet")], ["manuell", tr("Manuell")]])}${hand}`;
}
// Einstellungen › Aussehen: App und Display getrennt wählbar (an CN4 nur die App)
const aussehenSeite = r => `${aussehenWahl(r, "web.aussehen", tr("App"), tr("Gilt für die App auf jedem Handy."))}
    ${ohneDisplay() ? "" : aussehenWahl(r, "anzeige.aussehen", tr("Display an der Maschine"))}
    ${zuerstZeile()}`;
// Reiter „Verlauf“: welche Seite links steht und sich öffnet; gilt nur für dieses Gerät (dasselbe wie Halten und Ziehen)
function zuerstZeile() {
  const erst = verlaufReihenfolge()[0];
  const knopf = (id, t) => `<button data-verlauf-erst="${id}" class="${erst === id ? "an" : ""}" aria-pressed="${erst === id}">${t}</button>`;
  return `${kopfInfo(tr("Reiter „Verlauf“"), tr("Die erste Seite öffnet sich mit dem Reiter. Gilt nur für dieses Gerät. Geht auch im Reiter selbst: eine Hälfte ziehen, mit dem Finger vorher kurz halten."))}<div class="karte zuerst"><span class="titel">${tr("Zuerst zeigen")}</span><div class="segment eng" role="group" aria-label="${tr("Zuerst zeigen")}">${knopf("logbuch", tr("Bezüge"))}${knopf("heizung", tr("Heizung"))}</div></div>`;
}
/** − oder + am Shot-Ziel. Schnelle Tipps laufen nacheinander, jeder rechnet mit dem Stand, den N nach dem vorigen gemeldet hat.
 *  Alle geänderten Werte gehen in einer Anfrage hinaus, nie steht ein halber Schritt in N. */
function zielKlick(knopf, zeichnen) {
  const feld = ZIEL_REGELN.indexOf(knopf.dataset.regel), richtung = Number(knopf.dataset.r), abbruch = ziel.abbruch;
  ziel.kette = ziel.kette.then(async () => {
    if (abbruch !== ziel.abbruch || !S.regeln) return;   // ein früherer Tipp ist gescheitert: die folgenden nicht nachholen
    const ist = ZIEL_REGELN.map(id => S.regeln[id] ?? null);
    const s = zielSchritt(ist, feld, richtung, ZIEL_REGELN.map(id => S.rdef[id].bereich));
    if (!s.neu) { toast(s.grund); return; }
    const koerper = {};
    ZIEL_REGELN.forEach((id, i) => { if (s.neu[i] !== ist[i]) koerper[id] = s.neu[i]; });
    try { await api("/api/v1/regeln", { methode: "PUT", koerper }); }
    catch (e) { ziel.abbruch++; toast(regelFehler(e), true); return; }
    if (s.mit.length) {
      toast(`${tr("Mitgezogen:")} ${s.mit.map(i => `${ZIEL_NAMEN[i]} ${s.neu[i]} s`.replaceAll(" ", "\u00a0")).join(", ")}`);
      ziel.mit = s.mit;
      clearTimeout(ziel.uhr);
      ziel.uhr = setTimeout(() => { ziel.mit = []; zeichnen(); }, 1600);
    }
    zeichnen();
  });
}
const INHALT = { shot, erinnerungen, anzeige, "status-led": statusLed, region, aussehen: aussehenSeite,
  licht: r => ohneKopf(geraeteAbschnitt("licht", r)), toene: r => ohneKopf(geraeteAbschnitt("summer", r)), mini: (r, { mini, miniSendet }) => ohneKopf(geraeteAbschnitt("mini", r)) + miniSoftware(mini, miniSendet, zustandNr() === 3) };

// Licht, Töne und Mini-Display hängen an der Ersatzplatine: auf der Originalplatine (mit jeder Software) nur der Hinweis
const GERAETE = ["licht", "toene", "mini"];
export function seite(art) { return GERAETE.includes(art) ? regelSeite(() => innen(art), art === "mini" ? regelDa : ersatzDa) : innen(art); }

function innen(art) {
  // Die Regeln hält app.js für alle Seiten (S.regeln): Eine Änderung von einem anderen Handy oder am Display steht sofort hier
  let el, wartung = null, rezepte = null, rezeptId, mini = null, miniSendet = false, miniUhr, wartungUhr, wartungTakt;
  let uhr = null, uhrEntwurf = {}, uhrTakt;
  function zeichnen() {
    if (!el || document.activeElement?.matches?.("[data-zeit-regel], [data-regel-feld], [data-uhr]")) return;
    setHTML(el, S.regeln ? INHALT[art](S.regeln, { wartung, rezepte, mini, miniSendet, uhr, uhrEntwurf }) : `<p class="leise" style="margin:16px">${tr("Lädt …")}</p>`);
  }
  // Update des kleinen Displays: solange es läuft (rund 6 min), nur alle 20 s nachsehen. Jede Abfrage kann ein Paket stören, bei 2 s brach es ab
  async function miniLaden(anfrage) {
    clearTimeout(miniUhr);
    try { mini = await api("/api/v1/platine/mini", anfrage); }
    catch (e) { if (anfrage) toast(e.message, true); }
    miniSendet = false;
    if (!el?.isConnected) return;
    zeichnen();
    if (mini?.laeuft) miniUhr = setTimeout(miniLaden, 20000);
  }
  // Stand der Wartungen: beim Öffnen, alle 15 s und kurz nach „Erledigt“ oder einem neuen Intervall (N rechnet im nächsten Schritt)
  async function wartungLaden() {
    try { wartung = await api("/api/v1/wartung"); } catch { /* bleibt */ }
    zeichnen();
  }
  async function uhrLaden() {
    try { uhr = await api("/api/v1/uhr", { still: true }); } catch { /* bleibt */ }
    zeichnen();
  }
  async function uhrStellen() {
    const datum = uhrEntwurf.datum ?? uhr?.zeit?.slice(0, 10), zeit = uhrEntwurf.zeit ?? uhr?.zeit?.slice(11, 16);
    if (!datum || !zeit) return;
    try { uhr = await api("/api/v1/uhr", { methode: "POST", koerper: { zeit: `${datum}T${zeit}` } }); uhrEntwurf = {}; toast(tr("Uhr gestellt")); }
    catch (e) { toast(e.message, true); }
    zeichnen();
  }
  const wartungGleich = () => { clearTimeout(wartungUhr); wartungUhr = setTimeout(wartungLaden, 1200); };
  return {
    async aufbauen(e) {
      el = e;
      el.addEventListener("click", async ev => {
        if (ev.target.closest("[data-mini-start]")) {
          miniSendet = true; zeichnen();
          miniLaden({ methode: "POST", koerper: { aktion: "starten" } });
          return;
        }
        const rg = ev.target.closest("[data-regel]");
        if (rg) {
          if (ZIEL_REGELN.includes(rg.dataset.regel) && rg.dataset.r !== "0") zielKlick(rg, zeichnen);
          else if (await regelKlick(S.regeln, rg)) { zeichnen(); if (art === "erinnerungen") wartungGleich(); }
          return;
        }
        const erl = ev.target.closest("[data-erledigt]");
        if (erl) { erledigtFragen(erl.dataset.erledigt, erl.dataset.name, wartungGleich); return; }
        const au = ev.target.closest("[data-aussehen-regel]");
        if (au) {
          const id = au.dataset.aussehenRegel, v = au.dataset.wert;
          if (S.regeln?.[id] === v) return;
          // Antwort enthält die Regeln; das Aussehen der App wechselt dabei sofort (app.js, api)
          try { await api("/api/v1/regeln", { methode: "PUT", koerper: { [id]: v } }); }
          catch (e) { toast(regelFehler(e), true); }
          zeichnen(); return;
        }
        if (ev.target.closest("[data-uhr-stellen]")) { await uhrStellen(); return; }
        const eh = ev.target.closest("[data-einheit]");
        if (eh) {
          // Die Antwort enthält die Regeln; app.js stellt dann alle Seiten um
          try { await api("/api/v1/regeln", { methode: "PUT", koerper: { [eh.dataset.einheit]: eh.dataset.wert } }); }
          catch (e) { toast(regelFehler(e), true); }
          if (eh.dataset.einheit === "uhr.quelle") { uhrEntwurf = {}; await uhrLaden(); return; }
          zeichnen(); return;
        }
        const ve = ev.target.closest("[data-verlauf-erst]");
        if (ve) { verlaufErstSetzen(ve.dataset.verlaufErst); zeichnen(); return; }
        const s = ev.target.closest("[data-sperre]");
        if (s && !s.disabled) await absichtSenden("sperre", s.dataset.sperre === "true");
      });
      geraeteBinden(el, zeichnen);
      if (art === "region") {
        einstBinden(el, zeichnen);
        el.addEventListener("input", ev => { const f = ev.target.closest?.("[data-uhr]"); if (f) uhrEntwurf[f.dataset.uhr] = f.value; });
        uhrLaden();
        uhrTakt = abfrageTakt(uhrLaden, 15000);
      }
      el.addEventListener("change", async ev => {
        const id = ev.target.dataset?.zeitRegel;
        if (!id) return;
        ev.target.blur();
        try { await api("/api/v1/regeln", { methode: "PUT", koerper: { [id]: ev.target.value } }); }
        catch (e) { toast(regelFehler(e), true); }
        zeichnen();
      });
      zeichnen();
      try { await api("/api/v1/regeln"); } catch { toast(tr("Einstellungen ließen sich nicht laden."), true); }
      if (art === "mini" && originalDa()) miniLaden();
      if (art === "region") einstHolen(zeichnen, true);
      if (art === "erinnerungen" && el.isConnected) { wartungTakt = abfrageTakt(wartungLaden, 15000); await wartungLaden(); }
      zeichnen();
    },
    abbauen() { clearInterval(wartungTakt); clearInterval(uhrTakt); clearTimeout(wartungUhr); },
    zustand() {
      // Name des Rezepts, dessen Ziel gilt: nur holen, wenn ein anderes aktiv wird
      const id = art === "shot" ? zielJetzt()?.rezept_id ?? null : null;
      if (id !== null && id !== rezeptId) api("/api/v1/rezepte").then(r => { rezepte = r.rezepte; zeichnen(); }, () => {});
      rezeptId = id;
      if (art === "region") einstHolen(zeichnen);   // beim Direktaufruf ist der Regelrechner erst jetzt bekannt
      zeichnen();
    },
  };
}
