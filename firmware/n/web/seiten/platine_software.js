// Seite „Software der Hauptplatine“ (Technik und Service): laufende und mitgelieferte Version, eigene Datei, Update über CN4 mit
// Fortschritt, Abbruch und neuem Versuch, Weg zurück aus dem Lader. API: docs/plans/2026-12-22-api-platine.json.
// Welche Ansicht steht, entscheidet updateAnsicht (platine_stand.js). Das erste Aufspielen über CNP: platine_aufspielen.js.
import { S, esc, setHTML, toast } from "../app.js";
import { I, blatt } from "../ui.js";
import { platineApi, platineLaden, P, takten, cnpDa } from "../platine.js";
import { updateAnsicht, abbrechbar, UPDATE_SCHRITTE, dateiname } from "../platine_stand.js";
import { ablauf, meldung, pille, ring, wann } from "../platine_teile.js";

export const info = "Die Software der Hauptplatine kommt über das Kabel an CN4. Ein kleiner Lader im Chip nimmt sie an, prüft sie und startet sie erst, wenn sie vollständig ist.\n"
  + "Während des Updates sind Heizungen, Pumpe und Ventile aus. Geht nur im Standby oder wenn ein Fehler ansteht.\n"
  + "Bricht das Update ab, wartet der Lader auf einen neuen Versuch. Die Einstellungen bleiben erhalten.";

const kb = b => `${(b / 1024).toLocaleString("de-DE", { maximumFractionDigits: 1 })}\u00a0KB`;

