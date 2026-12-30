// Einstellungen › Geräte › „Waage unter der Tasse“ (seite(1)) und „Waage für den Siebträger“ mit den Siebträgern (seite(2)): Funkwaage suchen, einrichten, an- und ausschalten, auf null setzen.
// Zielgewicht und Ende des Bezugs gehören zum Kaffee (Rezept oder seiten/ende.js). Eine Waage der Ersatzplatine ist fest eingebaut: ohne Suche und ohne Entfernen.
import { esc, setHTML, api, toast, abfrageTakt, S, zahl, w } from "../app.js";
import { kopfInfo, mitInfo, blatt, DREH, I } from "../ui.js";
import { regelZeile, regelKlick } from "../komma.js";
import { wahlZeile, schalterZeile, geraeteBinden } from "../geraete.js";
import { regelDa, fehltHier } from "../regel.js";
import { STAND, ENDE, waageLaden, waageJetzt, waageAus, waageZeile, waageKlick, merken, waageDosisLaden, waagenName, siebBlatt, SIEBE_MAX } from "../waage.js";
import { t as tr, kernText } from "../sprache.js";

const INFO_WAAGE = tr("Die Suche findet Waagen, die ihr Gewicht über das WLAN oder per Direktfunk ausgeben, zum Beispiel die Half Decent Scale. Über WLAN muss die Waage im selben Netz sein wie der ESP. Die Verbindung bleibt im Haus.\nEndet der Bezug nach Gewicht, geht die Waage mit dem Hebel von selbst an.");
const INFO_FEIN = tr("Zeit zählt ab: Ab Hebel zählt wie auf den Displays, mit Vorbrühen nach dessen Pause. Ab dem ersten Tropfen braucht eine Notgrenze, sonst zählt der Hebel.\nNotgrenze: So lange läuft ein Bezug höchstens, der von selbst enden soll.\nNachtropfen lernen: Jeder saubere Bezug verbessert, wie viel früher die Pumpe stoppt.");
const INFO_EMPFEHLUNG = tr("Nach dem Bezug steht am großen Display und in der App, was du beim nächsten Kaffee ändern kannst: feiner oder gröber mahlen, mehr oder weniger Kaffeemehl. Es ist immer nur eins, das Kaffeemehl geht vor.\nKaffeemehl: So weit darf das Gewogene neben dem Rezept liegen, bevor ein Hinweis kommt.\nMahlgrad: So viel länger als eingestellt darf der Bezug dauern. „Feiner mahlen“ kommt, wenn das Gewicht vor der kürzesten Zeit erreicht ist.");
const INFO_AUS = tr("So lange nach dem Bezug schaltet die Maschine die Waage wieder aus, ebenso wenn du sie selbst einschaltest. Tarierst du sie in dieser Zeit in der App, beginnt die Zeit neu.\nAus: nur zusammen mit dem Standby.");
const INFO_ZWEITE = tr("Eine zweite Waage wiegt vor dem Bezug den Kaffee im Siebträger. Endet dein Rezept nach „Brew Ratio“, tippst du am großen Display auf „Start“. Die Maschine schaltet diese Waage ein, sagt dir Schritt für Schritt, was zu tun ist, und schaltet sie mit dem Hebel wieder aus.\nWillst du nur kurz nachwiegen, tipp auf der Startseite auf „Dosis“.");
const INFO_SIEBE = tr("Trag hier jeden Siebträger ein, den du benutzt, zum Beispiel mit einem Auslauf, mit zwei Ausläufen und bodenlos. Die Maschine zieht sein Gewicht ab und weiß so, wie viel Kaffee darin ist. Welcher auf der Waage steht, erkennt sie am Gewicht. Wiegen zwei fast gleich viel, leg im Rezept fest, welcher dazugehört.");
const INFO_NAME = tr("So heißt die Waage in der App. Ist das Feld leer, gilt der Name, mit dem sie sich meldet.");
const HDS = "Half Decent Scale";
const KEINE = `<div class="karte"><p class="lesetext">${tr("Keine Verbindung zum Gerät.")}</p></div>`;
/** Akku einer Waage: drei Felder wie an ihrer Anzeige oder „lädt“. Ohne Meldung keine Zeile */
const akkuBild = n => `<svg viewBox="0 0 27 13" width="27" height="13" role="img" aria-label="${tr("{n} von 3", { n })}" fill="currentColor"><rect x=".75" y=".75" width="23" height="11.5" rx="3" fill="none" stroke="currentColor" stroke-width="1.5" opacity=".45"/><rect x="25.2" y="4" width="1.8" height="5" rx=".9" opacity=".45"/>${[0, 1, 2].filter(i => i < n).map(i => `<rect class="an" x="${3 + 6.5 * i}" y="3" width="5" height="7" rx="1"/>`).join("")}</svg>`;
function akkuZeile(s) {
  const a = s.akku;
  if (!a) return "";
  const min = Math.floor(a.alter_s / 60), sub = a.warnung ? tr("Akku der Waage fast leer") : min >= 10 ? (min < 120 ? tr("vor {n} min", { n: min }) : tr("vor {n} h", { n: Math.floor(min / 60) })) : "";
  return `<div class="zeile" data-akku><span class="links"><span class="titel">${tr("Akku")}</span>${sub ? `<span class="sub">${sub}</span>` : ""}</span><span class="r"${a.warnung ? ' style="color:var(--kupfer)"' : ""}>${a.laedt ? tr("lädt") : akkuBild(a.balken)}</span></div>`;
}
const gross = t => t ? t[0].toUpperCase() + t.slice(1) : t;

