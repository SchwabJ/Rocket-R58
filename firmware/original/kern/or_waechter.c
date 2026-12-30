// Wächter. Grenzwerte aus firmware/regel/kern/rk_kern.c, Fundstelle je Zeile; was abweicht, ist begründet und in der
// LIESMICH als „abgeleitet“ geführt. Jeder verriegelte Fehler schaltet alles aus (or_kern.c).
//
// Welche Fehler (rr_fehler_t) es auf der Originalplatine gibt:
//   verriegelnd   F01/F02 Fühler, F04/F05 Übertemperatur, F06/F07 kein Anstieg, F08/F09 trocken, F10/F11 SSR klebt, F12 Füllzeit
//                 (Seite 54, or_kern.c), F13 Kesselsonde (nur im Betrieb), F14 Leck (nur mit Lecksensor bei Festwasser, auch im Standby), F20 Neustart durch Watchdog oder Unterspannung (or_init),
//                 F22 Einstellungen (or_einst.c). Quittieren geht erst, wenn die Ursache weg ist, danach bleibt die Maschine in Standby.
//   nur Hinweis   F19 Tank leer (Pumpe gesperrt), F25 Pumpenpause oder hängender Hebel: Kaffee heizt weiter.
//   F21           Einrichtung offen: keine Last, Seite 60, nichts zu quittieren.
// Unmöglich, weil die Platine nichts dafür misst (docs/originalplatine): F03 kein dritter Fühler, F15 keine
// zentrale Lastfreigabe, F16 kein Fühler auf der Platine, F17/F18/F23 keine Strommessung und keine eFuse, F26/F27 kein Hauptrelais.
// F24 Selbsttest: Das Programm prüfen Lader und HAL. Stimmt die Prüfsumme nicht, läuft dieser Kern gar nicht oder die HAL startet den
// Chip neu; danach steht F20 an und der Grund in RR_DIAG (or_hd.grund).
#include "or_intern.h"

#define NTC_FENSTER 5             // F01/F02: 0,5 s ungültig (F_NTC_MS)
#define UEBERTEMP_ZURUECK 500     // Quittung erst 5 K darunter (waechter())
#define ANSTIEG_STELL 80          // F06/F07: ≥ 80 % (F_ANSTIEG_STELL)
#define ANSTIEG_S 120             // F06/F07 (F_ANSTIEG_MS) bei voller Leistung; im Wechsel mit halber Leistung doppelt so lang
#define ANSTIEG_K 200             // F06/F07: 2,0 K (F_ANSTIEG_K)
// F08/F09: So viel darf der Fühler dem dreifachen Anstieg vorauseilen. Gemessen an der Maschine: Der volle Kessel wird neben der Heizung
// erst nach 8 s wärmer, dann bis 1,4 K/s, gemischt bleiben 0,55 K/s. 5 s über der Schwelle (F_SCHNELL_MS) war darum ein Fehlalarm
#define SCHNELL_VOR 1000          // 10 K
#define SCHNELL_SPRUNG 200        // 2 K: Mehr zählt je Sekunde nicht. Ein Wackelkontakt springt, ein leerer Kessel steigt länger als 5 s
#define KLEBT_TOT_S 30            // F10/F11 abgeleitet: Nachlaufen der Heizung nach dem Abschalten abwarten
#define KLEBT_S 20                // F10/F11 (F_KLEBT_MS)
#define SONDE_DS 100              // F13: 10 s unbekannt (F_SONDE_MS)
#define LECK_DS 30                // F14: 3 s nass, ein Spritzer zählt nicht (abgeleitet)
// K3, N10: Heizen wirkt nicht. Maß ist die Wärme (Summe der Stellgrößen), denn davon hängt ab, wie heiß ein Kessel wird, dessen Fühler
// sich gelöst hat. 100 % × s sind am Kaffeekessel 0,33 bis 0,66 K, am Dampfkessel 0,16 bis 0,32 K: Gemessen ist nur der Wechsel
// beider Heizungen (test/sim.h). Kaffee: 15 s volle Leistung. Dampf: 9 K vom Soll 122 °C aus, bei doppelter Leistung 18 K; dann hält ihn
// das Sicherheitsventil bei 131 °C. Die Mengen sind an 2.400 zufälligen Abläufen abgestimmt (test/zufall_test.c)
#define WIRK_STELL 50             // % darunter zählt nicht: Halten braucht rund 10 bis 30 %
#define WIRK_KAFFEE 1500          // % × s
#define WIRK_DAMPF(soll) ((uint16_t)(13350 - (soll)) * 5)   // % × s
#define WIRK_K 100                // 1,0 K
#define RUHE_S 15                 // nach Bezug und Füllen: Das kalte Wasser mischt sich noch (abgeleitet)
#define T_DAMPF_MIN 9000          // 90 °C: Tiefer bringt den Kessel keine Dampfentnahme, auch nicht auf 1.500 m Höhe mit 5 K Offset. Bei tieferem Soll gibt es keinen Dampf
#define AUSSETZEN_S 20            // Abschnitt beim Aussetzen; der erste zählt nicht (Nachlaufen der Heizung)
// Kaltes Wasser aus dem Nachfüllen kühlt den Kessel auch unter 90 °C, und der Fühler folgt erst nach. Einmal kam darum nach dem Leeren über den
// Servicehahn F07 bei 87 °C. Eine Sekunde Füllen sind mindestens 25 ml, von 15 auf 120 °C also 11 kJ. Die Heizung bringt 1,9 kJ/s (0,33 K/s bei 1,4 l):
// Jede Sekunde erklärt 570 % × s, bevor der Fühler steigen muss. Gerechnet wird mit 512
#define KALT_MAX_S 60             // mehr füllt er in einer Stunde nicht (F12), und die Summe bleibt weit unter WIRK_MAX
#define VERSUCHE 3
#define WIRK_PROBE 2500           // K4 braucht bis zu 20 s. Unter 80 °C ist das ungefährlich
#define WIRK_NOCHMAL_D 3000       // % × s: weitere Versuche kürzer, 4,8 K genügen, um 1 K zu sehen, auch wenn nebenbei der Kaffeekessel heizt
#define WIRK_NOCHMAL_K 1000       // 3,3 K
#define WIRK_BEZUG 6000           // % × s: Kaffee, spätestens dann ein Urteil, auch mitten in Bezügen
#define WIRK_BEZUG_NOCHMAL 2000   // nach einem vergeblichen Versuch. Einen heilen Fühler beweist das kalte Wasser in der Pause nach wenigen Sekunden
#define BEZUG_K 1500              // 15 K unter dem zuletzt erreichten Soll: So weit kühlt ein Bezug nicht, dann reicht schon die übliche Wärme (am Modell 6 K in 45 s)
#define WIRK_MAX 60000u           // Zähler läuft nicht über
// Der Wert steht knapp unter dem Soll: Die Regelung bringt eine Abweichung sonst weg, oder er bewegt sich. Steht er
// doch, sieht eine Pause nach: Ein heiler Fühler fällt ohne Heizung, dann heizt der Kessel sofort weiter
#define STEHT_AB 5                // 0,05 K unter dem Soll, oder mehr Leistung, als Halten braucht (am Modell 8 und 15 %)
#define HALTEN_K 30               // %
#define HALTEN_D 45
#define STEHT_K 20                // 0,2 K
#define STEIGT_K 100              // 1,0 K in der ersten Minute: So warm macht das Nachlaufen der Heizung. Langsamer steigt auch ein loser Fühler im warmen Gehäuse
#define FOLGT_K 30                // 0,3 K in höchstens 220 s: Wärmt der Dampfkessel stark mit, fällt der Kaffeekessel nur 2 mK/s. Gemessen an der Maschine: Kaffee 12 mK/s (der Dampfkessel wärmt mit), Dampf 25 mK/s
#define STELL_NICHTS 3            // %: Weniger überhitzt keinen Kessel, zählt also nicht
#define STEHT_STELL 20            // %: Auch wenig Heizen zählt mindestens so viel, sonst dauerte es kurz unter dem Soll zu lange
#define STEHT_KA 900              // % × s: 9 s volle Leistung, 45 s wenig
#define STEHT_D 2400              // 24 s und 120 s
// Beweis, dass ein Fühler am Kessel sitzt: Ohne Heizung (oder mit kaltem Wasser) fällt er schneller als vorher. Ein gelöster kann das
// nicht, er kühlt immer langsamer ab. Damit endet eine Pause sofort. Gemessen an der Maschine am Dampfkessel mit offenem Hahn: Nach 6 s war
// er 0,3 K gefallen, und 40 s Pause kosteten 3,8 K.
// Am Kaffeekessel kommt kurz vor einer fälligen Pause ein Kontrollpuls: ein paar Sekunden ohne Heizung, dann heizt er weiter und wartet auf
// die Antwort. Bis dahin zählt die Wärme weiter, ohne Antwort kommt die Pause nach höchstens so viel Wärme wie ohne den Puls. Gemessen an der
// Maschine: Beim Durchwärmen braucht der Kessel 24 bis 33 % zum Halten, und 24 s Pause kosteten 2,9 K
#define PULS_W 130                // % × s Wärme, die fehlt: 4 s bei 30 %
#define PULS_H 200                // unter 16 %, beim ruhigen Halten: 20 s bei 10 %, höchstens 25 s. Der Beweis beendet ihn früher
#define PULS_S 32                 // s, so lange darf die Antwort dauern
#define PULS_NACH 12              // s, wenn es bei weniger als 16 % schon schnell zählt, wie nach einem Bezug: Dort steigt der Kessel oft doch noch, der Puls kommt später.
                                  // Er dauert dann selbst 14 bis 25 s, die Antwort fällt meist hinein. Sonst kommt die Pause, nach so viel Wärme wie immer
