// Seite „Service“ der Ersatzplatine (Technik und Service › Service): Service-Betrieb, Ausgänge einzeln, Rohwerte, Fehler mit Quittieren,
// Ereignisse, STM32-Firmware mit Update, Neustart und Werkseinstellung (doppelt bestätigt).
import { esc, setHTML, api, toast, darfSenden } from "../app.js";
import { schalter, blatt, info, kopfInfo, nurAnzeige } from "../ui.js";
import { regelSeite, ersatzDa, regel, zustandNr, befehl, regelAnfrage, quittieren, fehlerZeilen, leseZeile, einstLaden, einstAbschnitt, einstBinden, tippt, EINST,
  ohm, amp, grad, fnr, hex32, zeitMS, ereignisText, ZUSTAND, hilfe, ventilName, netzText } from "../regel.js";

// Fest- und Tankventil sind dasselbe Relais K3: nur der Eintrag, der zur Einstellung „wasserquelle“ passt
const ausgaenge = () => {
  return [["pumpe", "Pumpe"], ["fuellventil", "Füllventil"],
    EINST.map.wasserquelle?.wert === 1 ? ["tankventil", "Tankventil (K3)"] : ["festwasser", "Festwasserventil (K3)"],
    ["ssr_kaffee", "Heizung Kaffeekessel (SSR)"], ["ssr_dampf", "Heizung Dampfkessel (SSR)"]];
};
const h2 = t => `<h2>${esc(t)}</h2>`;
const zahl = (v, nk = 0) => v == null ? "–" : Number(v).toLocaleString("de-DE", { maximumFractionDigits: nk }).replace("-", "−");
const knopfZeile = (titel, sub, knoepfe) => `<div class="zeile"><span class="links"><span class="titel">${esc(titel)}</span>${sub ? `<span class="sub">${esc(sub)}</span>` : ""}</span><span class="r">${knoepfe}</span></div>`;

// Die Originalplatine mit eigener Software hat ihre eigene Seite; alte Lesezeichen führen dorthin
export default function seite() { return regelSeite(() => ersatzDa() ? innen() : { aufbauen() { location.replace("#/platine-service"); } }); }

