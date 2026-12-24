// Prüfung der Display-Emulation (components/n_kern/src/n_emul.c) am Mac.
//
// 1. Feste Fälle: OK- und Datenrahmen Byte für Byte, CRC an/aus,
//    Tasten (lesen, quittieren, überschrieben, Frist, Schlange), falsche CRC, unbekannter Befehl.
// 2. Mitschnitte: Jeder Rahmen der Maschine geht in die Emulation. Jede protokollierte Antwort des echten
//    Displays wird mit dem verglichen, was die Emulation in diesem Moment antworten würde:
//      - OK-Rahmen müssen Byte für Byte gleich sein,
//      - Datenrahmen Wort für Wort; Abweichungen werden eingeordnet (siehe unten) und eingespielt,
//        danach muss der ganze Rahmen (Länge, Reihenfolge, CRC) Byte für Byte gleich sein.
//    Der Mitschnitt lässt einen Rahmen weg, wenn er dem zuletzt protokollierten mit gleichem Schlüssel
//    (Kanal, Befehl, VP) gleicht. Eine Abweichung ist deshalb erklärt, wenn
//      a) der Wert dem zuletzt protokollierten Schreiben der Maschine auf diese VP gleicht (weggelassene
//         Wiederholung),
//      b) VP 0x1000 (Taste am Display) oder 0x1001 (Seite, die das Display selbst wechselt),
//      c) VP 0x1100–0x1109 (Eingabe am Display, die Maschine holt sie mit Taste 12 ab),
//      d) die VP im Mitschnitt nie geschrieben wurde (Mitschnitt beginnt mitten im Betrieb).
//    Jede andere Abweichung ist ein Fehler.
// Aufruf: emul_test [mitschnitt …]   Rückgabe 0 = alles gut.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "n_dgus.h"
#include "n_emul.h"

static int g_fehler;

#define PRUEFE(b, ...)                                   \
    do {                                                 \
        if (!(b)) {                                      \
            g_fehler++;                                  \
            printf("  FEHLER %s:%d: ", __FILE__, __LINE__); \
            printf(__VA_ARGS__);                         \
            printf("\n");                                \
        }                                                \
    } while (0)

static uint16_t hex(const char *s, uint8_t *aus, uint16_t max)
{
    uint16_t n = 0;
    while (*s && n < max) {
        while (*s == ' ') s++;
        unsigned v;
        int gel = 0;
        if (sscanf(s, "%2x%n", &v, &gel) != 1 || gel != 2) break;
        aus[n++] = (uint8_t)v;
        s += 2;
    }
    return n;
}

static bool gleich(const uint8_t *a, uint16_t an, const char *soll_hex)
{
    uint8_t s[300];
    uint16_t sn = hex(soll_hex, s, sizeof s);
    return an == sn && memcmp(a, s, an) == 0;
}

static uint16_t maschine(ne_t *e, const char *rahmen_hex, int64_t ms, uint8_t *aus)
{
    uint8_t f[300];
    uint16_t n = hex(rahmen_hex, f, sizeof f);
    return ne_rahmen(e, f, n, ms, aus, 300);
}

// Rahmen der Maschine aus CMD + Daten bauen, CRC16/Modbus selbst gerechnet (für erfundene Fälle)
static uint16_t maschine_crc(ne_t *e, const char *koerper_hex, int64_t ms, uint8_t *aus)
{
    uint8_t f[300] = {0x5A, 0xA5};
    uint16_t n = (uint16_t)(3 + hex(koerper_hex, f + 3, 250));
    const uint16_t c = dgus_crc16_modbus(f + 3, (size_t)(n - 3));
    f[n++] = (uint8_t)(c & 0xFF);
    f[n++] = (uint8_t)(c >> 8);
    f[2] = (uint8_t)(n - 3);
    return ne_rahmen(e, f, n, ms, aus, 300);
}

