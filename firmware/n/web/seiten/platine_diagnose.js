// Seite „Diagnose“ der Hauptplatine: auf einen Blick grün, gelb oder rot, Einzelheiten im Blatt, Bericht als Datei. Bewertet wird in
// platine_diag.js. Darunter Warnungen und Ereignisse, die der ESP mitschreibt (GET regel/diagnose, regel/ereignisse).
import { S, esc, setHTML, api, toast, darfSenden } from "../app.js";
import { I, blatt, info as infoKnopf, regelKlick, festeEinheit } from "../ui.js";
import { geraeteBinden, warnungsAbschnitt } from "../geraete.js";
import { ohm, leseZeile, ereignisText, zeitMS, fehlerZeilen, regelDa, befehl } from "../regel.js";
import { platineApi, platineLaden, P, takten } from "../platine.js";
import { F, fehlerLaden, ampel, farbWort, leer, fehltPlatine } from "../platine_fehlerstand.js";
import { gruppen, gesamt, espPunkt, taktOffen, fehlerGruppen, bericht, dauer } from "../platine_diag.js";
import { t as tr, kernText } from "../sprache.js";

export const info = tr("Grün: in Ordnung. Gelb: ansehen, die Maschine läuft weiter. Rot: Störung. Grau: nur ein Wert oder nichts zu bewerten.\n")
  + tr("Zähler wie Empfangsfehler werden gelb, wenn sie steigen, während die Seite offen ist. Für ihre Höhe gibt es keine feste Grenze.");
// Was hinter einem Punkt steckt: nur im Blatt, hinter dem ⓘ
const ERKLAERT = {
  takt: tr("Der Chip der Hauptplatine hat keinen Quarz. Der ESP vergleicht seine Uhr mit der eigenen und schlägt eine Korrektur vor. Sie wirkt nach dem nächsten Neustart."),
  reset: tr("Ein Neustart ohne Absicht heißt: Das Programm hing, oder die Versorgung ist eingebrochen. Danach bleibt die Maschine aus, bis der Fehler quittiert ist."),
  speicher: tr("Ein Durchlauf der Regelung darf höchstens 10 ms dauern. Freier Stapel ist Arbeitsspeicher, der seit dem Start nie gebraucht wurde."),
  sonde: tr("Trocken heißt: Der Dampfkessel ist nicht voll und wird gefüllt, sobald die Maschine an ist."),
  eingriffe: tr("Was die Hauptplatine von sich aus getan hat, gezählt seit dem Start des ESP. Nichts davon ist ein Fehler. Eine Pause prüft, ob der Fühler noch am Kessel sitzt; jede steht mit Dauer und Temperatur im Journal unter Technik. Kurze Kontrollpulse werden nur gezählt. Die Startprobe heizt nach dem Einschalten zuerst nur den Kaffeekessel."),
};

