// Seite „Handbuch“ (Einstellungen › Sichern und Handbuch): durchsuchbares Nachschlagewerk zu Einstellungen, Fehlern, Einrichtung,
// Steckern, Pins und Sicherheitsgrenzen, dazu die Anleitung und eine anklickbare Platinenskizze. Alles kommt aus daten/handbuch.json
// und daten/platine.svg (erzeugt aus docs/handbuch.md, rr_einst.h, pins.md und der Platinendatei), beides wird erst hier geladen.
// Auf der Originalplatine mit eigener Software: nur Kapitel 12 und die Einstellungen, die sie kennt; Fehler stehen auf #/fehler.
// Adressen: #/handbuch (Übersicht), ?s=<Abschnitt>, ?e=<Eintrag>, z. B. ?e=einst-soll_kaffee, fehler-F06, schritt-3, stecker-X1, pin-NTC1.
import { messText, zellenText } from "../einheiten.js";
import { esc, setHTML } from "../app.js";
import { I, kopfInfo } from "../ui.js";
import { regelSeite, originalDa, einstTitel, einstLink, einstLaden, einstText, einstKennt, EINST, regel, SCHRITT } from "../regel.js";
import { hbDaten, hbLink, txt, md } from "../hb.js";

const ABSCHNITTE = [["anleitung", "Anleitung"], ["einst", "Einstellungen"], ["fehler", "Fehler"], ["schritte", "Einrichtung"], ["ereignisse", "Ereignisse"],
  ["stecker", "Stecker"], ["pins", "Pins des Regelrechners"], ["grenzen", "Sicherheitsgrenzen"], ["platine", "Platine"], ["verkabelung", "Verkabelung"]];