#define PULS_FRUEH 8              // % mehr eingerechnet: Fällt er im Puls unter das Soll, zählt die Wärme schneller
#define PULS_AB 150               // % × s, sonst käme er bei viel Leistung gleich, während sich der Wert noch bewegt
#define PULS_MEHR 5               // %: So viel mehr als beim letzten Beweis gilt noch als Halten
// Wer Dampf oder Kaffee zieht, dem setzt keine Heizung aus. Beim Schäumen nimmt der Dampf so viel Wärme mit, wie die volle Heizung bringt:
// Die Temperatur fällt beim Öffnen rasch, dann steht sie 2 bis 3 K unter dem Soll. Gemessen an der Maschine: Nach 24 s galt das als stehender
// Fühler, die Heizung ging 6 s aus, und der Kessel fiel mitten in der Milch von 120,5 auf 118,6 °C. Darum gilt ein rascher Fall als Zapfen:
// Stehen zählt danach nicht, es urteilt nur die Wärme. Ein gelöster Fühler fällt langsamer oder immer weiter, einer, der springt, schneller.
// Im Bezug beweist das kalte Wasser den Kaffeefühler. Die Wärme zählt weiter, das Urteil fällt erst 15 s nach dem Bezug
#define ZAPF_AB 20                // 0,2 K/s. Gemessen: 0,4 bis 0,8 K/s beim Öffnen
#define ZAPF_BIS 120              // 1,2 K/s: schneller fällt der Dampfkessel nicht (gemessen höchstens 0,9)
#define ZAPF_S 70                 // s, so lange gilt es
#define SPRUNG_S 127              // s, so lange gilt nach einem Sprung kein Zapfen
#define ZAPF_K 1000               // höchstens 10 K unter dem Soll, und seit dem letzten Beweis noch kein vergeblicher Versuch
#define WIRK_ZAPF 1000            // % × s mehr, bis er urteilt: Bei Soll 123 °C sind das 62 s volle Leistung
// Mehrere Milchkannen hintereinander: Ist der Hahn nur 3 bis 4 s zu, steigt der Kessel keine WIRK_K, und die Wärme aller Kannen zählte
// zusammen. Während des Zapfens beweist darum auch das Zudrehen den Fühler: Nach mindestens 3 ruhigen Sekunden steigt er zweimal nacheinander
// um 0,12 K. Gemessen an der Maschine: 0,18 bis 0,31 K/s, vorher unter 0,1 K/s. Einzelne Ausreißer und ein verrauschter, loser Fühler erfüllen das kaum
#define HAHN_K 12                 // 0,12 K in 1 s
#define HAHN_RUHE 3               // steigt: bis hier zählt es die ruhigen Sekunden,
#define HAHN_ZU 5                 // ab hier war der Hahn zu. Jede Sekunde ohne Anstieg zählt es wieder herunter: So reicht der Beweis bis kurz nach
#define HAHN_MAX 9                // dem Öffnen der nächsten Kanne, höchstens 5 s
#define HAELT_AB_S 120            // K2: so lange darf die Heizung nachlaufen, dann muss der Dampfkessel in 2 min 0,2 K verlieren. Das
#define HAELT_S 240               // sind 1,7 mK/s, bei 1,4 l Wasser rund 10 W. So gut ist kein Kessel isoliert (abgeleitet)
#define HAELT_K 20
#define HEISS_S 1800              // s. Kürzer schaukelt sich ein Kessel mit losem Fühler über Quittieren und Einschalten hoch (test_quittieren_lose)
#define PROBE_K 200               // K4: 2,0 K Unterschied zwischen beiden Fühlern
#define GESENKT_K 500             // 5 K über dem Soll: Jemand hat es gesenkt
#define PROBE_ENDE 300            // 3 K unter dem Kaffee-Soll endet sie

