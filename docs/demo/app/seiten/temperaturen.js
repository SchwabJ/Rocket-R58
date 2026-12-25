// Seite „Temperaturen und Eco“ (Einstellungen › Temperaturen und Eco, früher Teil von „Kessel“). Die Sollwerte stehen hier
// nur zum Ansehen: bedient werden sie an einem Ort, im Blatt „Soll ändern“ auf „Maschine“ (Konzept §3.2). Einstellbar sind
// Standby bei Pause (ein Kasten: Zeiten der Hauptplatine und Absenken von N), Aufheizen und der Fühlerabgleich; auf der
// Ersatzplatine dazu Eco und Standby des Regelrechners. Regler und Abschaltgrenzen liegen unter Technik und Service (Regler, Sicherheitsgrenzen).
import { einheit } from "../einheiten.js";
import { S, sollBereich, esc, setHTML, zahl, tZahl, tText, dauerText, w, api, darfSenden, abfrageTakt } from "../app.js";
import { regelDa, regel, einstLaden, einstAbschnitt, einstZeile, einstBinden, tippt, grad, zurEinstellung, hilfe, mitHilfe, originalDa, EINST, einstSetzen, ruheOk } from "../regel.js";
import { I, regelZeile, regelKlick, kopfInfo, nurAnzeige, schalter } from "../ui.js";
import { summeZuWatt, wattZuSumme, stufen, stufeVon, ampere } from "../heizlast.js";
import { t as tr, locale } from "../sprache.js";


