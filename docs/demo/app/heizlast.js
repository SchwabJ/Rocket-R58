// Beide Heizungen zugleich (Hauptplatine ab 1.12, Einstellung heiz_summe_prozent): Die Platine kennt nur die höchste Summe
// beider Stellgrößen (100 bis 200 %, jede einzelne bis 100 %). Die App stellt und zeigt sie in Watt, mit den Leistungen aus
// den Regeln heizung.kaffee_w und heizung.dampf_w. Die Watt sind die Obergrenze jeder Aufteilung: die stärkere Heizung voll,
// die schwächere mit dem Rest. Kaffee geht in der Platine vor; bei stärkerer Dampfheizung bekommt der Dampf trotzdem bis
// 100 %, wenn der Kaffee weniger will. Ohne DOM, damit es sich prüfen lässt (werkzeuge/simulator/tests/test_heizlast.py).
export const NETZ_V = 230;
const SCHRITT_W = 50;

export const summeZuWatt = (summe, k, d) => Math.round(Math.max(k, d) + Math.min(k, d) * (summe - 100) / 100);
/** Größte ganze Prozentzahl, bei der höchstens watt fließen (abgerundet). */
export const wattZuSumme = (watt, k, d) => Math.min(200, Math.max(100, 100 + Math.floor((watt - Math.max(k, d)) * 100 / Math.min(k, d))));
/** Stellungen des Reglers: von der stärkeren Heizung allein in 50-W-Schritten bis zu beiden voll. */
export function stufen(k, d) {
  const aus = [];
  for (let w = Math.max(k, d); w < k + d; w += SCHRITT_W) aus.push(w);
  aus.push(k + d);
  return aus;
}
/** Stellung, die zur Summe in der Platine passt: die erste, unter der die gerechnete Last bleibt. */
export function stufeVon(summe, k, d) {
  const w = summeZuWatt(summe, k, d), s = stufen(k, d), i = s.findIndex(x => x >= w);
  return i < 0 ? s.length - 1 : i;
}
export const ampere = watt => watt / NETZ_V;