typedef struct {                  // je Kessel
    uint8_t hoch_s;               // 0 = Stellgröße nicht hoch, sonst halbe Sekunden Vollleistung + 1
    uint8_t schnell_aktiv;
    int16_t vor;                  // Vorsprung vor dem dreifachen Anstieg, 0,01 K
    uint8_t aus_s;
    uint8_t ruhe;
    uint16_t wirk;                // Wärme im laufenden Abschnitt, 0 = keiner
    int16_t wirk_t0, wirk_tief;   // Temperatur an seinem Anfang und die tiefste seither
    uint8_t versuche;             // zuletzt so oft geheizt, ohne dass der Fühler folgte
    uint8_t flach;                // dabei hielt er wenigstens die Temperatur, 2 = er stand
    int16_t aussetz_t;
    uint8_t steht_n;              // doppelt so oft wurde schon ausgesetzt, weil der Wert stand
    uint16_t steht_w;             // Wärme, seit er steht, 0 = tut er nicht
    int16_t steht_t;
    uint8_t takt;
    int16_t alt, fiel16;          // Temperatur vor bis zu 16 s, und wie weit sie in den 16 s davor fiel
    int16_t hoch_t0, t_vor, aus_t0;
    int16_t probe_t;
} kessel_t;
static OR_NULL uint8_t puls_s;    // so lange gilt ein Abfall noch als Antwort auf den Kontrollpuls am Kaffeekessel, 0 = keiner läuft
static int16_t puls_t;            // so tief muss der Fühler dafür fallen
static uint8_t puls_stell;        // Stellgröße an seinem Anfang
static int32_t puls_i;            // und der I-Anteil: Was der Regler im Puls aufsummiert, gehört nicht zum Halten
static uint8_t kalt;              // 1 = das kalte Wasser des letzten Bezugs hat den Kaffeefühler bewiesen, seither kein Puls und keine Pause
static uint8_t frisch;            // 1 = das des laufenden Bezugs
static OR_NULL int8_t zapf;       // Dampf: über 0 = fiel eben rasch, unter 0 = sprang, zählt je Sekunde gegen 0
static uint8_t zulauf;            // Dampf: so viele Sekunden lief seit dem letzten Beweis kaltes Wasser nach
static uint8_t steig;             // Dampf: ruhige Sekunden, dann Anstiege nacheinander (HAHN_RUHE, HAHN_ZU)
static uint8_t gehalten;          // bis zu dieser Stellgröße hielt der Kaffeekessel sein Soll mit heilem Fühler
static kessel_t kessel[2];
// Arbeitskopie im 1-s-Lauf: Der S08 rechnet Felder über einen Zeiger teuer, an fester Adresse billig (spart 400 Byte)
static kessel_t arbeit;
#define k (&arbeit)
static int16_t erreicht;          // Kaffee-Soll, an das er zuletzt herankam: Wer es mitten im Bezug um 30 K erhöht, macht keinen Fühler lose
static OR_NULL uint8_t haelt_s;
static int16_t haelt_t0;
uint8_t or_klebt[2];
static uint8_t sonde_ds, leck_ds;
static uint8_t crc_s;

// Wirksame Grenze: feste Grenze der Firmware oder die kleinere aus der Einstellung. Die feste gilt für den Kessel ohne negativen
// Offset: Zeigt or_t 5 K zu wenig an, schaltet sie bei einer 5 K kleineren Anzeige ab (H3). Ein positiver Offset ist die sichere Seite.
int16_t or_tmax(uint8_t i) OR_STAPEL
{
    int16_t w = OR_W(TMAX_DAMPF), fest = OR_TMAX_DAMPF, o = OR_W(OFFSET_DAMPF);
    if (i == KAFFEE) {
        w = OR_W(TMAX_KAFFEE);
        fest = OR_TMAX_KAFFEE;
        o = OR_W(OFFSET_KAFFEE);
    }
    if (o < 0 && OR_WACHT(OR_P_OFFSET)) fest += o;
    return w < fest ? w : fest;
}

static uint16_t heiss_s;          // s, so lange lassen sich F06 und F07 noch nicht quittieren
#define F06_F07 ((uint8_t)(3 << RR_F_KEIN_ANSTIEG_KAFFEE))

