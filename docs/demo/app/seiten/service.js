// Seite „Service“ der Ersatzplatine (Technik und Service › Service): Service-Betrieb, Ausgänge einzeln, Rohwerte, Fehler mit Quittieren,
// Ereignisse, STM32-Firmware mit Update, Neustart und Werkseinstellung (doppelt bestätigt).
import { esc, setHTML, api, toast, darfSenden, abfrageTakt } from "../app.js";
import { schalter, blatt, info, kopfInfo, nurAnzeige } from "../ui.js";
import { t as tr, kernText, locale } from "../sprache.js";
import { regelSeite, ersatzDa, regel, zustandNr, befehl, regelAnfrage, quittieren, fehlerZeilen, leseZeile, einstLaden, einstAbschnitt, einstBinden, tippt, EINST,
  ohm, amp, grad, fnr, hex32, zeitMS, ereignisText, ZUSTAND, hilfe, ventilName, netzText } from "../regel.js";

// Fest- und Tankventil sind dasselbe Relais K3: nur der Eintrag, der zur Einstellung „wasserquelle“ passt
const ausgaenge = () => {
  return [["pumpe", tr("Pumpe")], ["fuellventil", tr("Füllventil")],
    EINST.map.wasserquelle?.wert === 1 ? ["tankventil", tr("Tankventil (K3)")] : ["festwasser", tr("Festwasserventil (K3)")],
    ["ssr_kaffee", tr("Heizung Kaffeekessel (SSR)")], ["ssr_dampf", tr("Heizung Dampfkessel (SSR)")]];
};
const h2 = t => `<h2>${esc(t)}</h2>`;
const zahl = (v, nk = 0) => v == null ? "–" : Number(v).toLocaleString(locale(), { maximumFractionDigits: nk }).replace("-", "−");
const knopfZeile = (titel, sub, knoepfe) => `<div class="zeile"><span class="links"><span class="titel">${esc(titel)}</span>${sub ? `<span class="sub">${esc(sub)}</span>` : ""}</span><span class="r">${knoepfe}</span></div>`;

// Die Originalplatine mit eigener Software hat ihre eigene Seite; alte Lesezeichen führen dorthin
export default function seite() { return regelSeite(() => ersatzDa() ? innen() : { aufbauen() { location.replace("#/platine-service"); } }); }

