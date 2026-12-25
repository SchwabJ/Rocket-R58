// Unterseite „System“ (Einstellungen › Verbindungen › System): WLAN, Adresse, Firmware, Software der Platine (nur Trägerplatine:
// leitung.platine), Uhr der Maschine mit „Uhr stellen“. Die Entwicklerseiten liegen unter Technik und Service › Entwickler.
import { S, esc, setHTML, dauerText, isoHM, isoZuMs, w, api, absichtSenden, absichtZeile, grundZeile, ausstehend, toast, darfSenden, ohneDisplay, abfrageTakt } from "../app.js";
import { I, regelKlick } from "../ui.js";
import { wahlZeile, geraeteBinden } from "../geraete.js";
import { t as tr, locale } from "../sprache.js";

const SOFTWARE = { original: tr("Originalsoftware"), eigen: tr("eigene Software") };
const SOFTWARE_INFO = tr("Auf der Originalplatine läuft die Originalsoftware von Rocket oder unsere eigene.\n")
  + tr("Automatisch: Der ESP hört an der Leitung zu und erkennt an gültigen Nachrichten, welche von beiden spricht. Er sendet nichts, bevor er sie erkannt hat. ")
  + tr("Wird die Platine umgeflasht, schaltet er von selbst um.\nOriginal und Eigene legen es fest. Auch dann sendet der ESP erst, wenn genau diese Software zu hören ist.");

export default function seite() {
  let el, timer, regeln = null;

  // Uhr der Maschine und Knopf „Uhr stellen“: wie bisher (Absicht uhr_stellen, Zeile darunter zeigt den Lauf)
  function knopf(art, text, wert, klasse = "") {
    const dis = ausstehend(art);
    return `<button class="knopf ${klasse}" data-absicht="${art}" data-wert='${esc(JSON.stringify(wert))}' ${dis ? "disabled" : ""}>${esc(text)}</button>`;
  }
  // Nur, wenn es den Weg dafür gibt: die Tastenfolge der Originalsoftware ist nicht vollständig belegt, der Regelrechner hat keine Uhr
  const uhrGeht = () => darfSenden() && S.adef.uhr_stellen?.weg_vollstaendig === true;
  function uhrBlock() {
    const u = w("maschine.uhr");
    if (u == null) return "";   // nur die Originalsoftware meldet ihre Uhr
    const abw = w("maschine.uhr_abweichung_s");
    let abwText = "–";
    if (abw != null) abwText = abw === 0 ? tr("stimmt") : `${tr("geht {a}", { a: dauerText(Math.abs(abw)) })} ${abw > 0 ? tr("vor") : tr("nach")}`;
    const datum = new Date(isoZuMs(u)).toLocaleDateString(locale(), { weekday: "short", day: "numeric", month: "numeric" });
    return `<h2>${tr("Uhr")}</h2><div class="liste"><div class="zeile"><span class="links"><span class="titel">${tr("Uhr der Maschine")}</span><span class="sub">${esc(datum)}${abw != null && Math.abs(abw) >= 60 ? ` · ${esc(abwText)}` : ""}</span></span>
        <span class="r" style="color:var(--text)">${esc(isoHM(u))}</span></div>
      ${uhrGeht() ? `<div class="zeile"><span class="links">${knopf("uhr_stellen", tr("Uhr stellen"), null, "voll")}${grundZeile("uhr_stellen")}${absichtZeile("uhr_stellen")}</span></div>` : ""}</div>`;
  }

  // Software der Platine: Auswahl und darunter, was N gerade hört. An CN4 spricht nur die eigene, dort gibt es nichts zu wählen
  function platineBlock() {
    const p = S.system?.leitung?.platine;
    if (!p || !regeln || ohneDisplay()) return "";
    const stand = p.erkannt ? tr("erkannt: {a}", { a: SOFTWARE[p.erkannt] }) : tr("noch nichts erkannt");
    return `<h2>${tr("Platine")}</h2><div class="liste">${wahlZeile(regeln, "platine.software", tr("Software"), stand, { auto: tr("Automatisch"), original: tr("Original"), eigen: tr("Eigene") }, SOFTWARE_INFO)}</div>`;
  }

  function zeichnen() {
    if (!el) return;
    const sys = S.system;
    const z = (t, v) => `<div class="zeile"><span class="titel">${esc(t)}</span><span class="r">${esc(v ?? "–")}</span></div>`;
    const n = sys?.n || {};
    const sicher = sys?.bootschutz?.aktiv;
    setHTML(el, `<div>
      <h2>${tr("Gerät")}</h2><div class="liste">
        ${z(tr("WLAN"), n.wlan?.ssid || tr("nicht verbunden"))}${z(tr("Adresse"), n.wlan?.ip || location.host)}${z(tr("Firmware"), n.fw)}${z(tr("Läuft seit"), n.laufzeit_s != null ? dauerText(n.laufzeit_s, true) : null)}
        ${sicher ? `<a class="zeile tipp" href="#/admin"><span class="links"><span class="titel rotf">${tr("Sicherer Modus")}</span><span class="sub">${tr("nur Anzeige und Tasten am Display")}</span></span><span class="r">${I.chev}</span></a>` : ""}
      </div>
      ${platineBlock()}
      ${uhrBlock()}
    </div>`);
  }

  async function laden() {
    try { S.system = await api("/api/v1/system"); } catch { /* Band */ }
    try { regeln = await api("/api/v1/regeln"); } catch { /* bleibt */ }
    zeichnen();
  }

  return {
    async aufbauen(e) {
      el = e;
      el.addEventListener("click", async ev => {
        const b = ev.target.closest("[data-absicht]");
        if (b && !b.disabled) {
          const art = b.dataset.absicht;
          const wert = b.dataset.wert === undefined ? null : JSON.parse(b.dataset.wert);
          const r = await absichtSenden(art, wert);
          if (r) toast(tr("{a}: ausstehend …", { a: S.adef[art]?.label || art }));
          return;
        }
        const rg = ev.target.closest("[data-regel]");
        if (rg) { const r = await regelKlick(regeln, rg); if (r) { regeln = r; zeichnen(); } }
      });
      geraeteBinden(el, r => { regeln = r; zeichnen(); setTimeout(laden, 1200); });   // danach zeigt der Stand die neue Quelle
      zeichnen();
      await laden();
      timer = abfrageTakt(laden, 10000);
    },
    zustand() { zeichnen(); },
    abbauen() { clearInterval(timer); },
  };
}
