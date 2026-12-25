// Seite „Admin“: Sicherung, Neustart, Firmware-Update (OTA), Matter-Kopplung zurücksetzen, sicheren Modus beenden (§11.3)
// und – nur im Simulator – die Simulator-Steuerung (§9).
import { S, $, esc, setHTML, zahl, api, toast, w, absicht, absichtSenden, absichtZeile, grundZeile, ausstehend, mitKennwort } from "../app.js";
import { zugang } from "../zugang.js";
import { info, kopfInfo } from "../ui.js";
import { t as tr, kernText } from "../sprache.js";

const SZENARIEN = [["kalt", tr("Kalt (aus, 21 °C)")], ["aufheizen", tr("Aufheizen")], ["bereit", tr("Bereit")], ["bezug", tr("Bezug läuft")], ["fehler", tr("Fehler 1")], ["standby", tr("Standby")], ["aus", tr("Netz aus")]];

export default function seite() {
  let el, sys = null;

  async function sim(koerper) {
    try { const r = await api("/api/v1/sim", { methode: "POST", koerper }); toast(r.text || tr("erledigt")); sys = await api("/api/v1/system"); S.system = sys; simZeichnen(); bootZeichnen(); }
    catch (e) { toast(e.message, true); }
  }

  // Matter: Status aus dem Zustand (Block „matter“), Aktionen über POST /api/v1/matter.
  function matterStatus() {
    const m = S.zustand?.matter;
    if (!S.vertrag?.matter) return tr("nicht eingerichtet");
    if (!m) return "–";
    return m.gekoppelt ? `${tr("gekoppelt mit {controller}", { controller: m.controller })} ${m.controller === 1 ? tr("Steuerung") : tr("Steuerungen")}` : tr("nicht gekoppelt");
  }
  async function matterAktion(koerper) {
    try {
      const r = await api("/api/v1/matter", { methode: "POST", koerper });
      // Befehle kommen als Absicht zurück (202, ausstehend): nie „erledigt“ melden, bevor die Maschine es bestätigt.
      toast(r.text || (r.zustand ? tr("Matter-Befehl {a}: Absicht {zustand}", { a: koerper.an ? tr("Ein") : tr("Standby"), zustand: r.zustand }) : tr("erledigt")));
    }
    catch (e) { toast(e.message, true); }
  }
  // Endpunkt „Maschine“: erstes nicht geplantes Ein/Aus aus dem Protokoll.
  const maschinenEndpunkt = () => (S.vertrag?.matter?.endpunkte || []).find(e => e.typ === "ein_aus" && !e.geplant)?.id;

  // Sicherer Modus (früher Boot-Schutz): Zustand aus den Werten bootschutz.*, Grenze und Fenster aus /system.
  // Beenden ist eine interne Absicht; sie geht als einzige Änderung auch im sicheren Modus (API sonst 423).
  function bootHTML() {
    const aktiv = w("bootschutz.aktiv") === true, n = w("bootschutz.neustarts") ?? sys?.bootschutz?.neustarts ?? 0;
    const b = sys?.bootschutz || {};
    const a = absicht("bootschutz_zuruecksetzen");
    const dis = !a.verfuegbar || ausstehend("bootschutz_zuruecksetzen") || (!aktiv && !n);
    return `${aktiv ? `<div class="kurzwert"><span class="rotf">${tr("Aktiv")}</span><b>${tr("nur Display")}</b></div>` : ""}
      <div class="kurzwert"><span>${tr("Neustarts in Folge")}</span><b>${tr("{a} von {b}", { a: esc(aktiv ? Math.max(n, b.grenze || 0) : n), b: esc(b.grenze ?? "–") })}</b></div>
      <button class="knopf${aktiv ? " gefahr" : ""}" id="ad-boot-reset" ${dis ? "disabled" : ""}>${aktiv ? tr("Sicheren Modus beenden") : tr("Neustart-Zähler löschen")}</button>
      ${grundZeile("bootschutz_zuruecksetzen")}${absichtZeile("bootschutz_zuruecksetzen")}`;
  }
  function bootZeichnen() { setHTML($("#ad-boot", el), bootHTML()); }

  function simZeichnen() {
    const ziel = $("#ad-sim", el);
    if (!ziel) return;
    if (!sys?.simulator) { setHTML(ziel, ""); return; }
    const replay = sys.modus === "replay";
    setHTML(ziel, `<section class="kachel voll"><h2>${tr("Simulator-Steuerung")} <span class="rechts leise">${tr("nur im Simulator")}</span></h2>
      ${replay ? `<div class="meldung hinweis"><span class="m-zeichen"></span><div>${tr("Replay läuft: Maschine, Bezug, Fehler und Szenarien gesperrt")}${info(tr("Die Rohwerte kommen aus dem Mitschnitt, deshalb lassen sich Maschine, Bezug, Fehler und Szenarien nicht steuern."), tr("Replay"))}</div></div>` : ""}
      <div class="raster r2">
      <div>
        <div class="sim-gruppe"><span class="f-label">${tr("Szenario")}</span><div class="knopfreihe">${SZENARIEN.map(([k, t]) => `<button class="knopf klein" data-sim='{"aktion":"szenario","name":"${k}"}' ${replay ? "disabled" : ""}>${esc(kernText(t))}</button>`).join("")}</div></div>
        <div class="sim-gruppe"><span class="f-label">${tr("Maschine")}${info(tr("„Taste am Original“: Jemand bedient das Original-Display (lokale Bedienung, stellt abgesenkte Sollwerte wieder her)."), tr("Maschine"))}</span><div class="knopfreihe">
          <button class="knopf klein" data-sim='{"aktion":"ein"}' ${replay ? "disabled" : ""}>${tr("Ein")}</button>
          <button class="knopf klein" data-sim='{"aktion":"standby"}' ${replay ? "disabled" : ""}>${tr("Standby")}</button>
          <button class="knopf klein" data-sim='{"aktion":"aus"}' ${replay ? "disabled" : ""}>${tr("Netz aus")}</button>
          <button class="knopf klein" data-sim='{"aktion":"taste","code":7}' ${replay ? "disabled" : ""}>${tr("Taste am Original")}</button></div></div>
        <div class="sim-gruppe"><span class="f-label">${tr("Bezug")}</span><div class="eingabe-reihe"><input type="number" id="sim-bezug" value="27" min="0.2" max="180" step="0.5" aria-label="${tr("Dauer des Bezugs in s")}"><span class="einheit-text">s</span>
          <button class="knopf klein primaer" data-sim-bezug ${replay ? "disabled" : ""}>${tr("Bezug starten")}</button></div>
          <div class="knopfreihe"><button class="knopf klein" data-sim='{"aktion":"bezug","dauer_s":0.6}' ${replay ? "disabled" : ""}>${tr("Geste 0,6 s")}</button><button class="knopf klein" data-sim='{"aktion":"bezug","dauer_s":4}' ${replay ? "disabled" : ""}>${tr("Spülen 4 s")}</button>
          <button class="knopf klein" data-sim='{"aktion":"bezug","dauer_s":40}' ${replay ? "disabled" : ""}>${tr("Zu lang 40 s")}</button><button class="knopf klein" data-sim='{"aktion":"bezug","dauer_s":75}' ${replay ? "disabled" : ""}>${tr("Wasser 75 s")}</button></div></div>
        <div class="sim-gruppe"><span class="f-label">${tr("Fehler")}</span><div class="knopfreihe"><button class="knopf klein gefahr" data-sim='{"aktion":"fehler","nummer":1}' ${replay ? "disabled" : ""}>${tr("Fehler 1 auslösen")}</button>
          <button class="knopf klein" data-sim='{"aktion":"fehler","nummer":0}' ${replay ? "disabled" : ""}>${tr("Fehler löschen")}</button></div></div>
      </div>
      <div>
        <div class="sim-gruppe"><span class="f-label">${tr("Störungen")}${info(tr("Datenabriss: Die Maschine sendet so lange keine Rahmen („Maschine sendet nicht“).\nESP antwortet nicht: Er schweigt in App und Display („Keine Verbindung“)."), tr("Störungen"))}</span>
          <div class="eingabe-reihe"><input type="number" id="sim-abriss" value="10" min="1" max="600" aria-label="${tr("Dauer Datenabriss in s")}"><span class="einheit-text">s</span><button class="knopf klein" data-sim-abriss ${replay ? "disabled" : ""}>${tr("Datenabriss")}</button></div>
          <div class="eingabe-reihe" style="margin-top:10px"><input type="number" id="sim-pause" value="6" min="1" max="120" aria-label="${tr("Dauer der Pause in s")}"><span class="einheit-text">s</span><button class="knopf klein" data-sim-pause>${tr("ESP antwortet nicht")}</button></div>
          <div class="knopfreihe" style="margin-top:10px"><button class="knopf klein" data-sim='{"aktion":"naechste_absicht_scheitert"}'>${tr("Nächste Absicht scheitert")}</button></div></div>
        <div class="sim-gruppe"><span class="f-label">${tr("Absturz des ESP")}${info(tr("Unerwarteter Neustart (Watchdog), die Maschine läuft weiter. Ab {a} in Folge greift der sichere Modus.", { a: Number(sys.bootschutz?.grenze) || 3 }), tr("Absturz des ESP"))}</span><div class="knopfreihe">
          <button class="knopf klein" data-sim='{"aktion":"absturz","anzahl":1}'>${tr("Absturz")}</button>
          <button class="knopf klein gefahr" data-sim='{"aktion":"absturz","anzahl":${Number(sys.bootschutz?.grenze) || 3}}'>${tr("Absturz-Schleife ({a}×)", { a: Number(sys.bootschutz?.grenze) || 3 })}</button></div></div>
        ${S.vertrag?.matter ? `<div class="sim-gruppe"><span class="f-label">Matter${info(tr("Wie ein Befehl aus Apple Home oder Google Home: Absicht mit Quelle „matter“, Ein gilt als Fern-Ein."), "Matter")}</span><div class="knopfreihe">
          <button class="knopf klein" data-matter='{"aktion":"koppeln_simulieren"}'>${tr("Steuerung koppeln")}</button>
          ${maschinenEndpunkt() ? `<button class="knopf klein" data-matter='{"aktion":"befehl_simulieren","endpunkt":${maschinenEndpunkt()},"an":true}'>${tr("Ein über Matter")}</button>
          <button class="knopf klein" data-matter='{"aktion":"befehl_simulieren","endpunkt":${maschinenEndpunkt()},"an":false}'>${tr("Standby über Matter")}</button>` : ""}</div></div>` : ""}
        <div class="sim-gruppe"><span class="f-label">${tr("Zeitraffer")}</span><div class="segment">${[1, 5, 10, 30, 60].map(f => `<button data-sim='{"aktion":"zeitraffer","faktor":${f}}' class="${f === sys.zeitraffer ? "aktiv" : ""}">${f}×</button>`).join("")}</div>
          <div class="unterzeile">${sys.zeitraffer > 1 ? tr("Modellzeit läuft {a}-mal so schnell.", { a: zahl(sys.zeitraffer, 0) }) : tr("Modellzeit läuft in Echtzeit.")}</div></div>
      </div></div></section>`);
  }

  function ota() {
    const sim = sys?.simulator;
    // Kein rohes Dateifeld: ein Knopf öffnet die Auswahl, daneben steht der gewählte Name
    // Ohne Feld-Rahmen und ohne leere Infozeile: keine Luft zwischen Überschrift, Auswahl und „Hochladen“
    return `<div class="knopfreihe" style="align-items:center;margin-top:0">
      <label class="knopf klein" style="cursor:pointer" ${sim ? 'aria-disabled="true"' : ""}>${tr("Datei wählen")}<input type="file" id="ad-ota-datei" accept=".bin" ${sim ? "disabled" : ""} hidden></label>
      <span id="ad-ota-name" class="unterzeile">${sim ? tr("im Simulator nicht möglich") : tr("keine Datei gewählt")}</span></div>
      <button class="knopf primaer" id="ad-ota" ${sim ? "disabled" : ""} style="margin-top:12px">${tr("Hochladen")}</button>
      <div id="ad-ota-info" class="unterzeile ad-meldung"></div>`;
  }

  // Betrieb des kleinen Baus (ESP32-C3) (nur dort vorhanden: GET /geraet/betrieb). Wirkt nach dem Neustart.
  const BETRIEBE = [["mithoeren", tr("Mithören (sendet nichts)")], ["durch", tr("Durchreichen mit Original-Display")], ["eigen", tr("Eigenes Display")]];
  async function betriebLaden() {
    let b;
    if (!/^Lauscher/.test(sys?.n?.fw || "")) return;   // sonst eine vergebliche Anfrage bei jedem Öffnen
    try { const r = await fetch("/geraet/betrieb"); if (!r.ok) return; b = await r.json(); } catch { return; }
    const k = document.createElement("section");
    k.className = "kachel";
    k.innerHTML = `${kopfInfo(tr("Betrieb"), tr("Eine Änderung wirkt nach dem Neustart."))}<div class="kurzwert"><span>${tr("Läuft")}</span><b>${esc((BETRIEBE.find(x => x[0] === b.aktiv) || [0, b.aktiv])[1])}</b></div>
      <select id="ad-betrieb" aria-label="${tr("Betrieb")}">${BETRIEBE.map(([v, t]) => `<option value="${v}" ${v === b.betrieb ? "selected" : ""}>${esc(t)}</option>`).join("")}</select>
      <label class="unterzeile" style="display:block;margin:8px 0"><input type="checkbox" id="ad-senden" ${b.senden ? "checked" : ""}> ${tr("Zur Maschine senden erlauben (nur mit Pegelwandler und Sendefreigabe)")}</label>
      <button class="knopf primaer" id="ad-betrieb-ok">${tr("Speichern")}</button> <span id="ad-betrieb-info" class="unterzeile"></span>`;
    el.querySelector(".raster").insertBefore(k, $("#ad-sim", el));
    $("#ad-betrieb-ok", el).addEventListener("click", async () => {
      const info = $("#ad-betrieb-info", el);
      try {
        const r = await fetch("/geraet/betrieb", { method: "POST", body: JSON.stringify({ betrieb: $("#ad-betrieb", el).value, senden: $("#ad-senden", el).checked }) });
        const d = await r.json().catch(() => ({}));
        if (!r.ok) throw new Error(d.fehler || tr("Fehler vom Gerät ({status})", { status: r.status }));
        info.textContent = tr("Gespeichert, wirkt nach dem Neustart.");
      } catch (e) { info.textContent = e.message; toast(e.message, true); }
    });
  }

  return {
    async aufbauen(x) {
      el = x;
      try { sys = await api("/api/v1/system"); S.system = sys; } catch { sys = S.system; }
      el.innerHTML = `<div class="raster r3">
        <section class="kachel">${kopfInfo(tr("Sicherung"), tr("Regeln und Pläne als JSON-Datei sichern und wieder einlesen."))}
          <div class="knopfreihe"><button class="knopf primaer" id="ad-export">${tr("Exportieren")}</button>
          <label class="knopf klein" for="ad-import" style="cursor:pointer">${tr("Importieren …")}</label><input type="file" id="ad-import" accept="application/json,.json" hidden></div>
          <div id="ad-import-info" class="unterzeile ad-meldung"></div></section>
        <section class="kachel">${kopfInfo(tr("Neustart"), tr("Die Seite ist danach einige Sekunden weg."))}
          <button class="knopf gefahr" id="ad-neustart">${tr("Neu starten")}</button></section>
        <section class="kachel"><h2>${tr("Update")}</h2>${ota()}</section>
        <section class="kachel">${kopfInfo(tr("Sicherer Modus"), `${tr("Startet der ESP")} ${sys?.bootschutz?.grenze ? tr("{grenze}-mal", { grenze: sys.bootschutz.grenze }) : tr("mehrmals")} ${tr("in Folge unerwartet neu, geht er in den sicheren Modus. Er bedient die Maschine dann nur noch wie das Original-Display: Anzeige und Tasten am Display laufen durch. Automationen, Zeitpläne, Fern-Ein und Sollwerte sind aus, Web und Matter nur lesend (Sicherung, Neustart, Regeln und Pläne lehnt er ab).")}${sys?.bootschutz?.fenster_min ? `\n${tr("Nach {fenster_min} min stabiler Laufzeit zählt er wieder von 0.", { fenster_min: sys.bootschutz.fenster_min })}` : ""}`)}<div id="ad-boot"></div></section>
        ${S.vertrag?.matter ? `<section class="kachel">${kopfInfo("Matter", tr("Zurücksetzen entfernt alle Steuerungen (Apple Home, Google Home …). Danach lässt er sich neu koppeln, WLAN und Einstellungen bleiben."))}<div class="kurzwert"><span>${tr("Status")}</span><b id="ad-matter-status">${esc(matterStatus())}</b></div>
          <button class="knopf gefahr" id="ad-matter-reset">${tr("Matter-Kopplung zurücksetzen")}</button></section>` : ""}
        <div id="ad-sim" class="voll" style="grid-column:1/-1"></div>
      </div>`;
      simZeichnen();
      bootZeichnen();
      betriebLaden();
      $("#ad-export", el).addEventListener("click", async () => {
        try {
          const d = await api("/api/v1/admin/sicherung");
          const blob = new Blob([JSON.stringify(d, null, 1)], { type: "application/json" });
          const a = document.createElement("a");
          a.href = URL.createObjectURL(blob);
          a.download = `rocket-n-sicherung-${new Date().toISOString().slice(0, 10)}.json`;
          document.body.appendChild(a); a.click(); a.remove();
          setTimeout(() => URL.revokeObjectURL(a.href), 2000);
          toast(tr("Sicherung exportiert"));
        } catch (e) { toast(e.message, true); }
      });
      $("#ad-import", el).addEventListener("change", async ev => {
        const f = ev.target.files[0];
        if (!f) return;
        try {
          const d = JSON.parse(await f.text());
          await api("/api/v1/admin/sicherung", { methode: "POST", koerper: d });
          $("#ad-import-info", el).textContent = tr("„{name}“ eingelesen: {b} Regeln, {c} Pläne.", { name: f.name, b: Object.keys(d.regeln || {}).length, c: (d.plaene?.plaene || []).length });
          toast(tr("Sicherung eingelesen"));
        } catch (e) {
          const felder = e.daten?.felder ? " (" + Object.entries(e.daten.felder).map(([k, v]) => `${k}: ${v}`).join("; ") + ")" : "";
          $("#ad-import-info", el).textContent = `${tr("Nicht eingelesen: {message}", { message: e.message })}${felder}`;
          toast(e.message, true);
        }
        ev.target.value = "";
      });
      $("#ad-matter-reset", el)?.addEventListener("click", async () => {
        if (!confirm(tr("Matter-Kopplung wirklich zurücksetzen? Alle Steuerungen verlieren die Maschine und müssen neu koppeln."))) return;
        await matterAktion({ aktion: "zuruecksetzen" });
      });
      $("#ad-ota-datei", el)?.addEventListener("change", ev => { const f = ev.target.files?.[0]; $("#ad-ota-name", el).textContent = f ? f.name : tr("keine Datei gewählt"); });
      $("#ad-ota", el).addEventListener("click", async () => {
        const f = $("#ad-ota-datei", el).files?.[0];
        const info = $("#ad-ota-info", el);
        if (!f) { toast(tr("Bitte zuerst die Datei wählen"), true); return; }
        info.textContent = tr("Lädt hoch …");
        try {
          // Erst fragen, dann übertragen: Ohne Anmeldung liefe die ganze Datei umsonst über das WLAN
          await mitKennwort(async () => {
            if (!(await zugang()).angemeldet) throw Object.assign(new Error(tr("Kennwort nötig")), { status: 401 });
          }, true);
          const r = await fetch("/api/v1/admin/ota", { method: "POST", body: f });
          const d = await r.json().catch(() => ({}));
          if (!r.ok) throw new Error(d.fehler || tr("Fehler vom Gerät ({status})", { status: r.status }));
          info.textContent = tr("Fertig, startet neu …");
          setTimeout(() => location.reload(), 12000);
        } catch (e) { info.textContent = e.message; toast(e.message, true); }
      });
      $("#ad-neustart", el).addEventListener("click", async () => {
        if (!confirm(tr("Wirklich neu starten?"))) return;
        try { const r = await api("/api/v1/admin/neustart", { methode: "POST", koerper: {} }); toast(r.text || tr("Neustart")); } catch (e) { toast(e.message, true); }
      });
      el.addEventListener("click", async ev => {
        const br = ev.target.closest("#ad-boot-reset");
        if (br) {
          if (br.disabled) return;
          if (w("bootschutz.aktiv") === true && !confirm(tr("Sicheren Modus beenden? Automationen, Zeitpläne, Web und Matter dürfen die Maschine danach wieder bedienen. Startet der ESP weiter neu, greift er wieder."))) return;
          await absichtSenden("bootschutz_zuruecksetzen", null);
          try { sys = await api("/api/v1/system"); S.system = sys; } catch { /* Band */ }
          bootZeichnen();
          return;
        }
        const mb = ev.target.closest("[data-matter]");
        if (mb && !mb.disabled) { matterAktion(JSON.parse(mb.dataset.matter)); return; }
        const b = ev.target.closest("[data-sim]");
        if (b && !b.disabled) { sim(JSON.parse(b.dataset.sim)); return; }
        if (ev.target.closest("[data-sim-bezug]")) { sim({ aktion: "bezug", dauer_s: Number($("#sim-bezug", el).value) || 27 }); return; }
        if (ev.target.closest("[data-sim-abriss]")) { sim({ aktion: "datenabriss", dauer_s: Number($("#sim-abriss", el).value) || 10 }); return; }
        if (ev.target.closest("[data-sim-pause]")) { sim({ aktion: "n_pause", dauer_s: Number($("#sim-pause", el).value) || 6 }); }
      });
    },
    zustand() { const s = $("#ad-matter-status", el); if (s) s.textContent = matterStatus(); bootZeichnen(); },
  };
}
