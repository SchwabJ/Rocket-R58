// Seite „Temperaturen und Eco“ (Einstellungen › Temperaturen und Eco, früher Teil von „Kessel“). Die Sollwerte stehen hier
// nur zum Ansehen: bedient werden sie an einem Ort, im Blatt „Soll ändern“ auf „Maschine“ (Konzept §3.2). Einstellbar sind
// „Nach dem letzten Kaffee“ (ein Kasten: Absenken von N und die Standby-Zeiten der Hauptplatine), Aufheizen und der Fühlerabgleich; auf der
// Ersatzplatine dazu Eco und Standby des Regelrechners. Regler und Abschaltgrenzen liegen unter Technik und Service (Regler, Sicherheitsgrenzen).
import { einheit } from "../einheiten.js";
import { S, sollBereich, esc, setHTML, zahl, tZahl, tText, w, api, darfSenden, abfrageTakt } from "../app.js";
import { regelDa, regel, einstLaden, einstAbschnitt, einstZeile, einstBinden, tippt, grad, zurEinstellung, hilfe, mitHilfe, originalDa, EINST, einstSetzen, ruheOk } from "../regel.js";
import { I, regelZeile, regelKlick, kopfInfo, nurAnzeige, schalter, stepper } from "../ui.js";
import { summeZuWatt, wattZuSumme, stufen, stufeVon, ampere } from "../heizlast.js";
import { t as tr, locale } from "../sprache.js";

