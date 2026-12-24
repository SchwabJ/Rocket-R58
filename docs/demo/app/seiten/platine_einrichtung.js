// Seite „Hauptplatine einrichten“ (Technik und Service): Assistent nach dem Aufspielen, ein Schritt je Bildschirm.
// Den Stand führt der ESP (GET/POST platine/einrichtung), er prüft auch selbst. Die Seite zeigt Livewerte (platine/diagnose) und
// springt nie von selbst weiter. API: docs/plans/2026-12-22-api-platine.json.
// Bis fuehler, wasser, ausgaenge und zuordnung bestanden sind, heizt die Maschine nicht. CN7 und CN8 (Heizungen) sind bis vor
// „zuordnung“ abgezogen und kommen nur stromlos dazu (Gesamtplan, „Erster Start“ und „Schritt ausgaenge“).
import { einheit, tWert, dWert, gradText } from "../einheiten.js";
import { esc, setHTML, toast, zahl, darfSenden, absichtSenden } from "../app.js";
import { I, blatt } from "../ui.js";
import { breiteVon, linien } from "../diagramm.js";
import { befehl, zustandNr } from "../regel.js";
import { platineApi, platineLaden, P, takten, halteBinden, halteTaste, AUSGANG } from "../platine.js";
import { ausgaengeStand, einrichtungAnsicht, merkeNach, neuEingeschaltet, PFLICHT, probenStand, UEBERSPRINGBAR, uebersprungen } from "../platine_stand.js";
import { bestehtWort, kuehltAb, quittAntwort } from "../platine_diag.js";
import { HAKEN, kopf, leiste, meldung, pille, ring, zeichen } from "../platine_teile.js";
import { brett } from "../platine_bilder.js";

export const info = "Die Einrichtung prüft nach dem Aufspielen einmal alles, was an der Hauptplatine hängt. Erst danach darf die Maschine heizen.\n"
  + "Fühler, Wasser, Ausgänge und Heizungen lassen sich nicht überspringen.\nJeder Schritt lässt sich später wiederholen.";

const SERVICE = 11, BEREIT = 6;                       // Zustände des Regelkerns, regel.js ZUSTAND
const NAME = { kaffee: "Kaffee", dampf: "Dampf" };
const FARBE = { kaffee: "var(--kupfer)", dampf: "var(--dampf)" };
const LAGER = "r58.einrichtung";
const g1 = v => v == null ? "–" : zahl(v, 1);

const TITEL = {
  verbindung: ["Hauptplatine verbinden", "Der ESP spricht über CN4 mit der Hauptplatine."],
  takt: ["Takt abgleichen", "Der ESP misst zwei Minuten lang, wie genau die Uhr im Chip geht. Liegt sie daneben, bekommt der Chip eine Korrektur. Sie gilt nach einem Neustart der Hauptplatine."],
  display: ["Zeigt das Display ein Bild?", "Das Display hängt an CN5 und wird von der Hauptplatine bedient. Vor der Einrichtung zeigt es, dass die Maschine noch nicht heizen darf."],
  fuehler: ["Stimmen die Temperaturen?", "Bei kalter Maschine zeigen beide Kessel ungefähr die Raumtemperatur. Nach dem Betrieb ist der Dampfkessel heißer als der Kaffeekessel.\nPasst ein Wert gar nicht, sind meist CN1 (Dampf) und CN2 (Kaffee) vertauscht oder lose."],
  wasser: ["Tank, Sonde und Hebel", "Der Hebel muss einmal nach oben und wieder nach unten. Am Ende liegt er unten.\nIst die Sonde trocken, fehlt Wasser im Dampfkessel."],
  ausgaenge: ["Pumpe und Ventile", "Halten schaltet ein, Loslassen schaltet aus. Nach ein paar Sekunden schaltet die Hauptplatine von selbst ab.\nVentile klicken, die Pumpe brummt.\nZur Pumpe den Hebel nach oben legen. Aus der Brühgruppe muss Wasser kommen, sonst ist der Kaffeekessel nicht voll und die Heizung darf nicht laufen.\nBrummt die Pumpe nach dem Loslassen weiter, klebt ihr Relais: Netzstecker ziehen."],
  umstecken: ["Jetzt CN7 und CN8 stecken", "CN7 ist die Heizung vom Dampfkessel, CN8 die vom Kaffeekessel. Beide Stecker sehen gleich aus, die Aufschrift entscheidet.\nBis die Maschine wieder läuft, ist die Verbindung weg. Sie kommt von selbst zurück."],
  zuordnung: ["Heizungen zuordnen", "Die Probe schaltet jede Heizung einzeln höchstens zehn Sekunden ein. Wärmer werden darf nur der Kessel, zu dem sie gehört. So fallen vertauschte Stecker auf, bevor die Maschine richtig heizt."],
  heizen: ["Erstes Aufheizen", "Beide Kessel heizen auf ihre Solltemperatur. Bleib dabei, bis die Maschine bereit ist.\nRiecht, brummt oder tropft etwas, zieh den Netzstecker."],
};