void or_waechter_init(void) OR_STAPEL
{
    uint8_t i, *p = (uint8_t *)kessel;
    for (i = 0; i < sizeof(kessel); i++) p[i] = 0;
    kessel[KAFFEE].t_vor = kessel[DAMPF].t_vor = RR_T_UNGUELTIG;
    kessel[KAFFEE].alt = kessel[KAFFEE].fiel16 = kessel[DAMPF].alt = kessel[DAMPF].fiel16 = 0x3A3A;   // 149 °C: kein Beweis, bevor 32 s gemessen sind. Zwei gleiche Bytes sparen 12 Byte Flash
    erreicht = OR_SOLL_KAFFEE_MAX;                // nach dem Start gilt das heutige Soll
    or_klebt[KAFFEE] = or_klebt[DAMPF] = 0;
    haelt_s = 0;
    puls_s = kalt = frisch = 0;
    zapf = steig = zulauf = 0;
    sonde_ds = leck_ds = 0;
    crc_s = 0;
    heiss_s = HEISS_S;
    gehalten = HALTEN_K;
}

// Ursachen aus den aktuellen Werten, ohne Nebenwirkung. Der 100-ms-Lauf und das Quittieren fragen beide hier, damit eine
// Freigabe nie auf dem Stand von vorhin beruht (Einstellung und Quittieren können im selben Takt kommen).
uint32_t or_ursachen(void) OR_STAPEL
{
    uint8_t i, b, lo = 0, hi = 0;         // F01 bis F07 und F08 bis F11 in Bytes gesammelt, 32 Bit zu schieben ist teuer
    int16_t grenze;
    uint32_t u;
    for (i = 0; i < 2; i++) {
        // F01/F02 Fühler offen oder kurz, auch im Standby. Kurze Aussetzer zählen erst, wenn er schon verriegelt ist (Quittieren)
        b = (uint8_t)(1 + i);
        if (or_t_schlecht[i] >= NTC_FENSTER || (or_t_schlecht[i] && ((uint8_t)or_verriegelt & (uint8_t)(b << RR_F_NTC_KAFFEE)))) lo |= (uint8_t)(b << RR_F_NTC_KAFFEE);
        // F04/F05 Übertemperatur, auch im Standby. Die Einstellung kann die feste Grenze nur senken. Quittung 5 K darunter.
        grenze = or_tmax(i);
        if ((uint8_t)or_verriegelt & (uint8_t)(b << RR_F_UEBERTEMP_KAFFEE)) grenze -= UEBERTEMP_ZURUECK;
        if (or_t[i] != RR_T_UNGUELTIG && or_t[i] > grenze) lo |= (uint8_t)(b << RR_F_UEBERTEMP_KAFFEE);
        // F08 bis F11: aus dem 1-s-Lauf
        if (kessel[i].schnell_aktiv && ((uint8_t)((uint16_t)or_verriegelt >> 8) & b)) hi |= b;   // vorher ist es nur das Nachlaufen neben der Heizung
        if (or_klebt[i]) hi |= (uint8_t)(b << (RR_F_SSR_KLEBT_KAFFEE - 8));
    }
    if (heiss_s) lo |= (uint8_t)or_verriegelt & F06_F07;
    u = (uint16_t)((uint16_t)hi << 8 | lo);
    static_assert(RR_F_TROCKEN_KAFFEE == 8 && RR_F_NTC_DAMPF == RR_F_NTC_KAFFEE + 1, "Fehlernummern");
    if (OR_W(DAMPF_AN)) {
        // F12: heißer Kessel und Sonde nicht nass: Quittieren abgelehnt
        if ((or_verriegelt & OR_BIT32(RR_F_FUELLZEIT)) && or_sonde[0] != RR_S_NASS && !or_kessel_kalt())
            u |= OR_BIT32(RR_F_FUELLZEIT);
        // F13 Sonde ohne gültige Messung
        if (or_sonde[0] == RR_S_UNBEKANNT && (or_betrieb() || (or_verriegelt & OR_BIT32(RR_F_SONDE)))) u |= OR_BIT32(RR_F_SONDE);
    }
    // F14 bleibt, bis die Sonde sicher trocken ist: Ausgefallen heißt nicht trocken
    if ((or_verriegelt & OR_BIT32(RR_F_LECK)) && or_tank_an == OR_TANK_LECK && or_sonde[1] != RR_S_TROCKEN) u |= OR_BIT32(RR_F_LECK);
    if (or_tank_leer() && or_start_fertig) u |= OR_BIT32(RR_F_WASSERMANGEL);   // F19: Pumpe gesperrt, solange es so ist
    if (OR_W(KENNLINIE_BELEGT) != 1) u |= OR_BIT32(RR_F_KEINE_KENNLINIE);
    if (or_pumpe_pause || (or_haengt && OR_WACHT(OR_P_HEBEL))) u |= OR_BIT32(RR_F_PUMPE_PAUSE);
#ifdef OR_PRUEFSTAND
    u &= ~or_test_aus;
#endif
    return u;
}

static void melde(uint8_t nr, uint8_t i, int16_t wert) OR_STAPEL { or_fehler((uint8_t)(nr + i), wert); }   // spart Flash

void or_waechter_100ms(void) OR_STAPEL
{
    uint8_t i;
    or_aktiv = or_ursachen();
    for (i = 0; i < 2; i++) {
        if (or_t_schlecht[i] >= NTC_FENSTER && OR_WACHT(RR_F_NTC_KAFFEE + i))
            or_fehler((uint8_t)(RR_F_NTC_KAFFEE + i), or_ein.adc[i]);
        if (or_t[i] != RR_T_UNGUELTIG && or_t[i] > or_tmax(i) && OR_WACHT(RR_F_UEBERTEMP_KAFFEE + i))
            melde(RR_F_UEBERTEMP_KAFFEE, i, or_t[i]);
    }
    if (or_aktiv & OR_BIT32(RR_F_SONDE)) {
        if (sonde_ds < 255) sonde_ds++;
        if (sonde_ds >= SONDE_DS) or_fehler(RR_F_SONDE, or_ein.sonde_roh[0]);
    } else sonde_ds = 0;
    if (or_tank_an == OR_TANK_LECK && or_sonde[1] == RR_S_NASS) {
        if (++leck_ds >= LECK_DS && OR_WACHT(RR_F_LECK)) melde(RR_F_LECK, 0, (int16_t)or_ein.sonde_roh[1]);
    } else leck_ds = 0;
    // F22 EEPROM defekt: gemeldet und verriegelt. Nach dem Quittieren versucht der Kern das Schreiben erneut.
    if (or_ee_fehler) {
        or_ee_fehler = 0;
        if (OR_WACHT(RR_F_EINSTELLUNGEN)) or_fehler(RR_F_EINSTELLUNGEN, 2);
    }
}

