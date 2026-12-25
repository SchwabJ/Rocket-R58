// Unterseite „Waage“ (Einstellungen › Waage): Funkwaage suchen, einrichten, auf null setzen, beim Bezug nutzen und wieder ausschalten.
// Zielgewicht und Ende des Bezugs gehören zum Kaffee (Rezept oder seiten/ende.js). Eine Waage der Ersatzplatine ist fest eingebaut: ohne Suche und ohne Entfernen.
import { esc, setHTML, api, toast, abfrageTakt, S, zahl, w } from "../app.js";
import { kopfInfo, mitInfo, blatt, DREH, I } from "../ui.js";
import { regelZeile, regelKlick } from "../komma.js";
import { wahlZeile, schalterZeile, geraeteBinden } from "../geraete.js";
import { regelDa, fehltHier } from "../regel.js";
import { STAND, ENDE, waageLaden, waageJetzt, waageAus, waageZeile, merken } from "../waage.js";
import { t as tr, kernText } from "../sprache.js";

const INFO_WAAGE = tr("Die Suche findet Waagen in deinem WLAN, die ihr Gewicht über das Netz ausgeben, zum Beispiel die Half Decent Scale. Die Waage muss im selben WLAN sein wie der ESP, die Verbindung bleibt im Haus.\nZum Bezug geht die Waage von selbst an, wenn sie das kann.");
const INFO_FEIN = tr("Zeit zählt ab: Ab Hebel zählt wie auf den Displays, mit Vorbrühen nach dessen Pause. Ab dem ersten Tropfen braucht eine Notgrenze, sonst zählt der Hebel.\nNotgrenze: So lange läuft ein Bezug höchstens, der von selbst enden soll.\nNachtropfen lernen: Jeder saubere Bezug verbessert, wie viel früher die Pumpe stoppt.");
const INFO_AUS = tr("Der Hebel schaltet die Waage ein. So lange nach dem Bezug schaltet die Maschine sie wieder aus. Tarierst du sie in dieser Zeit in der App, beginnt die Zeit neu.\nAus: nur zusammen mit dem Standby.\nSchaltest du die Waage sonst selbst ein, bleibt sie an.");
const INFO_MIT = tr("Aus: Der Bezug endet mit dem Hebel und die Waage bleibt aus. Rezept und Zielgewicht bleiben gespeichert, du findest sie unter Kaffee.\nDieselbe Taste ist am großen Display oben links.");
const HDS = "Half Decent Scale";
const gross = t => t ? t[0].toUpperCase() + t.slice(1) : t;

