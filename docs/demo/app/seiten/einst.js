// Unterseiten der Einstellungen (wie die Gruppen der iPhone-Einstellungen): shot (Kaffee › Zielfenster und Waage),
// erinnerungen (je Wartung Stand, Intervall und „Erledigt“), aussehen (App und Display, Einstellungen › Aussehen), anzeige, licht, toene, mini
// (Einstellungen › An der Maschine).
// Alles sind Regeln (PUT /api/v1/regeln); ein ab Werk nicht gesetzter Wert wird in seiner Zeile festgelegt.
import { kaffeeReihenfolge, kaffeeErstSetzen } from "../reihenfolge.js";
import { S, esc, setHTML, zahl, w, api, absichtSenden, laufendFuer, toast, AUSSEHEN, ohneDisplay } from "../app.js";
import { ZIEL_REGELN, ZIEL_NAMEN, zielSchritt, zielText } from "../ziel.js";
import { ersatzDa, originalDa, regelDa, regelSeite, zustandNr, lichtDa } from "../regel.js";
import { geraeteAbschnitt, geraeteBinden, miniSoftware, wahlZeile, schalterZeile } from "../geraete.js";
import { regelZeile, regelKlick } from "../komma.js";
import { I, DREH, schalter, regelFehler, rezeptName, zielJetzt, laeuftNoch, kopfInfo, blatt } from "../ui.js";

