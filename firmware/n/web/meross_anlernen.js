// Blatt „Steckdose anlernen“ auf der Seite Mühle: eine Meross-Steckdose ohne Konto einrichten. Alles macht der ESP (main/muehle_anlernen.c):
// Er verlässt dafür kurz das WLAN. Fehlgeschlagene Abfragen sind in dieser Zeit normal, das Ergebnis bleibt am ESP stehen.
import { esc, setHTML, api, toast } from "./app.js";
import { blatt, mitInfo, DREH, I } from "./ui.js";
import { muehleLaden } from "./muehle.js";
import { t as tr, kernText } from "./sprache.js";

const INFO = () => tr("Dafür brauchst du kein Meross-Konto und kein Internet. Der ESP wechselt etwa eine Minute in das WLAN der Steckdose, gibt ihr einen eigenen Schlüssel und dein WLAN und kommt zurück. So lange ist die App nicht erreichbar. Die Maschine regelt weiter, und die Steckdose schaltet dabei nicht.\nDas WLAN der Steckdose ist offen: Wer in diesem Moment in der Nähe mithört, könnte dein WLAN-Passwort lesen.\nDanach ist die Steckdose nicht mehr in der Meross-App und nicht mehr über das Meross-Plugin der Homebridge zu sehen. In Apple Home erscheint sie als „Mühle“ über die Rocket.\nZurück geht es jederzeit: Steckdose mit derselben Taste zurücksetzen und in der Meross-App einrichten.\nIhre LED kann dauernd grün blinken, weil sie den Server von Meross sucht. Schalten lässt sie sich trotzdem.");

const FEHLER = {
  keine_dose: () => tr("Keine Steckdose gefunden. Blinkt sie gelb und grün?"),
  belegt: () => tr("Gerade nicht möglich. Erst Bezug oder Update beenden."),
  wlan: () => tr("Der ESP muss dafür in deinem WLAN sein."),
  verbinden: () => tr("Der ESP kam nicht in das WLAN der Steckdose. Bitte näher heran und noch einmal."),
  dose: () => tr("Die Steckdose antwortet nicht. Bitte noch einmal."),
  kann_nicht: () => tr("Diese Steckdose lässt sich so nicht anlernen."),
  wlan_fehlt: () => tr("Die Steckdose sieht dein WLAN nicht. Sie braucht 2,4 GHz und guten Empfang."),
  abgelehnt: () => tr("Die Steckdose hat die Einrichtung abgelehnt. Bitte zurücksetzen und noch einmal."),
  frist: () => tr("Es hat zu lange gedauert. Bitte noch einmal."),
  heim: () => tr("Der ESP war nicht rechtzeitig zurück in deinem WLAN. Bitte noch einmal suchen."),
  nicht_gefunden: () => tr("Eingerichtet, aber im WLAN nicht zu finden. Leuchtet die Steckdose?"),
  wieder_offen: () => tr("Die Steckdose kam nicht in dein WLAN. Bitte noch einmal."),
  schluessel: () => tr("Die Steckdose hat den neuen Schlüssel nicht übernommen. Bitte zurücksetzen und noch einmal."),
  speicher: () => tr("Gerade zu wenig Speicher. Bitte gleich noch einmal."),
  eingabe: () => tr("Der Name beginnt mit Meross_."),
  abgebrochen: () => tr("Unterbrochen. Bitte noch einmal."),
  verbindung: () => tr("Keine Verbindung zum Gerät."),
};
const SUCHBAR = ["heim", "nicht_gefunden", "abgebrochen"];   // dafür lohnt „noch einmal suchen“ ohne neues Anlernen
const LAEUFT = ["sucht", "gleich", "dort", "zurueck", "findet"];
const FORT_MS = 5 * 60 * 1000;                               // so lange gilt „nicht erreichbar“ als normal
const schlaf = ms => new Promise(r => setTimeout(r, ms));
const uhr = s => `${Math.floor(s / 60)}:${String(s % 60).padStart(2, "0")}`;