const INFO_NACH = tr("Gezählt wird ab dem letzten Kaffee oder der letzten Bedienung. Nach dem Einschalten zählt das Absenken erst, wenn die Maschine durchgewärmt ist.\nAbsenken: Beide Kessel bleiben warm, aber kühler. Ein Tipp auf das große Display, „Aufwärmen“ in der App oder der Hebel holt die volle Temperatur zurück. Warte vor dem nächsten Kaffee kurz, sonst startet er noch zu kühl.\nStandby: Die Heizungen gehen aus. Er gehört hinter das Absenken, sonst wird nie abgesenkt.\nHebel weckt: Aus diesem Standby schaltet der Hebel die Maschine ein, hoch und wieder herunter. Kaffee läuft dabei nicht.\nBeispiel: absenken nach 30 min, Standby nach 60 min.");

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
  // Ein Kasten in der Reihenfolge, in der es geschieht: erst absenken (N), dann Standby. Die Hauptplatine mit eigener Software hat
  // dafür zwei Zeiten, seit dem letzten Bezug (eco_*, danach weckt der Hebel) und seit der letzten Bedienung (auto_standby_min), dazu
  // kann beim ESP noch eine stehen. Hier sind sie eine, die kürzeste gilt. Ihre „Absenkung in Eco“ wirkt nur nach einem Befehl, den niemand sendet
  let getippt = null, uhr = null;
  const einst = n => EINST.map[n]?.wert;
  function standbyNach() {
    const z = originalDa() ? [einst("eco_an") ? einst("eco_nach_min") : 0, einst("auto_standby_min"), regeln["leerlauf.standby_nach_min"]] : [regeln["leerlauf.standby_nach_min"]];
    const da = z.filter(v => v > 0);
    return getippt ?? (da.length ? Math.min(...da) : 0);
  }
  // War der Standby aus, weckt der Hebel wie ab Werk bei Rocket. Erst die Zeiten, dann der Schalter: So bleibt der Standby immer an
  async function standbySichern(v, weckt = einst("eco_an") || !einst("auto_standby_min")) {
    const plan = v ? { eco_nach_min: v, auto_standby_min: v, eco_an: weckt ? 1 : 0 } : { eco_an: 0, auto_standby_min: 0 };
    for (const n in plan) if (einst(n) !== plan[n] && !await einstSetzen(n, plan[n])) return;   // die Zeit im ESP bleibt dann stehen
    if (regeln["leerlauf.standby_nach_min"] > 0) try { regeln = await api("/api/v1/regeln", { methode: "PUT", koerper: { "leerlauf.standby_nach_min": 0 } }); } catch { /* bleibt, die Zeile zeigt es */ }
  }
  /** − oder + an „Standby nach“: 5 min je Schritt, über einer Stunde 10. Gesendet wird, wenn der Finger ruht. */
  function standbyKlick(r) {
    const jetzt = standbyNach(), neu = Math.min(Math.max(jetzt, 240), Math.max(0, r > 0 ? jetzt + (jetzt < 60 ? 5 : 10) : jetzt - (jetzt > 60 ? 10 : 5)));
    getippt = neu;
    clearTimeout(uhr);
    uhr = setTimeout(async () => { await standbySichern(neu); if (getippt === neu) getippt = null; zeichnen(); }, 700);
    zeichnen();
  }
  async function hebelWeckt() {
    const v = standbyNach();
    clearTimeout(uhr);
    await standbySichern(v, !einst("eco_an"));
    getippt = null;
    zeichnen();
  }
  function nachKaffee() {
    if (!regeln || !darfSenden()) return "";   // Standby und Absenken gehen als Befehle an die Maschine
    const platine = originalDa(), min = v => `${zahl(v)}\u00a0min`;
    if (platine && einst("auto_standby_min") == null) return "";
    const ab = regeln["leerlauf.absenken_nach_min"], sb = standbyNach(), nie = ab > 0 && sb > 0 && ab >= sb;
    const teile = [["var(--heizt)", tr("heiß"), ""]];
    if (ab > 0 && !nie) teile.push(["var(--heizt);opacity:.45", min(ab), tText(regeln["leerlauf.abgesenkt_kaffee_c"])]);
    if (sb > 0) teile.push(["", min(sb), tr("Standby")]);
    const bild = teile.length < 2 ? "" : `<div class="pause-bild" style="padding:16px 16px 12px"><div class="balken2">${teile.map(([f]) => `<div style="flex:1"><i style="width:100%;background:${f || "transparent"}"></i></div>`).join("")}</div>
      <div class="balken2-text">${teile.map(([, a, b]) => `<span style="flex:1">${a}${b ? `<br>${b}` : ""}</span>`).join("")}</div></div>`;
    const standby = platine ? `<div class="zeile" id="ez-eco_nach_min"><span class="links"><span class="titel" id="ez-auto_standby_min">${mitHilfe(tr("Standby nach"), hilfe("einst-eco_nach_min", tr("Standby nach")))}</span></span>
        <span class="r">${stepper("", tr("Standby nach"), sb ? min(sb) : tr("aus"), false, "data-standby-nach")}</span></div>${sb ? einstZeile("eco_an", tr("Hebel weckt")).replace('data-einst-an="eco_an"', "data-hebel-weckt") : ""}`
      : regelZeile(regeln, "leerlauf.standby_nach_min", tr("Standby nach"));
    return `${kopfInfo(tr("Nach dem letzten Kaffee"), INFO_NACH)}<div class="liste">${bild}${regelZeile(regeln, "leerlauf.absenken_nach_min", tr("Absenken nach"), nie ? tr("Standby kommt vorher") : "")}
      ${ab > 0 ? regelZeile(regeln, "leerlauf.abgesenkt_kaffee_c", tr("Kaffee abgesenkt")) + regelZeile(regeln, "leerlauf.abgesenkt_dampf_c", tr("Dampf abgesenkt")) : ""}${standby}</div>`;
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
    setHTML(el, `<div class="zwei"><div>${soll()}${aufheizen()}${beide()}${nachKaffee()}</div><div>${ersatz()}</div></div>`);
    zurEinstellung();
  }

  return {
    async aufbauen(e) {
      el = e;
      einstBinden(el, zeichnen);
      el.addEventListener("click", async ev => {
        const h = ev.target.closest("[data-heiz-an]");
        if (h && !h.disabled) { h.disabled = true; await einstSetzen("heiz_summe_prozent", summe() > 100 ? 100 : 200); zeichnen(); return; }
        const st = ev.target.closest("[data-standby-nach]");
        if (st) { standbyKlick(Number(st.dataset.r)); return; }
        const hw = ev.target.closest("[data-hebel-weckt]");
        if (hw && !hw.disabled) { hw.disabled = true; await hebelWeckt(); return; }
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
    abbauen() { timer.forEach(clearInterval); if (getippt != null) { clearTimeout(uhr); standbySichern(getippt); } },
  };
}