function innen() {
  let el, roh = null, ereignisse = [], stm = null, mini = null, miniNaechste = 0;
  const miniZeilen = [];   // jüngste Mitschnitt-Einträge (höchstens 200), älteste zuerst
  const timer = [];

  function rohListe() {
    const r = regel(), x = roh?.da ? roh : null;
    if (!x) return `<div class="liste"><div class="zeile"><span class="titel leise">noch keine Rohwerte</span></div></div>`;
    const hub = v => v == null ? "–" : `${zahl(v / 100, 1)} %`;
    const z = [
      ["Fühler Kaffeekessel", ohm(x.r_ntc_ohm[0])], ["Fühler Dampfkessel", ohm(x.r_ntc_ohm[1])], ["Fühler 3", ohm(x.r_ntc_ohm[2])],
      ["Platinenfühler", ohm(x.r_platine_ohm)], ["Sonde Kessel (Hub)", hub(x.sonde_hub[0])], ["Sonde Tank (Hub)", hub(x.sonde_hub[1])],
      ["Lecksensor", `${x.leck_promille} ‰`], ["Druck 1, 2, 3", x.druck_mv.map(v => `${v} mV`).join(" · ")], ["Referenzspannung", `${x.vdda_mv} mV`],
      ["Gesamtstrom (roh)", amp(x.strom_ma)], ["Nullpunkt Stromsensor", `${zahl(x.strom_mitte_mv)} mV`, "Soll etwa 1.500 mV"], ["Durchflusszähler", zahl(x.fluss_impulse)],
    ];
    if (x.waage_roh != null) z.push(["Waage roh", zahl(x.waage_roh)]);
    if (r) z.push(["Gesamtstrom", amp(r.strom_ma?.maschine)], ["Netzschalter", netzText(r).schalter], ["Hauptrelais", netzText(r).relais],
      ["5 V Sensoren", `${r.v5_mv} mV`], ["Freigabe 5V_FREI", `${r.frei_mv} mV`], ["Platine", grad(r.temperatur?.platine)], ["Pumpe im Fenster", `${r.pumpe_s} s`]);
    return `<div class="liste">${z.map(([n, v, s]) => leseZeile(n, v, s)).join("")}</div>`;
  }

  function fehlerListe() {
    const l = regel()?.fehler || [];
    fehlerZeilen(l);
    if (!l.length) return `<div class="liste"><div class="zeile"><span class="titel leise">keine Fehler</span></div></div>`;
    const offen = l.filter(f => f.verriegelt).length;
    return `<div class="liste">${l.map(f => `<div class="zeile"><span class="links"><span class="titel">${esc(f.text)}</span><span class="sub">${fnr(f.nr)}${f.aktiv ? " · besteht noch" : ""} ${hilfe("fehler-" + fnr(f.nr), fnr(f.nr))}</span></span>
      <span class="r">${f.verriegelt && darfSenden() ? `<button class="knopf klein" data-quittieren="${f.nr}">Quittieren</button>` : ""}</span></div>`).join("")}</div>
      ${offen > 1 && darfSenden() ? `<div class="knopfreihe"><button class="knopf klein" data-quittieren="0">Alle quittieren</button></div>` : ""}`;
  }

  function ereignisListe() {
    if (!ereignisse.length) return `<div class="liste"><div class="zeile"><span class="titel leise">noch keine Ereignisse</span></div></div>`;
    return `<div class="liste">${ereignisse.slice().reverse().map(x => `<div class="zeile"><span class="links"><span class="titel">${esc(ereignisText(x))}</span><span class="sub">Laufzeit ${zeitMS(x.laufzeit_ms)}</span></span></div>`).join("")}</div>`;
  }

  // Mitschnitt vom Original-OLED (CN9): Hexdump, Protokoll und Baudrate sind unbelegt, Fehlerzähler helfen beim Finden
  function miniKarte() {
    if (!mini) return `<div class="liste"><div class="zeile"><span class="titel leise">Mitschnitt nicht verfügbar</span></div></div>`;
    const f = mini.fehler || {};
    const asc = h => (h.match(/../g) || []).map(b => { const c = parseInt(b, 16); return c >= 32 && c < 127 ? String.fromCharCode(c) : "·"; }).join("");
    const zeilen = miniZeilen.slice(-60).reverse().map(e => `${String(e.ms).padStart(9)} ms  ${(e.hex.match(/../g) || []).join(" ").padEnd(3 * 16 - 1)}  ${asc(e.hex)}`).join("\n");
    return `<div class="liste">${leseZeile("Baudrate", `${zahl(mini.baud)} Baud`, "Startwert")}
      ${leseZeile("Bytes empfangen", zahl(mini.bytes_gesamt), `${zahl(mini.eintraege_gesamt)} Einträge${mini.verloren ? `, ${zahl(mini.verloren)} verloren (Ring voll)` : ""}`)}
      ${leseZeile("Leitungsfehler", zahl(["rahmen", "paritaet", "break", "ueberlauf"].reduce((s, k) => s + (f[k] || 0), 0)), `Rahmen\u00a0${zahl(f.rahmen)} · Parität\u00a0${zahl(f.paritaet)} · Unterbrechung\u00a0${zahl(f.break)} · Überlauf\u00a0${zahl(f.ueberlauf)}`)}
      ${knopfZeile("Mitschnitt löschen", "leert den Speicher im ESP", '<button class="knopf klein" data-mini-loeschen>Löschen</button>')}</div>
      ${zeilen ? `<pre class="lesetext" style="margin:8px 16px;font-size:12px;line-height:1.4;overflow:auto;max-height:260px" aria-label="Hexdump">${esc(zeilen)}</pre>`
        : `<p class="leer-satz" style="margin-top:8px">Noch keine Bytes.${info("Den Mitschnitt schaltet Einstellungen › An der Maschine › Mini-Display ein.", "Mitschnitt")}</p>`}`;
  }
  async function miniLaden() {
    try {
      const r = await api(`/api/v1/mini/mitschnitt?ab=${miniNaechste}&max=40`);
      mini = r;
      for (const e of r.eintraege || []) miniZeilen.push(e);
      if (miniZeilen.length > 200) miniZeilen.splice(0, miniZeilen.length - 200);
      if (r.naechste != null) miniNaechste = r.naechste;
    } catch { mini = null; }
  }

  function stm32() {
    const r = regel();
    const fw = stm?.laeuft?.firmware ?? r?.stm32?.firmware;
    const crc = stm?.laeuft?.bild_crc ?? r?.stm32?.bild_crc;
    const ab = stm?.abbild;
    const proz = stm?.update_prozent ?? -1;
    return `<div class="liste">
      ${leseZeile("Firmware im Regelrechner", fw ?? "–")}${leseZeile("Abbild-CRC im Regelrechner", crc == null ? "–" : hex32(crc))}
      ${ab ? leseZeile("Abbild im ESP", hex32(ab.crc), `${zahl(ab.groesse)} Byte, ${ab.abweichend ? "weicht vom Regelrechner ab" : "gleich wie im Regelrechner"}`) : leseZeile("Abbild im ESP", "keins eingebettet")}
      ${proz >= 0 || stm?.update_text ? leseZeile("Update", proz >= 0 ? `${proz} %` : "–", stm?.update_text || "") : ""}
      ${knopfZeile("Update", "Abbild aus dem ESP einspielen, nur im Standby", `<button class="knopf klein haupt" data-update ${ab ? "" : "disabled"}>Update</button>`)}
    </div>`;
  }

  function zeichnen() {
    if (!el || tippt(el)) return;
    const r = regel(), service = zustandNr() === 11;
    const aus = r?.ausgaenge || {};
    const zaehler = r?.zaehler || {};
    const darf = darfSenden();   // ohne Freigabe nur, was der Regelrechner von selbst meldet
    setHTML(el, `<div class="zwei"><div>
      ${!darf ? nurAnzeige() : `${h2("Service")}<div class="liste"><div class="zeile"><span class="links"><span class="titel">Service-Betrieb</span><span class="sub">${esc(ZUSTAND[zustandNr()] || "–")}${service ? "" : " · aus"}</span></span>
        <span class="r">${schalter(service, "Service-Betrieb", `data-service="${!service}"`)}</span></div></div>
      ${kopfInfo("Ausgänge", "Jeder Ausgang läuft höchstens 30 s, die Wächter bleiben aktiv. Heizungen gehen nur mit gültiger Kennlinie.")}<div class="liste">${ausgaenge().map(([n, t]) => `<div class="zeile"><span class="titel">${esc(t)}</span><span class="r">${schalter(!!aus[n], t, `data-ausgang="${n}" data-an="${!aus[n]}"`)}</span></div>`).join("")}</div>`}
      ${h2("Fehler")}${fehlerListe()}
      ${h2("Ereignisse")}${ereignisListe()}
    </div><div>
      ${h2("Rohwerte")}${rohListe()}
      ${h2("Mini-Display (Mitschnitt)")}${miniKarte()}
      ${h2("Regelrechner")}${darf ? `${stm32()}<div style="height:8px"></div>` : ""}<div class="liste">${leseZeile("Verbindung", r?.verbunden ? "verbunden" : "getrennt", `Rahmen\u00a0${zahl(zaehler.rahmen_gut)} · CRC-Fehler\u00a0${zahl(zaehler.crc_fehler)} · Verluste\u00a0${zahl(zaehler.verluste)}`)}</div>
      ${!darf ? "" : `${einstAbschnitt(h2("Weitere Einstellungen"), ["einrichtung_fertig", "hebel_oben_pegel"])}
      ${h2("Neustart und Werkseinstellung")}<div class="liste">
        ${knopfZeile("Regelrechner neu starten", "nur im Standby", '<button class="knopf klein" data-neustart>Neustart</button>')}
        ${knopfZeile("Werkseinstellung", "löscht auch Kennlinien und gelernte Ströme", '<button class="knopf klein gefahr" data-werk>Zurücksetzen</button>')}
      </div>`}
    </div></div>`);
  }

  async function laden() {
    try { roh = await api("/api/v1/regel/roh"); } catch { /* bleibt */ }
    zeichnen();
  }
  async function langsam() {
    try { ereignisse = (await api("/api/v1/regel/ereignisse")).ereignisse || []; } catch { /* bleibt */ }
    try { stm = await api("/api/v1/regel/stm32"); } catch { /* bleibt */ }
    await miniLaden();
    await einstLaden();
    zeichnen();
  }

  function werkseinstellung() {
    blatt(`<div class="blatt-kopf"><span>Werkseinstellung</span><button data-b="zu">Abbrechen</button></div>
      <p class="lesetext">Alle Einstellungen gehen auf die Werkswerte zurück, auch die Fühlerkennlinien und die gelernten Heizströme. Die Maschine muss danach neu eingerichtet werden.</p>
      <button class="knopf gefahr" data-b="weiter">Weiter</button>`, (a) => {
      if (a !== "weiter") return;
      blatt(`<div class="blatt-kopf"><span>Wirklich zurücksetzen?</span><button data-b="zu">Abbrechen</button></div>
        <p class="lesetext">Das lässt sich nicht rückgängig machen. Ohne Kennlinie heizt die Maschine erst wieder nach der Einrichtung.</p>
        <button class="knopf gefahr" data-b="ja">Werkseinstellung laden</button>`, async (b) => {
        if (b !== "ja") return;
        const r = await befehl({ befehl: "werkseinstellung", bestaetigt: true }, { zustand409: "Geht nur im Standby, in der Einrichtung oder bei einem Fehler, nicht im Service." });
        if (r) { toast("Werkseinstellung geladen."); setTimeout(langsam, 1500); }
        return false;
      });
      return false;
    });
  }
  function updateFragen() {
    blatt(`<div class="blatt-kopf"><span>Update des Regelrechners</span><button data-b="zu">Abbrechen</button></div>
      <p class="lesetext">Das Abbild aus dem ESP wird in den Regelrechner geschrieben. Dabei ruht die Regelung, die Heizungen sind aus. Nur im Standby.</p>
      <button class="knopf haupt" data-b="ja">Update starten</button>`, async (a) => {
      if (a !== "ja") return;
      try { await regelAnfrage("POST", "/stm32/update", {}); toast("Update angefordert."); setTimeout(langsam, 1000); }
      catch (e) { toast(e.message, true); }
      return false;
    });
  }

  return {
    async aufbauen(e) {
      el = e;
      einstBinden(el, zeichnen);
      el.addEventListener("click", async ev => {
        if (ev.target.closest("[data-mini-loeschen]")) {
          try { await api("/api/v1/mini/mitschnitt/loeschen", { methode: "POST", koerper: {} }); miniZeilen.length = 0; miniNaechste = 0; toast("Mitschnitt gelöscht."); } catch { toast("Ließ sich nicht löschen.", true); }
          await miniLaden(); zeichnen(); return;
        }
        const q = ev.target.closest("[data-quittieren]");
        if (q && !q.disabled) { q.disabled = true; await quittieren(Number(q.dataset.quittieren)); return; }
        const s = ev.target.closest("[data-service]");
        if (s && !s.disabled) { await befehl({ befehl: "service", an: s.dataset.service === "true" }, { zustand409: "Service geht nur im Standby ohne schweren Fehler." }); return; }
        const a = ev.target.closest("[data-ausgang]");
        if (a && !a.disabled) { await befehl({ befehl: "ausgang", ausgang: a.dataset.ausgang, an: a.dataset.an === "true" }, { zustand409: "Erst den Service-Betrieb einschalten." }); return; }
        if (ev.target.closest("[data-neustart]")) { const r = await befehl({ befehl: "neustart" }, { zustand409: "Neustart geht nur im Standby." }); if (r) toast("Der Regelrechner startet neu."); return; }
        if (ev.target.closest("[data-werk]")) { werkseinstellung(); return; }
        if (ev.target.closest("[data-update]")) updateFragen();
      });
      zeichnen();
      await Promise.all([laden(), langsam()]);
      timer.push(setInterval(laden, 500), setInterval(langsam, 3000));
    },
    zustand() { zeichnen(); },
    abbauen() { timer.forEach(clearInterval); },
  };
}