// ------------------------------------------------------------------ feste Fälle
static void feste_faelle(void)
{
    printf("Feste Fälle\n");
    uint8_t a[300];
    ne_t *e = ne_neu();
    PRUEFE(e != NULL, "ne_neu");
    // Schreiben VP 1000 = 0000 0002 0000 (mit CRC) → OK mit CRC (Mitschnitt: 5A A5 05 82 4F 4B A5 EF)
    uint16_t n = maschine(e, "5A A5 0B 82 10 00 00 00 00 02 00 00 D2 9A", 0, a);
    PRUEFE(gleich(a, n, "5A A5 05 82 4F 4B A5 EF"), "OK-Rahmen mit CRC");
    PRUEFE(ne_wort(e, 0x1001) == 2, "VP 1001 = 2");
    // Lesen VP 1000 ×3 → Daten
    n = maschine(e, "5A A5 06 83 10 00 03 68 64", 10, a);
    PRUEFE(gleich(a, n, "5A A5 0C 83 10 00 03 00 00 00 02 00 00 D8 E0"), "Datenrahmen VP 1000 ×3");
    // Seitenwechsel über 0x0084
    n = maschine(e, "5A A5 09 82 00 84 5A 01 00 02 8B CF", 20, a);
    PRUEFE(n == 8 && e->seite == 2, "Seite über 0x0084");
    // falsche CRC: keine Antwort
    n = maschine(e, "5A A5 06 83 10 00 03 68 65", 30, a);
    PRUEFE(n == 0 && e->z.crc_fehler == 1, "falsche CRC ohne Antwort");
    // unbekannter Befehl 0x80: keine Antwort (CRC über 80 00 01 selbst rechnen)
    {
        uint8_t f[8] = {0x5A, 0xA5, 0x05, 0x80, 0x00, 0x01, 0, 0};
        uint16_t c = dgus_crc16_modbus(f + 3, 3);
        f[6] = (uint8_t)(c & 0xFF);
        f[7] = (uint8_t)(c >> 8);
        n = ne_rahmen(e, f, 8, 40, a, sizeof a);
        PRUEFE(n == 0 && e->z.unbekannt == 1, "unbekannter Befehl ohne Antwort");
    }

    // Taste: hinlegen, Maschine liest, Maschine quittiert
    PRUEFE(ne_taste(e, 0x16, 0x11, true, 100), "Taste einreihen");
    n = maschine(e, "5A A5 06 83 10 00 03 68 64", 110, a);
    PRUEFE(gleich(a, n, "5A A5 0C 83 10 00 03 00 16 00 11 00 00 60 E6"), "Taste 0x16 auf Seite 0x11");
    PRUEFE(e->taste_gelesen, "Taste als gelesen markiert");
    n = maschine_crc(e, "82 10 00 00 00 00 11 00 00", 130, a);   // Quittung: 0000 0011 0000
    PRUEFE(n == 8 && e->z.tasten_quittiert == 1 && e->letzte_lokal && ne_wort(e, 0x1000) == 0, "Quittung");

    // Schlange: zwei Tasten, die zweite erst nach Quittung und Pause (100 ms nach der letzten Quittung)
    PRUEFE(ne_taste(e, 13, 4, false, 200), "Taste in der Pause einreihen");
    PRUEFE(ne_wort(e, 0x1000) == 0, "in der Pause steht noch keine Taste");
    PRUEFE(ne_taste(e, 25, 16, false, 300), "zweite Taste");
    PRUEFE(ne_wort(e, 0x1000) == 13 && ne_wort(e, 0x1001) == 4, "erste Taste steht nach der Pause");
    // Maschine schreibt 0x1000, bevor sie gelesen hat: Taste bleibt stehen
    maschine(e, "5A A5 0B 82 10 00 00 00 00 02 00 00 D2 9A", 310, a);
    PRUEFE(ne_wort(e, 0x1000) == 13 && ne_wort(e, 0x1001) == 4 && e->z.tasten_erneuert == 1, "überschrieben → erneuert");
    maschine(e, "5A A5 06 83 10 00 03 68 64", 320, a);
    maschine_crc(e, "82 10 00 00 00 00 0C 00 00", 340, a);   // Quittung, Seite 12
    PRUEFE(e->z.tasten_quittiert == 2 && !e->letzte_lokal, "zweite Quittung (Taste von N)");
    PRUEFE(ne_wort(e, 0x1000) == 0 && ne_wort(e, 0x1001) == 12, "Pause vor der nächsten Taste");
    ne_schritt(e, 445);
    PRUEFE(ne_wort(e, 0x1000) == 25 && ne_wort(e, 0x1001) == 16, "nächste Taste nach der Pause");
    // Frist: niemand liest → verworfen
    ne_schritt(e, 445 + NE_TASTE_FRIST_MS + 1);
    PRUEFE(e->z.tasten_verworfen == 1 && ne_wort(e, 0x1000) == 0 && e->anzahl == 0, "Frist abgelaufen");
    // Schlange voll
    for (int i = 0; i < NE_SCHLANGE; i++) ne_taste(e, (uint16_t)(1 + i), 2, false, 5000);
    PRUEFE(!ne_taste(e, 99, 2, false, 5000), "Schlange voll");
    ne_frei(e);

    // ohne CRC (frischer Kanal): OK ohne CRC
    e = ne_neu();
    n = maschine(e, "5A A5 05 82 50 00 00 01", 0, a);
    PRUEFE(gleich(a, n, "5A A5 03 82 4F 4B"), "OK ohne CRC");
    n = maschine(e, "5A A5 04 83 50 00 01", 0, a);
    PRUEFE(gleich(a, n, "5A A5 06 83 50 00 01 00 01"), "Daten ohne CRC");
    ne_frei(e);
}

