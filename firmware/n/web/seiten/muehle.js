// Unterseite „Mühle“ (Einstellungen › An der Maschine › Mühle): Kaffeemühle an einer smarten Steckdose im WLAN. Oben der
// Schalter, darunter die Automatik (Regeln muehle.*, dieselben wie am großen Display, Seite 29), darunter die Einrichtung.
// Ohne eingerichtete Steckdose steht hier nur die Einrichtung. Geheimnisse (Schlüssel, Passwort) kommen nie vom ESP zurück:
// ein leeres Feld heißt „unverändert“.
import { esc, setHTML, api, toast } from "../app.js";
import { schalter, regelZeile, regelKlick, kopfInfo, blatt, DREH, I } from "../ui.js";
import { schalterZeile, geraeteBinden } from "../geraete.js";
import { muehleLaden, muehleZeile, muehleKlick, TYPEN } from "../muehle.js";

const INFO_EIN = "Von Hand: nur über den Schalter.\nMit der Maschine: die Mühle geht mit der Maschine an, auch beim Zurückkommen aus dem Standby.\nWenn durchgewärmt: die Mühle geht an, wenn alle Temperaturen erreicht sind und die Zeit zum Durchwärmen um ist. War die Maschine beim Einschalten noch warm, sofort.\nEin Schalten von Hand gilt, bis die Automatik das nächste Mal schaltet.";
const INFO_AUS = "Geht die Maschine in den Standby, geht die Mühle aus, egal wie sie eingeschaltet wurde.";
const INFO_DOSE = "Die Steckdose muss im selben WLAN sein wie der ESP, die Verbindung bleibt im Haus.\nMeross braucht den Geräteschlüssel deines Meross-Kontos. Shelly und Tasmota brauchen Benutzer und Passwort nur, wenn in der Steckdose eines gesetzt ist.\nBei Tasmota wird das erste Relais geschaltet. Eine Tasmota-Steckdose mit Passwort findet die Suche nicht: Adresse von Hand eintragen.";

const WAHL = [["hand", "Von Hand"], ["maschine", "Mit der Maschine"], ["aufgeheizt", "Wenn durchgewärmt"]];