static void klebt(uint8_t i, int16_t d) OR_STAPEL
{
    if (!OR_WACHT(RR_F_SSR_KLEBT_KAFFEE + i)) return;
    if (OR_WACHT(OR_P_NETZAUS)) or_klebt[i] = 1;   // bis zum nächsten Netz-Ein: Ein Thermostat trennt, kühlt ab und schaltet wieder ein
    melde(RR_F_SSR_KLEBT_KAFFEE, i, d);
}

// K3 und N10. Löst sich ein Fühler, kühlt er ab und der Regler heizt mit voller Leistung. Am Dampfkessel sieht das zuerst aus wie eine
// Dampfentnahme. Darum setzt dort die Heizung aus, statt zu verriegeln. Ohne Heizung ist Warten ungefährlich, und danach trennt es sich:
//   - Unter 90 °C fällt nur ein gelöster Fühler: F07.
//   - Fällt die Temperatur nicht mehr, ist der Hahn wieder zu. Der nächste Versuch muss sie heben, beim dritten vergeblichen kommt F07.
//   - Heizen hielt die Temperatur, ohne Heizung fällt sie: Der Fühler sitzt am Kessel, die Versuche zählen neu.
// Dem Kaffeekessel entzieht außer dem Bezug nichts so viel Wärme: Fällt er trotz Heizen, kommt dort gleich F06. Steht er, setzt auch
// seine Heizung aus.
//
// Wärme zählt immer, auch im Bezug. Nur das Urteil wartet, bis sich das kalte Wasser gemischt hat: Sonst löschte ein Bezug nach dem anderen
// den Beweis, und der Kessel liefe ungebremst hoch. Eine Pause geht auch im Bezug weiter: Ein heiler Fühler fällt dabei schnell.
static OR_NULL uint8_t nr;        // Kessel, der im 1-s-Lauf dran ist
static OR_NULL uint8_t stell;     // seine Stellgröße
static OR_NULL int16_t temp;      // seine Temperatur
static void kein_anstieg(void)
{
    zulauf = 0;                   // sonst zählte das kalte Wasser nach Quittieren und Einschalten noch einmal
    melde(RR_F_KEIN_ANSTIEG_KAFFEE, nr, temp);
}
static void wirkung(void)     // ohne OR_STAPEL: Variablen in der Zero Page, spart 180 Byte
{
    int16_t d;
    static OR_NULL int16_t soll;
    uint16_t genug, lange;        // % × s
    uint8_t zu, fiel, folgt;
    stell = or_stell[nr];
    fiel = !(++k->takt & 15);
    d = k->alt - temp;            // so weit fiel er in den letzten höchstens 16 s
    folgt = d >= k->fiel16 + FOLGT_K;
    zu = or_ausgesetzt[nr];
    if (zu == 1) k->aussetz_t = temp;
    // Seit dem Abschalten schneller gefallen als beim Heizen davor: Ohne diesen Vergleich käme der Beweis je nach Lage des Fensters erst nach 20 s
    else if (zu && zu <= 1 + AUSSETZEN_S && k->aussetz_t - temp >= ((k->fiel16 + 15) >> 4) * (uint8_t)(zu - 1) + FOLGT_K) folgt = 1;
    if (fiel) {
        k->fiel16 = d < 0 ? 0 : d;
        k->alt = temp;
    }
    if (nr ? or_fuellt : or_bezug && (or_vorbr_pause || or_aus & OR_A_PUMPE)) {                  // Hebel oben ohne laufende Pumpe (F25) bringt kein kaltes Wasser
        if (!nr) {
            or_puls = 0;
            if (k->ruhe < RUHE_S) frisch = 0;    // ein neuer Bezug
        } else {
            if (or_ausgesetzt[nr]) k->wirk = 0;    // sonst folgte gleich nach dem Füllen die nächste Pause
            or_ausgesetzt[nr] = 0;
            k->versuche = 0;
            if (zulauf < KALT_MAX_S) zulauf++;
        }
        k->ruhe = RUHE_S;
    } else if (k->ruhe) k->ruhe--;
    d = temp - k->steht_t;
    if (or_ausgesetzt[nr]) {
        if (!nr) {
            or_puls = puls_s = kalt = 0;
            gehalten = HALTEN_K;
        } else if (!k->flach && temp < T_DAMPF_MIN) goto fehler;
        if (folgt) {
            if (nr) k->steht_n = 0;
            else if (k->steht_n) k->steht_n--;    // ein halber Beweis, den Rest bringt der Anstieg danach
        folgte:
            k->versuche = 0;
            goto weiter;
        }
        if (k->flach > 1 && d > STEIGT_K && or_ausgesetzt[nr] <= 1 + 3 * AUSSETZEN_S) {     // steigt vom Nachlaufen der Heizung: Der Fühler sitzt am Kessel
            k->steht_n = 0;
            goto weiter;
        }
        if (k->flach < 2 && temp - k->wirk_tief >= WIRK_K && (!nr || temp - k->alt > STEIGT_K / 2)) {   // Die Wärme kam nur spät an. Dampf: schneller, als ein loser im Gehäuse steigt
            goto folgte;
        }
        if (or_ausgesetzt[nr] == 1 + AUSSETZEN_S) k->aussetz_t = temp;
        d = k->aussetz_t - temp;
        zu = ++or_ausgesetzt[nr];
        if (zu <= 2 + AUSSETZEN_S || (k->flach > 1 ? zu <= (nr ? 1 + 3 * AUSSETZEN_S : 1 + 12 * AUSSETZEN_S) && d < FOLGT_K : zu <= 1 + 2 * AUSSETZEN_S)) return;
        fiel = k->wirk && k->wirk_t0 - k->aussetz_t >= WIRK_K / 2;
        if (k->flach > 1) {                       // stand: Fällt er ohne Heizung, sitzt der Fühler am Kessel
            if (d >= FOLGT_K && (nr || !fiel)) k->steht_n -= nr ? k->steht_n : 1;    // Kaffee: ein halber Beweis, langsam gelöst fällt er auch
        } else if (k->flach && d >= WIRK_K + WIRK_K / 2) {
            if (nr || !fiel) k->versuche = 0;          // fiel er schon beim Heizen, sagt weiteres Fallen nichts
        } else if (d >= WIRK_K) {                 // fällt noch: weiter ohne Heizung
            k->aussetz_t = temp;
            or_ausgesetzt[nr] = 2 + AUSSETZEN_S;
            return;
        }
    weiter:
        or_ausgesetzt[nr] = 0;
        k->steht_w = k->wirk = 0;                 // Was der Kessel in der Pause verloren hat, zählt nicht
        return;
    }
    if (nr) {
        lange = STEHT_D;
        soll = OR_W(SOLL_DAMPF);
        genug = WIRK_NOCHMAL_D;
        if (!k->versuche) {
            genug = WIRK_DAMPF(11000);            // darunter wächst nur der Abstand zum Ventil
            if (soll >= 11000) {
                genug = WIRK_DAMPF(soll);
                if (zapf > 0 && !k->steht_n && soll - temp <= ZAPF_K) {
                    genug += WIRK_ZAPF;
                    k->steht_w = 0;
                    if (steig >= HAHN_ZU) {       // Hahn war zu: Der Fühler sitzt am Kessel, und die nächste Kanne beginnt
                        k->wirk = k->hoch_s = 0;
                        zapf = ZAPF_S;
                    }
                }
            }
        }
        genug += (uint16_t)(uint8_t)(zulauf << 1) << 8;
    } else {
        // Fiel er zuletzt wie ein heiler, dann einmal mehr Geduld. Nach einem Bezug halb so viel: So hat der Regler den Kessel am Soll, bevor der Puls kommt
        lange = k->steht_n == 1 ? 2 * STEHT_KA : kalt ? STEHT_KA + STEHT_KA / 2 : STEHT_KA;
        soll = or_soll_kaffee();
        if (soll < erreicht || soll - temp < BEZUG_K) erreicht = soll;
        if (temp <= soll && k->steht_t > soll) {     // vom Überschwingen: Sonst finge die Zählung von vorn an, wenn er knapp unter dem Soll einfriert
            k->steht_t = soll;
            d = temp - soll;
        }
        genug = k->versuche ? WIRK_NOCHMAL_K : or_probe ? WIRK_PROBE : WIRK_KAFFEE;
    }
    if (d > STEHT_K && k->steht_w) {              // steigt: Er steht nicht. Gleich nach einer Pause zählt das nicht
        k->steht_w = 0;
        if (!nr || soll < T_DAMPF_MIN) k->steht_n = 0;    // Dampf: So langsam steigt auch ein loser im warmen Gehäuse, dort zählt erst 1 K oder ein Abfall ohne Heizung. Bei tiefem Soll kühlt der Kessel dafür zu langsam
    }
    // Hält der Kessel das Soll, steht der Wert auch bei heilem Fühler. Dort zählt es viel langsamer, und um so schneller, je mehr Leistung
    // er dafür braucht, mindestens aber 1 je Sekunde: Sonst fiele ein Fühler, der genau dort einfriert, erst auf, wenn der Kessel glüht. Blieb der Kontrollpuls ohne Antwort, zählt es wieder schnell
    zu = !k->steht_n && (nr || puls_s != 1) && stell < (nr ? HALTEN_D : gehalten) && soll - temp <= STEHT_AB ? (uint8_t)(((uint16_t)stell * stell >> 7) + 1) : stell < STEHT_STELL ? STEHT_STELL : stell;
    if (!nr && or_probe) k->steht_w = 0;                            // K4 sieht gerade nach
    else if (stell < STELL_NICHTS) ;                               // ohne Heizung steht der Wert zu Recht
    else if (!k->steht_w || -d > STEHT_K) {
        k->steht_t = temp;
        if (nr || k->ruhe || stell < HALTEN_K || !k->steht_w) k->steht_w = 1;    // Kaffee ohne Bezug: Fällt er beim Heizen, zählt das wie Stehen
    } else if (k->steht_w <= lange || (k->ruhe && k->steht_w <= 3 * lange)) k->steht_w += zu;
    else if (!nr && frisch && k->ruhe) ;                          // Das kalte Wasser dieses Bezugs hat ihn bewiesen: Urteil erst danach
    else if (OR_WACHT(OR_P_STEHT)) {
        k->steht_w = 0;
        if ((k->steht_n += 2) + 2 * k->versuche >= 2 * VERSUCHE) goto fehler;
        k->flach = 2;
        goto aussetzen;
    }
    if (!nr) {
        if (k->ruhe) {
            gehalten = HALTEN_K;
            if (folgt) kalt = frisch = 1;
        }
        if (puls_s > 1) {
            puls_s--;
            if (temp <= puls_t) {                 // Er folgt der Heizung, das gilt so viel wie eine Pause
                or_puls = puls_s = k->hoch_s = 0;
                k->steht_w = 0;
                k->steht_n = 1;
                gehalten = puls_stell + PULS_MEHR;
                if (!k->ruhe) or_pid[KAFFEE].i = puls_i;    // im Bezug braucht der Regler, was er gerade aufbaut
            }
        } else if (k->steht_w <= PULS_AB) puls_s = 0;    // 1 = keine Antwort: kein zweiter Puls, bis die Pause kam oder der Wert sich bewegt hat
        // Nicht im Bezug und in den 15 s danach: Dort springt die Stellgröße, und das kalte Wasser beweist den Fühler ohnehin
        else if (!puls_s && !k->ruhe && k->steht_n < 2 && (uint8_t)(stell - STELL_NICHTS) < WIRK_STELL - STELL_NICHTS && k->steht_w + (uint8_t)(stell < 16 && zu >= STEHT_STELL ? PULS_NACH : PULS_S) * (uint8_t)(zu + PULS_FRUEH) > lange && OR_WACHT(OR_P_PULS)) {
            kalt = 0;
            puls_t = -32767;
            puls_s = PULS_S;
            puls_stell = stell;
            puls_i = or_pid[KAFFEE].i;
            or_puls = stell < 8 ? PULS_H / 8 : (stell < 16 ? PULS_H / 2 : PULS_W / 2) / (stell >> 1);
        }
        d = temp - FOLGT_K - 2 * k->fiel16;       // vom höchsten Punkt im Fenster an: Er kann am Anfang noch gestiegen sein. Doppelt so langes Fenster
        if (d > puls_t) puls_t = d;
        if (or_puls) {                            // was der Kessel beim Heizen verlor, bleibt gezählt
            or_puls--;
            return;
        }
    }
    if (stell < WIRK_STELL && !(nr && or_gebremst) && !k->ruhe) {
        k->wirk = 0;
        return;
    }
    if (!k->wirk) k->wirk_t0 = k->wirk_tief = temp;
    if (k->wirk < WIRK_MAX) k->wirk += stell;
    if (temp < k->wirk_tief) k->wirk_tief = temp;
    if (temp - k->wirk_tief >= WIRK_K) {             // Heizen wirkt: Der Fühler sitzt am Kessel
        k->wirk = k->hoch_s = 0;                  // auch die 120 s von vorn: Sonst reichten 45 s Dampf und das Aufholen danach für F07
        k->versuche = 0;
        if (nr) k->steht_n = zulauf = 0;
        return;
    }
    if (k->ruhe) {
        k->wirk_t0 = temp;                           // Was das kalte Wasser gekühlt hat, zählt nicht als Fallen
        if (nr || frisch || (k->wirk < (k->versuche ? WIRK_BEZUG_NOCHMAL : WIRK_BEZUG) && (k->wirk < genug || erreicht - temp < BEZUG_K))) return;    // Füllen: höchstens 60 s je Stunde (F12), das Urteil kommt danach
    } else if (k->wirk < genug) return;
    k->flach = k->wirk_t0 - temp < WIRK_K;
    if (!k->flach && (!nr || temp < T_DAMPF_MIN)) goto fehler;
    if (!OR_WACHT(OR_P_LOSE_K + nr)) return;
    if (2 * ++k->versuche + k->steht_n < 2 * VERSUCHE && (!nr || OR_WACHT(OR_P_AUSGESETZT))) {
    aussetzen:
        or_ausgesetzt[nr] = 1;
        return;
    }
fehler:
    if (!OR_WACHT(OR_P_LOSE_K + nr) || !OR_WACHT(RR_F_KEIN_ANSTIEG_KAFFEE + nr)) return;
    kein_anstieg();
}