export default function seite(nr = 1) {
  let el, stand = null, zweite = null, gesucht2 = false, regeln = null, timer, gesucht = false, gefragt = false, fein = null;
  const platine = () => waageJetzt()?.quelle === "platine";
  const da = () => platine() || !!stand?.eingerichtet;
  const verbunden = () => platine() ? !!waageJetzt()?.da : stand?.zustand === "verbunden";

  /** Die Demo kennt keinen eigenen Namen: dann ohne Antippen */
  const nameZeile = (s, nr) => {
    const innen = pfeil => `<span class="links"><span class="titel">${tr("Name")}</span>${s.art === "hds" ? `<span class="sub">${HDS}</span>` : ""}</span><span class="r">${esc(waagenName(s) || tr("unbekannt"))}${pfeil}</span>`;
    return s.eigener_name === undefined ? `<div class="zeile">${innen("")}</div>` : `<button type="button" class="zeile tipp wlan-netz" data-name="${nr}">${innen(I.chev)}</button>`;
  };
  const akkuSchalter = () => regeln && S.rdef["waage.akku_warnung"] ? schalterZeile(regeln, "waage.akku_warnung", tr("Akkuwarnung")) : "";
  function oben() {
    if (!da()) return "";
    const wg = waageJetzt(), schlaeft = verbunden() && waageAus(), bezug = w("bezug.laeuft") === true;
    const g = verbunden() && !schlaeft && wg?.gewicht_g != null ? `${zahl(wg.gewicht_g, 1)}\u00a0g` : "";
    const titel = schlaeft ? ENDE.aus : verbunden() && wg?.stand === "still" ? tr("Schickt kein Gewicht") : platine() ? tr("Eingebaut") : gross(STAND[stand.zustand] || stand.zustand);
    const unter = platine() ? "" : stand.art === "direkt" ? tr("Direktfunk") : stand.adresse || "";
    return `<div class="liste"><div class="zeile"><span class="links"><span class="titel">${esc(titel)}</span>${unter ? `<span class="sub">${esc(unter)}</span>` : ""}</span><span class="r"><b class="waage-zahl">${g}</b></span></div>
      ${platine() ? "" : nameZeile(stand, 1) + (stand.akku ? akkuZeile(stand) + akkuSchalter() : "")}${!verbunden() || platine() ? "" : waageZeile() + (schlaeft ? "" : `<div class="zeile"><span class="links"><span class="titel">${tr("Auf null setzen")}</span></span><span class="r"><button type="button" class="knopf klein" data-tara ${bezug ? "disabled" : ""}>${tr("Tarieren")}</button></span></div>`)}</div>`;
  }
  function suche() {
    if (da() || !stand) return "";
    const l = stand.gefunden || [];
    return `${kopfInfo(tr("Waage unter der Tasse"), INFO_WAAGE)}<div class="wlan-knoepfe" style="margin-top:0">${stand.sucht ? `<button type="button" class="knopf" disabled>${DREH}${tr("Sucht …")}</button>`
      : `<button type="button" class="knopf" data-suchen>${tr("Waage suchen")}</button>`}</div>
      ${l.length ? `<div class="liste" style="margin-top:12px">${l.map((f, i) => `<button type="button" class="zeile tipp wlan-netz" data-fund="${i}"><span class="links"><span class="titel">${esc(f.name || tr("Waage"))}</span><span class="sub">${esc([f.art === "direkt" ? tr("Direktfunk") : f.adresse, f.art === "hds" && HDS].filter(Boolean).join(" · "))}</span></span><span class="r">${I.chev}</span></button>`).join("")}</div>`
        : gesucht && !stand.sucht ? `<p class="lesetext" style="text-align:center">${tr("Nichts gefunden")}</p><div class="wlan-knoepfe" style="margin-top:0"><button type="button" class="wlan-textknopf" data-adresse>${tr("Adresse eingeben")}</button></div>` : ""}`;
  }
  const fundListe = (l, daten) => `<div class="liste" style="margin-top:12px">${l.map((f, i) => `<button type="button" class="zeile tipp wlan-netz" ${daten}="${i}"><span class="links"><span class="titel">${esc(f.name || tr("Waage für den Siebträger"))}</span><span class="sub">${esc([f.art === "hds" ? HDS : "", f.adresse].filter(Boolean).join(" · "))}</span></span></button>`).join("")}</div>`;
  /** Zweite Waage für das Kaffeemehl. Ein älterer ESP kennt sie nicht: dann nichts */
  function zweiteTeil() {
    if (!zweite?.gefunden) return "";   // die Demo kennt nur die Siebträger
    const kopf = kopfInfo(tr("Waage"), INFO_ZWEITE), l = zweite.gefunden || [];
    if (zweite.eingerichtet) return `${kopf}<div class="liste">${nameZeile(zweite, 2)}${akkuZeile(zweite)}${zweite.art !== "hds" ? akkuSchalter() : ""}</div><div class="wlan-knoepfe"><button type="button" class="wlan-textknopf" data-weg2>${tr("Waage entfernen")}</button></div>`;
    return `${kopf}<div class="wlan-knoepfe" style="margin-top:0">${zweite.sucht ? `<button type="button" class="knopf" disabled>${DREH}${tr("Sucht …")}</button>` : `<button type="button" class="knopf" data-suchen2>${tr("Waage suchen")}</button>`}</div>
      ${l.length ? fundListe(l, "data-fund2") : gesucht2 && !zweite.sucht ? `<p class="lesetext" style="text-align:center">${tr("Nichts gefunden")}</p>` : ""}`;
  }
  function siebTeil() {
    const l = zweite?.siebtraeger;
    if (!l) return "";
    return `${zweite.gefunden ? '<div class="abstand"></div>' : ""}${kopfInfo(tr("Siebträger"), INFO_SIEBE)}<div class="liste">${l.map(s => `<button type="button" class="zeile tipp wlan-netz" data-sieb="${s.id}"><span class="links"><span class="titel">${esc(s.name)}</span></span><span class="r">${zahl(s.leer_g, 1)}\u00a0g${I.chev}</span></button>`).join("")}${l.length < SIEBE_MAX ? `<button type="button" class="zeile tipp wlan-netz" data-sieb=""><span class="links"><span class="titel kupfer">${tr("Siebträger hinzufügen")}</span></span></button>` : ""}</div>`;
  }
  function feinZeile() {
    return regeln && S.rdef["shot.ende_art"] && (da() || regeln["shot.ende_art"] !== "aus") ? `<div class="abstand"></div><div class="liste"><button type="button" class="zeile tipp wlan-netz" data-fein><span class="links"><span class="titel">${tr("Feineinstellung")}</span></span><span class="r">${I.chev}</span></button></div>` : "";
  }
  function ausNach() {
    const t = tr("Automatisch ausschalten");
    return regeln && stand?.eingerichtet && !platine() ? `<div class="abstand"></div><div class="liste">${regelZeile(regeln, "waage.aus_nach_min", t).replace(`>${esc(t)}<`, () => `>${mitInfo(t, INFO_AUS)}<`)}</div>` : "";
  }
  /** Mahlempfehlung: Schalter und Schwellen. Ein älterer ESP kennt die Regeln nicht: dann nichts */
  function empfehlung() {
    if (!regeln || !S.rdef["shot.empfehlung"] || !da()) return "";
    const an = (regeln["shot.empfehlung"] ?? "an") === "an", mehl = regeln["shot.dosis_doppelt_g"], p = regeln["shot.empfehlung_dosis_prozent"];
    // In 0,1 g wie im ESP, unter 0,3 g kommt nie ein Hinweis
    const ab = mehl && p ? tr("bei {a} g ab {b} g", { a: zahl(mehl, mehl % 1 ? 1 : 0), b: zahl(Math.max(3, Math.ceil(Math.round(mehl * 10) * p / 100)) / 10, 1) }) : "";
    return `${kopfInfo(tr("Nach dem Bezug"), INFO_EMPFEHLUNG)}<div class="liste">${schalterZeile(regeln, "shot.empfehlung", tr("Mahlempfehlung"))}
      ${an ? regelZeile(regeln, "shot.empfehlung_dosis_prozent", tr("Kaffeemehl ab"), ab) + regelZeile(regeln, "shot.empfehlung_zeit_prozent", tr("Mahlgrad ab")) : ""}</div>`;
  }
  function feinInnen() {
    const n = waageJetzt()?.gelernt_aus || 0, ersetzt = regeln["shot.ende_ab"] === "tropfen" && !regeln["shot.ende_notgrenze_s"];
    return `<div class="liste">${wahlZeile(regeln, "shot.ende_ab", tr("Zeit zählt ab"), ersetzt ? tr("Braucht eine Notgrenze") : "", { hebel: tr("Hebel"), tropfen: tr("Erster Tropfen") })}
      ${regelZeile(regeln, "shot.ende_notgrenze_s", tr("Notgrenze"))}</div><div class="abstand"></div>
      <div class="liste">${schalterZeile(regeln, "shot.ende_lernen", tr("Nachtropfen lernen"))}
      <div class="zeile"><span class="links"><span class="titel">${tr("Gelernt")}</span><span class="sub">${n ? `${zahl(n)} ${n === 1 ? tr("Bezug") : tr("Bezüge")}` : tr("noch nichts")}</span></span><span class="r"><button type="button" class="knopf klein" data-vergessen ${n ? "" : "disabled"}>${tr("Zurücksetzen")}</button></span></div></div>`;
  }
  function zeichnen() {
    if (!el) return;
    regeln = S.regeln || regeln;   // auch, was gerade am Display geändert wurde
    if (!regelDa()) { el.innerHTML = fehltHier(regelDa); el.gebaut = false; return; }
    if (!el.gebaut) { el.innerHTML = `<div class="eng">${(nr === 2 ? ["zweite", "siebe"] : ["stand", "suche", "aus", "fein", "empf", "weg"]).map(t => `<div data-teil="${t}"></div>`).join("")}</div>`; el.gebaut = true; }
    const teil = n => el.querySelector(`[data-teil="${n}"]`);
    if (nr === 2) {
      setHTML(teil("zweite"), zweite ? zweiteTeil() : gefragt ? KEINE : "");
      setHTML(teil("siebe"), siebTeil());
      return;
    }
    if (!stand && !platine()) { setHTML(teil("suche"), ""); return; }
    setHTML(teil("stand"), oben());
    setHTML(teil("suche"), suche());
    setHTML(teil("aus"), ausNach());
    setHTML(teil("fein"), feinZeile());
    setHTML(teil("empf"), empfehlung());
    setHTML(teil("weg"), da() && !platine() ? `<div class="wlan-knoepfe"><button type="button" class="wlan-textknopf" data-entfernen>${tr("Waage entfernen")}</button></div>` : "");
    if (fein?.isConnected && regeln) setHTML(fein.querySelector("[data-innen]"), feinInnen());
  }
  async function laden() {
    if (!regelDa()) { zeichnen(); return; }
    if (!regeln) { try { regeln = await api("/api/v1/regeln"); } catch { /* nächster Takt */ } }
    if (nr === 2) { zweite = await waageDosisLaden() || zweite; gefragt = true; zeichnen(); return; }
    const neu = await waageLaden();
    if (!neu && !stand) { zeichnen(); setHTML(el.querySelector('[data-teil="stand"]'), KEINE); return; }
    stand = neu || stand;
    zeichnen();
  }
  async function senden(koerper, ok = "", pfad = "waage") {
    try { await api("/api/v1/" + pfad, { methode: "POST", koerper }); if (ok) toast(ok); return true; }
    catch (e) { toast(!e.status ? tr("Keine Verbindung zum Gerät.") : kernText(e.daten?.fehler) || tr("Ließ sich nicht speichern."), true); return false; }
  }
  const kopf = (titel, rechts = '<span class="blatt-platz"></span>') => `<div class="blatt-kopf"><button type="button" data-b="zu">${tr("Abbrechen")}</button><span class="blatt-titel">${titel}</span>${rechts}</div>`;
  /** Für Netze, in denen die Suche nichts findet (getrennte WLANs, Gastnetz). */
  function adresseFragen() {
    let art = "waage";
    const b = blatt(`${kopf(tr("Adresse eingeben"), `<button type="button" data-b="ok" style="font-weight:600">${tr("Sichern")}</button>`)}
      <div class="segment"><button type="button" class="an" data-art="waage" aria-pressed="true">${tr("Waage")}</button><button type="button" data-art="hds" aria-pressed="false">${HDS}</button></div>
      <div class="liste"><label class="zeile wlan-feld"><span class="titel">${tr("Adresse")}</span><input id="w-adresse" type="text" inputmode="decimal" autocomplete="off" placeholder="192.168.…"></label></div>`, async (aktion, bl) => {
      const adresse = bl.querySelector("#w-adresse").value.trim();
      if (aktion !== "ok") return false;
      if (!adresse) { bl.querySelector("#w-adresse").focus(); return true; }
      if (!await senden({ aktion: "einrichten", adresse, art }, tr("Waage gespeichert"))) return true;
      await laden();
      return false;
    });
    b.addEventListener("click", ev => {
      const k = ev.target.closest("[data-art]");
      if (!k) return;
      art = k.dataset.art;
      b.querySelectorAll("[data-art]").forEach(x => { x.classList.toggle("an", x === k); x.setAttribute("aria-pressed", String(x === k)); });
    });
    setTimeout(() => b.querySelector("#w-adresse").focus(), 60);
  }
  function nameFragen(nr) {
    const s = nr === "2" ? zweite : stand;
    const b = blatt(`${kopf(mitInfo(tr("Name der Waage"), INFO_NAME), `<button type="button" data-b="ok" style="font-weight:600">${tr("Sichern")}</button>`)}
      <div class="liste"><div class="zeile eingabe"><label class="titel" for="w-name">${tr("Name")}</label><input id="w-name" class="textfeld" type="text" maxlength="16" autocomplete="off" enterkeyhint="done" placeholder="${esc(s.name || tr("unbekannt"))}" value="${esc(s.eigener_name || "")}"></div></div>`, async (aktion, bl) => {
      if (aktion !== "ok") return false;
      if (!await senden({ aktion: "name", name: bl.querySelector("#w-name").value.trim() }, tr("Name gespeichert"), nr === "2" ? "waage/dosis" : "waage")) return true;
      await laden();
      return false;
    });
    b.addEventListener("input", () => { b.dataset.geaendert = "1"; });
    setTimeout(() => b.querySelector("#w-name").focus(), 60);
  }
  function feinOeffnen() {
    fein = blatt(`<div class="blatt-kopf"><span class="blatt-platz"></span><span class="blatt-titel">${kopfInfo(tr("Feineinstellung"), INFO_FEIN).replace(/<\/?h2>/g, "")}</span><button type="button" data-b="zu" style="font-weight:600">${tr("Fertig")}</button></div><div data-innen></div>`);
    setHTML(fein.querySelector("[data-innen]"), feinInnen());
    geraeteBinden(fein, r => { regeln = r; zeichnen(); });
    fein.addEventListener("click", async ev => {
      const st = ev.target.closest("[data-regel]");
      if (st) { const r = await regelKlick(regeln, st); if (r) { regeln = r; zeichnen(); } return; }
      if (ev.target.closest("[data-vergessen]")) await senden({ aktion: "lernen_loeschen" }, tr("Gelerntes gelöscht"), "regel/waage");
    });
  }
  async function klick(ev) {
    const st = ev.target.closest("[data-regel]"), fund = ev.target.closest("[data-fund]"), auf = s => ev.target.closest(s);
    if (st) { const r = await regelKlick(regeln, st); if (r) { regeln = r; zeichnen(); } return; }
    if (fund) {
      const f = stand.gefunden[Number(fund.dataset.fund)];
      if (f && await senden({ aktion: "einrichten", ...(f.name ? { name: f.name, art: f.art, ...(f.art === "direkt" ? { adresse: f.adresse } : {}) } : { adresse: f.adresse, port: f.port, art: f.art }) }, tr("Waage gespeichert"))) await laden();
      return;
    }
    if (auf("[data-suchen]")) { if (await senden({ aktion: "suchen" })) { gesucht = true; await laden(); } return; }
    if (auf("[data-suchen2]")) { if (await senden({ aktion: "suchen" }, "", "waage/dosis")) { gesucht2 = true; await laden(); } return; }
    const fund2 = auf("[data-fund2]"), f2 = fund2 && zweite.gefunden[Number(fund2.dataset.fund2)];
    if (f2) { if (await senden({ aktion: "einrichten", name: f2.name, art: f2.art }, tr("Waage gespeichert"), "waage/dosis")) await laden(); return; }
    const benannt = auf("[data-name]");
    if (benannt) { nameFragen(benannt.dataset.name); return; }
    const sieb = auf("[data-sieb]");
    if (sieb) { siebBlatt(zweite, zweite.siebtraeger.find(s => String(s.id) === sieb.dataset.sieb), d => { zweite = d; zeichnen(); }); return; }
    if (auf("[data-weg2]")) { if (await senden({ aktion: "entfernen" }, tr("Waage entfernt"), "waage/dosis")) { gesucht2 = false; await laden(); } return; }
    if (auf("[data-tara]")) { await senden({ aktion: "tara" }, tr("Tariert")); return; }
    if (await waageKlick(ev, zeichnen)) return;
    if (auf("[data-adresse]")) { adresseFragen(); return; }
    if (auf("[data-fein]")) { feinOeffnen(); return; }
    if (auf("[data-entfernen]")) blatt(`${kopf(tr("Waage entfernen?"))}<div class="wlan-knoepfe"><button type="button" class="knopf haupt" data-b="weg">${tr("Entfernen")}</button></div>`, async aktion => {
      if (aktion !== "weg") return false;
      if (await senden({ aktion: "entfernen" }, tr("Waage entfernt"))) { gesucht = false; await laden(); }
      return false;
    });
  }

  return {
    async aufbauen(e) {
      el = e;
      geraeteBinden(el, r => { merken(regeln = r); zeichnen(); });
      el.addEventListener("click", klick);
      await laden();
      timer = abfrageTakt(laden, 3000);
    },
    zustand() { if (stand || zweite) zeichnen(); },
    abbauen() { clearInterval(timer); fein?.remove(); fein = null; },
  };
}