/** gewaehlt() nach dem Anlernen, vonHand() = lieber den Schlüssel eintippen. */
export function merossAnlernen({ gewaehlt, vonHand }) {
  let schritt = "bereit", netze = [], weg = false, fehler = "", vorgemerkt = false, name = false, bis = 0;
  const b = blatt(`<div class="blatt-kopf"><button type="button" data-b="zu" style="justify-self:start">${tr("Schließen")}</button>
      <span class="blatt-titel">${mitInfo("Meross", INFO(), tr("Steckdose anlernen"))}</span><span class="blatt-platz"></span></div>
    <div data-k="inhalt"></div><p class="hinweis" role="alert"></p><div class="wlan-knoepfe" data-k="knoepfe"></div>`, async (aktion, _b, z) => {
    if (aktion === "zu") { schliessen(); return false; }
    if (aktion === "hand") { schliessen(); vonHand(); return false; }
    if (aktion === "name") { name = true; zeichnen(); q("#ma-netz").focus(); }
    if (aktion === "start") {
      const n = q("#ma-netz")?.value.trim();
      if (name && !n) fehlerZeigen("eingabe");
      else starten(n ? { aktion: "anlernen", netz: n } : { aktion: "anlernen" });
    }
    if (aktion === "netz") starten({ aktion: "anlernen", netz: z.dataset.netz });
    if (aktion === "suchen") starten({ aktion: "anlernen_suchen" });
    return !weg;
  });
  const q = s => b.querySelector(s), k = n => q(`[data-k="${n}"]`);
  const lebt = () => { if (!weg && !b.isConnected) schliessen(); return !weg; };

  function schliessen() {
    if (weg) return;
    weg = true;
    clearInterval(takt);
    // Solange der ESP noch nicht fort ist, bricht er ab. Danach bringt er es zu Ende, die Seite Mühle zeigt das Ergebnis
    if (schritt !== "bereit" || fehler) api("/api/v1/muehle", { methode: "POST", koerper: { aktion: "anlernen_abbrechen" } }).catch(() => { /* gerade fort */ });
    b.remove();
  }
  function fehlerZeigen(code) { schritt = "bereit"; fehler = code; zeichnen(); }

  function zeile(text, stand, sub = "") {   // stand: 0 kommt noch, 1 läuft, 2 fertig
    return `<div class="zeile"><span class="links"><span class="titel${stand ? "" : " leise"}">${text}</span>${sub ? `<span class="sub">${sub}</span>` : ""}</span><span class="r kupfer">${stand === 1 ? DREH : stand === 2 ? "✓" : ""}</span></div>`;
  }
  function verlauf() {
    const i = schritt === "sucht" ? 0 : schritt === "findet" ? 2 : 1;
    const rest = Math.max(0, Math.ceil((bis - Date.now()) / 1000));
    const zeit = rest ? tr("höchstens noch {zeit}", { zeit: uhr(rest) }) : "";
    return `<div class="liste">${zeile(tr("Steckdose suchen"), i ? 2 : 1)}
      ${zeile(tr("Einrichten"), i > 1 ? 2 : i, i === 1 ? `${tr("ESP kurz nicht erreichbar")}${zeit ? `<br>${zeit}` : ""}` : "")}
      ${zeile(tr("Im WLAN finden"), i === 2 ? 1 : 0, i === 2 ? zeit : "")}</div>`;
  }
  function zeichnen() {
    if (!lebt()) return;
    const laeuft = LAEUFT.includes(schritt);
    q(".hinweis").textContent = fehler ? (FEHLER[fehler] || FEHLER.dose)() : "";
    if (laeuft) setHTML(k("inhalt"), verlauf());
    else if (schritt === "wahl") setHTML(k("inhalt"), `<h2>${tr("Welche ist die Mühle?")}</h2><div class="liste">${netze.map(n =>
      `<button type="button" class="zeile tipp wlan-netz" data-b="netz" data-netz="${esc(n)}"><span class="links"><span class="titel">${esc(n)}</span></span><span class="r">${I.chev}</span></button>`).join("")}</div>`);
    else setHTML(k("inhalt"), `<div class="liste"><div class="zeile"><span class="links"><span class="titel">${tr("Taste an der Steckdose halten, bis sie gelb und grün blinkt")}</span><span class="sub">${tr("etwa 5 bis 10 Sekunden")}</span></span></div>
      ${name ? `<label class="zeile wlan-feld"><span class="titel">${tr("Name")}</span><input id="ma-netz" type="text" autocomplete="off" autocapitalize="off" autocorrect="off" spellcheck="false" maxlength="32" placeholder="Meross_SW_…"></label>` : ""}</div>`);
    const neu = SUCHBAR.includes(fehler) && vorgemerkt;
    setHTML(k("knoepfe"), schritt !== "bereit" ? "" : `${neu ? `<button type="button" class="knopf haupt" data-b="suchen">${tr("Noch einmal suchen")}</button>
      <button type="button" class="wlan-textknopf" data-b="start">${tr("Neu anlernen")}</button>` : `<button type="button" class="knopf haupt" data-b="start">${tr("Steckdose anlernen")}</button>`}
      ${fehler === "keine_dose" && !name ? `<button type="button" class="wlan-textknopf" data-b="name">${tr("Name des WLANs eingeben")}</button>` : ""}
      ${neu ? "" : `<button type="button" class="wlan-textknopf" data-b="hand">${tr("Schlüssel von Hand eingeben")}</button>`}`);
  }

  async function starten(koerper) {
    if (LAEUFT.includes(schritt)) return;
    document.activeElement?.blur?.();
    schritt = koerper.aktion === "anlernen" ? "sucht" : "findet";
    fehler = ""; bis = 0; zeichnen();
    try { await api("/api/v1/muehle", { methode: "POST", koerper }); }
    catch (e) {
      if (!lebt()) return;
      if (e.status === 401) { schritt = "bereit"; schliessen(); return; }   // Kennwort der App nötig: das Blatt dafür zeigt app.js
      const code = e.daten?.code;
      if (code !== "laeuft") {
        fehlerZeigen(!e.status ? "verbindung" : FEHLER[code] ? code : "dose");
        if (e.status && !FEHLER[code]) q(".hinweis").textContent = kernText(e.daten?.fehler) || "";
        return;
      }
    }
    await verfolgen();
  }

  async function verfolgen() {
    let zuletzt = Date.now();
    while (lebt()) {
      await schlaf(800);
      const s = await muehleLaden();
      if (!lebt()) return;
      if (!s) {
        if (Date.now() - zuletzt > FORT_MS) { fehlerZeigen("verbindung"); return; }
        if (schritt === "gleich" || schritt === "sucht") schritt = "dort";
        zeichnen();
        continue;
      }
      zuletzt = Date.now();
      const a = s.anlernen;
      vorgemerkt = !!a?.vorgemerkt;
      if (a?.zustand === "fertig") {
        toast(tr("Steckdose angelernt"));
        schliessen();
        gewaehlt(s);
        return;
      }
      if (a?.zustand === "wahl") { schritt = "wahl"; netze = a.netze || []; zeichnen(); return; }
      if (!LAEUFT.includes(a?.zustand)) { fehlerZeigen(a?.fehler || "abgebrochen"); return; }   // „aus“: Der ESP ist neu gestartet
      schritt = a.zustand;
      if (a.rest_s) bis = Date.now() + a.rest_s * 1000;
      zeichnen();
    }
  }

  const takt = setInterval(() => { if (LAEUFT.includes(schritt)) zeichnen(); }, 1000);
  zeichnen();
  // Läuft schon eines (Blatt zwischendurch geschlossen) oder wartet noch eine Vormerkung?
  muehleLaden().then(s => {
    if (!s?.anlernen || !lebt() || schritt !== "bereit") return;
    vorgemerkt = s.anlernen.vorgemerkt;
    if (LAEUFT.includes(s.anlernen.zustand)) { schritt = s.anlernen.zustand; if (s.anlernen.rest_s) bis = Date.now() + s.anlernen.rest_s * 1000; zeichnen(); verfolgen(); }
    else if (s.anlernen.zustand === "fehler" && !fehler) fehlerZeigen(s.anlernen.fehler);
    else if (vorgemerkt && !fehler) fehlerZeigen("nicht_gefunden");
  });
}