// ------------------------------------------------------------------ Mitschnitte
typedef struct {
    uint32_t md, md_schreiben, md_lesen, dm_ok, dm_ok_gleich, dm_daten, dm_andere;
    uint32_t woerter, gleich, wiederholung, taste, seite, eingabe, nie, unterschied;
    uint32_t aufbau_gleich, antwort_n, antwort_max_ms;
} stat_t;

static uint16_t *g_letzt;      // zuletzt protokolliertes Schreiben der Maschine je VP
static uint8_t *g_letzt_da;

static void mitschnitt(const char *pfad)
{
    FILE *f = fopen(pfad, "r");
    if (!f) {
        printf("  FEHLER: %s nicht lesbar\n", pfad);
        g_fehler++;
        return;
    }
    const char *name = strrchr(pfad, '/') ? strrchr(pfad, '/') + 1 : pfad;
    ne_t *e = ne_neu();
    memset(g_letzt_da, 0, 65536u / 8u);
    stat_t s = {0};
    static char z[16384];
    uint8_t fr[300], a[300];
    int64_t vorige_ms = -1;
    bool vorige_lesen = false;
    uint16_t vorige_vp = 0;
    uint8_t vorige_n = 0;
    int fehler_gezeigt = 0;
    while (fgets(z, sizeof z, f)) {
        const char *m = strstr(z, " ms] ");
        const char *r = strstr(z, " RAHMEN ");
        if (!m || !r || z[0] == '#') continue;
        const char *k = strchr(z, '[');
        long long ms = k ? atoll(k + 1) : 0;
        bool md = strstr(z, "M\xE2\x86\x92" "D RAHMEN") != NULL;
        bool dm = strstr(z, "D\xE2\x86\x92" "M RAHMEN") != NULL;
        const char *b = strstr(r, " B: ");
        if (!b || (!md && !dm)) continue;
        uint16_t n = hex(b + 4, fr, sizeof fr);
        if (n < 4) continue;
        if (md) {
            s.md++;
            ne_rahmen(e, fr, n, ms, a, sizeof a);
            const dgus_rahmen_t rr = dgus_zerlegen(fr, n, true, 2);
            vorige_lesen = false;
            if (rr.cmd == 0x82 && rr.dn >= 4) {
                s.md_schreiben++;
                uint16_t vp = (uint16_t)((rr.d[0] << 8) | rr.d[1]);
                for (uint16_t i = 0; i + 1 < rr.dn - 2 + 1 && 2 + 2 * i + 1 < rr.dn; i++) {
                    uint16_t adr = (uint16_t)(vp + i);
                    g_letzt[adr] = (uint16_t)((rr.d[2 + 2 * i] << 8) | rr.d[3 + 2 * i]);
                    g_letzt_da[adr >> 3] |= (uint8_t)(1u << (adr & 7));
                }
            } else if (rr.cmd == 0x83 && rr.dn == 3) {
                s.md_lesen++;
                vorige_lesen = true;
                vorige_vp = (uint16_t)((rr.d[0] << 8) | rr.d[1]);
                vorige_n = rr.d[2];
            }
            vorige_ms = ms;
            continue;
        }
        // Antwort des echten Displays
        const dgus_rahmen_t rr = dgus_zerlegen(fr, n, true, 2);
        const bool crc = rr.crc == DGUS_CRC_OK;
        if (dgus_ist_ok_antwort(&rr)) {
            s.dm_ok++;
            uint16_t an = ne_ok_antwort(crc, a, sizeof a);
            if (an == n && memcmp(a, fr, n) == 0) s.dm_ok_gleich++;
            else PRUEFE(false, "%s @%lld ms: OK-Rahmen anders", name, ms);
        } else if (rr.cmd == 0x83 && rr.dn >= 3) {
            s.dm_daten++;
            const uint16_t vp = (uint16_t)((rr.d[0] << 8) | rr.d[1]);
            const uint8_t wn = rr.d[2];
            if (vorige_lesen && vorige_vp == vp && vorige_n == wn && vorige_ms >= 0) {
                s.antwort_n++;
                if ((uint32_t)(ms - vorige_ms) > s.antwort_max_ms) s.antwort_max_ms = (uint32_t)(ms - vorige_ms);
            }
            for (uint8_t i = 0; i < wn && 3 + 2 * i + 1 < rr.dn; i++) {
                const uint16_t adr = (uint16_t)(vp + i);
                const uint16_t soll = (uint16_t)((rr.d[3 + 2 * i] << 8) | rr.d[4 + 2 * i]);
                const uint16_t ist = ne_wort(e, adr);
                s.woerter++;
                if (soll == ist) {
                    s.gleich++;
                    continue;
                }
                const bool letzt = (g_letzt_da[adr >> 3] >> (adr & 7)) & 1u;
                if (letzt && g_letzt[adr] == soll) s.wiederholung++;
                else if (adr == NE_VP_TASTE) s.taste++;
                else if (adr == NE_VP_SEITE) s.seite++;
                else if (adr >= 0x1100 && adr <= 0x1109) s.eingabe++;
                else if (!ne_beschrieben(e, adr)) s.nie++;
                else {
                    s.unterschied++;
                    if (fehler_gezeigt++ < 10)
                        PRUEFE(false, "%s @%lld ms: VP %04X Display %04X, Emulation %04X", name, ms, adr, soll, ist);
                    else g_fehler++;
                }
                ne_wort_setzen(e, adr, soll);
            }
            uint16_t an = ne_lese_antwort(e, vp, wn, crc, a, sizeof a);
            if (an == n && memcmp(a, fr, n) == 0) s.aufbau_gleich++;
            else PRUEFE(false, "%s @%lld ms: Datenrahmen VP %04X ×%u anders aufgebaut", name, ms, vp, wn);
        } else {
            s.dm_andere++;
        }
        vorige_lesen = false;
    }
    fclose(f);
    printf("%s: Maschine %u Rahmen (%u Schreiben, %u Lesen) | Display: OK %u/%u gleich, Daten %u (Aufbau %u gleich), "
           "andere %u\n",
           name, s.md, s.md_schreiben, s.md_lesen, s.dm_ok_gleich, s.dm_ok, s.dm_daten, s.aufbau_gleich, s.dm_andere);
    printf("  Wörter %u: gleich %u, erklärt %u (Wiederholung %u, Taste %u, Seite %u, Eingabe %u, nie geschrieben %u), "
           "Unterschiede %u\n",
           s.woerter, s.gleich, s.wiederholung + s.taste + s.seite + s.eingabe + s.nie, s.wiederholung, s.taste,
           s.seite, s.eingabe, s.nie, s.unterschied);
    if (s.antwort_n)
        printf("  Antwortzeit des Originals: höchstens %u ms (%u Paare Lesen→Daten)\n",
               s.antwort_max_ms, s.antwort_n);
    printf("  Emulation: Tasten erneuert %u, CRC-Fehler %u, unbekannt %u, VP-Tabelle %u von %d Plätzen (voll: %u)\n",
           e->z.tasten_erneuert, e->z.crc_fehler, e->z.unbekannt, ne_belegt(e), NE_MAX_BELEGT, e->z.tabelle_voll);
    PRUEFE(e->z.tabelle_voll == 0, "VP-Tabelle ist übergelaufen");
    ne_frei(e);
}

int main(int argc, char **argv)
{
    feste_faelle();
    g_letzt = calloc(65536u, sizeof *g_letzt);
    g_letzt_da = calloc(65536u / 8u, 1);
    for (int i = 1; i < argc; i++) mitschnitt(argv[i]);
    free(g_letzt);
    free(g_letzt_da);
    printf(g_fehler ? "Emulation: %d Fehler\n" : "Emulation: alles gleich oder erklärt (%d Fehler)\n", g_fehler);
    return g_fehler ? 1 : 0;
}