function innen() {
  let el, roh = null, ereignisse = [], stm = null, mini = null, miniNaechste = 0;
  const miniZeilen = [];   // jüngste Mitschnitt-Einträge (höchstens 200), älteste zuerst
  const timer = [];

  function rohListe() {
    const r = regel(), x = roh?.da ? roh : null;
    if (!x) return `<div class="liste"><div class="zeile"><span class="titel leise">${tr("noch keine Rohwerte")}</span></div></div>`;
    const hub = v => v == null ? "–" : `${zahl(v / 100, 1)} %`;
    const z = [
      [tr("Fühler Kaffeekessel"), ohm(x.r_ntc_ohm[0])], [tr("Fühler Dampfkessel"), ohm(x.r_ntc_ohm[1])], [tr("Fühler 3"), ohm(x.r_ntc_ohm[2])],
      [tr("Platinenfühler"), ohm(x.r_platine_ohm)], [tr("Sonde Kessel (Hub)"), hub(x.sonde_hub[0])], [tr("Sonde Tank (Hub)"), hub(x.sonde_hub[1])],
      [tr("Lecksensor"), `${x.leck_promille} ‰`], [tr("Druck 1, 2, 3"), x.druck_mv.map(v => tr("{v} mV", { v })).join(" · ")], [tr("Referenzspannung"), tr("{vdda_mv} mV", { vdda_mv: x.vdda_mv })],
      [tr("Gesamtstrom (roh)"), amp(x.strom_ma)], [tr("Nullpunkt Stromsensor"), tr("{a} mV", { a: zahl(x.strom_mitte_mv) }), tr("Soll etwa 1.500 mV")], [tr("Durchflusszähler"), zahl(x.fluss_impulse)],
    ];
    if (x.waage_roh != null) z.push([tr("Waage roh"), zahl(x.waage_roh)]);
    if (r) z.push([tr("Gesamtstrom"), amp(r.strom_ma?.maschine)], [tr("Netzschalter"), netzText(r).schalter], [tr("Hauptrelais"), netzText(r).relais],
      [tr("5 V Sensoren"), tr("{v5_mv} mV", { v5_mv: r.v5_mv })], [tr("Freigabe 5V_FREI"), tr("{frei_mv} mV", { frei_mv: r.frei_mv })], [tr("Platine"), grad(r.temperatur?.platine)], [tr("Pumpe im Fenster"), `${r.pumpe_s} s`]);
    return `<div class="liste">${z.map(([n, v, s]) => leseZeile(n, v, s)).join("")}</div>`;
  }

  function fehlerListe() {
    const l = regel()?.fehler || [];
    fehlerZeilen(l);
    if (!l.length) return `<div class="liste"><div class="zeile"><span class="titel leise">${tr("keine Fehler")}</span></div></div>`;
    const offen = l.filter(f => f.verriegelt).length;
    return `<div class="liste">${l.map(f => `<div class="zeile"><span class="links"><span class="titel">${esc(kernText(f.text))}</span><span class="sub">${fnr(f.nr)}${f.aktiv ? tr(" · besteht noch") : ""} ${hilfe("fehler-" + fnr(f.nr), fnr(f.nr))}</span></span>
      <span class="r">${f.verriegelt && darfSenden() ? `<button class="knopf klein" data-quittieren="${f.nr}">${tr("Quittieren")}</button>` : ""}</span></div>`).join("")}</div>
      ${offen > 1 && darfSenden() ? `<div class="knopfreihe"><button class="knopf klein" data-quittieren="0">${tr("Alle quittieren")}</button></div>` : ""}`;
  }

  function ereignisListe() {
    if (!ereignisse.length) return `<div class="liste"><div class="zeile"><span class="titel leise">${tr("noch keine Ereignisse")}</span></div></div>`;
    return `<div class="liste">${ereignisse.slice().reverse().map(x => `<div class="zeile"><span class="links"><span class="titel">${esc(ereignisText(x))}</span><span class="sub">${tr("Laufzeit {a}", { a: zeitMS(x.laufzeit_ms) })}</span></span></div>`).join("")}</div>`;
  }

  // Mitschnitt vom Original-OLED (CN9): Hexdump, Protokoll und Baudrate sind unbelegt, Fehlerzähler helfen beim Finden
  function miniKarte() {
    if (!mini) return `<div class="liste"><div class="zeile"><span class="titel leise">${tr("Mitschnitt nicht verfügbar")}</span></div></div>`;
    const f = mini.fehler || {};
    const asc = h => (h.match(/../g) || []).map(b => { const c = parseInt(b, 16); return c >= 32 && c < 127 ? String.fromCharCode(c) : "·"; }).join("");
    const zeilen = miniZeilen.slice(-60).reverse().map(e => `${String(e.ms).padStart(9)} ms  ${(e.hex.match(/../g) || []).join(" ").padEnd(3 * 16 - 1)}  ${asc(e.hex)}`).join("\n");
    return `<div class="liste">${leseZeile(tr("Baudrate"), tr("{a} Baud", { a: zahl(mini.baud) }), tr("Startwert"))}
      ${leseZeile(tr("Bytes empfangen"), zahl(mini.bytes_gesamt), `${tr("{a} Einträge", { a: zahl(mini.eintraege_gesamt) })}${mini.verloren ? tr(", {a} verloren (Ring voll)", { a: zahl(mini.verloren) }) : ""}`)}
      ${leseZeile(tr("Leitungsfehler"), zahl(["rahmen", "paritaet", "break", "ueberlauf"].reduce((s, k) => s + (f[k] || 0), 0)), `${tr("Rahmen\u00a0{a}", { a: zahl(f.rahmen) })} · ${tr("Parität\u00a0{a}", { a: zahl(f.paritaet) })} · ${tr("Unterbrechung\u00a0{a}", { a: zahl(f.break) })} · ${tr("Überlauf\u00a0{a}", { a: zahl(f.ueberlauf) })}`)}
      ${knopfZeile(tr("Mitschnitt löschen"), tr("leert den Speicher im ESP"), '<button class="knopf klein" data-mini-loeschen>' + tr("Löschen") + '</button>')}</div>
      ${zeilen ? `<pre class="lesetext" style="margin:8px 16px;font-size:12px;line-height:1.4;overflow:auto;max-height:260px" aria-label="${tr("Hexdump")}">${esc(zeilen)}</pre>`
        : `<p class="leer-satz" style="margin-top:8px">${tr("Noch keine Bytes.")}${info(tr("Den Mitschnitt schaltet Einstellungen › An der Maschine › Mini-Display ein."), tr("Mitschnitt"))}</p>`}`;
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
      ${leseZeile(tr("Firmware im Regelrechner"), fw ?? "–")}${leseZeile(tr("Abbild-CRC im Regelrechner"), crc == null ? "–" : hex32(crc))}
      ${ab ? leseZeile(tr("Abbild im ESP"), hex32(ab.crc), tr("{a} Byte, {b}", { a: zahl(ab.groesse), b: ab.abweichend ? tr("weicht vom Regelrechner ab") : tr("gleich wie im Regelrechner") })) : leseZeile(tr("Abbild im ESP"), tr("keins eingebettet"))}
      ${proz >= 0 || stm?.update_text ? leseZeile(tr("Update"), proz >= 0 ? `${proz} %` : "–", stm?.update_text || "") : ""}
      ${knopfZeile(tr("Update"), tr("Abbild aus dem ESP einspielen, nur im Standby"), `<button class="knopf klein haupt" data-update ${ab ? "" : "disabled"}>${tr("Update")}</button>`)}
    </div>`;
  }

  function zeichnen() {
    if (!el || tippt(el)) return;
    const r = regel(), service = zustandNr() === 11;
    const aus = r?.ausgaenge || {};
    const zaehler = r?.zaehler || {};
    const darf = darfSenden();   // ohne Freigabe nur, was der Regelrechner von selbst meldet
    setHTML(el, `<div class="zwei"><div>
      ${!darf ? nurAnzeige() : `${h2(tr("Service"))}<div class="liste"><div class="zeile"><span class="links"><span class="titel">${tr("Service-Betrieb")}</span><span class="sub">${esc(ZUSTAND[zustandNr()] || "–")}${service ? "" : tr(" · aus")}</span></span>
        <span class="r">${schalter(service, tr("Service-Betrieb"), `data-service="${!service}"`)}</span></div></div>
      ${kopfInfo(tr("Ausgänge"), tr("Jeder Ausgang läuft höchstens 30 s, die Wächter bleiben aktiv. Heizungen gehen nur mit gültiger Kennlinie."))}<div class="liste">${ausgaenge().map(([n, t]) => `<div class="zeile"><span class="titel">${esc(t)}</span><span class="r">${schalter(!!aus[n], t, `data-ausgang="${n}" data-an="${!aus[n]}"`)}</span></div>`).join("")}</div>`}
      ${h2(tr("Fehler"))}${fehlerListe()}
      ${h2(tr("Ereignisse"))}${ereignisListe()}
    </div><div>
      ${h2(tr("Rohwerte"))}${rohListe()}
      ${h2(tr("Mini-Display (Mitschnitt)"))}${miniKarte()}
      ${h2(tr("Regelrechner"))}${darf ? `${stm32()}<div style="height:8px"></div>` : ""}<div class="liste">${leseZeile(tr("Verbindung"), r?.verbunden ? tr("verbunden") : tr("getrennt"), `${tr("Rahmen\u00a0{a}", { a: zahl(zaehler.rahmen_gut) })} · ${tr("CRC-Fehler\u00a0{a}", { a: zahl(zaehler.crc_fehler) })} · ${tr("Verluste\u00a0{a}", { a: zahl(zaehler.verluste) })}`)}</div>
      ${!darf ? "" : `${einstAbschnitt(h2(tr("Weitere Einstellungen")), ["einrichtung_fertig", "hebel_oben_pegel"])}
      ${h2(tr("Neustart und Werkseinstellung"))}<div class="liste">
        ${knopfZeile(tr("Regelrechner neu starten"), tr("nur im Standby"), '<button class="knopf klein" data-neustart>' + tr("Neustart") + '</button>')}
        ${knopfZeile(tr("Werkseinstellung"), tr("löscht auch Kennlinien und gelernte Ströme"), '<button class="knopf klein gefahr" data-werk>' + tr("Zurücksetzen") + '</button>')}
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
    blatt(`<div class="blatt-kopf"><span>${tr("Werkseinstellung")}</span><button data-b="zu">${tr("Abbrechen")}</button></div>
      <p class="lesetext">${tr("Alle Einstellungen gehen auf die Werkswerte zurück, auch die Fühlerkennlinien und die gelernten Heizströme. Die Maschine muss danach neu eingerichtet werden.")}</p>
      <button class="knopf gefahr" data-b="weiter">${tr("Weiter")}</button>`, (a) => {
      if (a !== "weiter") return;
      blatt(`<div class="blatt-kopf"><span>${tr("Wirklich zurücksetzen?")}</span><button data-b="zu">${tr("Abbrechen")}</button></div>
        <p class="lesetext">${tr("Das lässt sich nicht rückgängig machen. Ohne Kennlinie heizt die Maschine erst wieder nach der Einrichtung.")}</p>
        <button class="knopf gefahr" data-b="ja">${tr("Werkseinstellung laden")}</button>`, async (b) => {
        if (b !== "ja") return;
        const r = await befehl({ befehl: "werkseinstellung", bestaetigt: true }, { zustand409: tr("Geht nur im Standby, in der Einrichtung oder bei einem Fehler, nicht im Service.") });
        if (r) { toast(tr("Werkseinstellung geladen.")); setTimeout(langsam, 1500); }
        return false;
      });
      return false;
    });
  }
  function updateFragen() {
    blatt(`<div class="blatt-kopf"><span>${tr("Update des Regelrechners")}</span><button data-b="zu">${tr("Abbrechen")}</button></div>
      <p class="lesetext">${tr("Das Abbild aus dem ESP wird in den Regelrechner geschrieben. Dabei ruht die Regelung, die Heizungen sind aus. Nur im Standby.")}</p>
      <button class="knopf haupt" data-b="ja">${tr("Update starten")}</button>`, async (a) => {
      if (a !== "ja") return;
      try { await regelAnfrage("POST", "/stm32/update", {}); toast(tr("Update angefordert.")); setTimeout(langsam, 1000); }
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
          try { await api("/api/v1/mini/mitschnitt/loeschen", { methode: "POST", koerper: {} }); miniZeilen.length = 0; miniNaechste = 0; toast(tr("Mitschnitt gelöscht.")); } catch { toast(tr("Ließ sich nicht löschen."), true); }
          await miniLaden(); zeichnen(); return;
        }
        const q = ev.target.closest("[data-quittieren]");
        if (q && !q.disabled) { q.disabled = true; await quittieren(Number(q.dataset.quittieren)); return; }
        const s = ev.target.closest("[data-service]");
        if (s && !s.disabled) { await befehl({ befehl: "service", an: s.dataset.service === "true" }, { zustand409: tr("Service geht nur im Standby ohne schweren Fehler.") }); return; }
        const a = ev.target.closest("[data-ausgang]");
        if (a && !a.disabled) { await befehl({ befehl: "ausgang", ausgang: a.dataset.ausgang, an: a.dataset.an === "true" }, { zustand409: tr("Erst den Service-Betrieb einschalten.") }); return; }
        if (ev.target.closest("[data-neustart]")) { const r = await befehl({ befehl: "neustart" }, { zustand409: tr("Neustart geht nur im Standby.") }); if (r) toast(tr("Der Regelrechner startet neu.")); return; }
        if (ev.target.closest("[data-werk]")) { werkseinstellung(); return; }
        if (ev.target.closest("[data-update]")) updateFragen();
      });
      zeichnen();
      await Promise.all([laden(), langsam()]);
      timer.push(abfrageTakt(laden, 500), abfrageTakt(langsam, 3000));
    },
    zustand() { zeichnen(); },
    abbauen() { timer.forEach(clearInterval); },
  };
}