// K4: Beim Start mit kaltem Kaffeekessel heizt zuerst nur er. Steigt dafür der Fühler am Dampfkessel, sind die beiden vertauscht: Standby,
// und die Einrichtung ist wieder offen, bis die Zuordnung neu geprüft ist. Steigt keiner, kommt F06.
static void probe(void) OR_STAPEL
{
    int16_t a, d;
    if (or_t_schlecht[KAFFEE] || or_t_schlecht[DAMPF]) return;    // ohne gültigen Wert kein Vergleich, auch bevor F01 und F02 gemeldet sind
    if (or_probe == 1 || kessel[KAFFEE].ruhe) {          // erster Lauf; ein Bezug kühlt den Kaffeekessel, danach von vorn
        kessel[KAFFEE].probe_t = or_t[KAFFEE];
        kessel[DAMPF].probe_t = or_t[DAMPF];
        or_probe = or_t[KAFFEE] < OR_T_PROBE ? 2 : 0;    // so heiß wird er nur, wenn sein Fühler zu ihm gehört
        return;
    }
    if (or_t[KAFFEE] > or_soll_kaffee() - PROBE_ENDE) or_probe = 0;    // schon warm genug: Er heizt kaum, und der Dampfkessel wartete ewig
    a = or_t[KAFFEE] - kessel[KAFFEE].probe_t;
    d = or_t[DAMPF] - kessel[DAMPF].probe_t;
    if (a - d >= PROBE_K) or_probe = 0;
    else if (d >= PROBE_K && d - a >= PROBE_K) {
        or_zustand_setzen(RR_Z_STANDBY);
        (void)or_einst_schreiben(RR_E_KENNLINIE_BELEGT, 0);
    }
}

