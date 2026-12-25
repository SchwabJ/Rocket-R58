// Seite „Software der Hauptplatine“ (Technik und Service): laufende und mitgelieferte Version, eigene Datei, Update über CN4 mit
// Fortschritt, Abbruch und neuem Versuch, Weg zurück aus dem Lader. API: docs/plans/2026-12-22-api-platine.json.
// Welche Ansicht steht, entscheidet updateAnsicht (platine_stand.js). Das erste Aufspielen über CNP: platine_aufspielen.js.
import { S, esc, setHTML, toast } from "../app.js";
import { I, blatt } from "../ui.js";
import { platineApi, platineLaden, P, takten, cnpDa } from "../platine.js";
import { updateAnsicht, abbrechbar, UPDATE_SCHRITTE, dateiname } from "../platine_stand.js";
import { ablauf, meldung, pille, ring, wann } from "../platine_teile.js";
import { t, kernText, locale } from "../sprache.js";

export const info = t("Die Software der Hauptplatine kommt über das Kabel an CN4. Ein kleiner Lader im Chip nimmt sie an, prüft sie und startet sie erst, wenn sie vollständig ist.\n")
  + t("Während des Updates sind Heizungen, Pumpe und Ventile aus. Geht nur im Standby oder wenn ein Fehler ansteht.\n")
  + t("Bricht das Update ab, wartet der Lader auf einen neuen Versuch. Die Einstellungen bleiben erhalten.");