const ORIGINAL = ["anleitung", "einst"];   // Abschnitte auf der Originalplatine
const abschnitte = () => originalDa() ? ABSCHNITTE.filter(a => ORIGINAL.includes(a[0])) : ABSCHNITTE;
const VON_PRAEFIX = { kap: "anleitung", einst: "einst", fehler: "fehler", schritt: "schritte", ereignis: "ereignisse", stecker: "stecker", pin: "pins", grenzen: "grenzen", platine: "platine", verkabelung: "verkabelung" };
const abschnittVon = id => VON_PRAEFIX[id.split("-")[0]] || "anleitung";
const link = (id, t, sub) => `<a class="zeile tipp" href="#/handbuch?e=${encodeURIComponent(id)}"><span class="links"><span class="titel">${esc(t)}</span>${sub ? `<span class="sub">${esc(sub)}</span>` : ""}</span><span class="r">${I.chev}</span></a>`;
const kurz = (s, n = 90) => { s = (s || "").replace(/[`*]/g, ""); return s.length > n ? s.slice(0, n - 1).trimEnd() + "…" : s; };
/** Erste Textzeile eines Kapitels (ohne Überschriften, Tabellen, Aufzählungszeichen) als Vorschau. */
const ersterSatz = t => ((t || "").split("\n").find(z => /^[-*\d.\s]*[A-ZÄÖÜ„]/.test(z) && !/^\s*[|#<]/.test(z)) || "").replace(/^[-*\d.\s]+/, "");
const feld = (titel, inhalt) => inhalt ? `<div class="hb-feld"><b>${esc(titel)}</b><div>${inhalt}</div></div>` : "";
const verweise = (liste, id, text) => liste.length ? liste.map(x => hbLink(id(x), text ? text(x) : x)).join(", ") : "";

export const info = "Das Handbuch erklärt jede Einstellung, jeden Fehler, jeden Einrichtungsschritt und den Anschluss der Platine.\nOben suchen oder einen Abschnitt wählen. Überall in der Oberfläche führt das kleine Buch-Zeichen zum passenden Eintrag.";

/** Eintrag und Abschnitt aus der Adresse. Eingaben von außen: s nur aus der Liste der Abschnitte, e nur als Schlüssel zum
    Nachschlagen (nie ausgegeben). */
function stelle() {
  const q = new URLSearchParams(location.hash.split("?")[1] || ""), e = q.get("e"), sq = q.get("s");
  return { e, s: abschnitte().some(a => a[0] === sq) ? sq : e ? abschnittVon(e) : "" };
}
/** Rückweg am Seitenkopf (app.js): vom Eintrag in seinen Abschnitt, vom Abschnitt in die Übersicht, von dort wie jede Seite. */
export function zurueck() {
  const { e, s } = stelle(), einzeln = ["grenzen", "platine", "verkabelung"].includes(s);
  if (e && !einzeln) return { href: `#/handbuch?s=${s}`, titel: Object.fromEntries(ABSCHNITTE)[s] };
  return s ? { href: "#/handbuch", titel: "Handbuch" } : null;
}

export default function seite() { return regelSeite(innen); }

function innen() {
  let el, d = null, svg = null, plan = null, suche = "";

  /** Einstellungen, die die Originalplatine kennt (die übrigen liefert die API ohne Wert). */
  const bekannt = () => d.einstellungen.filter(e => einstKennt(e.name));

  function eintraege() {
    const l = [];
    if (originalDa()) {
      for (const k of d.original.kapitel) l.push({ id: "kap-" + k.nr, abs: "anleitung", titel: k.titel, sub: kurz(ersterSatz(k.text), 80), text: k.text });
      for (const e of bekannt()) l.push({ id: "einst-" + e.name, abs: "einst", titel: einstTitel(e.name), sub: e.name, text: `${e.name} ${e.original || e.bewirkt} ${e.gruppe}` });
      return l;
    }
    for (const k of d.kapitel) l.push({ id: "kap-" + k.nr, abs: "anleitung", titel: `${k.nr}. ${k.titel}`, sub: kurz(ersterSatz(k.text), 80), text: k.text });
    for (const e of d.einstellungen) l.push({ id: "einst-" + e.name, abs: "einst", titel: einstTitel(e.name), sub: e.name, text: `${e.name} ${e.bewirkt} ${e.wechsel} ${e.gruppe}` });
    for (const f of d.fehler) l.push({ id: "fehler-" + f.nr, abs: "fehler", titel: `${f.nr} ${f.text}`, sub: kurz(f.ausloeser), text: `${f.nr} ${f.text} ${f.ausloeser} ${f.reaktion} ${f.tun}` });
    for (const s of d.schritte) l.push({ id: "schritt-" + s.nr, abs: "schritte", titel: `${s.nr} · ${s.name}`, sub: kurz(s.tun), text: `${s.name} ${s.tun} ${s.gelingt}` });
    for (const x of d.ereignisse) l.push({ id: "ereignis-" + x.nr, abs: "ereignisse", titel: `${x.nr} · ${x.name}`, sub: kurz(x.bedeutung), text: `${x.name} ${x.bedeutung}` });
    for (const s of d.stecker) l.push({ id: "stecker-" + s.ref, abs: "stecker", titel: `${s.ref} ${s.name}`, sub: s.spannung, text: `${s.ref} ${s.name} ${s.angeschlossen} ${s.pole.map(p => p.netz).join(" ")}` });
    for (const p of d.pins) l.push({ id: "pin-" + p.signal, abs: "pins", titel: p.signal, sub: `${p.portpin} · ${kurz(p.funktion, 60)}`, text: `${p.signal} ${p.portpin} ${p.funktion}` });
    l.push({ id: "grenzen", abs: "grenzen", titel: "Feste Grenzen der Wächter", sub: "F04 bis F23", text: d.grenzen.map(g => `${g.fehler} ${g.titel}`).join(" ") + " " + d.texte.sicher });
    l.push({ id: "platine", abs: "platine", titel: "Platinenskizze", sub: "Stecker anklicken", text: "platine skizze stecker oben unten 230 V 5 V" });
    l.push({ id: "verkabelung", abs: "verkabelung", titel: "Verkabelungsplan", sub: "alle Leitungen, Stecker anklicken", text: "verkabelung plan leitungen kabel" });
    return l;
  }

  function detail(id) {
    const [art, ...r] = id.split("-"), k = r.join("-");
    if (originalDa()) {
      if (art === "kap") { const x = d.original.kapitel.find(c => String(c.nr) === k); return x && `<h2>${esc(x.titel)}</h2><div class="karte">${md(x.text)}</div>`; }
      return art === "einst" ? einstOriginal(bekannt().find(e => e.name === k)) : null;
    }
    if (art === "kap") { const x = d.kapitel.find(c => String(c.nr) === k); return x && `<h2>${esc(x.titel)}</h2><div class="karte">${md(x.text)}</div>`; }
    if (art === "einst") return einst(d.einstellungen.find(e => e.name === k));
    if (art === "fehler") return fehler(d.fehler.find(f => f.nr === k));
    if (art === "schritt") return schritt(d.schritte.find(s => String(s.nr) === k));
    if (art === "ereignis") { const x = d.ereignisse.find(e => String(e.nr) === k); return x && `<h2>Ereignis ${x.nr}</h2><div class="karte"><p class="kartentitel">${esc(x.name)}</p>${feld("Bedeutung", txt(x.bedeutung))}</div>`; }
    if (art === "stecker") return stecker(d.stecker.find(s => s.ref === k));
    if (art === "pin") return pin(d.pins.find(p => p.signal === k));
    if (id === "grenzen") return grenzen();
    if (id === "platine") return platine();
    if (id === "verkabelung") return verkabelung();
    return null;
  }
  // Grenzen und Werkswert kommen von der Platine selbst, sie weichen von der Ersatzplatine ab
  const einstOriginal = e => {
    if (!e) return null;
    const w = EINST.map[e.name], lk = einstLink(e.name);
    return `<h2>Einstellung</h2><div class="karte"><p class="kartentitel">${esc(einstTitel(e.name))}</p><p class="kartenunter"><code>${esc(e.name)}</code></p>
      ${feld("Wirkung", txt(e.original || e.bewirkt))}
      ${feld("Bereich", `${esc(einstText(e.name, w.min))} bis ${esc(einstText(e.name, w.max))}`)}${feld("Werkswert", esc(einstText(e.name, w.werk)))}
      ${feld("Änderbar", e.sicher ? "nur im Standby" : "jederzeit")}
      ${lk ? `<div class="knopfreihe" style="margin-top:12px"><a class="knopf klein" href="${lk}">Zur Einstellung</a></div>` : ""}</div>`;
  };
  const einst = e => {
    if (!e) return null;
    const lk = einstLink(e.name);
    return `<h2>Einstellung</h2><div class="karte"><p class="kartentitel">${esc(einstTitel(e.name))}</p><p class="kartenunter"><code>${esc(e.name)}</code> · ${esc(e.gruppe)}</p>
      ${feld("Wirkung", txt(e.bewirkt))}${feld("Wechselwirkung", txt(e.wechsel))}
      ${feld("Bereich", esc(zellenText(e.bereich, /^(eco_absenkung|offset_)/.test(e.name)) + (e.einheit ? "  (" + e.einheit + ")" : "")))}${feld("Werkswert", esc(zellenText(e.werk_text, /^(eco_absenkung|offset_)/.test(e.name))))}
      ${feld("Änderbar", e.sicher ? "nur im Standby (sicherheitsrelevant, der Regelrechner lehnt sonst ab)" : "jederzeit")}
      ${feld("Signale", verweise(e.signale, x => "pin-" + x))}${feld("Stecker", verweise(e.stecker, x => "stecker-" + x))}
      ${lk ? `<div class="knopfreihe" style="margin-top:12px"><a class="knopf klein" href="${lk}">Zur Einstellung</a></div>` : ""}</div>`;
  };
  const fehler = f => {
    if (!f) return null;
    const g = d.grenzen.filter(x => x.fehler.split("/").includes(f.nr) || x.fehler.includes(f.nr));
    const jetzt = (regel()?.fehler || []).some(x => "F" + String(x.nr).padStart(2, "0") === f.nr);
    return `<h2>Fehler</h2><div class="karte"><p class="kartentitel">${f.nr} · ${esc(f.text)}</p><p class="kartenunter">${jetzt ? "steht gerade an" : "liegt gerade nicht vor"}</p>
      ${feld("Auslöser", txt(f.ausloeser))}
      ${g.length ? feld("Feste Grenzwerte", g.map(x => x.werte.map(w => `${esc(w.text)} ${esc(messText(w))}`).join(" · ")).join("<br>") + ` · ${hbLink("grenzen", "alle Grenzen")}`) : ""}
      ${feld("Reaktion der Maschine", txt(f.reaktion))}${feld("Was tun", txt(f.tun))}${feld("Quittieren", txt(f.quittieren))}</div>`;
  };
  const schritt = s => s && `<h2>Einrichtungsschritt</h2><div class="karte"><p class="kartentitel">${s.nr} · ${esc(s.name)}</p>
      ${feld("Was du tust", txt(s.tun))}${feld("Gelingt, wenn", txt(s.gelingt))}
      ${feld("Einstellungen", verweise(s.einstellungen, x => "einst-" + x, einstTitel))}${feld("Signale", verweise(s.signale, x => "pin-" + x))}
      <div class="knopfreihe" style="margin-top:12px"><a class="knopf klein" href="#/einrichtung">Zur Einrichtung</a></div></div>`;
  const stecker = s => s && `<h2>Stecker</h2><div class="karte"><p class="kartentitel">${esc(s.ref)} · ${esc(s.name)}</p>
      <p class="kartenunter">${s.spannung === "230 V" ? "230 V, nur stromlos stecken" : "Kleinspannung"} · Lage ${s.x.toLocaleString("de-DE")} mm von links, ${s.y.toLocaleString("de-DE")} mm von oben${s.unten ? " (Unterseite)" : ""}</p>
      ${feld("Angeschlossen", txt(s.angeschlossen))}${feld("Hinweis", txt(s.hinweis))}
      <div class="tabelle-rolle"><table class="hb-tabelle"><thead><tr><th>Pol</th><th>Netz</th><th>Signal am Regelrechner</th><th>Spannung</th></tr></thead><tbody>${
        s.pole.map(p => `<tr><td>${esc(p.pol)}</td><td>${esc(p.netz)}</td><td>${p.signale.length ? verweise(p.signale, x => "pin-" + x) : "–"}</td><td>${esc(p.spannung)}</td></tr>`).join("")}</tbody></table></div>
      ${feld("Einstellungen", verweise(s.einstellungen, x => "einst-" + x, einstTitel))}
      <div class="knopfreihe" style="margin-top:12px"><a class="knopf klein" href="#/handbuch?e=platine&h=${encodeURIComponent(s.ref)}">Auf der Platine zeigen</a></div></div>`;
  const pin = p => p && `<h2>Pin des Regelrechners</h2><div class="karte"><p class="kartentitel">${esc(p.signal)}</p><p class="kartenunter">STM32G071 · Pin ${esc(p.pin)} · ${esc(p.portpin)}</p>
      ${feld("Funktion", txt(p.funktion))}${feld("Richtung", esc(p.richtung))}${feld("Pegel und Grenzen", txt(p.pegel))}${feld("Zustand beim Reset", txt(p.reset))}
      ${feld("Stecker", verweise(p.stecker, x => "stecker-" + x.split(":")[0], x => x.replace(":", " Pol ")))}
      ${feld("Einstellungen", verweise(p.einstellungen, x => "einst-" + x, einstTitel))}${feld("Einrichtungsschritte", verweise(p.schritte, x => "schritt-" + x, x => `${x} · ${SCHRITT[x] || ""}`))}
      ${feld("Quelle", esc(p.quelle))}
      <div class="knopfreihe" style="margin-top:12px"><a class="knopf klein" href="#/anschluesse">Live auf der Seite Anschlüsse</a></div></div>`;
  const grenzen = () => `${kopfInfo("Feste Grenzen der Wächter", `Die Werte stehen im Quelltext des Regelrechners (${[...new Set(d.grenzen.map(g => g.quelle))].join(", ")}) und werden daraus gelesen.`)}<div class="karte">${md(d.texte.sicher)}</div>
      <div class="liste" style="margin-top:12px">${d.grenzen.map(g => `<div class="zeile"><span class="links"><span class="titel">${g.fehler.split("/").map(n => hbLink("fehler-" + n, n)).join("/")} · ${esc(g.titel)}</span>
        <span class="sub">${g.werte.map(w => `${esc(w.text)} ${esc(messText(w))}`).join(" · ")}</span></span></div>`).join("")}</div>`;
  const platine = () => {
    const h = (/[?&]h=([A-Z0-9]+)/.exec(location.hash) || [])[1];
    let s = svg || "";
    if (h) s = s.replace(`data-ref="${h}"`, `data-ref="${h}" data-hl="1"`);
    return `${kopfInfo("Platinenskizze", "Oben sitzen die Stecker mit Kleinspannung (5 V und weniger), unten der Netzstecker X1 mit 230 V (orange).\nStecker antippen öffnet den Eintrag.")}<div class="karte"><div class="platine" id="platine">${s}</div></div>`;
  };

  // Verkabelungsplan (hardware/ersatzplatine/werkzeuge/verkabelung.py, über handbuch_bauen.py nach daten/verkabelung.svg kopiert):
  // wird erst beim Öffnen geladen; als Vorschau eingebettet, zum Lesen in voller Größe in einem eigenen Tab.
  const verkabelung = () => `${kopfInfo("Verkabelungsplan", "Vollständiger Plan aller Leitungen, Pin für Pin, mit Netzklemme X25 und Netzschalter.\n„Am Gerät prüfen“ heißt: noch ungeprüft, vor dem Anschließen nachsehen.")}<div class="karte">${plan ? `<div class="platine" id="verkabelung">${plan}</div>
      <p class="kartenunter" style="margin-top:12px">Arbeiten nur spannungsfrei, Netzstecker ziehen: X25 Pol 1 führt Netz-L auch bei ausgeschaltetem Netzschalter.</p>
      <p style="margin-top:8px"><a class="knopf haupt" href="daten/verkabelung.svg" target="_blank" rel="noopener">Plan groß öffnen</a></p>
      <p style="margin-top:8px"><a class="knopf" href="#/handbuch?s=stecker">Stecker im Handbuch</a></p>` : `<p class="lesetext">Der Verkabelungsplan liegt noch nicht vor.</p>`}</div>`;

  function ergebnisse() {
    const w = suche.toLowerCase().split(/\s+/).filter(Boolean);
    const l = eintraege().filter(x => w.every(t => (x.titel + " " + x.sub + " " + x.text).toLowerCase().includes(t))).slice(0, 60);
    const name = Object.fromEntries(ABSCHNITTE);
    return l.length ? `<div class="liste">${l.map(x => link(x.id, x.titel, `${name[x.abs]}${x.sub ? " · " + x.sub : ""}`)).join("")}</div>` : `<div class="karte"><p class="lesetext">Dazu gibt es keinen Eintrag.</p></div>`;
  }

  function zeichnen() {
    if (!el || !d) return;
    const { e, s } = stelle();
    const gliederung = `<div class="liste">${abschnitte().map(([id, t]) => `<a class="zeile tipp${id === s ? " gewaehlt" : ""}" href="#/handbuch?s=${encodeURIComponent(id)}"><span class="links"><span class="titel">${esc(t)}</span></span><span class="r">${I.chev}</span></a>`).join("")}</div>`;
    let inhalt = "";
    if (e) inhalt = detail(e) || `<div class="karte"><p class="lesetext">Diesen Eintrag gibt es nicht.</p></div>`;
    else if (s === "platine") inhalt = platine();
    else if (s === "verkabelung") inhalt = verkabelung();
    else if (s === "grenzen") inhalt = grenzen();
    else if (s) inhalt = `<h2>${esc(Object.fromEntries(ABSCHNITTE)[s] || "")}</h2><div class="liste">${eintraege().filter(x => x.abs === s).map(x => link(x.id, x.titel, x.sub)).join("")}</div>`;
    setHTML(el, `<div class="hb-suche"><input type="search" id="hb-suche" placeholder="Im Handbuch suchen" aria-label="Im Handbuch suchen" value="${esc(suche)}" autocomplete="off"></div>
      <div id="hb-ergebnis">${suche ? ergebnisse() : ""}</div>
      <div class="zwei" id="hb-inhalt" ${suche ? "hidden" : ""}><div class="hb-gliederung${s ? " nur-breit" : ""}">${gliederung}</div><div>${inhalt}</div></div>`);   // schmal: Übersicht oder Abschnitt, nicht beides untereinander
    el._html = null;   // Eingabefeld behält seinen Fokus nur, wenn nicht neu gesetzt wird (siehe suchen)
  }

  function suchen(v) {
    suche = v.trim();
    const erg = el.querySelector("#hb-ergebnis"), inh = el.querySelector("#hb-inhalt");
    erg.innerHTML = suche ? ergebnisse() : "";
    inh.hidden = !!suche;
  }

  return {
    async aufbauen(e) {
      el = e;
      el.innerHTML = `<p class="lesetext leise">Handbuch wird geladen …</p>`;
      try { d = await hbDaten(); } catch { el.innerHTML = `<div class="karte"><p class="lesetext">Das Handbuch ließ sich nicht laden.</p></div>`; return; }
      if (originalDa()) await einstLaden();
      if (/[?&]s=platine|[?&]e=platine/.test(location.hash)) { try { svg = await (await fetch("daten/platine.svg")).text(); } catch { svg = ""; } }
      if (/[?&](s|e)=verkabelung/.test(location.hash)) { try { const r = await fetch("daten/verkabelung.svg"); plan = r.ok ? await r.text() : ""; } catch { plan = ""; } }
      el.addEventListener("input", ev => { if (ev.target.id === "hb-suche") suchen(ev.target.value); });
      el.addEventListener("click", ev => {
        const g = ev.target.closest("[data-ref]");
        if (g) location.hash = `#/handbuch?e=stecker-${encodeURIComponent(g.dataset.ref)}`;
      });
      el.addEventListener("keydown", ev => {
        const g = ev.target.closest?.("[data-ref]");
        if (g && (ev.key === "Enter" || ev.key === " ")) { ev.preventDefault(); location.hash = `#/handbuch?e=stecker-${encodeURIComponent(g.dataset.ref)}`; }
      });
      zeichnen();
    },
    zustand() { /* Inhalt ist statisch */ },
  };
}