static void sekunde(void) OR_STAPEL
{
    uint8_t stark;
    int16_t d, rate, schnell;
    temp = or_t[nr];
    if (!or_betrieb() || (nr && (!or_dampf_soll_an() || temp > OR_W(SOLL_DAMPF) + GESENKT_K))) or_ausgesetzt[nr] = k->versuche = k->steht_n = 0, k->wirk = k->steht_w = 0;   // jetzt darf er abkühlen
    if (temp == RR_T_UNGUELTIG) {
        k->hoch_s = k->schnell_aktiv = k->aus_s = 0;
        k->wirk = k->vor = 0;
        k->t_vor = RR_T_UNGUELTIG;
        return;
    }
    rate = nr == KAFFEE ? OR_W(RATE_K) : OR_W(RATE_D);   // mK/s
    schnell = (int16_t)((uint16_t)rate * 3 / 10);
    wirkung();
    // F06/F07 Heizen ohne Wirkung, nicht während Bezug bzw. Füllen (kaltes Wasser). Ab halber Leistung doppelte Frist: beim Wechsel, und
    // wenn der Kaffeekessel dem Dampfkessel nicht mehr übrig lässt (N2)
    stark = or_stell[nr] >= ANSTIEG_STELL ? 2 : or_stell[nr] >= 50;
    if (stark && !(nr == KAFFEE ? or_bezug : or_fuellt)) {
        if (k->hoch_s == 0) {
            k->hoch_t0 = temp;
            k->hoch_s = 1;
        } else if ((k->hoch_s = (uint8_t)(k->hoch_s + stark)) > 2 * ANSTIEG_S) {
            if (temp - k->hoch_t0 < ANSTIEG_K && OR_WACHT(RR_F_KEIN_ANSTIEG_KAFFEE + nr))
                kein_anstieg();
            k->hoch_s = 0;
        }
    } else if (nr || puls_s < 2) k->hoch_s = 0;
    // F08/F09 zu schneller Anstieg (Kessel trocken): Was je Sekunde über 3 × Rate liegt, wird gesammelt, was darunter liegt, abgezogen.
    // Die Rate ist gemessen, während beide Kessel im Wechsel heizten: Allein heizt einer bis zu doppelt so schnell. Im Wechsel gilt
    // darum die halbe Schwelle. Nach Bezug und Füllen mischt sich noch kaltes Wasser
    if (or_geteilt) schnell >>= 1;
    d = k->t_vor == RR_T_UNGUELTIG ? 0 : (int16_t)(temp - k->t_vor);
    k->t_vor = temp;
    k->schnell_aktiv = d > schnell && !k->ruhe && !(nr && or_probe);   // K4: steigt dann mit dem Kaffeekessel
    if (nr) {
        if (zapf > 0) zapf--;
        else if (zapf) zapf++;
        stell = steig;                            // in der Zero Page, spart Flash
        if (d >= HAHN_K) {
            if (stell < HAHN_RUHE) stell = 0;
            else if (stell < HAHN_MAX) stell++;
        } else {
            if (stell >= HAHN_ZU) stell--;
            else if (stell != HAHN_RUHE && ++stell > HAHN_RUHE) stell = HAHN_RUHE;
            if (d <= -ZAPF_AB) {
                if (stell < HAHN_ZU) stell = 0;
                if (d < -ZAPF_BIS) zapf = -SPRUNG_S;
                else if (zapf >= 0) zapf = ZAPF_S;
            }
        }
        steig = stell;
    }
    if ((d -= schnell) > SCHNELL_SPRUNG) d = SCHNELL_SPRUNG;
    k->vor += d;
    if (k->vor < 0 || k->ruhe || (nr && or_probe)) k->vor = 0;
    if (k->vor > SCHNELL_VOR) {
        k->vor = 0;
        if (OR_WACHT(RR_F_TROCKEN_KAFFEE + nr)) melde(RR_F_TROCKEN_KAFFEE, nr, (d + schnell) * 10);
    }
    // F10/F11 SSR klebt: Kessel steigt bei 0 % weiter. Maß ist die halbe Aufheizrate über 20 s: Rate × 20 s / 2 in 0,01 K
    // = Zahlenwert der Rate in mK/s. (Die feste Schwelle 0,3 K/s aus rk_kern.c kann der Dampfkessel mit 0,16 K/s nie
    // erreichen, dort deckte die Strommessung den Fall ab.)
    // Im Service zählt jede Heizung für beide Kessel: Vertauschte Fühler oder Stecker sollen als solche auffallen (das prüft der
    // Assistent), nicht als klebendes SSR. Ein wirklich klebendes meldet sich danach genauso.
    if (or_stell[nr] == 0 && !or_bezug && !(or_zustand == RR_Z_SERVICE && or_stell[nr ^ 1])) {
        if (k->aus_s < KLEBT_TOT_S) {
            if (++k->aus_s == KLEBT_TOT_S) k->aus_t0 = temp;
        } else if (++k->aus_s >= KLEBT_TOT_S + KLEBT_S) {
            if (temp - k->aus_t0 >= rate) klebt(nr, temp - k->aus_t0);
            k->aus_t0 = temp;
            k->aus_s = KLEBT_TOT_S;
        }
        // K2: Bei 1,8 bar hält das Sicherheitsventil die Temperatur, bei offenem Hahn der Siedepunkt. Dann steigt nichts, der Kessel
        // kocht aber leer. Ohne Heizung müsste er abkühlen, auch neben einem heißeren Kaffeekessel: Gemessen an der Maschine mit Kaffee
        // 96 °C und Dampf aus 82 auf 78 °C in 460 s, also 1 K in 2 min, das Fünffache der Grenze. Beim Kaffeekessel gibt es das nicht:
        // Nichts hält ihn unter F04, dafür wärmt ihn der Dampfkessel mit
        if (nr && temp >= T_DAMPF_MIN) {
            if (++haelt_s == HAELT_AB_S) haelt_t0 = temp;
            else if (haelt_s >= HAELT_S) {
                d = temp - haelt_t0;
                if (d > -HAELT_K && OR_WACHT(OR_P_HAELT)) klebt(DAMPF, d);
                haelt_s = HAELT_AB_S;
                haelt_t0 = temp;
            }
            return;
        }
    } else k->aus_s = 0;
    if (nr) haelt_s = 0;
}
#undef k