export default function seite() {
  let el, stand = null, regeln = null, timer, offen = false, typ = null, formStand = "", gebaut = "", gesucht = false;

  const fest = () => stand?.eingerichtet;
  const typJetzt = () => typ || stand?.typ || "meross";

  function oben() {
    return fest() ? `<div class="liste">${muehleZeile(stand, stand.adresse)}</div>` : "";
  }
  // Drei lange Namen passen am iPhone in keine Knopfleiste: je eine Zeile mit Haken
  const wahl = (v, name, an) => `<button type="button" class="zeile tipp wlan-netz" data-regel-setzen="muehle.einschalten" data-wert="${v}" aria-pressed="${an}"><span class="links"><span class="titel">${name}</span></span><span class="r kupfer">${an ? "✓" : ""}</span></button>`;
  function automatik() {
    if (!fest() || !regeln) return "";
    const ein = regeln["muehle.einschalten"];
    return `${kopfInfo("Einschalten", INFO_EIN)}<div class="liste">
      ${WAHL.map(([v, name]) => wahl(v, name, ein === v)).join("")}
      ${ein === "aufgeheizt" ? regelZeile(regeln, "bereitschaft.n_min", "Durchwärmen") : ""}</div>
      ${kopfInfo("Ausschalten", INFO_AUS)}<div class="liste">${schalterZeile(regeln, "muehle.aus_mit_standby", "Mit dem Standby")}</div>`;
  }
  function funde() {
    const l = stand?.gefunden || [];
    if (!l.length) return gesucht && stand && !stand.sucht ? `<p class="lesetext" style="text-align:center">Nichts gefunden</p>` : "";
    return `<div class="liste" style="margin-top:12px">${l.map(f => `<button type="button" class="zeile tipp wlan-netz" data-fund="${esc(f.adresse)}" data-typ="${esc(f.typ)}">
      <span class="links"><span class="titel">${esc(f.name || TYPEN[f.typ] || f.typ)}</span><span class="sub">${f.name ? `${esc(TYPEN[f.typ] || f.typ)} · ` : ""}${esc(f.adresse)} · …${esc(f.kennung)}</span></span>
      <span class="r">${f.gemerkt ? "eingerichtet" : I.chev}</span></button>`).join("")}</div>`;
  }
  function suchKnopf() {
    return stand?.sucht
      ? `<button type="button" class="knopf" disabled>${DREH}Sucht …</button>`
      : `<button type="button" class="knopf" data-suchen>Steckdose suchen</button>`;
  }
  // Gespeichertes gilt nur für die gespeicherte Adresse: Bei einer anderen löscht das Gerät Schlüssel, Benutzer und Passwort
  const dieselbe = () => stand?.typ === typJetzt() && el.querySelector("#m-adresse")?.value.trim() === stand.adresse;
  function platzhalter() {
    const g = dieselbe(), s = el.querySelector("#m-schluessel"), p = el.querySelector("#m-passwort");
    if (s) s.placeholder = g && stand.schluessel_da ? "gespeichert" : "erforderlich";
    if (p) p.placeholder = g && stand.passwort_da ? "gespeichert" : "falls gesetzt";
  }
  // Das Formular wird nur neu gebaut, wenn sich Typ oder Gespeichertes ändert: Sonst verlöre das iPhone beim Tippen den Fokus
  function formular() {
    const t = typJetzt(), gleich = stand?.typ === t;
    const feld = (id, titel, art, platz, wert = "") => `<label class="zeile wlan-feld"><span class="titel">${titel}</span>
      <input id="${id}" type="${art}" autocomplete="off" autocapitalize="off" spellcheck="false" placeholder="${platz}" value="${esc(wert)}"${id === "m-adresse" ? ' inputmode="decimal"' : ""}></label>`;
    const geheim = t === "meross"
      ? feld("m-schluessel", "Schlüssel", "password", gleich && stand?.schluessel_da ? "gespeichert" : "erforderlich")
      : feld("m-benutzer", "Benutzer", "text", "falls gesetzt") + feld("m-passwort", "Passwort", "password", gleich && stand?.passwort_da ? "gespeichert" : "falls gesetzt");
    return `<div class="segment">${Object.entries(TYPEN).map(([k, n]) => `<button type="button" data-form-typ="${k}" class="${k === t ? "an" : ""}" aria-pressed="${k === t}">${n}</button>`).join("")}</div>
      <div class="liste">${feld("m-adresse", "Adresse", "text", "192.168.…", gleich ? stand?.adresse || "" : "")}${geheim}</div>
      <div class="wlan-knoepfe"><button type="button" class="knopf haupt" data-speichern>Speichern</button></div>`;
  }
  function geruest() {
    gebaut = ""; formStand = "";
    el.innerHTML = `<div class="eng"><div data-teil="oben"></div><div data-teil="automatik"></div>
      <div data-teil="dose"></div></div>`;
  }
  function zeichnen() {
    if (!el || !stand) return;
    const teil = n => el.querySelector(`[data-teil="${n}"]`);
    setHTML(teil("oben"), oben());
    setHTML(teil("automatik"), automatik());
    const auf = !fest() || offen;
    const art = `${auf}|${fest()}`;
    if (gebaut !== art) {
      gebaut = art;
      formStand = "";
      teil("dose").innerHTML = `${kopfInfo("Steckdose", INFO_DOSE)}
        ${fest() ? `<div class="liste"><button type="button" class="zeile tipp wlan-netz" data-aendern aria-expanded="${auf}"><span class="links"><span class="titel">${esc(TYPEN[stand.typ] || stand.typ)}</span></span><span class="r">${auf ? "Schließen" : "Ändern"}</span></button></div>` : ""}
        ${auf ? `<div data-teil="suche" style="margin-top:12px"></div><div data-teil="funde"></div><div data-teil="form" style="margin-top:12px"></div>
          ${fest() ? `<div class="wlan-knoepfe"><button type="button" class="wlan-textknopf" data-entfernen>Steckdose entfernen</button></div>` : ""}` : ""}`;
    }
    if (!auf) return;
    setHTML(teil("suche"), `<div class="wlan-knoepfe" style="margin-top:0">${suchKnopf()}</div>`);
    setHTML(teil("funde"), funde());
    const neu = `${typJetzt()}|${stand.typ}|${stand.adresse}|${stand.schluessel_da}|${stand.passwort_da}`;
    if (formStand !== neu) { formStand = neu; teil("form").innerHTML = formular(); }
  }

  // Schlägt schon die erste Abfrage fehl, sagt die Seite das und fragt weiter: Sie baut sich auf, sobald das Gerät antwortet
  async function laden() {
    if (!regeln) { try { regeln = await api("/api/v1/regeln"); } catch { /* nächster Takt */ } }
    const neu = await muehleLaden();
    if (!neu) {
      if (!stand) setHTML(el.querySelector('[data-teil="oben"]'), `<div class="karte"><p class="lesetext">Keine Verbindung zum Gerät.</p></div>`);
      return;
    }
    stand = neu;
    zeichnen();
  }
  async function senden(koerper, ok) {
    try {
      const antwort = await api("/api/v1/muehle", { methode: "POST", koerper });
      if (ok) toast(ok);
      return antwort || true;
    } catch (e) {
      toast(!e.status ? "Keine Verbindung zum Gerät." : e.daten?.fehler || "Ließ sich nicht speichern.", true);
      return false;
    }
  }
  async function speichern() {
    const wert = id => el.querySelector("#" + id)?.value.trim() || "";
    const t = typJetzt(), k = { aktion: "einrichten", typ: t };
    if (wert("m-adresse")) k.adresse = wert("m-adresse");
    if (t === "meross") { if (wert("m-schluessel")) k.schluessel = wert("m-schluessel"); }
    else {
      if (wert("m-benutzer")) k.benutzer = wert("m-benutzer");
      if (el.querySelector("#m-passwort")?.value) k.passwort = el.querySelector("#m-passwort").value;
    }
    if (!k.adresse) { toast("Bitte die Adresse eintragen oder suchen.", true); return; }
    if (t === "meross" && !k.schluessel && !(dieselbe() && stand.schluessel_da)) { toast("Bitte den Schlüssel eintragen.", true); return; }
    // War eine Anmeldung gespeichert und hat das Gerät sie verworfen (neue Adresse, anderes Gerät), bleibt das Formular offen
    const hatte = stand.typ === t && (stand.passwort_da || stand.schluessel_da);
    const neu = await senden(k, "");
    if (!neu) return;
    const fehlt = hatte && !neu.passwort_da && !neu.schluessel_da && !k.passwort && !k.schluessel;
    if (fehlt) toast(t === "meross" ? "Anmeldung fehlt: Schlüssel neu eintragen." : "Anmeldung fehlt: Benutzer und Passwort neu eintragen.", true);
    else toast("Steckdose gespeichert");
    offen = fehlt; typ = null; gebaut = ""; await laden();
  }

  return {
    async aufbauen(e) {
      el = e;
      geruest();
      geraeteBinden(el, r => { regeln = r; zeichnen(); });
      el.addEventListener("input", ev => { if (ev.target.id === "m-adresse") platzhalter(); });
      el.addEventListener("click", async ev => {
        if (await muehleKlick(ev, stand)) { await laden(); return; }
        const st = ev.target.closest("[data-regel]");
        if (st) { const r = await regelKlick(regeln, st); if (r) { regeln = r; zeichnen(); } return; }
        if (ev.target.closest("[data-aendern]")) { offen = !offen; typ = null; gebaut = ""; zeichnen(); return; }
        if (ev.target.closest("[data-suchen]")) { if (await senden({ aktion: "suchen" })) { gesucht = true; await laden(); } return; }
        const fund = ev.target.closest("[data-fund]");
        if (fund) {
          typ = fund.dataset.typ;
          zeichnen();
          el.querySelector("#m-adresse").value = fund.dataset.fund;
          platzhalter();
          return;
        }
        const ft = ev.target.closest("[data-form-typ]");
        if (ft) { typ = ft.dataset.formTyp; zeichnen(); return; }
        if (ev.target.closest("[data-speichern]")) { await speichern(); return; }
        if (ev.target.closest("[data-entfernen]")) {
          blatt(`<div class="blatt-kopf"><button data-b="zu">Abbrechen</button><span class="blatt-titel">Steckdose entfernen?</span><span class="blatt-platz"></span></div>
            <div class="wlan-knoepfe"><button type="button" class="knopf haupt" data-b="weg">Entfernen</button></div>`, async aktion => {
            if (aktion !== "weg") return aktion !== "zu";
            if (await senden({ aktion: "entfernen" }, "Steckdose entfernt")) { offen = false; typ = null; gebaut = ""; await laden(); }
            return false;
          });
        }
      });
      await laden();
      timer = setInterval(laden, 3000);
    },
    zustand() { zeichnen(); },
    abbauen() { clearInterval(timer); },
  };
}
