// Seite „Fehler“ der Hauptplatine. Ohne „?nr=“ die Liste (aktive zuerst) und der Verlauf, mit „?nr=4“ ein Fehler: Bedeutung, Folge,
// Quittieren, Prüfschritte zum Abhaken, Livewerte und Ursachen. Alle Texte kommen aus GET platine/fehler (n_fehler_hilfe.c).
import { esc, setHTML, toast, darfSenden } from "../app.js";
import { I, nurAnzeige, festeEinheit } from "../ui.js";
import { leseZeile } from "../regel.js";
import { platineApi, platineLaden, P, takten } from "../platine.js";
import { F, fehlerLaden, fehlerZeile, ampel, farbWort, leer, fehltPlatine, wann } from "../platine_fehlerstand.js";
import { fehlerGruppen, fehlerFarbe, kuerzel, steht, quittierbar, auftreten, livewert, quittAntwort, bestehtWort, ART } from "../platine_diag.js";
import { t as tr, kernText } from "../sprache.js";

// Zahl und Einheit sowie „CN1 = NTC STEAM“ brechen nicht mitten im Paar um
const fest = t => festeEinheit(t).replace(/(\S) = (?=\S)/g, "$1\u00a0=\u00a0");
const nrJetzt = () => { const m = /[?&]nr=(\d+)/.exec(location.hash); return m ? Number(m[1]) : null; };
export const zurueck = () => nrJetzt() == null ? null : { href: "#/fehler", titel: tr("Fehler") };
// Wohin es bei diesen Fehlern weitergeht; sonst zur Diagnose
const WEITER = { 21: ["#/platine-einrichtung", tr("Zur Einrichtung")], 102: ["#/platine-software", tr("Zur Software")], 103: ["#/platine-software", tr("Zur Software")] };
const DIAGNOSE = ["#/platine-diagnose", tr("Zur Diagnose")];

// Häkchen je Auftreten im Handy merken; ohne Speicher (privates Fenster) gelten sie nur, solange die Seite offen ist
const SPEICHER = "r58.pruefen";
let haken = null;
function hakenLesen() {
  if (!haken) { try { haken = JSON.parse(localStorage.getItem(SPEICHER)) || {}; } catch { haken = {}; } }
  return haken;
}
function hakenSetzen(f, i, an) {
  const h = hakenLesen(), k = auftreten(f), l = new Set(h[k] || []);
  if (an) l.add(i); else l.delete(i);
  for (const x of Object.keys(h)) if (x.split("-")[0] === String(f.nr)) delete h[x];   // je Fehler nur das letzte Auftreten
  if (l.size) h[k] = [...l].sort((a, b) => a - b);
  try { localStorage.setItem(SPEICHER, JSON.stringify(h)); } catch { /* gilt bis zum Neuladen */ }
}