// Tauscht Arbeitskopie und Kessel. Dazwischen liest niemand kessel[]: or_ursachen() läuft in einem anderen Schritt desselben Takts
static void tauschen(uint8_t i) OR_STAPEL
{
    uint8_t n, b, *p = (uint8_t *)&kessel[i];
    for (n = 0; n < sizeof(arbeit); n++) {
        b = *p;
        *p++ = ((uint8_t *)&arbeit)[n];
        ((uint8_t *)&arbeit)[n] = b;
    }
}

// Je Kessel einmal in der Sekunde, in verschiedenen 100-ms-Läufen: hält den längsten Takt kurz
void or_waechter_1s(uint8_t i) OR_STAPEL
{
    if (i == KAFFEE) {
        if (!((uint8_t)or_verriegelt & F06_F07)) heiss_s = HEISS_S;
        else if (heiss_s) heiss_s--;
        if (!or_betrieb()) or_probe = 0;
        if (or_probe) probe();
    }
    tauschen(i);
    nr = i;
    sekunde();
    tauschen(i);
}

void or_waechter_crc(void) OR_STAPEL
{
    // F22 Einstellungen im RAM verfälscht: alle 10 s Prüfsumme
    if (++crc_s >= 10) {
        crc_s = 0;
        if (!or_einst_crc_ok() && OR_WACHT(RR_F_EINSTELLUNGEN)) {
            or_einst_werk();
            or_fehler(RR_F_EINSTELLUNGEN, 3);
        }
    }
}
