// Unterseite „Mühle“ (Einstellungen › Geräte › Mühle): Kaffeemühle an einer smarten Steckdose im WLAN. Oben der
// Schalter, darunter die Automatik (Regeln muehle.einschalten, muehle.nachlauf_s und muehle.aus_mit_standby, dieselben wie am großen Display, Seite 29) und die Mahlempfehlung nach dem Bezug, darunter die Einrichtung.
// Ohne eingerichtete Steckdose steht die Einrichtung oben und die Automatik darunter. Geheimnisse (Schlüssel, Passwort) kommen nie vom ESP zurück:
// ein leeres Feld heißt „unverändert“.
import { esc, setHTML, api, toast, abfrageTakt, S, zahl } from "../app.js";
import { schalter, kopfInfo, blatt, DREH, I } from "../ui.js";
import { regelZeile, regelKlick } from "../komma.js";
import { waageLaden, waageJetzt } from "../waage.js";
import { schalterZeile, geraeteBinden } from "../geraete.js";
import { muehleLaden, muehleZeile, muehleKlick, TYPEN } from "../muehle.js";
import { merossAnlernen } from "../meross_anlernen.js";
import { kopplungscode, matterFehler, matterFormular, matterVerlauf } from "../matter_koppeln.js";
import { t as tr, kernText } from "../sprache.js";

const INFO_EIN = tr("Von Hand: nur über den Schalter.\nMit der Maschine: die Mühle geht mit der Maschine an, auch beim Zurückkommen aus dem Standby.\nWenn durchgewärmt: die Mühle geht an, wenn alle Temperaturen erreicht sind und die Zeit zum Durchwärmen um ist. War die Maschine beim Einschalten noch warm, sofort.\nNur zum Mahlen: „Start“ am großen Display führt durch den Kaffee, beim Schritt „Mahlen“ geht die Mühle an. Nach dem Wiegen läuft sie noch so lange weiter, wie bei „Nachlaufen“ steht, falls etwas fehlt. Mit dem Hebel geht sie sofort aus. Von Hand eingeschaltet, geht sie mit dem nächsten Bezug aus.\nEin Schalten von Hand gilt, bis die Automatik das nächste Mal schaltet.");
const INFO_AUS = tr("Geht die Maschine in den Standby, geht die Mühle aus, egal wie sie eingeschaltet wurde.");
const INFO_EMPFEHLUNG = tr("Nach dem Bezug steht am großen Display und in der App, was du beim nächsten Kaffee ändern kannst: feiner oder gröber mahlen, mehr oder weniger Kaffeemehl. Es ist immer nur eins, das Kaffeemehl geht vor.\nKaffeemehl: So weit darf das Gewogene neben dem Rezept liegen, bevor ein Hinweis kommt.\nMahlgrad: So viel länger als eingestellt darf der Bezug dauern. „Feiner mahlen“ kommt, wenn das Gewicht vor der kürzesten Zeit erreicht ist.");
const INFO_DOSE = tr("Die Suche findet Steckdosen von Shelly, Meross und Tasmota in deinem WLAN. Geräte aus Apple Home zeigt sie nicht, Apple gibt sie nicht weiter. Ein Shelly in der Mühle erscheint hier von selbst, auch wenn er in Apple Home eingebunden ist.\nDie Steckdose muss im selben WLAN sein wie der ESP, die Verbindung bleibt im Haus.\nMeross wird einmal angelernt, ohne Meross-Konto. Shelly und Tasmota brauchen Benutzer und Passwort nur, wenn in der Steckdose eines gesetzt ist.\nBei Tasmota wird das erste Relais geschaltet. Eine Tasmota-Steckdose mit Passwort findet die Suche nicht: Adresse von Hand eintragen.\nEine Matter-Steckdose, auch eine aus Apple Home, koppelst du mit einem Code.");

const INFO_HAND = tr("Damit bleibt die Steckdose in der Meross-App. Die Rocket braucht dafür ihren Geräteschlüssel, von Hand eingetragen.");

const WAHL = [["hand", tr("Von Hand")], ["maschine", tr("Mit der Maschine")], ["aufgeheizt", tr("Wenn durchgewärmt")], ["bedarf", tr("Nur zum Mahlen")]];