// Zielzeit: drei Regeln, die zusammenpassen müssen (Ziel von < Ziel bis < Zu lang ab). − und + ziehen den Nachbarn mit
// (zielKlick), er leuchtet dann kurz auf. Bringt das aktive Rezept sein eigenes Ziel mit, steht das oben: Es gilt zuerst.
const ziel = { mit: [], kette: Promise.resolve(), abbruch: 0 };
function shot(r, { rezepte }) {
  const z = zielJetzt(), rz = z?.rezept_id != null ? rezepte?.find(x => x.id === z.rezept_id) : null;
  const vorrang = z?.rezept_id != null ? `<div class="liste"><a class="zeile tipp" href="#/rezepte"><span class="links"><span class="titel">Aktives Rezept</span>${rz ? `<span class="sub">${esc(rezeptName(rz))}</span>` : ""}</span>
      <span class="r"><span class="nw">${zielText(z)}</span>${I.chev}</span></a></div><h2>Ohne Rezept</h2>` : "";
  return `${kopfInfo("Zielzeit", "Mit Zielzeit bewertet die Maschine jeden Shot: zu kurz, im Ziel, zu lang. „Zu lang ab“ ist freiwillig und färbt sehr lange Shots rot.\nEin aktives Rezept mit eigener Zielzeit gilt zuerst, die Werte ohne Rezept danach.\nStößt ein Wert an seinen Nachbarn, rückt dieser mit.")}${vorrang}<div class="liste">
      ${ZIEL_REGELN.map((id, i) => regelZeile(r, id, ZIEL_NAMEN[i], "", ziel.mit.includes(i))).join("")}</div>
    <h2>Bezug</h2><div class="liste">
      ${regelZeile(r, "shot.dosis_doppelt_g", "Kaffee je Bezug")}</div>
    ${ersatzDa() ? geraeteAbschnitt("waage", r) : ""}`;
}
// Wartungen (GET /api/v1/wartung): je Wartung Stand, Intervall und „Erledigt“, jederzeit, nicht erst wenn fällig
const WARTUNGEN = [["rueckspuelen", "Rückspülen", "wartung.rueckspuelen_bezuege"], ["filter", "Wasserfilter", "wartung.filter_monate"], ["entkalken", "Entkalken", "wartung.entkalken_monate"]];
/** Wie lange oder wie viele Bezüge das letzte Mal her ist. */
function pflegeHer(x) {
  if (!x || !x.verwertbar || x.seit == null) return "Noch keine Daten";
  if (x.grundlage === "bezuege") return x.seit === 0 ? "Seither kein Bezug" : `Vor ${zahl(x.seit)} ${x.seit === 1 ? "Bezug" : "Bezügen"}`;
  const monate = Math.round(x.seit / 30.44);   // Eine Kesselmaschine entkalkt man alle zwei bis drei Jahre: ab zwei Monaten sagen Tage nichts mehr
  return x.seit === 0 ? "Heute" : monate >= 2 ? `Vor ${zahl(monate)} Monaten` : `Vor ${zahl(x.seit)} ${x.seit === 1 ? "Tag" : "Tagen"}`;
}
/** Wann die Wartung wieder dran ist. */
function pflegeFaellig(x) {
  if (!x || !x.verwertbar || x.intervall == null) return "";   // ohne Intervall sagt das „Festlegen“ darunter alles
  if (x.faellig) return "Jetzt fällig";
  if (!x.intervall) return "Erinnerung aus";
  if (x.grundlage === "bezuege") { const n = Math.max(0, x.intervall - x.seit); return `Fällig in ${zahl(n)} ${n === 1 ? "Bezug" : "Bezügen"}`; }
  return x.faellig_ab ? `Fällig ab ${new Date(x.faellig_ab + "T12:00").toLocaleDateString("de-DE", { day: "numeric", month: "long", year: "numeric" })}` : "";
}
function erinnerungen(r, { wartung }) {
  const laeuft = laufendFuer("wartung_erledigt");
  return `${WARTUNGEN.map(([art, name, regel]) => {
    const x = wartung?.wartungen?.find(w => w.art === art), wann = pflegeFaellig(x);
    const erklaerung = `${x?.text ? x.text + ".\n" : ""}Gezählt wird ab dem letzten „Erledigt“, anfangs ab Inbetriebnahme.`;
    return `${kopfInfo(name, erklaerung)}<div class="liste">
      <div class="zeile"><span class="links"><span class="titel">${esc(pflegeHer(x))}</span>${wann ? `<span class="sub"><span${x.faellig ? ' class="kupfer"' : ""}>${esc(wann)}</span></span>` : ""}</span>
      <span class="r">${laeuft?.zustand === "ausstehend" && laeuft.wert === art ? DREH
        : `<button class="knopf klein${x?.faellig ? " haupt" : ""}" data-erledigt="${art}" data-name="${esc(name)}" aria-label="${esc(name)} erledigt">Erledigt</button>`}</span></div>
      ${regelZeile(r, regel, "Erinnern alle")}</div>`;
  }).join("")}
    ${ersatzDa() ? `${kopfInfo("Erinnern nach Litern", "Die Liter zählt der Durchflusszähler; ohne ihn bleibt diese Erinnerung stumm. Den Stand zeigt Technik und Service › Diagnose.")}<div class="liste">
      ${regelZeile(r, "wartung.entkalken_liter", "Entkalken", "Liter seit dem letzten Entkalken")}${regelZeile(r, "wartung.filter_liter", "Wasserfilter", "Liter seit dem letzten Wechsel")}</div>` : ""}`;
}
/** Kurze Rückfrage, dann die Absicht wartung_erledigt; danach den neuen Stand holen. */
function erledigtFragen(art, name, laden) {
  blatt(`<div class="blatt-kopf"><button data-b="zu">Abbrechen</button><span class="blatt-titel">${esc(name)}</span><span class="blatt-platz"></span></div>
    <button class="knopf haupt" data-b="ja">Als erledigt markieren</button>`, b => {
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
/** Status-LED an der Hauptplatine; die übrigen Zeilen nur, wenn sie an ist (wie beim kleinen Display). */
function statusLed(r) {
  if (!lichtDa() || !S.rdef["led.an"]) return "";
  const an = (r["led.an"] ?? S.rdef["led.an"].standard) === "an";
  return `${kopfInfo("Status-LED", "Die LED an der Klemme LAMP der Hauptplatine.\nBeim Aufheizen blinkt sie im Sekundentakt, bei Fehlern schnell. Im Standby heißt „blinkt“: alle 4 Sekunden kurz.")}<div class="liste">
      ${schalterZeile(r, "led.an", "Status-LED")}${an ? wahlZeile(r, "led.standby", "Im Standby", "", { aus: "aus", an: "leuchtet", blinkt: "blinkt" })
      + schalterZeile(r, "led.aufheizen", "Beim Aufheizen blinken") + schalterZeile(r, "led.fehler", "Bei Fehlern blinken") : ""}</div>`;
}
function anzeige(r) {
  const zeit = (id, titel) => S.rdef[id] ? `<div class="zeile"><span class="titel">${esc(titel)}</span><span class="r"><input type="time" data-zeit-regel="${esc(id)}" value="${esc(r[id] || "")}" aria-label="${esc(titel)}"></span></div>` : "";
  const gesperrt = w("box.gesperrt") ?? S.zustand?.absichten?.sperre?.aktuell ?? false;
  return `<h2>Helligkeit</h2><div class="liste">
      ${regelZeile(r, "anzeige.helligkeit_tag", "Tagsüber")}${regelZeile(r, "anzeige.helligkeit_nacht", "Nachts")}
      ${lichtDa() ? regelZeile(r, "anzeige.helligkeit_standby", "Im Standby") : ""}
      ${zeit("anzeige.nacht_von", "Nachts ab")}${zeit("anzeige.nacht_bis", "Nachts bis")}</div>
    ${statusLed(r)}
    <h2>Anzeige</h2><div class="liste">
      ${ohneDisplay() ? "" : regelZeile(r, "anzeige.schoner_min", "Bildschirmschoner", "startet nach")}
      ${regelZeile(r, "anzeige.bezug_rueckkehr_s", "Shot-Anzeige", "bleibt stehen")}</div>
    ${ohneDisplay() ? "" : `<h2>Putzen</h2><div class="liste">
      <div class="zeile"><span class="links"><span class="titel">Bedienung sperren</span><span class="sub">Tasten am Display gesperrt</span></span><span class="r">${schalter(!!gesperrt, "Bedienung sperren", `data-sperre="${!gesperrt}"`, laeuftNoch("sperre"))}</span></div></div>`}`;
}
// Die erste Überschrift eines Geräte-Abschnitts wiederholt nur den Seitentitel: weglassen
const ohneKopf = h => h.replace(/^<h2>[^<]*<\/h2>/, "");
// Einstellungen › Region: Einheiten, unabhängig von der Sprache; eine Regel im ESP, gespeichert und gesendet wird immer °C und bar
function region(r) {
  const wahl = (id, titel, werte) => {
    if (!S.rdef[id]) return "";
    const an = r[id] ?? S.rdef[id].standard;
    return `<div class="karte zuerst"><span class="titel">${titel}</span><div class="segment eng einheit-wahl" role="group" aria-label="${titel}">${werte.map(([v, t]) =>
      `<button data-einheit="${id}" data-wert="${v}" class="${an === v ? "an" : ""}" aria-pressed="${an === v}">${t}</button>`).join("")}</div></div>`;
  };
  return `${kopfInfo("Einheiten", "Die Temperatur gilt für die App und das große Display, der Druck nur für die App.")}${wahl("anzeige.temperatur", "Temperatur", [["C", "°C"], ["F", "°F"]])}${wahl("anzeige.druck", "Druck", [["bar", "bar"], ["psi", "psi"]])}`;
}
// Einstellungen › Aussehen: App und Display getrennt wählbar (an CN4 nur die App)
const aussehenSeite = r => `${aussehenWahl(r, "web.aussehen", "App", "Gilt für die App auf jedem Handy.")}
    ${ohneDisplay() ? "" : aussehenWahl(r, "anzeige.aussehen", "Display an der Maschine")}
    ${zuerstZeile()}`;
// Reiter „Kaffee“: welche Seite links steht und sich öffnet; gilt nur für dieses Gerät (dasselbe wie Halten und Ziehen)
function zuerstZeile() {
  const erst = kaffeeReihenfolge()[0];
  const knopf = (id, t) => `<button data-kaffee-erst="${id}" class="${erst === id ? "an" : ""}" aria-pressed="${erst === id}">${t}</button>`;
  return `${kopfInfo("Reiter „Kaffee“", "Die erste Seite öffnet sich mit dem Reiter. Gilt nur für dieses Gerät. Geht auch im Reiter selbst: eine Hälfte halten und ziehen.")}<div class="karte zuerst"><span class="titel">Zuerst zeigen</span><div class="segment eng" role="group" aria-label="Zuerst zeigen">${knopf("rezepte", "Rezepte")}${knopf("logbuch", "Logbuch")}</div></div>`;
}
/** − oder + an der Zielzeit. Schnelle Tipps laufen nacheinander, jeder rechnet mit dem Stand, den N nach dem vorigen gemeldet hat.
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
      toast(`Mitgezogen: ${s.mit.map(i => `${ZIEL_NAMEN[i]} ${s.neu[i]} s`.replaceAll(" ", "\u00a0")).join(", ")}`);
      ziel.mit = s.mit;
      clearTimeout(ziel.uhr);
      ziel.uhr = setTimeout(() => { ziel.mit = []; zeichnen(); }, 1600);
    }
    zeichnen();
  });
}
const INHALT = { shot, erinnerungen, anzeige, region, aussehen: aussehenSeite,
  licht: r => ohneKopf(geraeteAbschnitt("licht", r)), toene: r => ohneKopf(geraeteAbschnitt("summer", r)), mini: (r, { mini, miniSendet }) => ohneKopf(geraeteAbschnitt("mini", r)) + miniSoftware(mini, miniSendet, zustandNr() === 3) };

// Licht, Töne und Mini-Display hängen an der Ersatzplatine: auf der Originalplatine (mit jeder Software) nur der Hinweis
const GERAETE = ["licht", "toene", "mini"];
export function seite(art) { return GERAETE.includes(art) ? regelSeite(() => innen(art), art === "mini" ? regelDa : ersatzDa) : innen(art); }

function innen(art) {
  // Die Regeln hält app.js für alle Seiten (S.regeln): Eine Änderung von einem anderen Handy oder am Display steht sofort hier
  let el, wartung = null, rezepte = null, rezeptId, mini = null, miniSendet = false, miniUhr, wartungUhr, wartungTakt;
  function zeichnen() {
    if (!el || document.activeElement?.matches?.("[data-zeit-regel], [data-regel-feld]")) return;
    setHTML(el, S.regeln ? INHALT[art](S.regeln, { wartung, rezepte, mini, miniSendet }) : `<p class="leise" style="margin:16px">Lädt …</p>`);
  }
  // Update des kleinen Displays: solange es läuft, alle 2 s nachsehen
  async function miniLaden(anfrage) {
    clearTimeout(miniUhr);
    try { mini = await api("/api/v1/platine/mini", anfrage); }
    catch (e) { if (anfrage) toast(e.message, true); }
    miniSendet = false;
    if (!el?.isConnected) return;
    zeichnen();
    if (mini?.laeuft) miniUhr = setTimeout(miniLaden, 2000);
  }
  // Stand der Wartungen: beim Öffnen, alle 15 s und kurz nach „Erledigt“ oder einem neuen Intervall (N rechnet im nächsten Schritt)
  async function wartungLaden() {
    try { wartung = await api("/api/v1/wartung"); } catch { /* bleibt */ }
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
        const eh = ev.target.closest("[data-einheit]");
        if (eh) {
          // Die Antwort enthält die Regeln; app.js stellt dann alle Seiten um
          try { await api("/api/v1/regeln", { methode: "PUT", koerper: { [eh.dataset.einheit]: eh.dataset.wert } }); }
          catch (e) { toast(regelFehler(e), true); }
          zeichnen(); return;
        }
        const ke = ev.target.closest("[data-kaffee-erst]");
        if (ke) { kaffeeErstSetzen(ke.dataset.kaffeeErst); zeichnen(); return; }
        const s = ev.target.closest("[data-sperre]");
        if (s && !s.disabled) await absichtSenden("sperre", s.dataset.sperre === "true");
      });
      geraeteBinden(el, zeichnen);
      el.addEventListener("change", async ev => {
        const id = ev.target.dataset?.zeitRegel;
        if (!id) return;
        ev.target.blur();
        try { await api("/api/v1/regeln", { methode: "PUT", koerper: { [id]: ev.target.value } }); }
        catch (e) { toast(regelFehler(e), true); }
        zeichnen();
      });
      zeichnen();
      try { await api("/api/v1/regeln"); } catch { toast("Einstellungen ließen sich nicht laden.", true); }
      if (art === "mini" && originalDa()) miniLaden();
      if (art === "erinnerungen" && el.isConnected) { wartungTakt = setInterval(wartungLaden, 15000); await wartungLaden(); }
      zeichnen();
    },
    abbauen() { clearInterval(wartungTakt); clearTimeout(wartungUhr); },
    zustand() {
      // Name des Rezepts, dessen Ziel gilt: nur holen, wenn ein anderes aktiv wird
      const id = art === "shot" ? zielJetzt()?.rezept_id ?? null : null;
      if (id !== null && id !== rezeptId) api("/api/v1/rezepte").then(r => { rezepte = r.rezepte; zeichnen(); }, () => {});
      rezeptId = id;
      zeichnen();
    },
  };
}