export default function seite() {
  let el, wahl, takt, miterlebt = false, sendet = "";   // sendet: "start" | "abbruch" | "datei"

  const ansicht = () => updateAnsicht({ sw: P.software, fehlt: P.fehlt, getrennt: P.getrennt, miterlebt });
  async function laden() {
    await platineLaden();
    if (["lauf", "einschalten"].includes(ansicht().v)) miterlebt = true;
    zeichnen();
  }

  // ---- Bausteine
  const aufspielKnopf = (quelle, text, klasse) => `<button class="knopf ${klasse}" data-auf="${quelle}" ${P.software.update?.moeglich && !sendet ? "" : "disabled"}>${esc(text)}</button>`;
  const grund = () => !P.software.update?.moeglich && P.software.update?.grund ? `<p class="hp-grund">${esc(P.software.update.grund)}</p>` : "";
  function dateiZeile(knopf) {
    const d = P.software.datei;
    return `<div class="zeile gestapelt"><span class="links"><span class="titel">${d ? esc(d.name) : "Eigene Datei"}</span>${d ? `<span class="sub">Version ${esc(d.version)} · ${kb(d.bytes)}</span>` : ""}</span>
      <span class="r"><button class="knopf klein" data-datei ${sendet ? "disabled" : ""}>${sendet === "datei" ? "Lädt …" : d ? "Andere Datei" : "Datei wählen"}</button>${d && knopf ? aufspielKnopf("datei", "Aufspielen", "klein haupt") : ""}</span></div>`;
  }
  function letztes() {
    const z = P.software.letztes;
    if (z?.art !== "update") return "";
    return `<div class="zeile"><span class="links"><span class="titel">Letztes Update</span>${wann(z.zeit) ? `<span class="sub">${wann(z.zeit)}</span>` : ""}</span><span class="r">${z.ok ? "geklappt" : `<span class="rot">nicht fertig</span>`}</span></div>`;
  }
  const cnpZeile = () => cnpDa() ? `<a class="zeile tipp" href="#/platine-aufspielen"><span class="links"><span class="titel">Erstes Aufspielen</span><span class="sub">am Tisch, über CNP</span></span><span class="r">${I.chev}</span></a>` : "";
  const liste = (titel, zeilen) => { const z = zeilen.filter(Boolean).join(""); return z ? `<h2>${titel}</h2><div class="liste">${z}</div>` : ""; };

  // ---- Ansichten
  const ANSICHT = {
    laden: () => meldung("warte", "Wird geladen"),
    getrennt: () => meldung("stumm", "Keine Verbindung", "Der ESP antwortet nicht"),
    fehlt: () => `<div class="karte"><p class="lesetext">Diese Seite gibt es nur mit der Originalplatine.</p></div>`,
    cnp: () => meldung("warte", "Aufspielen über CNP läuft") + `<a class="knopf haupt" href="#/platine-aufspielen">Ansehen</a>`,
    programm: () => {
      const s = P.software, neu = s.mitgeliefert?.neuer;
      return `<div class="karte hp-held"><p class="hp-klein">Auf der Hauptplatine</p><p class="hp-version">${esc(s.laeuft?.version ?? "–")}</p>
        ${neu ? pille("achtung", `Version ${s.mitgeliefert.version} ist da`) : pille("gut", "Neueste Version")}
        ${neu ? aufspielKnopf("mitgeliefert", `Auf ${s.mitgeliefert.version} aktualisieren`, "haupt") + grund() : ""}</div>
        ${liste("Andere Version", [!neu && s.mitgeliefert && `<div class="zeile"><span class="links"><span class="titel">Im ESP enthalten</span><span class="sub">Version ${esc(s.mitgeliefert.version)}</span></span><span class="r">${aufspielKnopf("mitgeliefert", "Neu aufspielen", "klein")}</span></div>`, dateiZeile(true)])}
        ${neu ? "" : grund()}${liste("Mehr", [letztes(), cnpZeile()])}`;
    },
    original: () => `<div class="karte hp-held"><p class="hp-klein">Auf der Hauptplatine</p><p class="hp-version wort">Rockets Software</p>
      ${cnpDa() ? `<a class="knopf haupt" href="#/platine-aufspielen">Eigene Software aufspielen</a>` : pille("aus", "Eigene Software kommt über CNP")}</div>`,
    unbekannt: a => {
      const s = P.software, geht = s.update?.moeglich;
      return meldung(a.fehler ? "fehler" : "stumm", a.fehler ? "Update nicht fertig" : "Hauptplatine meldet sich nicht", a.fehler && a.fehler.length < 60 ? a.fehler : "Strom und Kabel an CN4 prüfen",
        "Sitzt das Kabel und die Hauptplatine bleibt stumm, hilft neu aufspielen. Dabei wird die Maschine einmal aus- und wieder eingeschaltet: In den ersten Sekunden danach hört der Lader im Chip zu."
          + (a.fehler ? `\nLetzte Meldung: ${a.fehler}` : ""))
        + `<div class="hp-knoepfe">${s.mitgeliefert && geht ? aufspielKnopf("mitgeliefert", `Neu aufspielen: ${s.mitgeliefert.version}`, "") : ""}${grund()}</div>`
        + liste("Mehr", [dateiZeile(geht && !!s.datei), cnpZeile()]);
    },
    einschalten: () => (P.getrennt ? meldung("warte", "Maschine wieder einschalten", "Danach geht es von selbst weiter")
      : meldung("achtung", "Maschine ausschalten", "10 Sekunden warten, dann wieder einschalten"))
      + `<div class="hp-knoepfe"><button class="knopf gefahr" data-abbruch ${sendet || P.getrennt ? "disabled" : ""}>${sendet === "abbruch" ? "Bricht ab …" : "Update abbrechen"}</button></div>`,
    lader: a => {
      const s = P.software, d = s.datei, da = s.laeuft?.version;   // vor dem Löschen abgebrochen: Das Programm ist noch vollständig
      return meldung(a.fehler ? "fehler" : "achtung", a.fehler ? "Update nicht fertig" : da ? "Im Lader" : "Wartet auf Software",
        da ? `Aus- und Einschalten startet Version ${da}` : a.fehler && a.fehler.length < 60 ? a.fehler : "Heizungen, Pumpe und Ventile sind aus",
        `Die Hauptplatine steht im Lader. Sie heizt und pumpt nicht, bis ${da ? "sie neu startet" : "wieder eine vollständige Software darauf ist"}.\nDer Lader bleibt auch nach Aus- und Einschalten bereit, ein neuer Versuch geht jederzeit.`
          + (a.fehler ? `\nLetzte Meldung: ${a.fehler}` : ""))
        + `<div class="hp-knoepfe">${s.mitgeliefert ? aufspielKnopf("mitgeliefert", `${a.fehler ? "Neu versuchen mit" : "Aufspielen:"} ${s.mitgeliefert.version}`, "haupt") : ""}${grund()}</div>`
        + liste("Eigene Datei", [dateiZeile(!!d)]);
    },
    lauf: () => {
      const l = P.software.lauf;
      return `<div class="hp-lauf">${ring(l.prozent)}${ablauf(UPDATE_SCHRITTE, l.schritt)}</div>
        ${P.getrennt ? pille("warte", "Keine Verbindung, das Update läuft weiter") : ""}
        <div class="hp-knoepfe"><button class="knopf gefahr" data-abbruch ${sendet || !abbrechbar(P.software) || P.getrennt ? "disabled" : ""}>${sendet === "abbruch" ? "Bricht ab …" : "Update abbrechen"}</button></div>`;
    },
    fertig: () => meldung("gut", `Version ${P.software.laeuft?.version ?? ""} läuft`, "Geprüft und gestartet") + `<div class="hp-knoepfe"><button class="knopf haupt" data-schliessen>Fertig</button></div>`,
    fehler: a => meldung("fehler", "Update nicht fertig", a.fehler) + pille("gut", `Version ${P.software.laeuft?.version ?? ""} läuft weiter`)
      + `<div class="hp-knoepfe">${aufspielKnopf("mitgeliefert", "Neu versuchen", "haupt")}${grund()}<button class="knopf" data-schliessen>Schließen</button></div>`,
  };
  function zeichnen() {
    if (!el) return;
    const a = ansicht();
    setHTML(el, ANSICHT[a.v](a));
  }

  // ---- Bedienen
  async function senden(art, f, erfolg) {
    sendet = art; zeichnen();
    try { await f(); erfolg?.(); }
    catch (e) { toast(e.message, true); }
    sendet = "";
    takt.gleich(); zeichnen();
  }
  function aufspielen(quelle) {
    const s = P.software, v = quelle === "datei" ? s.datei : s.mitgeliefert;
    if (!v) return;
    blatt(`<div class="blatt-kopf"><span class="blatt-platz"></span><span class="blatt-titel">Version ${esc(v.version)}</span><button data-b="zu">Abbrechen</button></div>
      <div class="hp-frage"><p class="hp-titel">Jetzt aufspielen?</p><p class="hp-unter">So lange ist die Maschine aus.</p></div>
      <button class="knopf haupt" data-b="ja">Aufspielen</button>`, b => {
      if (b !== "ja") return true;
      senden("start", () => platineApi("POST", "software/aktualisieren", { quelle }), () => {
        // Bis die erste Antwort da ist, steht hier noch der vorige Lauf, vielleicht „fertig“. Der neue ist angenommen, also läuft er
        P.software.lauf = { art: "update", schritt: "vorbereiten", prozent: null, text: null, fehler: null, seit_s: 0 };
        miterlebt = true;
      });
      return false;
    });
  }
  function abbrechen() {
    blatt(`<div class="blatt-kopf"><span class="blatt-platz"></span><span class="blatt-titel">Update abbrechen?</span><span class="blatt-platz"></span></div>
      <div class="hp-frage"><p class="hp-titel">${["vorbereiten", "einstieg"].includes(P.software.lauf?.schritt) ? "Noch ist nichts gelöscht" : "Danach bleibt die Maschine aus"}</p><p class="hp-unter">${["vorbereiten", "einstieg"].includes(P.software.lauf?.schritt) ? "Die bisherige Software bleibt erhalten" : "bis ein Update vollständig durchläuft"}</p></div>
      <button class="knopf haupt" data-b="zu">Weiter aufspielen</button><div class="luecke"></div><button class="knopf gefahr" data-b="ja">Abbrechen</button>`, b => {
      if (b === "ja") senden("abbruch", () => platineApi("POST", "software/abbrechen", {}));
      return false;
    });
  }
  function hochladen(f) {
    if (!f) return;
    senden("datei", () => platineApi("POST", "software/datei", undefined, { roh: f, timeout: 30000, kopf: { "X-Dateiname": dateiname(f.name), "Content-Type": "application/octet-stream" } }),
      () => toast("Datei geprüft und bereit."));
  }

  return {
    aufbauen(e) {
      el = document.createElement("div");
      // Eigenes Feld außerhalb des neu gezeichneten Bereichs: Sonst ginge die Auswahl verloren, wenn währenddessen gezeichnet wird
      wahl = Object.assign(document.createElement("input"), { type: "file", accept: ".bin,application/octet-stream", hidden: true });
      e.append(el, wahl);
      wahl.addEventListener("change", () => { hochladen(wahl.files[0]); wahl.value = ""; });
      el.addEventListener("click", ev => {
        const b = ev.target.closest("button");
        if (!b || b.disabled) return;
        if (b.dataset.auf) aufspielen(b.dataset.auf);
        else if ("abbruch" in b.dataset) abbrechen();
        else if ("datei" in b.dataset) wahl.click();
        else if ("schliessen" in b.dataset) { miterlebt = false; zeichnen(); }
      });
      zeichnen();
      takt = takten(laden, () => ["lauf", "einschalten"].includes(ansicht().v) ? 700 : 3000);
    },
    // Meldet der Zustand schon ein Update (anderes Handy, Start eben), nicht auf den 3-s-Takt warten: Sonst fehlt so lange „Abbrechen“
    zustand() { if (S.zustand?.regel?.leitung === "update" && !["lauf", "einschalten"].includes(ansicht().v)) takt?.gleich(); },
    abbauen() { takt?.aus(); el = null; },
  };
}