export default function seite() {
  let el, stand = null, regeln = null, timer, gesucht = false, fein = null;
  const platine = () => waageJetzt()?.quelle === "platine";
  const da = () => platine() || !!stand?.eingerichtet;
  const verbunden = () => platine() ? !!waageJetzt()?.da : stand?.zustand === "verbunden";

  function oben() {
    if (!da()) return "";
    const wg = waageJetzt(), schlaeft = verbunden() && waageAus(), bezug = w("bezug.laeuft") === true;
    const g = verbunden() && !schlaeft && wg?.gewicht_g != null ? `${zahl(wg.gewicht_g, 1)}\u00a0g` : "";
    const titel = schlaeft ? ENDE.aus : verbunden() && wg?.stand === "still" ? tr("Schickt kein Gewicht") : platine() ? tr("Eingebaut") : gross(STAND[stand.zustand] || stand.zustand);
    const unter = platine() ? "" : [stand.name, stand.adresse].filter(Boolean).join(" · ");
    return `<div class="liste"><div class="zeile"><span class="links"><span class="titel">${esc(titel)}</span>${unter ? `<span class="sub">${esc(unter)}</span>` : ""}</span><span class="r"><b class="waage-zahl">${g}</b></span></div>
      ${!verbunden() || platine() ? "" : schlaeft ? `<div class="zeile"><span class="links"><span class="titel">${tr("Waage")}</span></span><span class="r"><button type="button" class="knopf klein" data-an>${tr("Einschalten")}</button></span></div>`
        : `<div class="zeile"><span class="links"><span class="titel">${tr("Auf null setzen")}</span></span><span class="r"><button type="button" class="knopf klein" data-tara ${bezug ? "disabled" : ""}>${tr("Tarieren")}</button></span></div>`}</div>`;
  }
  function suche() {
    if (da() || !stand) return "";
    const l = stand.gefunden || [];
    return `${kopfInfo(tr("Waage"), INFO_WAAGE)}<div class="wlan-knoepfe" style="margin-top:0">${stand.sucht ? `<button type="button" class="knopf" disabled>${DREH}${tr("Sucht …")}</button>`
      : `<button type="button" class="knopf" data-suchen>${tr("Waage suchen")}</button>`}</div>
      ${l.length ? `<div class="liste" style="margin-top:12px">${l.map((f, i) => `<button type="button" class="zeile tipp wlan-netz" data-fund="${i}"><span class="links"><span class="titel">${esc(f.name || tr("Waage"))}</span><span class="sub">${esc([f.adresse, f.art === "hds" && HDS].filter(Boolean).join(" · "))}</span></span><span class="r">${I.chev}</span></button>`).join("")}</div>`
        : gesucht && !stand.sucht ? `<p class="lesetext" style="text-align:center">${tr("Nichts gefunden")}</p><div class="wlan-knoepfe" style="margin-top:0"><button type="button" class="wlan-textknopf" data-adresse>${tr("Adresse eingeben")}</button></div>` : ""}`;
  }
  /** Macht sie beim Bezug mit? Womit er endet, steht im Rezept oder unter Kaffee › Ende des Bezugs. */
  function beimShot() {
    const mit = regeln && waageZeile(mitInfo(tr("Beim Bezug nutzen"), INFO_MIT));
    return mit ? `<div class="abstand"></div><div class="liste">${mit}</div>` : "";
  }
  function feinZeile() {
    return regeln && S.rdef["shot.ende_art"] && (da() || regeln["shot.ende_art"] !== "aus") ? `<div class="abstand"></div><div class="liste"><button type="button" class="zeile tipp wlan-netz" data-fein><span class="links"><span class="titel">${tr("Feineinstellung")}</span></span><span class="r">${I.chev}</span></button></div>` : "";
  }
  function ausNach() {
    const t = tr("Ausschalten nach dem Bezug");
    return regeln && stand?.eingerichtet && !platine() ? `<div class="abstand"></div><div class="liste">${regelZeile(regeln, "waage.aus_nach_min", t).replace(`>${esc(t)}<`, () => `>${mitInfo(t, INFO_AUS)}<`)}</div>` : "";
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
    if (!el.gebaut) { el.innerHTML = `<div class="eng">${["stand", "suche", "mit", "aus", "fein", "weg"].map(t => `<div data-teil="${t}"></div>`).join("")}</div>`; el.gebaut = true; }
    const teil = n => el.querySelector(`[data-teil="${n}"]`);
    if (!stand && !platine()) { setHTML(teil("suche"), ""); return; }
    setHTML(teil("stand"), oben());
    setHTML(teil("suche"), suche());
    setHTML(teil("mit"), beimShot());
    setHTML(teil("aus"), ausNach());
    setHTML(teil("fein"), feinZeile());
    setHTML(teil("weg"), da() && !platine() ? `<div class="wlan-knoepfe"><button type="button" class="wlan-textknopf" data-entfernen>${tr("Waage entfernen")}</button></div>` : "");
    if (fein?.isConnected && regeln) setHTML(fein.querySelector("[data-innen]"), feinInnen());
  }
  async function laden() {
    if (!regelDa()) { zeichnen(); return; }
    if (!regeln) { try { regeln = await api("/api/v1/regeln"); } catch { /* nächster Takt */ } }
    const neu = await waageLaden();
    if (!neu && !stand) { zeichnen(); setHTML(el.querySelector('[data-teil="stand"]'), `<div class="karte"><p class="lesetext">${tr("Keine Verbindung zum Gerät.")}</p></div>`); return; }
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
      if (f && await senden({ aktion: "einrichten", ...(f.name ? { name: f.name } : { adresse: f.adresse, port: f.port, art: f.art }) }, tr("Waage gespeichert"))) await laden();
      return;
    }
    if (auf("[data-suchen]")) { if (await senden({ aktion: "suchen" })) { gesucht = true; await laden(); } return; }
    if (auf("[data-tara]")) { await senden({ aktion: "tara" }, tr("Tariert")); return; }
    if (auf("[data-an]")) { await senden({ aktion: "an" }); return; }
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
    zustand() { if (stand) zeichnen(); },
    abbauen() { clearInterval(timer); fein?.remove(); fein = null; },
  };
}
