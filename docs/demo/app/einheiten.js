// Einheiten nach Region (Einstellungen › Region): °C oder °F, bar oder psi. Umgerechnet wird nur die Anzeige, hier an einer
// Stelle; die API, die Regeln und alle gespeicherten Werte bleiben in °C und bar/mbar. Ohne Importe (in node prüfbar).
// Absolute Temperaturen rechnen ×9/5 + 32, Unterschiede (Absenkung, Abgleich, Anstieg, Raten) nur ×9/5.
const ABLAGE = "r58.einheiten";
const PSI_JE_BAR = 14.5038;
let T = "C", P = "bar";
try { [T, P] = (localStorage.getItem(ABLAGE) || "C,bar").split(","); } catch { /* ohne Speicher bis zur ersten Antwort °C */ }

/** Übernimmt die Wahl; true, wenn sich etwas geändert hat. */
export function einheitenSetzen(temperatur, druck) {
  const t = temperatur === "F" ? "F" : "C", p = druck === "psi" ? "psi" : "bar";
  if (t === T && p === P) return false;
  T = t; P = p;
  try { localStorage.setItem(ABLAGE, `${t},${p}`); } catch { /* egal */ }
  return true;
}
export const istF = () => T === "F";
export const istPsi = () => P === "psi";
export const einheit = () => istF() ? "°F" : "°C";
/** Kaufmännisch runden (wie das große Display: 96 °C = 205 °F). */
export const rund = (v, nk = 0) => Math.sign(v) * Math.round(Math.abs(v) * 10 ** nk + 1e-7) / 10 ** nk;
/** Absolute Temperatur aus °C in die Anzeige; in °F ganze Grad. */
export const tWert = c => c == null || !istF() ? c : rund(c * 9 / 5 + 32);
export const tZurueck = v => v == null || !istF() ? v : (v - 32) * 5 / 9;
/** Temperaturunterschied aus °C in die Anzeige (ungerundet, die Stellenzahl bestimmt die Anzeige). */
export const dWert = d => d == null || !istF() ? d : d * 9 / 5;
export const dZurueck = v => v == null || !istF() ? v : v * 5 / 9;
/** Nachkommastellen absoluter Werte. */
export const tStellen = nk => istF() ? 0 : nk;
export const dStellen = nk => istF() ? Math.min(nk, 1) : nk;
export const pWert = bar => bar == null || !istPsi() ? bar : bar * PSI_JE_BAR;
export const pZurueck = v => v == null || !istPsi() ? v : v / PSI_JE_BAR;
/** Druck aus mbar als Text: „1050 mbar“ oder „15,2 psi“. */
export const mbarText = m => istPsi() ? `${pWert(m / 1000).toFixed(1).replace(".", ",")} psi` : `${m} mbar`;
export const druckEinheit = () => istPsi() ? "psi" : "bar";

// ------------------------------------------------------------------ Fertige Sätze (vom ESP: Journal, Gründe, Fehlerhilfe)
const Z = "[-−]?\\d+(?:[.,]\\d+)?";   // das Journal schreibt Punkte, andere Sätze Kommas
// „93 °C“, „110 bis 126 °C“, „93,0 → 91,5 °C“, „97 > 93 °C“, „0,33 °C/s“
const STELLE = new RegExp(`(?:(${Z})(\\s?°C)?(\\s?(?:bis|–|→|>|/)\\s?(?:höchstens\\s)?))?(${Z})(\\s?)°C(/s|/min)?`, "g");
const VOR_UNTERSCHIED = /(?:±|Abweichung\s|um\s|Anstieg\s(?:<\s|unter\s|über\s)?|Z\s−\s|Soll\s−\s|Überschwingen\s)$/;
const NACH_UNTERSCHIED = /^\s(?:unter|darunter|darüber|tief|tiefer|höher|kühler|wärmer)(?![a-zäöü])/;
const zahlVon = s => Number(s.replace("−", "-").replace(",", "."));
const text = (v, nk) => v.toLocaleString("de-DE", { minimumFractionDigits: nk, maximumFractionDigits: nk }).replace("-", "−");
/** Ein Satz mit Temperaturen in der gewählten Einheit. In °C kommt er unverändert zurück. */
export function gradText(s) {
  if (!istF() || typeof s !== "string" || !s.includes("°C")) return s;
  const zuordnung = s.includes("richtig zugeordnet");   // dort sind es Erwärmungen, keine Temperaturen
  return s.replace(STELLE, (alles, a, aEinheit, mitte, b, luecke, je, ab, ganz) => {
    const unterschied = zuordnung || !!je || VOR_UNTERSCHIED.test(ganz.slice(0, ab)) || NACH_UNTERSCHIED.test(ganz.slice(ab + alles.length));
    const um = z => {
      if (!unterschied) return text(tWert(zahlVon(z)), 0);
      const nk = (z.split(/[.,]/)[1] || "").length, v = rund(dWert(zahlVon(z)), Math.max(nk, 1));
      return text(v, nk || (Number.isInteger(v) ? 0 : 1));
    };
    return `${a != null ? um(a) + (aEinheit ? aEinheit.replace("C", "F") : "") + mitte : ""}${um(b)}${luecke}°F${je || ""}`;
  }).replaceAll("°C", "°F");
}

/** Grenzwert aus dem Handbuch (Text, Zahl, Einheit getrennt): erst als Satz umrechnen, nur so ist „Anstieg unter 2 °C“ ein Unterschied. */
export const messText = w => gradText(`${w.text} ${w.wert} ${w.einheit}`).slice(w.text.length + 1).replace(" ", "\u00a0");
/** Tabellenzelle des Handbuchs („40 °C … 100 °C“); ob es Unterschiede sind, weiß der Aufrufer. */
export const zellenText = (s, unterschied) => !istF() ? s : String(s).replace(/(-?\d+(?:,\d+)?) °C/g, (_, z) => {
  const v = unterschied ? rund(dWert(zahlVon(z)), 1) : tWert(zahlVon(z));
  return `${text(v, Number.isInteger(v) ? 0 : 1)} °F`;
});