export default function seite() {
  const nr = nrJetzt();
  let el, takt, diag = null, ansicht = "fehler", antwort = null, sendet = false;

  const zustandText = f => f.zustand === "aktiv" ? bestehtWort(f.nr) : f.zustand === "verriegelt" ? tr("Ursache weg") : tr("zurzeit nicht");
  const unter = f => [kuerzel(f.nr), zustandText(f), wann(f.zuletzt) && tr("seit {a}", { a: wann(f.zuletzt) })].filter(Boolean).join(" · ");

  // ---- Quittieren
  async function quittieren(n) {
    sendet = true; antwort = null; zeichnen();
    try {
      const r = await platineApi("POST", "fehler/quittieren", { nr: n });
      const noch = r?.noch_aktiv || [];
      if (r?.quittiert && !noch.length) { toast(tr("Quittiert.")); }
      else antwort = quittAntwort(noch);
    } catch (e) { antwort = e.message; }
    sendet = false;
    await fehlerLaden();
    zeichnen();
  }
  const antwortZeile = () => antwort ? `<p class="pd-antwort" role="alert">${esc(antwort)}</p>` : "";
  const quittKnopf = (n, t) => darfSenden() ? `<button class="knopf haupt" data-quittieren="${n}" ${sendet ? "disabled" : ""}>${sendet ? tr("Quittiert …") : t}</button>${antwortZeile()}` : nurAnzeige();

  // ---- Liste
  function verlauf() {
    if (!F.verlauf.length) return leer("gut", tr("Kein Verlauf"), tr("Noch kein Fehler aufgetreten"));
    const name = n => F.fehler.find(f => f.nr === n)?.name || kuerzel(n) || tr("Fehler des ESP");
    const farbe = v => v.art === "gekommen" ? fehlerFarbe(F.fehler.find(f => f.nr === v.nr) || { nr: v.nr }) : v.art === "quittiert" ? "gut" : "neutral";
    return `<div class="liste">${F.verlauf.slice(0, 100).map(v => `<div class="zeile">${ampel(farbe(v))}<span class="links"><span class="titel">${esc(name(v.nr))}</span>
      <span class="sub">${esc([ART[v.art] || v.art, wann(v.zeit)].filter(Boolean).join(" · "))}</span></span></div>`).join("")}</div>`;
  }
  function liste() {
    const g = fehlerGruppen(F.fehler), offen = g.aktiv.filter(quittierbar);
    const teil = (t, l, sub, farbe) => l.length ? `<h2>${t}</h2><div class="liste">${l.map(f => fehlerZeile(f, sub(f), farbe)).join("")}</div>` : "";
    const kopf = g.aktiv.length ? `<div class="liste pd-aktiv">${g.aktiv.map(f => fehlerZeile(f, esc(unter(f)))).join("")}</div>` : leer("gut", tr("Kein Fehler"));
    return `${kopf}${offen.length > 1 ? `<div class="pd-knopf">${quittKnopf(0, tr("Alle quittieren"))}</div>` : ""}
      ${teil(tr("Früher aufgetreten"), g.frueher, f => esc([kuerzel(f.nr), `${f.anzahl} ×`, wann(f.zuletzt) && tr("zuletzt {a}", { a: wann(f.zuletzt) })].filter(Boolean).join(" · ")), "neutral")}
      ${g.nie.length ? `<h2>${tr("Alle anderen")}</h2><div class="liste">${g.nie.map(f => `<a class="zeile tipp" href="#/fehler?nr=${Number(f.nr)}"><span class="links"><span class="titel">${esc(f.name)}</span></span><span class="r">${kuerzel(f.nr)}${I.chev}</span></a>`).join("")}</div>` : ""}`;
  }
  const segment = () => `<div class="segment" role="group" aria-label="${tr("Ansicht")}">${[["fehler", tr("Fehler")], ["verlauf", tr("Verlauf")]].map(([k, t]) =>
    `<button class="${ansicht === k ? "an" : ""}" data-ansicht="${k}" aria-pressed="${ansicht === k}">${t}</button>`).join("")}</div>`;

  // ---- ein Fehler
  function pruefen(f) {
    const l = f.pruefen || [], da = new Set(hakenLesen()[auftreten(f)] || []);
    if (!l.length) return "";
    const n = l.filter((_, i) => da.has(i)).length;
    return `<h2 class="pd-h2"><span>${tr("Prüfen")}</span><span>${tr("{n} von {length}", { n, length: l.length })}</span></h2><div class="liste pd-schritte">${l.map((t, i) =>
      `<button class="zeile tipp" role="checkbox" aria-checked="${da.has(i)}" data-schritt="${i}"><i class="pd-haken" aria-hidden="true"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="3" stroke-linecap="round" stroke-linejoin="round"><path d="M6 12.5l4 4 8-9"/></svg></i><span class="links">${esc(fest(t))}</span></button>`).join("")}</div>`;
  }
  function werte(f) {
    const l = (f.werte || []).map(p => livewert(p, diag, P.software)).filter(Boolean);
    return l.length ? `<h2>${tr("Werte jetzt")}</h2><div class="liste">${l.map(([t, v]) => leseZeile(t, v)).join("")}</div>` : "";
  }
  function einzeln() {
    const f = F.fehler.find(x => x.nr === nr);
    if (!f) return leer("stumm", tr("Diesen Fehler gibt es hier nicht")) + `<a class="knopf" href="#/fehler">${tr("Alle Fehler")}</a>`;
    const farbe = steht(f) ? fehlerFarbe(f) : "gut", da = steht(f), v = F.verlauf.filter(x => x.nr === nr).slice(0, 8);
    const [ziel, wort] = WEITER[nr] || DIAGNOSE;
    const kopf = `<div class="karte pd-fehler"><p class="pd-stand">${ampel(farbe, da ? farbWort[farbe] : "")}${esc(da ? unter(f) : [kuerzel(nr), zustandText(f)].filter(Boolean).join(" · "))}</p>
      <p class="pd-name">${esc(f.name)}</p><p class="pd-text">${esc(fest(f.bedeutung))}</p>${f.folge ? `<p class="pd-text leise">${esc(fest(f.folge))}</p>` : ""}
      ${quittierbar(f) ? `<div class="pd-knopf">${quittKnopf(nr, tr("Quittieren"))}</div>` : ""}
      ${WEITER[nr] && da ? `<div class="pd-knopf"><a class="knopf haupt" href="${ziel}">${wort}</a></div>` : ""}</div>`;
    return `<div class="zwei"><div>${kopf}${pruefen(f)}</div><div>${werte(f)}
      ${f.ursachen?.length ? `<h2>${tr("Mögliche Ursachen")}</h2><div class="liste">${f.ursachen.map(u => `<div class="zeile"><span class="links">${esc(fest(u))}</span></div>`).join("")}</div>` : ""}
      ${v.length ? `<h2>${tr("Verlauf")}</h2><div class="liste">${v.map(x => leseZeile(ART[x.art] || x.art, wann(x.zeit) || tr("ohne Uhrzeit"))).join("")}</div>` : ""}
      ${WEITER[nr] ? "" : `<div class="pd-knopf"><a class="knopf" href="${ziel}">${wort}</a></div>`}</div></div>`;
  }

  function zeichnen() {
    if (!el) return;
    if (F.fehlt) { setHTML(el, fehltPlatine()); return; }
    if (!F.fehler) { setHTML(el, !F.meldung ? leer("warte", tr("Lädt …")) : F.getrennt ? leer("stumm", tr("Keine Verbindung"), tr("Der ESP antwortet nicht")) : leer("rot", tr("Nicht gelesen"), F.meldung)); return; }
    const alt = F.meldung ? `<p class="pd-alt" role="status">${F.getrennt ? tr("Keine Verbindung, letzter Stand") : esc(kernText(F.meldung))}</p>` : "";
    setHTML(el, alt + (nr != null ? einzeln() : segment() + (ansicht === "verlauf" ? verlauf() : liste())));
  }
  async function laden() {
    const p = [fehlerLaden()];
    const w = nr == null ? [] : F.fehler?.find(f => f.nr === nr)?.werte || [];
    if (w.some(x => !x.startsWith("software."))) p.push(platineApi("GET", "diagnose").then(d => { diag = d; }, () => { diag = null; }));
    if (w.some(x => x.startsWith("software."))) p.push(platineLaden());
    const erst = nr != null && !F.fehler;
    await Promise.all(p);
    zeichnen();
    if (erst && F.fehler) takt?.gleich();   // erst jetzt ist bekannt, welche Livewerte dazugehören
  }

  return {
    aufbauen(e) {
      el = e;
      el.addEventListener("click", ev => {
        const q = ev.target.closest("[data-quittieren]");
        if (q && !q.disabled) { quittieren(Number(q.dataset.quittieren)); return; }
        const a = ev.target.closest("[data-ansicht]");
        if (a) { ansicht = a.dataset.ansicht; zeichnen(); return; }
        const s = ev.target.closest("[data-schritt]");
        if (!s) return;
        hakenSetzen(F.fehler.find(f => f.nr === nr), Number(s.dataset.schritt), s.getAttribute("aria-checked") !== "true");
        const i = s.dataset.schritt;
        zeichnen();
        el.querySelector(`[data-schritt="${i}"]`)?.focus({ preventScroll: true });
      });
      zeichnen();
      takt = takten(laden, 2000);
    },
    zustand() {},
    abbauen() { takt?.aus(); el = null; },
  };
}