export default function seite() {
  let el, regeln = null, einstGeholt = false;
  const timer = [];

  function soll() {
    const zeile = (art, wid, name, einst) => {
      const b = sollBereich(art), v = w(wid);
      const t = esc(name);
      return `<div class="zeile" id="ez-${einst}"><span class="links"><span class="titel">${regelDa() ? mitHilfe(name, " " + hilfe("einst-" + einst, name)) : t}</span>${b ? `<span class="sub">${tr("möglich {a} bis {b}", { a: tZahl(b[0]), b: tText(b[1]) })}</span>` : ""}</span>
        <span class="r" style="color:var(--text)"><span class="nw">${v == null ? "–" : tText(v)}</span></span></div>`;
    };
    const an = w("kessel.dampf.an");
    return `<h2>${tr("Soll")}</h2><div class="liste">${zeile("soll_kaffee", "kessel.kaffee.soll", tr("Kaffee"), "soll_kaffee")}${zeile("soll_dampf", "kessel.dampf.soll", tr("Dampf"), "soll_dampf")}
      <div class="zeile" id="ez-dampf_an"><span class="titel">${tr("Dampfkessel")}</span><span class="r">${an == null ? "–" : an ? tr("an") : tr("aus")}</span></div>
      ${darfSenden() ? `<a class="zeile tipp" href="#/maschine?blatt=soll"><span class="links"><span class="titel kupfer">${tr("Soll ändern")}</span></span><span class="r">${I.chev}</span></a>` : ""}</div>${darfSenden() ? "" : nurAnzeige()}`;
  }
  // Ein Kasten für alles, was bei Pause passiert. Auf der eigenen Software der Originalplatine stehen ihre beiden Standby-Zeiten
  // mit darin; ihre „Absenkung in Eco“ fehlt: Sie wirkt nur nach einem Befehl „ECO“, den weder App noch Display senden
  function pause() {
    if (!regeln || !darfSenden()) return "";   // Standby und Absenken gehen als Befehle an die Maschine
    const rest = w("leerlauf.rest_s"), ph = w("leerlauf.phase");
    const naechstes = rest != null && ph && ph !== "inaktiv" ? tr("nächster Schritt in etwa {a}", { a: dauerText(rest) }) : "";
    const platine = originalDa();
    const ohne = platine ? einstZeile("auto_standby_min", tr("Ohne Bedienung"), tr("0 = aus")) : "";
    const bezug = platine ? einstZeile("eco_an", tr("Nach letztem Bezug"), tr("Standby, der Hebel weckt"))
      + (EINST.map.eco_an?.wert ? einstZeile("eco_nach_min", tr("Wartezeit")) : "") : "";
    // Die Zeit von N nur, wenn die Platine keine eigene hat oder dort noch ein Wert steht, den man sonst nicht abschalten könnte
    const esp = !ohne || regeln["leerlauf.standby_nach_min"] > 0
      ? regelZeile(regeln, "leerlauf.standby_nach_min", ohne ? tr("Zusätzlich über die App") : tr("Ohne Bedienung"), tr("Standby")) : "";
    const absenken = regelZeile(regeln, "leerlauf.absenken_nach_min", tr("Absenken nach"), naechstes || tr("ohne Bedienung kühler halten"))
      + (regeln["leerlauf.absenken_nach_min"] > 0 ? regelZeile(regeln, "leerlauf.abgesenkt_kaffee_c", tr("Kaffee abgesenkt"))
        + regelZeile(regeln, "leerlauf.abgesenkt_dampf_c", tr("Dampf abgesenkt")) : "");
    return `${kopfInfo(tr("Standby bei Pause"), tr("Jede Zeit zählt für sich, die kürzeste greift zuerst.\nOhne Bedienung: seit der letzten Taste oder dem letzten Bezug.\nAbsenken: Die Kessel bleiben warm, aber kühler."))}
      <div class="liste">${ohne}${bezug}${esp}${absenken}</div>`;
  }
  function aufheizen() {
    if (!regeln) return "";
    return `${kopfInfo(tr("Aufheizen"), tr("Durchwärmen: Sind alle Temperaturen erreicht, läuft diese Zeit, bis Brühgruppe und Tassen warm sind. Danach ist die Maschine bereit.\nVorgewärmt ab: Ist der Kaffeekessel beim Einschalten noch wärmer, entfällt das Durchwärmen."))}<div class="liste">
      ${regelZeile(regeln, "bereitschaft.n_min", tr("Durchwärmen"))}
      ${regelZeile(regeln, "bereitschaft.warm_ab_c", tr("Vorgewärmt ab"))}</div>`;
  }
  // Nur eigene Software auf der Originalplatine, die die Einstellung kennt (ab 1.12); sonst gibt es den Abschnitt nicht
  const summe = () => originalDa() && darfSenden() ? EINST.map.heiz_summe_prozent?.wert ?? null : null;
  const leistung = () => [regeln["heizung.kaffee_w"], regeln["heizung.dampf_w"]];
  const lastText = w => `${w.toLocaleString(locale())} W · ${zahl(ampere(w), 1)} A`;
  function beide() {
    const s = summe();
    if (s == null || regeln?.["heizung.kaffee_w"] == null || regeln["heizung.dampf_w"] == null) return "";
    const [k, d] = leistung(), an = s > 100, zu = ruheOk() ? "" : "disabled";
    const regler = an ? `<div class="zeile mit-regler"><span class="links"><span class="titel">${tr("Höchstens zusammen")}</span></span><span class="r"><span class="nw" data-last>${lastText(summeZuWatt(s, k, d))}</span></span>
        <input type="range" class="breit" data-heiz-watt min="0" max="${stufen(k, d).length - 1}" step="1" value="${stufeVon(s, k, d)}" aria-label="${tr("Höchstens zusammen in Watt")}" ${zu}></div>` : "";
    return `${kopfInfo(tr("Beide Heizungen zugleich"), tr("Die Heizungen schalten ganz ein oder ganz aus, die Zahl ist der Mittelwert, die Spitze ist immer die Summe."))}<div class="liste">
      <div class="zeile" id="ez-heiz_summe_prozent"><span class="links"><span class="titel">${tr("Erlauben")}</span>${zu ? '<span class="sub">' + tr("nur im Standby änderbar") + '</span>' : ""}</span>
        <span class="r">${schalter(an, tr("Beide Heizungen zugleich"), "data-heiz-an").replace("<button", `<button ${zu}`)}</span></div>
      ${regler}
      ${regelZeile(regeln, "heizung.kaffee_w", tr("Heizleistung Kaffee"))}
      ${regelZeile(regeln, "heizung.dampf_w", tr("Heizleistung Dampf"))}</div>`;
  }
  function ersatz() {
    if (!regelDa() || !darfSenden()) return "";   // ohne Senden sind die Einstellungen des Regelrechners nicht zu lesen
    const r = regel();
    const ist = k => r?.temperatur?.[k] != null ? tr("jetzt {a}", { a: grad(r.temperatur[k]) }) : "";
    return `${originalDa() ? "" : einstAbschnitt("<h2>" + tr("Eco und Standby am Regelrechner") + "</h2>", ["eco_an", "eco_nach_min", "eco_absenkung", "auto_standby_min"], { eco_an: tr("Eco"), eco_absenkung: tr("Absenkung"), auto_standby_min: tr("Standby nach") })}
      ${einstAbschnitt(kopfInfo(tr("Fühlerabgleich"), `${tr("Gleicht die Anzeige am Fühler um wenige Zehntel {a} an, zum Beispiel nach einer Messung mit einem Referenzthermometer.", { a: einheit() })}${ist("kaffee") ? ` ${tr("Kaffeekessel {a}.", { a: ist("kaffee") })}` : ""}`), ["offset_kaffee", "offset_dampf"], { offset_kaffee: tr("Kaffeefühler"), offset_dampf: tr("Dampffühler") })}`;
  }
  function zeichnen() {
    if (!el || tippt(el)) return;
    if (regelDa() && darfSenden() && !einstGeholt) { einstGeholt = true; einstLaden().then(zeichnen); }   // Ersatzplatine erst später erkannt
    setHTML(el, `<div class="zwei"><div>${soll()}${aufheizen()}${beide()}${pause()}</div><div>${ersatz()}</div></div>`);
    zurEinstellung();
  }

  return {
    async aufbauen(e) {
      el = e;
      einstBinden(el, zeichnen);
      el.addEventListener("click", async ev => {
        const h = ev.target.closest("[data-heiz-an]");
        if (h && !h.disabled) { h.disabled = true; await einstSetzen("heiz_summe_prozent", summe() > 100 ? 100 : 200); zeichnen(); return; }
        const rg = ev.target.closest("[data-regel]");
        if (rg) { const r = await regelKlick(regeln, rg); if (r) { regeln = r; zeichnen(); } }
      });
      // Beim Ziehen läuft nur die Zahl mit, geschrieben wird beim Loslassen
      const gewaehlt = t => wattZuSumme(stufen(...leistung())[Number(t.value)], ...leistung());
      el.addEventListener("input", ev => {
        const t = ev.target.closest("[data-heiz-watt]");
        if (t) el.querySelector("[data-last]").textContent = lastText(summeZuWatt(gewaehlt(t), ...leistung()));
      });
      el.addEventListener("change", async ev => {
        const t = ev.target.closest("[data-heiz-watt]");
        if (!t) return;
        const s = gewaehlt(t);
        t.blur();
        await einstSetzen("heiz_summe_prozent", s);
        zeichnen();
      });
      zeichnen();
      try { regeln = await api("/api/v1/regeln"); } catch { /* bleibt */ }
      if (regelDa() && darfSenden()) { einstGeholt = true; await einstLaden(); }
      zeichnen();
      timer.push(abfrageTakt(async () => { if (regelDa() && darfSenden() && await einstLaden()) zeichnen(); }, 6000));
    },
    zustand() { zeichnen(); },
    abbauen() { timer.forEach(clearInterval); },
  };
}