const kb = b => t("{a}\u00a0KB", { a: (b / 1024).toLocaleString(locale(), { maximumFractionDigits: 1 }) });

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
  const grund = () => !P.software.update?.moeglich && P.software.update?.grund ? `<p class="hp-grund">${esc(kernText(P.software.update.grund))}</p>` : "";
  function dateiZeile(knopf) {
    const d = P.software.datei;
    return `<div class="zeile gestapelt"><span class="links"><span class="titel">${d ? esc(d.name) : t("Eigene Datei")}</span>${d ? `<span class="sub">${t("Version {a}", { a: esc(d.version) })} · ${kb(d.bytes)}</span>` : ""}</span>
      <span class="r"><button class="knopf klein" data-datei ${sendet ? "disabled" : ""}>${sendet === "datei" ? t("Lädt …") : d ? t("Andere Datei") : t("Datei wählen")}</button>${d && knopf ? aufspielKnopf("datei", t("Aufspielen"), "klein haupt") : ""}</span></div>`;
  }
  function letztes() {
    const z = P.software.letztes;
    if (z?.art !== "update") return "";
    return `<div class="zeile"><span class="links"><span class="titel">${t("Letztes Update")}</span>${wann(z.zeit) ? `<span class="sub">${wann(z.zeit)}</span>` : ""}</span><span class="r">${z.ok ? t("geklappt") : `<span class="rot">${t("nicht fertig")}</span>`}</span></div>`;
  }
  const cnpZeile = () => cnpDa() ? `<a class="zeile tipp" href="#/platine-aufspielen"><span class="links"><span class="titel">${t("Erstes Aufspielen")}</span><span class="sub">${t("am Tisch, über CNP")}</span></span><span class="r">${I.chev}</span></a>` : "";
  const liste = (titel, zeilen) => { const z = zeilen.filter(Boolean).join(""); return z ? `<h2>${titel}</h2><div class="liste">${z}</div>` : ""; };

  // ---- Ansichten
  const ANSICHT = {
    laden: () => meldung("warte", t("Wird geladen")),
    getrennt: () => meldung("stumm", t("Keine Verbindung"), t("Der ESP antwortet nicht")),
    fehlt: () => `<div class="karte"><p class="lesetext">${t("Diese Seite gibt es nur mit der Originalplatine.")}</p></div>`,
    cnp: () => meldung("warte", t("Aufspielen über CNP läuft")) + `<a class="knopf haupt" href="#/platine-aufspielen">${t("Ansehen")}</a>`,
    programm: () => {
      const s = P.software, neu = s.mitgeliefert?.neuer;
      return `<div class="karte hp-held"><p class="hp-klein">${t("Auf der Hauptplatine")}</p><p class="hp-version">${esc(s.laeuft?.version ?? "–")}</p>
        ${neu ? pille("achtung", t("Version {version} ist da", { version: s.mitgeliefert.version })) : pille("gut", t("Neueste Version"))}
        ${neu ? aufspielKnopf("mitgeliefert", t("Auf {version} aktualisieren", { version: s.mitgeliefert.version }), "haupt") + grund() : ""}</div>
        ${liste(t("Andere Version"), [!neu && s.mitgeliefert && `<div class="zeile"><span class="links"><span class="titel">${t("Im ESP enthalten")}</span><span class="sub">${t("Version {a}", { a: esc(s.mitgeliefert.version) })}</span></span><span class="r">${aufspielKnopf("mitgeliefert", t("Neu aufspielen"), "klein")}</span></div>`, dateiZeile(true)])}
        ${neu ? "" : grund()}${liste(t("Mehr"), [letztes(), cnpZeile()])}`;
    },
    original: () => `<div class="karte hp-held"><p class="hp-klein">${t("Auf der Hauptplatine")}</p><p class="hp-version wort">${t("Rockets Software")}</p>
      ${cnpDa() ? `<a class="knopf haupt" href="#/platine-aufspielen">${t("Eigene Software aufspielen")}</a>` : pille("aus", t("Eigene Software kommt über CNP"))}</div>`,
    unbekannt: a => {
      const s = P.software, geht = s.update?.moeglich;
      return meldung(a.fehler ? "fehler" : "stumm", a.fehler ? t("Update nicht fertig") : t("Hauptplatine meldet sich nicht"), a.fehler && a.fehler.length < 60 ? a.fehler : t("Strom und Kabel an CN4 prüfen"),
        t("Sitzt das Kabel und die Hauptplatine bleibt stumm, hilft neu aufspielen. Dabei wird die Maschine einmal aus- und wieder eingeschaltet: In den ersten Sekunden danach hört der Lader im Chip zu.")
          + (a.fehler ? `\n${t("Letzte Meldung: {fehler}", { fehler: a.fehler })}` : ""))
        + `<div class="hp-knoepfe">${s.mitgeliefert && geht ? aufspielKnopf("mitgeliefert", t("Neu aufspielen: {version}", { version: s.mitgeliefert.version }), "") : ""}${grund()}</div>`
        + liste(t("Mehr"), [dateiZeile(geht && !!s.datei), cnpZeile()]);
    },
    einschalten: () => (P.getrennt ? meldung("warte", t("Maschine wieder einschalten"), t("Danach geht es von selbst weiter"))
      : meldung("achtung", t("Maschine ausschalten"), t("10 Sekunden warten, dann wieder einschalten")))
      + `<div class="hp-knoepfe"><button class="knopf gefahr" data-abbruch ${sendet || P.getrennt ? "disabled" : ""}>${sendet === "abbruch" ? t("Bricht ab …") : t("Update abbrechen")}</button></div>`,
    lader: a => {
      const s = P.software, d = s.datei, da = s.laeuft?.version;   // vor dem Löschen abgebrochen: Das Programm ist noch vollständig
      return meldung(a.fehler ? "fehler" : "achtung", a.fehler ? t("Update nicht fertig") : da ? t("Im Lader") : t("Wartet auf Software"),
        da ? t("Aus- und Einschalten startet Version {da}", { da }) : a.fehler && a.fehler.length < 60 ? a.fehler : t("Heizungen, Pumpe und Ventile sind aus"),
        t("Die Hauptplatine steht im Lader. Sie heizt und pumpt nicht, bis {a}. Der Lader bleibt auch nach Aus- und Einschalten bereit, ein neuer Versuch geht jederzeit.", { a: da ? t("sie neu startet") : t("wieder eine vollständige Software darauf ist") })
          + (a.fehler ? `\n${t("Letzte Meldung: {fehler}", { fehler: a.fehler })}` : ""))
        + `<div class="hp-knoepfe">${s.mitgeliefert ? aufspielKnopf("mitgeliefert", `${a.fehler ? t("Neu versuchen mit") : t("Aufspielen:")} ${s.mitgeliefert.version}`, "haupt") : ""}${grund()}</div>`
        + liste(t("Eigene Datei"), [dateiZeile(!!d)]);
    },
    lauf: () => {
      const l = P.software.lauf;
      return `<div class="hp-lauf">${ring(l.prozent)}${ablauf(UPDATE_SCHRITTE, l.schritt)}</div>
        ${P.getrennt ? pille("warte", t("Keine Verbindung, das Update läuft weiter")) : ""}
        <div class="hp-knoepfe"><button class="knopf gefahr" data-abbruch ${sendet || !abbrechbar(P.software) || P.getrennt ? "disabled" : ""}>${sendet === "abbruch" ? t("Bricht ab …") : t("Update abbrechen")}</button></div>`;
    },
    fertig: () => meldung("gut", t("Version {a} läuft", { a: P.software.laeuft?.version ?? "" }), t("Geprüft und gestartet")) + `<div class="hp-knoepfe"><button class="knopf haupt" data-schliessen>${t("Fertig")}</button></div>`,
    fehler: a => meldung("fehler", t("Update nicht fertig"), kernText(a.fehler)) + pille("gut", t("Version {a} läuft weiter", { a: P.software.laeuft?.version ?? "" }))
      + `<div class="hp-knoepfe">${aufspielKnopf("mitgeliefert", t("Neu versuchen"), "haupt")}${grund()}<button class="knopf" data-schliessen>${t("Schließen")}</button></div>`,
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
    blatt(`<div class="blatt-kopf"><span class="blatt-platz"></span><span class="blatt-titel">${t("Version {a}", { a: esc(v.version) })}</span><button data-b="zu">${t("Abbrechen")}</button></div>
      <div class="hp-frage"><p class="hp-titel">${t("Jetzt aufspielen?")}</p><p class="hp-unter">${t("So lange ist die Maschine aus.")}</p></div>
      <button class="knopf haupt" data-b="ja">${t("Aufspielen")}</button>`, b => {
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
    blatt(`<div class="blatt-kopf"><span class="blatt-platz"></span><span class="blatt-titel">${t("Update abbrechen?")}</span><span class="blatt-platz"></span></div>
      <div class="hp-frage"><p class="hp-titel">${["vorbereiten", "einstieg"].includes(P.software.lauf?.schritt) ? t("Noch ist nichts gelöscht") : t("Danach bleibt die Maschine aus")}</p><p class="hp-unter">${["vorbereiten", "einstieg"].includes(P.software.lauf?.schritt) ? t("Die bisherige Software bleibt erhalten") : t("bis ein Update vollständig durchläuft")}</p></div>
      <button class="knopf haupt" data-b="zu">${t("Weiter aufspielen")}</button><div class="luecke"></div><button class="knopf gefahr" data-b="ja">${t("Abbrechen")}</button>`, b => {
      if (b === "ja") senden("abbruch", () => platineApi("POST", "software/abbrechen", {}));
      return false;
    });
  }
  function hochladen(f) {
    if (!f) return;
    senden("datei", () => platineApi("POST", "software/datei", undefined, { roh: f, timeout: 30000, kopf: { "X-Dateiname": dateiname(f.name), "Content-Type": "application/octet-stream" } }),
      () => toast(t("Datei geprüft und bereit.")));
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
