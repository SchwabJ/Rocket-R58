// Shot-Ziel (von, bis, „zu lang ab“): das eine Ziel, das N rechnet und das alle Anzeigen lesen (Zustand, Block „shot_ziel“),
// und der Schritt mit − und + auf der Zielseite. Rein rechnend, ohne Seite und ohne Netz (Test: test_shot_ziel.py).
import { t } from "./sprache.js";
export const ZIEL_REGELN = ["shot.ziel_von_s", "shot.ziel_bis_s", "shot.warn_ab_s"];
export const ZIEL_NAMEN = [t("Ziel von"), t("Ziel bis"), t("Zu lang ab")];

/** Ein Schritt am Feld (0 von, 1 bis, 2 zu lang ab). ist: drei Werte, null = nicht gesetzt; bereich: je Feld [lo, hi].
 *  Stößt der Wert an einen Nachbarn, zieht er ihn um eine Sekunde mit, damit die Reihenfolge von < bis < „zu lang ab“ nie an
 *  einem einzelnen Tipp scheitert. Kommt dabei einer an seine Grenze, ist der Schritt gesperrt (neu null, grund als Text).
 *  mit: mitgezogene Felder. Dieselbe Regel hat das DWIN (nl_ziel_schritt im Kern). */
export function zielSchritt(ist, feld, richtung, bereich) {
  const zu = (i, grund) => ({ neu: null, mit: [], grund: grund ?? (richtung > 0 ? t("„{a}“ geht höchstens bis {b} s", { a: ZIEL_NAMEN[i], b: bereich[i][1] }) : t("„{a}“ geht frühestens ab {b} s", { a: ZIEL_NAMEN[i], b: bereich[i][0] })) });
  if (ist[feld] == null) return zu(feld, t("„{a}“ ist noch nicht festgelegt", { a: ZIEL_NAMEN[feld] }));
  const neu = [...ist], mit = [];
  const drin = i => neu[i] >= bereich[i][0] && neu[i] <= bereich[i][1];
  neu[feld] += richtung;
  if (!drin(feld)) return zu(feld);
  for (let i = feld + richtung, p = feld; i >= 0 && i < neu.length; i += richtung) {
    if (neu[i] == null) continue;
    if ((neu[i] - neu[p]) * richtung > 0) break;   // Abstand reicht, dahinter ändert sich nichts
    neu[i] = neu[p] + richtung;
    if (!drin(i)) return zu(i);
    mit.push(i);
    p = i;
  }
  return { neu, mit, grund: null };
}
/** Bilanz über Shots: im Ziel, gewertet (ohne von Hand weit vor dem Ziel beendete) und ob z für alle gewerteten galt. */
export function zielBilanz(shots, z) {
  const mit = shots.filter(b => b.bewertung);
  return { im: mit.filter(b => b.bewertung === "ziel").length, gewertet: mit.length, gilt: mit.every(b => b.bewertung === urteilJetzt(b.dauer_s, z)) };
}
/** „25–30 s“ eines Ziels aus dem Zustand. */
export const zielText = z => `${Number(z.von_s)}–${Number(z.bis_s)}\u00a0s`;
/** Bewertung wie nl_bewertung im Kern, nur für den laufenden Shot (fertige Shots tragen das Urteil von N). */
export function urteilJetzt(s, z) {
  if (!z || s == null) return null;
  s = Math.floor(s);   // ganze Sekunden wie die Displays
  return s < z.von_s ? "kurz" : s <= z.bis_s ? "ziel" : z.zu_lang_ab_s == null || s < z.zu_lang_ab_s ? "lang" : "warnung";
}