export default function seite() {
  let el, stand = null, regeln = null, waage = null, timer, offen = false, typ = null, formStand = "", gebaut = "", gesucht = false, vonHand = false, codeFehler = "", codeWert = "", schaut = false;

  const da = () => waageJetzt()?.quelle === "platine" || !!waage?.eingerichtet;
  const fest = () => stand?.eingerichtet;
  const koppelt = () => !!stand?.matter?.laeuft;
  const typJetzt = () => koppelt() ? "matter" : typ || stand?.typ || "meross";

  function oben() {
    return fest() ? `<div class="liste">${muehleZeile(stand, [stand.name, stand.adresse].filter(Boolean).join(" · "))}</div>` : "";
  }
  // Drei lange Namen passen am iPhone in keine Knopfleiste: je eine Zeile mit Haken
  const wahl = (v, name, an) => `<button type="button" class="zeile tipp wlan-netz" data-regel-setzen="muehle.einschalten" data-wert="${v}" aria-pressed="${an}"><span class="links"><span class="titel">${name}</span></span><span class="r kupfer">${an ? "✓" : ""}</span></button>`;
  function automatik() {
    if (!regeln) return "";
    const ein = regeln["muehle.einschalten"];
    return `${kopfInfo(tr("Einschalten"), INFO_EIN)}<div class="liste">
      ${WAHL.map(([v, name]) => wahl(v, name, ein === v)).join("")}
      ${ein === "aufgeheizt" ? regelZeile(regeln, "bereitschaft.n_min", tr("Durchwärmen")) : ""}
      ${ein === "bedarf" ? regelZeile(regeln, "muehle.nachlauf_s", tr("Nachlaufen")) : ""}</div>
      ${kopfInfo(tr("Ausschalten"), INFO_AUS)}<div class="liste">${schalterZeile(regeln, "muehle.aus_mit_standby", tr("Mit dem Standby"))}</div>`;
  }
  /** Mahlempfehlung: Schalter und Schwellen. Sie braucht die Waage unter der Tasse; ein älterer ESP kennt die Regeln nicht: dann nichts */
  function empfehlung() {
    if (!regeln || !S.rdef["shot.empfehlung"] || !da()) return "";
    const an = (regeln["shot.empfehlung"] ?? "an") === "an", mehl = regeln["shot.dosis_doppelt_g"], p = regeln["shot.empfehlung_dosis_prozent"];
    // In 0,1 g wie im ESP, unter 0,3 g kommt nie ein Hinweis
    const ab = mehl && p ? tr("bei {a} g ab {b} g", { a: zahl(mehl, mehl % 1 ? 1 : 0), b: zahl(Math.max(3, Math.ceil(Math.round(mehl * 10) * p / 100)) / 10, 1) }) : "";
    return `${kopfInfo(tr("Nach dem Bezug"), INFO_EMPFEHLUNG)}<div class="liste">${schalterZeile(regeln, "shot.empfehlung", tr("Mahlempfehlung"))}
      ${an ? regelZeile(regeln, "shot.empfehlung_dosis_prozent", tr("Kaffeemehl ab"), ab) + regelZeile(regeln, "shot.empfehlung_zeit_prozent", tr("Mahlgrad ab")) : ""}</div>`;
  }
  function funde() {
    const l = stand?.gefunden || [];
    if (!l.length) return gesucht && stand && !stand.sucht ? `<p class="lesetext" style="text-align:center">${tr("Nichts gefunden")}</p>` : "";
    return `<div class="liste" style="margin-top:12px">${l.map(f => `<button type="button" class="zeile tipp wlan-netz" data-fund="${esc(f.adresse)}" data-typ="${esc(f.typ)}">
      <span class="links"><span class="titel">${esc(f.name || TYPEN[f.typ] || f.typ)}</span><span class="sub">${f.name ? `${esc(TYPEN[f.typ] || f.typ)} · ` : ""}${esc(f.adresse)} · …${esc(f.kennung)}</span></span>
      <span class="r">${f.gemerkt ? "eingerichtet" : I.chev}</span></button>`).join("")}</div>`;
  }
  function suchKnopf() {
    return stand?.sucht
      ? `<button type="button" class="knopf" disabled>${DREH}${tr("Sucht …")}</button>`
      : `<button type="button" class="knopf" data-suchen>${tr("Steckdose suchen")}</button>`;
  }
  // Gespeichertes gilt nur für die gespeicherte Adresse: Bei einer anderen löscht das Gerät Schlüssel, Benutzer und Passwort
  const dieselbe = () => stand?.typ === typJetzt() && el.querySelector("#m-adresse")?.value.trim() === stand.adresse;
  function platzhalter() {
    const g = dieselbe(), s = el.querySelector("#m-schluessel"), p = el.querySelector("#m-passwort");
    if (s) s.placeholder = g && stand.schluessel_da ? tr("gespeichert") : tr("erforderlich");
    if (p) p.placeholder = g && stand.passwort_da ? tr("gespeichert") : tr("falls gesetzt");
  }
  const typWahl = () => `<div class="segment">${Object.entries(TYPEN).map(([k, n]) => `<button type="button" data-form-typ="${k}" class="${k === typJetzt() ? "an" : ""}" aria-pressed="${k === typJetzt()}">${n}</button>`).join("")}</div>`;
  // Das Formular wird nur neu gebaut, wenn sich Typ oder Gespeichertes ändert: Sonst verlöre das iPhone beim Tippen den Fokus
  function formular() {
    if (typJetzt() === "meross" && !vonHand) return `${typWahl()}<div class="wlan-knoepfe"><button type="button" class="knopf haupt" data-anlernen>${tr("Steckdose anlernen")}</button>
      <button type="button" class="wlan-textknopf" data-hand>${tr("Schlüssel von Hand eingeben")}</button></div>`;
    const t = typJetzt(), gleich = stand?.typ === t;
    if (t === "matter") return `${typWahl()}${koppelt() ? matterVerlauf(stand.matter.schritt) : fest() && gleich ? "" : matterFormular(codeFehler, codeWert)}`;
    const feld = (id, titel, art, platz, wert = "") => `<label class="zeile wlan-feld"><span class="titel">${titel}</span>
      <input id="${id}" type="${art}" autocomplete="off" autocapitalize="off" spellcheck="false" placeholder="${platz}" value="${esc(wert)}"${id === "m-adresse" ? ' inputmode="decimal"' : ""}></label>`;
    const geheim = t === "meross"
      ? feld("m-schluessel", tr("Schlüssel"), "password", gleich && stand?.schluessel_da ? tr("gespeichert") : tr("erforderlich"))
      : feld("m-benutzer", tr("Benutzer"), "text", tr("falls gesetzt")) + feld("m-passwort", tr("Passwort"), "password", gleich && stand?.passwort_da ? tr("gespeichert") : tr("falls gesetzt"));
    return `${typWahl()}${t === "meross" ? kopfInfo(tr("Von Hand"), INFO_HAND) : ""}
      <div class="liste">${feld("m-adresse", tr("Adresse"), "text", "192.168.…", gleich ? stand?.adresse || "" : "")}${geheim}</div>
      <div class="wlan-knoepfe"><button type="button" class="knopf haupt" data-speichern>${tr("Speichern")}</button>${t === "meross" ? `<button type="button" class="wlan-textknopf" data-anlernen>${tr("Steckdose anlernen")}</button>` : ""}</div>`;
  }
  function geruest() {
    gebaut = ""; formStand = "";
    el.innerHTML = `<div class="eng"><div data-teil="oben"></div><div data-teil="automatik"></div>
      <div data-teil="dose"></div><div data-teil="automatik-unten"></div></div>`;
  }
  function zeichnen() {
    if (!el || !stand) return;
    const teil = n => el.querySelector(`[data-teil="${n}"]`);
    setHTML(teil("oben"), oben());
    setHTML(teil("automatik"), fest() ? automatik() + empfehlung() : "");
    setHTML(teil("automatik-unten"), fest() ? "" : automatik() + empfehlung());
    const auf = !fest() || offen || koppelt();
    const art = `${auf}|${fest()}`;
    if (gebaut !== art) {
      gebaut = art;
      formStand = "";
      teil("dose").innerHTML = `${kopfInfo(tr("Steckdose"), INFO_DOSE)}
        ${fest() ? `<div class="liste"><button type="button" class="zeile tipp wlan-netz" data-aendern aria-expanded="${auf}"><span class="links"><span class="titel">${esc(TYPEN[stand.typ] || stand.typ)}</span></span><span class="r">${auf ? tr("Schließen") : tr("Ändern")}</span></button></div>` : ""}
        ${auf ? `<div data-teil="suche" style="margin-top:12px"></div><div data-teil="funde"></div><div data-teil="form" style="margin-top:12px"></div>
          ${fest() ? `<div class="wlan-knoepfe"><button type="button" class="wlan-textknopf" data-entfernen>${tr("Steckdose entfernen")}</button></div>` : ""}` : ""}`;
    }
    if (!auf) return;
    setHTML(teil("suche"), `<div class="wlan-knoepfe" style="margin-top:0">${suchKnopf()}</div>`);
    setHTML(teil("funde"), funde());
    const neu = `${typJetzt()}|${vonHand}|${stand.typ}|${stand.adresse}|${stand.schluessel_da}|${stand.passwort_da}|${koppelt() ? stand.matter.schritt : ""}`;
    if (formStand !== neu) { formStand = neu; teil("form").innerHTML = formular(); }
  }

  // Schlägt schon die erste Abfrage fehl, sagt die Seite das und fragt weiter: Sie baut sich auf, sobald das Gerät antwortet
  async function laden() {
    if (!regeln) { try { regeln = await api("/api/v1/regeln"); } catch { /* nächster Takt */ } }
    if (!waage) waage = await waageLaden();
    const neu = await muehleLaden();
    if (!neu) {
      if (!stand) setHTML(el.querySelector('[data-teil="oben"]'), `<div class="karte"><p class="lesetext">${tr("Keine Verbindung zum Gerät.")}</p></div>`);
      return;
    }
    if (schaut) return;   // zusehen() führt den Stand gerade selbst
    stand = neu;
    zeichnen();
    if (koppelt()) zusehen();   // Seite zwischendurch verlassen: weiter mit dem Verlauf
  }
  async function senden(koerper, ok) {
    try {
      const antwort = await api("/api/v1/muehle", { methode: "POST", koerper });
      if (ok) toast(ok);
      return antwort || true;
    } catch (e) {
      toast(!e.status ? tr("Keine Verbindung zum Gerät.") : kernText(e.daten?.fehler) || tr("Ließ sich nicht speichern."), true);
      return false;
    }
  }
  // Der ESP koppelt, die Seite schaut zu. Den Code kennt danach niemand mehr
  async function koppeln() {
    const feld = el.querySelector("#m-code"), code = kopplungscode(feld.value);
    const zeigen = f => { codeFehler = f; const h = el.querySelector('[data-teil="form"] .form-hinweis'); if (h) h.textContent = matterFehler(f); };
    zeigen("");
    if (!code) { zeigen("code"); return; }
    feld.blur();
    try { await api("/api/v1/muehle", { methode: "POST", koerper: { aktion: "koppeln", code } }); }
    catch (e) { if (e.status !== 401) zeigen(!e.status ? "netz" : e.daten?.code || "verbindung"); return; }
    typ = "matter"; codeWert = feld.value;
    stand = { ...stand, matter: { laeuft: true, schritt: "sucht", fehler: null } };
    zeichnen();
    await zusehen();
  }
  async function zusehen() {
    if (schaut) return;
    schaut = true;
    typ = "matter";   // auch nach einem Neuladen mittendrin bleibt danach das Codefeld mit der Meldung stehen
    while (el?.isConnected && koppelt()) {
      await new Promise(r => setTimeout(r, 700));
      const neu = await muehleLaden();
      if (neu) stand = neu;
      if (neu && !koppelt()) {
        codeFehler = neu.matter?.fehler || "";
        formStand = "";
        if (fest() && neu.typ === "matter") { toast(tr("Steckdose gekoppelt")); codeWert = ""; schaut = false; await fertig(); return; }
      }
      zeichnen();
    }
    schaut = false;
  }
  const fertig = async () => { offen = false; vonHand = false; typ = null; gebaut = ""; await laden(); };
  // Den Schlüssel selbst eintragen: das Formular mit der angetippten Adresse
  function handEingabe(adresse) {
    typ = "meross"; vonHand = true; zeichnen();
    if (adresse) el.querySelector("#m-adresse").value = adresse;
    platzhalter();
    el.querySelector(adresse ? "#m-schluessel" : "#m-adresse").focus();
  }
  const anlernen = adresse => merossAnlernen({ gewaehlt: fertig, vonHand: () => handEingabe(adresse) });
  async function speichern() {
    const wert = id => el.querySelector("#" + id)?.value.trim() || "";
    const t = typJetzt(), k = { aktion: "einrichten", typ: t };
    if (wert("m-adresse")) k.adresse = wert("m-adresse");
    if (t === "meross") { if (wert("m-schluessel")) k.schluessel = wert("m-schluessel"); }
    else {
      if (wert("m-benutzer")) k.benutzer = wert("m-benutzer");
      if (el.querySelector("#m-passwort")?.value) k.passwort = el.querySelector("#m-passwort").value;
    }
    if (!k.adresse) { toast(tr("Bitte die Adresse eintragen oder suchen."), true); return; }
    if (t === "meross" && !k.schluessel && !(dieselbe() && stand.schluessel_da)) { toast(tr("Bitte den Schlüssel eintragen."), true); return; }
    // War eine Anmeldung gespeichert und hat das Gerät sie verworfen (neue Adresse, anderes Gerät), bleibt das Formular offen
    const hatte = stand.typ === t && (stand.passwort_da || stand.schluessel_da);
    const neu = await senden(k, "");
    if (!neu) return;
    const fehlt = hatte && !neu.passwort_da && !neu.schluessel_da && !k.passwort && !k.schluessel;
    if (fehlt) toast(t === "meross" ? tr("Anmeldung fehlt: Schlüssel neu eintragen.") : tr("Anmeldung fehlt: Benutzer und Passwort neu eintragen."), true);
    else toast(tr("Steckdose gespeichert"));
    offen = fehlt; typ = null; gebaut = ""; await laden();
  }

  return {
    async aufbauen(e) {
      el = e;
      geruest();
      geraeteBinden(el, r => { regeln = r; zeichnen(); });
      el.addEventListener("input", ev => { if (ev.target.id === "m-adresse") platzhalter(); });
      el.addEventListener("keydown", ev => { if (ev.key === "Enter" && ev.target.id === "m-code") koppeln(); });
      el.addEventListener("click", async ev => {
        if (await muehleKlick(ev, stand)) { await laden(); return; }
        const st = ev.target.closest("[data-regel]");
        if (st) { const r = await regelKlick(regeln, st); if (r) { regeln = r; zeichnen(); } return; }
        if (ev.target.closest("[data-aendern]")) { offen = !offen; vonHand = false; typ = null; gebaut = ""; zeichnen(); return; }
        if (ev.target.closest("[data-suchen]")) { if (await senden({ aktion: "suchen" })) { gesucht = true; await laden(); } return; }
        const fund = ev.target.closest("[data-fund]");
        if (fund) {
          const f = stand.gefunden.find(x => x.adresse === fund.dataset.fund);
          // Meross: anlernen. Die eingerichtete bleibt, wie sie ist
          if (f?.typ === "meross" && !(f.gemerkt && stand.schluessel_da && !stand.schluessel_falsch)) {
            anlernen(f.adresse);
            return;
          }
          typ = fund.dataset.typ;
          if (typ === "meross") return;
          zeichnen();
          el.querySelector("#m-adresse").value = fund.dataset.fund;
          platzhalter();
          return;
        }
        const ft = ev.target.closest("[data-form-typ]");
        if (ft) { if (koppelt()) return; typ = ft.dataset.formTyp; codeFehler = codeWert = ""; zeichnen(); return; }
        if (ev.target.closest("[data-koppeln]")) { await koppeln(); return; }
        if (ev.target.closest("[data-koppeln-abbrechen]")) { await senden({ aktion: "koppeln_abbrechen" }); return; }
        if (ev.target.closest("[data-anlernen]")) { anlernen(""); return; }
        if (ev.target.closest("[data-hand]")) { handEingabe(""); return; }
        if (ev.target.closest("[data-speichern]")) { await speichern(); return; }
        if (ev.target.closest("[data-entfernen]")) {
          blatt(`<div class="blatt-kopf"><button data-b="zu">${tr("Abbrechen")}</button><span class="blatt-titel">${tr("Steckdose entfernen?")}</span><span class="blatt-platz"></span></div>
            <div class="wlan-knoepfe"><button type="button" class="knopf haupt" data-b="weg">${tr("Entfernen")}</button></div>`, async aktion => {
            if (aktion !== "weg") return aktion !== "zu";
            if (await senden({ aktion: "entfernen" }, tr("Steckdose entfernt"))) { offen = false; typ = null; gebaut = ""; await laden(); }
            return false;
          });
        }
      });
      await laden();
      timer = abfrageTakt(laden, 3000);
    },
    zustand() { zeichnen(); },
    abbauen() { clearInterval(timer); },
  };
}