export default function seite() {
  let el, oben, stoer, unten, takt, halten, D = null, G = null, F = [], ort = null, getrennt = false, sendet = "", meld = "";
  let wasser = false;   // „Aus der Brühgruppe kommt Wasser“, ohne das bleibt „zuordnung“ gesperrt
  let stillePumpe = false;   // „Losgelassen ist die Pumpe still“ (N4): Ein klebendes Relais misst die Platine nicht
  let dienst = 0, hebel = new Set(), probe = {}, kurve = [], zuletzt = null, nFehler = 0;
  let merk = {};
  try { merk = JSON.parse(sessionStorage.getItem(LAGER)) || {}; } catch { /* leer */ }
  const merke = m => { merk = m; try { sessionStorage.setItem(LAGER, JSON.stringify(m)); } catch { /* gilt dann, bis die Seite zu ist */ } };

  const ansicht = () => einrichtungAnsicht({ d: D, ort });
  const schritt = id => D?.schritte.find(s => s.id === id);
  /** Vor der Probe kommen CN7 und CN8 dazu. Wer sie schon einmal gestartet hat, hat sie stecken. */
  const umstecken = a => a.id === "zuordnung" && a.s.stand === "offen" && !a.s.werte && !merk.gesteckt;

  // ---- Laden
  async function laden() {
    try {
      const [d, g] = await Promise.all([platineApi("GET", "einrichtung", undefined, { timeout: 3000 }), platineApi("GET", "diagnose", undefined, { timeout: 3000 })]);
      D = d; G = g; getrennt = false;
      if (P.fehlt || !P.software) platineLaden();
    } catch (e) {
      if (e.status === 404) P.fehlt = true; else if (e.status === 0) getrennt = true; else throw e;
    }
    if (!getrennt && !P.fehlt && nFehler++ % 4 === 0) {
      try { F = (await platineApi("GET", "fehler", undefined, { timeout: 3000 })).fehler.filter(f => f.zustand !== "frei"); } catch { /* bleibt */ }
    }
    if (!el) return;
    if (!getrennt && G) {
      if (typeof G.hebel === "boolean") hebel.add(G.hebel);
      const w = schritt("zuordnung")?.werte;
      if (w?.beide) probe = w.beide;
      else if (w?.heizung) probe[w.heizung] = w;
      else if (["offen", "fehler"].includes(schritt("zuordnung")?.stand)) probe = {};   // neu gestartet oder abgebrochen: alte Werte gelten nicht mehr
      const t = Object.fromEntries((G.fuehler || []).map(f => [f.name, f.grad]));
      if (G.fuehler) kurve.push([Date.now() / 1000, t.kaffee ?? null, t.dampf ?? null]);
      if (kurve.length > 1800) kurve = kurve.filter((_, i) => i % 2 === 0);
    }
    if (!ort && D?.schritt) ort = D.schritt;
    zeichnen();
  }

  // ---- Bausteine
  const fuehler = n => G?.fuehler?.find(f => f.name === n);
  /** Probe am Tisch: kein einziger Fühler gesteckt und noch keine Pflichtprüfung bestanden. Dann ist das kein Defekt. */
  const amTisch = () => !!G?.fuehler?.length && G.fuehler.every(f => f.grad == null) && PFLICHT.every(id => schritt(id)?.stand !== "fertig");
  const temperatur = (n, extra = "") => {
    const f = fuehler(n), gut = f?.grad != null, leer = !gut && amTisch();
    return `<div class="karte hp-wert"><span class="hp-klein">${NAME[n]}</span><span class="hp-zahl" style="color:${gut ? FARBE[n] : leer ? "var(--leise)" : "var(--rot)"}">${f?.grad == null ? "–" : g1(tWert(f.grad))}<small>${einheit()}</small></span><span class="hp-unter">${gut ? extra || "&nbsp;" : leer ? "nicht gesteckt" : esc(gradText(f?.text) || "kein Wert")}</span></div>`;
  };
  const punkt = (gut, titel, wert, sub) => `<div class="zeile hp-punkt"><span class="hp-haken ${gut === true ? "gut" : gut === false ? "fehler" : ""}">${gut === true ? HAKEN : gut === false ? "!" : ""}</span><span class="links"><span class="titel">${titel}</span>${sub ? `<span class="sub">${esc(sub)}</span>` : ""}</span><span class="r">${esc(wert)}</span></div>`;
  const knopf = (t, text, klasse = "", aus = false) => `<button class="knopf ${klasse}" data-t="${t}" ${aus || sendet || getrennt ? "disabled" : ""}>${text}</button>`;
  const pumpeLief = () => D?.schritte.find(s => s.id === "ausgaenge")?.geprueft?.pumpe === "geprueft";
  const pumpeStill = () => pumpeLief() && G?.ausgaenge?.pumpe !== true;   // erst nach dem Loslassen gibt es etwas zu hören
  const hakenZeile = (t, an, titel, sub, frei = pumpeLief()) => `<button class="zeile tipp hp-punkt" data-t="${t}" role="checkbox" aria-checked="${an}" ${frei ? "" : "disabled"}><span class="hp-haken ${an ? "gut" : ""}">${an ? HAKEN : ""}</span><span class="links"><span class="titel">${titel}</span><span class="sub">${sub}</span></span></button>`;
  const weiter = (text = "Weiter", aus = false) => knopf("fertig", sendet === "fertig" ? "Prüft …" : text, "haupt", aus);

  // ---- Inhalt je Schritt: { oben, unten, unter }
  const INHALT = {
    verbindung: a => ({ oben: a.s.stand === "fertig" || G?.esp?.verbunden ? zeichen("gut") : zeichen("warte"), unter: a.s.text, unten: weiter("Weiter", !G?.esp?.verbunden) }),
    takt: a => {
      const t = G?.takt, offen = a.s.stand !== "fertig" && (t?.neustart_noetig === true || /neu ?start/i.test(a.s.text || "")), prozent = t?.abweichung_promille == null ? null : Math.abs(t.abweichung_promille) / 10;
      const misst = a.s.stand === "laeuft" || prozent == null, daneben = !misst && !offen && t.vorschlag != null && t.vorschlag !== (t.korrektur ?? 0) && a.s.stand !== "fertig";
      if (offen) return { oben: zeichen("achtung"), unter: "Die Korrektur gilt nach einem Neustart", unten: knopf("neustart", sendet === "neustart" ? "Startet neu …" : "Hauptplatine neu starten", "haupt") };
      return { oben: misst ? ring(null, "") : `<div class="hp-meldung">${zeichen(daneben ? "achtung" : "gut")}<p class="hp-version">${zahl(prozent, 1)}<small>%</small></p></div>`,
        unter: misst ? a.s.text || "Misst" : daneben ? "Abweichung, eine Korrektur ist möglich" : "Abweichung, das passt",
        unten: daneben ? knopf("takt", "Takt korrigieren", "haupt") : weiter("Weiter", misst) };
    },
    display: () => ({ oben: zeichen(G?.display?.verbunden ? "gut" : "fehler") + pille(G?.display?.verbunden ? "gut" : "achtung", G?.display?.verbunden ? "Display antwortet" : "Display meldet sich nicht"), unten: weiter("Ja, ich sehe ein Bild", !G?.display?.verbunden) }),
    fuehler: () => ({ oben: `<div class="hp-paar">${temperatur("kaffee")}${temperatur("dampf")}</div>${amTisch() ? pille("aus", "Am Tisch richtig: Es steckt keiner") : ""}`, unten: weiter("Ja, das passt", fuehler("kaffee")?.grad == null || fuehler("dampf")?.grad == null) }),
    wasser: a => {
      const so = G?.sonde?.zustand, ta = G?.tank, sicher = a.s.stand === "fertig", h = sicher || (hebel.has(true) && hebel.has(false) && !G?.hebel);
      const wass = ta === "voll" || ta === "Festwasser";
      return { oben: `<div class="liste">${punkt(so == null ? null : so === "nass", "Sonde im Dampfkessel", so ?? "–")}${punkt(ta == null ? null : wass, "Wasser", ta ?? "–")}${punkt(h || null, "Hebel", G?.hebel == null ? "–" : G.hebel ? "oben" : "unten", h ? "" : hebel.has(true) ? "Wieder nach unten legen" : "Einmal nach oben legen")}</div>`,
        unten: weiter("Weiter", !(so === "nass" && wass && h)) };
    },
    ausgaenge: a => {
      const punkte = ausgaengeStand(a.s);   // die Heizungen prüft erst „zuordnung“
      if (a.s.stand === "fertig") return { oben: zeichen("gut"), unter: a.s.text, unten: weiter() };
      if (!dienst || (zustandNr() !== SERVICE && Date.now() - dienst > 4000))   // der Zustand kommt etwas nach der Antwort
         return { oben: zeichen("achtung"), unter: "CN7 und CN8 sind noch ab", unten: knopf("service", sendet === "service" ? "Schaltet frei …" : "Ausgänge freischalten", "haupt", !darfSenden()) };
      return { oben: `<div class="hp-halten">${punkte.map(([x, da]) => `<div class="hp-halten-zeile"><span class="hp-haken ${da ? "gut" : ""}">${da ? HAKEN : ""}</span>${halteTaste(x, AUSGANG[x], getrennt)}</div>`).join("")}</div>
        <div class="liste hp-wasser">${hakenZeile("wasser", wasser, "Aus der Brühgruppe kommt Wasser", "Hebel oben, Pumpe läuft")}${hakenZeile("still", stillePumpe, "Die Pumpe verstummt", "Nach dem Loslassen", pumpeStill())}</div>`,
        unter: "Jeden kurz halten und hinhören", unten: weiter("Alles geprüft", !(punkte.length && punkte.every(([, da]) => da) && wasser && stillePumpe)) };
    },
    zuordnung: a => {
      if (umstecken(a)) {
        const neu = neuEingeschaltet(merk.umstecken, G?.laufzeit_s, Date.now()) && !getrennt;
        return { titel: "umstecken", oben: `<div class="karte hp-bild">${brett({ CN7: "hier", CN8: "hier" }, "CN7 Dampf und CN8 Kaffee, links am Rand")}</div>
          <ol class="hp-liste"><li>Netzstecker ziehen, 5 Minuten warten</li><li><b>CN7</b> Dampf und <b>CN8</b> Kaffee aufstecken</li><li>Deckel drauf, wieder einschalten</li></ol>
          ${neu ? pille("gut", "Neu eingeschaltet") : pille("warte", getrennt ? "Maschine ist aus" : "Wartet auf das Ausschalten")}`,
          unten: knopf("gesteckt", "Beide stecken", "haupt", !neu) + (neu ? "" : `<button class="knopf" data-t="steckt-schon">Stecken schon</button>`) };
      }
      const laeuft = a.s.stand === "laeuft", gut = a.s.stand === "fertig", schlecht = a.s.stand === "fehler";
      const heizt = laeuft ? a.s.werte?.heizung : null, hoch = Math.max(2, ...Object.values(probe).flatMap(w => [w.kaffee_k || 0, w.dampf_k || 0]));
      const balken = (w, n, soll) => `<div class="hp-balken"><span>${NAME[n]}</span><i><b style="width:${Math.min(100, Math.max(0, w[n + "_k"] || 0) / hoch * 100).toFixed(0)}%;background:${FARBE[n]}"></b></i><span class="hp-k">+${g1(dWert(Math.max(0, w[n + "_k"] || 0)))} ${einheit()}</span></div>`;
      const worte = probenStand({ stand: a.s.stand, laeuft: heizt, proben: probe });
      const karte = h => {
        const w = probe[h], stand = worte[h === "kaffee" ? 0 : 1];
        return `<div class="karte hp-probe ${heizt === h ? "dran" : ""}"><p class="hp-probe-kopf"><span>Heizung ${NAME[h]}</span><span class="${["falsch", "ohne Wirkung"].includes(stand) ? "rot" : "hp-unter"}">${stand}</span></p>${balken(w || {}, "kaffee")}${balken(w || {}, "dampf")}</div>`;
      };
      const tausch = schlecht && /vertauscht/i.test(a.s.text || "");
      return { oben: (gut ? zeichen("gut") : schlecht ? zeichen("fehler") : "") + (schlecht ? `<p class="hp-grund">${esc(gradText(a.s.text || ""))}</p>` : "")
          + (tausch ? `<div class="karte hp-bild">${brett({ CN1: "hier", CN2: "hier", CN7: "hier", CN8: "hier" }, "CN1 und CN2 oben rechts, CN7 und CN8 links")}</div>` : "")
          + (laeuft || Object.keys(probe).length ? karte("kaffee") + karte("dampf") : gut ? "" : `<div class="hp-paar">${temperatur("kaffee")}${temperatur("dampf")}</div>`),
        unter: laeuft ? gradText(a.s.text) : gut ? "Jede Heizung wärmt ihren Kessel" : schlecht ? "" : "Jede Heizung läuft kurz einzeln",
        unten: gut ? weiter() : laeuft ? "" : knopf("starten", sendet === "starten" ? "Startet …" : schlecht ? "Probe wiederholen" : "Probe starten", "haupt", !darfSenden()) + (schlecht ? `<button class="knopf" data-t="umstecken-neu">Stecker tauschen</button>` : "") };
    },
    heizen: a => {
      const nr = zustandNr(), steht = F.some(f => f.quittierbar && f.nr < 100), bereit = nr === BEREIT || a.s.stand === "fertig", laeuft = a.s.stand === "laeuft";
      return { oben: `<div class="hp-paar">${temperatur("kaffee")}${temperatur("dampf")}</div>${kurve.length > 5 && (laeuft || bereit) ? `<div class="karte">${diagramm()}</div>` : ""}`,
        unter: bereit ? "Beide Kessel sind auf Temperatur" : laeuft ? "Heizt auf, bitte dabeibleiben" : steht ? "Erst den Fehler quittieren" : "Wasserhahn auf, Deckel drauf",
        unten: bereit ? weiter("Fertig") : laeuft ? `<button class="knopf gefahr" data-t="standby">Ausschalten</button>` : knopf("ein", "Einschalten", "haupt", !darfSenden() || steht) };
    },
  };
  function diagramm() {
    const x1 = kurve[kurve.length - 1][0], x0 = Math.min(kurve[0][0], x1 - 60), w = kurve.flatMap(k => [k[1], k[2]]).filter(v => v != null);
    const y0 = Math.floor(Math.min(...w) / 20) * 20, y1 = Math.max(y0 + 40, Math.ceil(Math.max(...w) / 20) * 20), st = y1 - y0 > 80 ? 40 : 20;
    const yt = []; for (let y = y0; y <= y1; y += st) yt.push(y);
    const min = Math.max(1, Math.round((x1 - x0) / 60));
    return linien({ w: breiteVon(oben) - 32, h: 160, x: [x0, x1], y: [y0, y1], yt, xt: [[x0, `vor ${min} min`], [x1, "jetzt"]], temp: true, titel: "Temperaturen beim Aufheizen",
      reihen: ["kaffee", "dampf"].map((n, i) => ({ punkte: kurve.map(k => [k[0], k[i + 1]]), farbe: FARBE[n] })) });
  }
  /** Fehler der Maschine mit ihren Prüfschritten (Texte vom ESP), direkt im Schritt. F21 „Einrichtung nicht abgeschlossen“ fehlt: Genau hier ist man dabei. */
  const stoerung = () => F.filter(f => f.nr !== 21 && !(amTisch() && (f.nr === 1 || f.nr === 2))).slice(0, 2).map(f => `<div class="karte hp-stoerung"><p class="hp-probe-kopf"><span class="rot">${esc(f.name)}</span>${f.zustand === "aktiv" && kuehltAb(f.nr) ? `<span class="hp-unter">${bestehtWort(f.nr)}</span>` : ""}</p><ol class="hp-liste">${(f.pruefen || []).slice(0, 3).map(p => `<li>${esc(p)}</li>`).join("")}</ol>
      <div class="knopfreihe">${f.quittierbar && f.zustand === "verriegelt" ? `<button class="knopf klein haupt" data-quitt="${f.nr}">Behoben</button>` : ""}<a class="knopf klein" href="#/fehler?nr=${f.nr}">Mehr</a></div></div>`).join("");

  function listeHTML() {
    return `<div class="liste">${D.schritte.map(s => {
      const ue = uebersprungen(s), gut = s.stand === "fertig" && !ue;
      return `<button class="zeile tipp hp-punkt" data-ort="${s.id}"><span class="hp-haken ${gut ? "gut" : s.stand === "fehler" ? "fehler" : ""}">${gut ? HAKEN : s.stand === "fehler" ? "!" : ""}</span><span class="links"><span class="titel">${esc(s.titel)}</span>${ue ? `<span class="sub">Übersprungen</span>` : ""}</span><span class="r">${I.chev}</span></button>`;
    }).join("")}</div>`;
  }
  function zeichnen() {
    if (!el) return;
    const a = ansicht();
    let o = "", u = "", st = "";
    if (P.fehlt) o = `<div class="karte"><p class="lesetext">Diese Seite gibt es nur mit der Originalplatine.</p></div>`;
    else if (a.v === "laden") o = getrennt ? meldung("stumm", "Keine Verbindung", "Der ESP antwortet nicht") : meldung("warte", "Wird geladen");
    else if (a.v === "fertig") { o = meldung("gut", "Alles eingerichtet", "Die Maschine ist startklar") + listeHTML(); u = `<a class="knopf haupt" href="#/maschine">Zur Maschine</a>`; }
    else if (a.v === "liste") { o = listeHTML(); u = D.schritt ? `<button class="knopf haupt" data-ort="${D.schritt}">Weiter einrichten</button>` : `<a class="knopf haupt" href="#/maschine">Zur Maschine</a>`; }
    else {
      const i = INHALT[a.id](a), t = TITEL[i.titel || a.id], fertig = a.s.stand === "fertig" || uebersprungen(a.s);
      o = leiste(a.nr, D.schritte.length) + kopf(t[0], i.unter, t[1]) + `<div class="hp-schritt">${i.oben}</div>` + (getrennt && !i.titel ? pille("warte", "Keine Verbindung") : "") + (meld ? `<p class="hp-grund">${esc(meld)}</p>` : "");
      st = i.titel ? "" : stoerung();
      const kannSpringen = !fertig && UEBERSPRINGBAR.includes(a.id) && a.s.stand !== "laeuft";
      u = i.unten + (kannSpringen && !(a.id === "heizen" && zustandNr() === BEREIT) ? knopf("ueberspringen", "Überspringen") : "") + (fertig && a.id !== "verbindung" ? knopf("neu", "Noch einmal prüfen") : "") + `<button class="knopf hp-leise" data-ort="liste">Alle Schritte</button>`;
    }
    document.body.classList.toggle("hp-still", a.v === "schritt" && umstecken(a));
    setHTML(oben, o); setHTML(stoer, st); setHTML(unten, u);
    halten?.auffrischen();
    const stelle = a.v + (a.id || "") + (a.v === "schritt" && umstecken(a) ? "u" : "");
    if (stelle !== zuletzt) { if (zuletzt !== null) window.scrollTo(0, 0); zuletzt = stelle; beimZeigen(a); }
  }
  /** Einmal, wenn ein Bildschirm erscheint. */
  function beimZeigen(a) {
    if (a.v === "schritt" && umstecken(a) && G?.laufzeit_s != null && !merk.umstecken) { merke({ ...merk, umstecken: { laufzeit_s: G.laufzeit_s, um: Date.now() } }); }
  }

  // ---- Bedienen
  async function tun(art, f) {
    if (sendet) return null;
    sendet = art; meld = ""; zeichnen();
    let r = null;
    try { r = await f() ?? true; } catch (e) { meld = e.message; }
    sendet = "";
    if (!el) return r;
    await laden();
    return r;
  }
  function dienstAus() {
    if (!dienst) return;
    dienst = 0;
    platineApi("POST", "service", { an: false }, { keepalive: true }).catch(() => {});   // der Kern verlässt den Service sonst nach seiner Frist selbst
  }
  function gehe(id) { if (id !== "ausgaenge") dienstAus(); ort = id; meld = ""; hebel = new Set(typeof G?.hebel === "boolean" ? [G.hebel] : []); zeichnen(); }
  const melden = (s, ergebnis) => platineApi("POST", "einrichtung", { schritt: s, ergebnis, ...(s === "ausgaenge" && ergebnis === "fertig" && { wasser_kommt: wasser, pumpe_still: stillePumpe }) }, { timeout: 8000 });
  const TUN = {
    async fertig() {
      const id = ansicht().id, r = await tun("fertig", () => melden(id, "fertig"));
      if (r) merke(merkeNach(merk, id));
      if (r) gehe(r.schritt ?? null);
    },
    async ueberspringen() {
      const id = ansicht().id, r = await tun("springen", () => melden(id, "ueberspringen"));
      if (r) gehe(r.schritt ?? null);
    },
    neu() {
      const id = ansicht().id, los = async () => {
        wasser = stillePumpe = false; probe = {}; kurve = [];
        if (await tun("neu", () => melden(id, "neu"))) gehe(id);
      };
      if (!PFLICHT.includes(id)) { los(); return; }
      blatt(`<div class="blatt-kopf"><span class="blatt-platz"></span><span class="blatt-titel">Noch einmal prüfen?</span><span class="blatt-platz"></span></div>
        <div class="hp-frage"><p class="hp-titel">Heizen ist dann gesperrt</p><p class="hp-unter">bis die Einrichtung wieder fertig ist</p></div>
        <button class="knopf haupt" data-b="ja">Noch einmal prüfen</button><div class="luecke"></div><button class="knopf" data-b="zu">Abbrechen</button>`, b => { if (b === "ja") los(); return false; });
    },
    wasser: () => { wasser = !wasser; zeichnen(); },
    still: () => { stillePumpe = !stillePumpe; zeichnen(); },
    takt: () => tun("takt", () => platineApi("POST", "takt", { uebernehmen: true })),   // danach sagt der ESP im Text, dass ein Neustart fehlt
    neustart: () => tun("neustart", () => befehl({ befehl: "neustart" })),
    async service() {
      const r = await tun("service", async () => { const x = await platineApi("POST", "service", { an: true }); dienst = Date.now(); return x; });
      if (r) zeichnen();
    },
    gesteckt() { merke({ ...merk, gesteckt: true, umstecken: undefined }); zeichnen(); },
    "steckt-schon"() {
      blatt(`<div class="blatt-kopf"><span class="blatt-platz"></span><span class="blatt-titel">CN7 und CN8</span><span class="blatt-platz"></span></div>
        <div class="hp-frage"><p class="hp-titel">Stecken beide wirklich schon?</p><p class="hp-unter">Nie unter Spannung aufstecken</p></div>
        <button class="knopf haupt" data-b="ja">Ja, beide stecken</button><div class="luecke"></div><button class="knopf" data-b="zu">Abbrechen</button>`, b => { if (b === "ja") TUN.gesteckt(); return false; });
    },
    "umstecken-neu"() {
      blatt(`<div class="blatt-kopf"><span class="blatt-platz"></span><span class="blatt-titel">Stecker tauschen</span><button data-b="zu">Fertig</button></div>
        <ol class="hp-liste"><li>Netzstecker ziehen, 5 Minuten warten</li><li>Stecker nach Aufschrift tauschen</li><li>Deckel drauf, wieder einschalten</li></ol>`, () => false);
    },
    async starten() { probe = {}; await tun("starten", () => melden("zuordnung", "starten")); },
    async ein() { kurve = []; if (await absichtSenden("ein", null)) toast("Schaltet ein."); },
    async standby() { await absichtSenden("standby", null); },
  };

  return {
    aufbauen(e) {
      el = e;
      oben = document.createElement("div"); stoer = document.createElement("div"); unten = document.createElement("div");
      unten.className = "hp-knoepfe";
      el.append(oben, stoer, unten);
      halten = halteBinden(el, { beiStand: (x, s) => {   // was als geprüft gilt, sagt der ESP: gleich nachfragen statt erst in einer Sekunde
        if (s.phase === "aus" || s.phase === "abgelehnt") takt?.gleich();
      } });
      el.addEventListener("click", async ev => {
        const b = ev.target.closest("[data-t], [data-ort], [data-quitt]");
        if (!b || b.disabled) return;
        if (b.dataset.t) TUN[b.dataset.t]?.();
        else if (b.dataset.ort) gehe(b.dataset.ort);
        else {
          const r = await tun("quitt", () => platineApi("POST", "fehler/quittieren", { nr: Number(b.dataset.quitt) }));
          if (r?.noch_aktiv?.length) toast(quittAntwort(r.noch_aktiv), true);
          nFehler = 0; takt.gleich();
        }
      });
      zeichnen();
      takt = takten(laden, 1000);
      window.addEventListener("pagehide", dienstAus);
    },
    zustand() { zeichnen(); },
    abbauen() { takt?.aus(); halten?.abbauen(); dienstAus(); window.removeEventListener("pagehide", dienstAus); document.body.classList.remove("hp-still"); el = null; },
  };
}