export default function seite() {
  let el, takt, d = null, vorher = null, stand = { fehlt: false, meldung: "", getrennt: false }, sendet = false, neustart = false;
  let ohmWerte = {}, stat = null, regeln = null, ereignisse = [], naechstes = 0, espStand = null, offen = null;   // offen: { id, b } das geöffnete Blatt

  // ---- Laden
  async function laden() {
    const l = [platineApi("GET", "diagnose").then(x => {
      vorher ||= x;   // Vergleich mit dem Stand beim Öffnen: Was seither steigt, ist gerade gestört
      d = x; stand = { fehlt: false, meldung: "", getrennt: false };
    }, e => { stand = { fehlt: e.status === 404, meldung: e.message, getrennt: e.status === 0 }; }), fehlerLaden()];
    if (Date.now() >= naechstes) { naechstes = Date.now() + 10000; l.push(langsam()); }
    await Promise.all(l);
    zeichnen();
  }
  async function langsam() {
    const still = f => f.catch(() => null);
    const [r, z, g, x, y, m] = await Promise.all([still(api("/api/v1/regel/roh")), still(api("/api/v1/regel/diagnose")), still(api("/api/v1/regeln")), still(api("/api/v1/regel/ereignisse")), still(api("/api/v1/system")), still(api("/api/v1/muehle")), platineLaden()]);
    ohmWerte = r?.da ? { kaffee: ohm(r.r_ntc_ohm?.[0]), dampf: ohm(r.r_ntc_ohm?.[1]) } : {};
    if (y?.n) espStand = espPunkt(y.n, m?.matter?.messung);
    stat = z || stat; regeln = g || regeln; ereignisse = x?.ereignisse || ereignisse;
  }

  // ---- Zeichnen
  // Übernommen, aber noch nicht neu gestartet: Der Chip geht so falsch wie vorher
  const alleGruppen = () => { const g = gruppen(d && { ...d, leitung: S.zustand?.regel?.leitung, esp_punkt: espStand }, vorher, ohmWerte); if (neustart || d?.takt?.neustart_noetig) for (const p of g[0].punkte) if (p.id === "takt") Object.assign(p, { stand: "gelb", text: tr("Neustart nötig") }); return g; }
  const punktZeile = p => `<button class="zeile tipp" data-punkt="${p.id}" aria-haspopup="dialog">${ampel(p.stand, farbWort[p.stand])}<span class="links"><span class="titel">${esc(p.titel)}</span></span>
    <span class="r">${esc(festeEinheit(p.text))}${I.chev}</span></button>`;
  function fehlerVerweis() {
    const n = F.fehler ? fehlerGruppen(F.fehler).aktiv.length : 0;
    return `<a class="zeile tipp" href="#/fehler"><span class="links"><span class="titel">${tr("Fehler")}</span></span><span class="r">${F.fehler ? n || tr("keiner") : ""}${I.chev}</span></a>`;
  }
  const mehrZeile = (id, titel, rechts) => `<button class="zeile tipp" data-punkt="${id}" aria-haspopup="dialog"><span class="links"><span class="titel">${titel}</span></span><span class="r">${esc(rechts)}${I.chev}</span></button>`;
  function warnungen() {
    const l = stat?.warnungen || [];
    return l.length ? `<h2>${tr("Warnungen")}</h2><div class="liste">${l.map(x => { const [erst, ...rest] = String(kernText(x.text)).split(/(?<=[.!?])\s+/);
      return `<div class="zeile">${ampel("gelb", tr("Hinweis"))}<span class="links">${esc(festeEinheit(erst))}${rest.length ? infoKnopf(rest.join(" "), tr("Warnung")) : ""}</span></div>`; }).join("")}</div>` : "";
  }
  const pausenText = e => { const n = (e.pausen?.kaffee ?? 0) + (e.pausen?.dampf ?? 0); return n === 1 ? tr("1 Pause") : n ? tr("{n} Pausen", { n }) : tr("keine Pause"); };
  function zeichnen() {
    if (!el) return;
    if (stand.fehlt) { setHTML(el, fehltPlatine()); return; }
    if (!d) { setHTML(el, !stand.meldung ? leer("warte", tr("Lädt …")) : stand.getrennt ? leer("stumm", tr("Keine Verbindung"), tr("Der ESP antwortet nicht")) : leer("rot", tr("Nicht gelesen"), stand.meldung)); return; }
    const g = alleGruppen(), alles = gesamt(g, F.fehler), tag = alles.ziel ? "a" : "div";
    const kopf = `<${tag} class="pd-gesamt ${alles.stand}" ${alles.ziel ? `href="${alles.ziel}" role="alert"` : `role="status"`}>${ampel(alles.stand)}<div><p class="pd-gross">${esc(alles.text)}</p><p class="pd-unter">${stand.meldung ? stand.getrennt ? tr("Keine Verbindung, letzter Stand") : esc(stand.meldung)
      : d.laufzeit_s == null ? tr("Hauptplatine meldet sich nicht") : tr("läuft seit {a}", { a: esc(festeEinheit(dauer(d.laufzeit_s))) })}${alles.weitere ? ` · ${tr("{weitere} weitere Fehler", { weitere: alles.weitere })}` : ""}</p></div>${alles.ziel ? I.chev : ""}</${tag}>`;
    const block = x => `<h2>${esc(x.titel)}</h2><div class="liste">${x.punkte.map(punktZeile).join("")}</div>`;
    setHTML(el, `${kopf}<div class="zwei"><div>${block(g[0])}${block(g[1])}</div><div>${block(g[2])}
      ${warnungen()}<h2>${tr("Mehr")}</h2><div class="liste">${fehlerVerweis()}${eingriffe() ? mehrZeile("eingriffe", tr("Eingriffe"), pausenText(eingriffe())) : ""}${mehrZeile("ereignisse", tr("Ereignisse"), ereignisse.length ? String(ereignisse.length) : tr("keine"))}
        ${regeln && regelDa() ? mehrZeile("schwellen", tr("Warnungen einstellen"), "") : ""}</div>
      <div class="pd-knopf"><button class="knopf haupt" data-bericht>${tr("Bericht speichern")}</button></div></div></div>`);
    blattZeichnen();
  }

  // Eingriffe der Hauptplatine (n_eingriff.c): nur mit eigener Software auf der Originalplatine
  const eingriffe = () => S.zustand?.regel?.eingriffe;
  function eingriffeZeilen(e) {
    const paar = p => `${p?.kaffee ?? 0} · ${p?.dampf ?? 0}`;
    return [[tr("Heizpausen Kaffee · Dampf"), paar(e.pausen)], [tr("Kurze Pulse Kaffee · Dampf"), paar(e.pulse)], [tr("Startproben"), String(e.startproben ?? 0)]];
  }

  // ---- Blatt mit Einzelheiten, läuft mit
  function blattInhalt(id) {
    if (id === "ereignisse") {
      fehlerZeilen((F.fehler || []).map(f => ({ nr: f.nr, text: f.name })));
      return ereignisse.length ? `<div class="liste">${ereignisse.slice().reverse().map(x => `<div class="zeile"><span class="links"><span class="titel">${esc(ereignisText(x))}</span><span class="sub">${tr("Laufzeit {a}", { a: zeitMS(x.laufzeit_ms) })}</span></span></div>`).join("")}</div>` : leer("gut", tr("Noch keine Ereignisse"));
    }
    if (id === "schwellen") return warnungsAbschnitt(regeln, false);
    if (id === "eingriffe") return `<div class="liste">${eingriffeZeilen(eingriffe() || {}).map(([t, v]) => leseZeile(t, v)).join("")}</div>`;
    const p = alleGruppen().flatMap(x => x.punkte).find(x => x.id === id), n = stat?.neustarts;
    const zusatz = id === "reset" && n ? [[tr("Neustarts der Platine gezählt"), String(n.stm32_beobachtet ?? "–")], [tr("ESP gestartet"), `${n.s3_starts ?? "–"} ×`], [tr("davon unerwartet"), String(n.s3_unerwartet ?? "–")]] : [];
    return `<div class="pd-blattkopf">${ampel(p.stand)}<span>${esc(festeEinheit(p.text))}</span></div><div class="liste">${[...p.zeilen, ...zusatz].map(([t, v]) => leseZeile(t, v)).join("")}</div>${id === "takt" ? taktTeil() : ""}`;
  }
  function taktTeil() {
    if (neustart || d?.takt?.neustart_noetig) return `<div class="pd-knopf"><button class="knopf haupt" data-b="neustart" ${sendet ? "disabled" : ""}>${tr("Jetzt neu starten")}</button><p class="pd-hinweis">${tr("Wirkt nach dem Neustart")}</p></div>`;
    if (!taktOffen(d)) return "";
    return darfSenden() ? `<div class="pd-knopf"><button class="knopf haupt" data-b="takt" ${sendet ? "disabled" : ""}>${tr("Übernehmen")}</button></div>` : `<p class="pd-hinweis">${tr("Nur Anzeige")}</p>`;
  }
  const TITEL = { ereignisse: tr("Ereignisse"), schwellen: tr("Warnungen"), eingriffe: tr("Eingriffe") };
  function oeffnen(id) {
    const titel = TITEL[id] || alleGruppen().flatMap(x => x.punkte).find(p => p.id === id)?.titel || "";
    const b = blatt(`<div class="blatt-kopf"><span class="blatt-platz">${ERKLAERT[id] ? infoKnopf(ERKLAERT[id], titel) : ""}</span><span class="blatt-titel">${esc(titel)}</span><button data-b="zu" style="font-weight:600">${tr("Fertig")}</button></div><div data-pd-innen></div>`,
      a => a === "takt" ? taktUebernehmen() : a === "neustart" ? neuStarten() : undefined);
    b.querySelector(".blatt").setAttribute("aria-label", titel);
    if (id === "schwellen") {
      geraeteBinden(b, r => { regeln = r; blattZeichnen(); });
      b.addEventListener("click", async ev => { const k = ev.target.closest("[data-regel]"); if (k) { const r = await regelKlick(regeln, k); if (r) { regeln = r; blattZeichnen(); } } });
    }
    offen = { id, b };
    blattZeichnen();
  }
  function blattZeichnen() {
    if (!offen) return;
    if (!offen.b.isConnected || offen.b.classList.contains("geht")) { offen = null; return; }
    setHTML(offen.b.querySelector("[data-pd-innen]"), blattInhalt(offen.id));
  }
  async function taktUebernehmen() {
    sendet = true; blattZeichnen();
    try {
      const r = await platineApi("POST", "takt", { uebernehmen: true });
      neustart = r?.neustart_noetig === true;
      if (!neustart) toast(tr("Übernommen."));   // sonst sagt es das Blatt selbst, die Meldung läge über dem Knopf
    } catch (e) { toast(e.message, true); }
    sendet = false;
    takt.gleich(); blattZeichnen();
  }
  async function neuStarten() {
    sendet = true; blattZeichnen();
    const r = await befehl({ befehl: "neustart" }, { zustand409: tr("Neustart geht nur im Standby.") });
    sendet = false;
    if (r) { neustart = false; toast(tr("Die Hauptplatine startet neu.")); }
    blattZeichnen();
  }

  function speichern() {
    const zeilen = ereignisse.map(x => `${zeitMS(x.laufzeit_ms)}  ${ereignisText(x)}`);
    const t = bericht({ d: { ...d, esp_punkt: espStand }, sw: P.software, fehler: F.fehler, verlauf: F.verlauf, ereignisse: zeilen, esp: S.system?.n?.fw, jetzt: Date.now(), ohm: ohmWerte });
    const a = document.createElement("a"), tag = new Date();
    a.href = URL.createObjectURL(new Blob([t], { type: "text/plain;charset=utf-8" }));
    a.download = `rocket-diagnose-${tag.getFullYear()}-${String(tag.getMonth() + 1).padStart(2, "0")}-${String(tag.getDate()).padStart(2, "0")}.txt`;
    document.body.appendChild(a); a.click(); a.remove();
    setTimeout(() => URL.revokeObjectURL(a.href), 2000);
  }

  return {
    aufbauen(e) {
      el = e;
      el.addEventListener("click", ev => {
        const p = ev.target.closest("[data-punkt]");
        if (p) oeffnen(p.dataset.punkt);
        else if (ev.target.closest("[data-bericht]")) speichern();
      });
      zeichnen();
      takt = takten(laden, 2000);
    },
    zustand() {},
    abbauen() { takt?.aus(); offen?.b.remove(); offen = null; el = null; },
  };
}
