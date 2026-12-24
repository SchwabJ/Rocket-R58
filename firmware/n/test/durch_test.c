// Prüfung des Durchreichens (components/n_kern/src/n_durch.c) am Mac.
//
// 1. Byte-Treue: Die Display→Maschine-Ströme der Mitschnitte gehen in zufälliger Stückelung durch
//    ndr_display_bytes (Maschine→Display-Rahmen dazwischen in ndr_maschine_rahmen). Ohne anstehende Taste muss
//    die Ausgabe Byte für Byte der Eingabe gleichen, auch mit erlaubtem Einschleusen. Dazu Störbytes und halbe Rahmen.
// 2. Feste Fälle zum Einschleusen (n_durch.h): nur Wort 0 und CRC ändern sich, gleiche
//    Länge; kein Einschleusen bei zu wenig ruhigen Abfragen, naher Berührung, ohne Erlaubnis, falscher Seite,
//    falscher CRC, echter Taste (Sperre 60 s) oder anderem Rahmen; Quittung, Fristen, byteweise Stückelung.
// Aufruf: durch_test [mitschnitt …]   Rückgabe 0 = alles gut.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "n_dgus.h"
#include "n_durch.h"

static int g_fehler;

#define PRUEFE(b, ...)                                      \
    do {                                                    \
        if (!(b)) {                                         \
            g_fehler++;                                     \
            printf("  FEHLER %s:%d: ", __FILE__, __LINE__); \
            printf(__VA_ARGS__);                            \
            printf("\n");                                   \
        }                                                   \
    } while (0)

static uint32_t g_zufall = 12345;
static uint32_t zufall(void)
{
    g_zufall = g_zufall * 1103515245u + 12345u;
    return (g_zufall >> 16) & 0x7FFF;
}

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

// Antwort des Displays auf „Lesen VP 1000 ×3“ mit CRC
static void antwort(uint8_t *f, uint16_t taste, uint16_t seite, uint16_t w2)
{
    const uint8_t kopf[7] = {0x5A, 0xA5, 0x0C, 0x83, 0x10, 0x00, 0x03};
    memcpy(f, kopf, 7);
    const uint16_t w[3] = {taste, seite, w2};
    for (int i = 0; i < 3; i++) {
        f[7 + 2 * i] = (uint8_t)(w[i] >> 8);
        f[8 + 2 * i] = (uint8_t)(w[i] & 0xFF);
    }
    const uint16_t c = dgus_crc16_modbus(f + 3, 10);
    f[13] = (uint8_t)(c & 0xFF);
    f[14] = (uint8_t)(c >> 8);
}

// Bytes in Stücken (stueck 0 = zufällig 1…40) durchschicken, Ausgabe anhängen
static uint32_t schicken(ndr_t *d, const uint8_t *in, uint32_t n, int64_t ms, int stueck, uint8_t *aus)
{
    uint32_t o = 0;
    for (uint32_t i = 0; i < n;) {
        uint32_t k = stueck ? (uint32_t)stueck : 1 + zufall() % 40;
        if (k > n - i) k = n - i;
        uint8_t a[256 + NDR_ANTWORT_N];
        const uint16_t m = ndr_display_bytes(d, in + i, (uint16_t)k, ms, a, sizeof a);
        memcpy(aus + o, a, m);
        o += m;
        i += k;
    }
    return o;
}

// Ruhige Abfragen einspielen (Display auf Seite seite), Ausgabe muss gleich bleiben
static void ruhig(ndr_t *d, int anzahl, uint16_t seite, int64_t *ms)
{
    for (int i = 0; i < anzahl; i++) {
        uint8_t f[NDR_ANTWORT_N], a[64];
        antwort(f, 0, seite, 0);
        *ms += 200;
        ndr_schritt(d, *ms, a, sizeof a);
        const uint32_t m = schicken(d, f, sizeof f, *ms, 0, a);
        PRUEFE(m == sizeof f && memcmp(a, f, m) == 0, "ruhige Abfrage %d verändert", i);
    }
}

static void maschine_quittiert(ndr_t *d, int64_t ms)
{
    // Maschine: Schreiben VP 1000 = 0, VP 1001 = 7 (mit CRC)
    uint8_t f[16] = {0x5A, 0xA5, 0x09, 0x82, 0x10, 0x00, 0x00, 0x00, 0x00, 0x07};
    const uint16_t c = dgus_crc16_modbus(f + 3, 7);
    f[10] = (uint8_t)(c & 0xFF);
    f[11] = (uint8_t)(c >> 8);
    ndr_maschine_rahmen(d, f, 12, ms);
}

static void feste_faelle(void)
{
    printf("Feste Fälle\n");
    uint8_t f[NDR_ANTWORT_N], a[128];
    int64_t ms = 1000;
    ndr_t d;

    // Einschleusen: nach 3 ruhigen Abfragen wird die vierte Antwort ersetzt, byteweise gestückelt
    ndr_init(&d);
    ndr_erlauben(&d, true);
    PRUEFE(ndr_taste(&d, 26, 2, false, ms), "Taste nicht angenommen");
    ruhig(&d, 2, 2, &ms);   // erst 2 ruhige: noch nichts
    PRUEFE(d.z.ersetzt == 0, "zu früh ersetzt");
    ruhig(&d, 1, 2, &ms);
    antwort(f, 0, 2, 0x1234);
    ms += 200;
    uint32_t m = schicken(&d, f, sizeof f, ms, 1, a);
    PRUEFE(m == NDR_ANTWORT_N, "Länge %u", m);
    PRUEFE(d.z.ersetzt == 1, "nicht ersetzt");
    PRUEFE(a[7] == 0 && a[8] == 26, "Code %02X %02X", a[7], a[8]);
    PRUEFE(memcmp(a, f, 7) == 0 && memcmp(a + 9, f + 9, 4) == 0, "mehr als Wort 0 geändert");
    PRUEFE(dgus_crc16_modbus(a + 3, 10) == (uint16_t)(a[13] | (a[14] << 8)), "CRC falsch");
    PRUEFE(dgus_zerlegen(a, (uint16_t)m, true, 2).crc == DGUS_CRC_OK, "Zerleger: CRC nicht ok");
    // bis zur Quittung keine zweite Ersetzung
    PRUEFE(ndr_taste(&d, 27, 2, false, ms), "zweite Taste nicht angenommen");
    ruhig(&d, 4, 2, &ms);
    PRUEFE(d.z.ersetzt == 1, "vor der Quittung erneut ersetzt");
    maschine_quittiert(&d, ms);
    PRUEFE(d.z.quittiert == 1 && d.anzahl == 1, "Quittung nicht erkannt");
    ruhig(&d, 3, 2, &ms);   // nach der Quittung braucht es wieder 3 ruhige Abfragen
    antwort(f, 0, 2, 0);
    ms += 200;
    m = schicken(&d, f, sizeof f, ms, 0, a);
    PRUEFE(d.z.ersetzt == 2 && a[8] == 27, "zweite Taste nicht eingeschleust");

    // Quittung bleibt aus: nach 2 s verworfen
    ms += NDR_QUITTUNG_MS + 1;
    ndr_schritt(&d, ms, a, sizeof a);
    PRUEFE(d.z.verworfen_frist == 1 && d.anzahl == 0, "Quittungsfrist greift nicht");

    // Echte Taste in der gehaltenen Antwort: unverändert, Abbruch, 60 s Sperre
    ndr_init(&d);
    ndr_erlauben(&d, true);
    ms = 1000;
    ndr_taste(&d, 26, 2, false, ms);
    ruhig(&d, 3, 2, &ms);
    antwort(f, 9, 2, 0);
    ms += 200;
    m = schicken(&d, f, sizeof f, ms, 3, a);
    PRUEFE(m == sizeof f && memcmp(a, f, m) == 0, "echte Taste verändert");
    PRUEFE(d.z.abbruch_taste == 1 && d.anzahl == 0 && d.z.ersetzt == 0, "kein Abbruch bei echter Taste");
    PRUEFE(!ndr_taste(&d, 26, 2, false, ms + 1000), "Sperre greift nicht");
    PRUEFE(!ndr_taste(&d, 26, 2, false, ms + NDR_SPERRE_MS - 1), "Sperre zu kurz");
    PRUEFE(ndr_taste(&d, 26, 2, false, ms + NDR_SPERRE_MS), "Sperre endet nicht");
    // Berührung liegt < 10 s zurück: nichts einschleusen
    ndr_init(&d);
    ndr_erlauben(&d, true);
    ms = 1000;
    ruhig(&d, 1, 2, &ms);
    antwort(f, 9, 2, 0);   // echte Taste (ohne anstehende Taste: nur beobachtet)
    ms += 200;
    schicken(&d, f, sizeof f, ms, 0, a);
    ndr_taste(&d, 26, 2, false, ms);
    ruhig(&d, 5, 2, &ms);
    PRUEFE(d.z.ersetzt == 0, "trotz naher Berührung ersetzt");
    ms += NDR_BERUEHRUNG_MS;
    ndr_schritt(&d, ms, a, sizeof a);   // die erste Taste ist inzwischen abgelaufen
    PRUEFE(d.anzahl == 0, "alte Taste nicht abgelaufen");
    ndr_taste(&d, 26, 2, false, ms);
    antwort(f, 0, 2, 0);
    ms += 200;
    schicken(&d, f, sizeof f, ms, 0, a);
    PRUEFE(d.z.ersetzt == 1, "nach der Berührungsfrist nicht ersetzt");

    // Falsche Seite: unverändert, Abbruch
    ndr_init(&d);
    ndr_erlauben(&d, true);
    ms = 1000;
    ndr_taste(&d, 26, 7, false, ms);
    ruhig(&d, 4, 2, &ms);
    PRUEFE(d.z.abbruch_seite == 1 && d.z.ersetzt == 0 && d.anzahl == 0, "falsche Seite nicht abgebrochen");
    // Seite egal: die nächste Antwort wird ersetzt
    ndr_taste(&d, 26, NDR_SEITE_EGAL, false, ms);
    antwort(f, 0, 2, 0);
    ms += 200;
    schicken(&d, f, sizeof f, ms, 0, a);
    PRUEFE(d.z.ersetzt == 1, "Seite egal: nicht ersetzt");

    // Falsche CRC in der gehaltenen Antwort: unverändert, Abbruch
    ndr_init(&d);
    ndr_erlauben(&d, true);
    ms = 1000;
    ndr_taste(&d, 26, 2, false, ms);
    ruhig(&d, 3, 2, &ms);
    antwort(f, 0, 2, 0);
    f[14] ^= 0xFF;
    ms += 200;
    m = schicken(&d, f, sizeof f, ms, 0, a);
    PRUEFE(m == sizeof f && memcmp(a, f, m) == 0, "falsche CRC verändert");
    PRUEFE(d.z.abbruch_crc == 1 && d.z.ersetzt == 0, "falsche CRC nicht abgebrochen");

    // Anderer Rahmen (OK) bei anstehender Taste: unverändert, Taste bleibt; Störbyte 5A davor
    ndr_init(&d);
    ndr_erlauben(&d, true);
    ms = 1000;
    ndr_taste(&d, 26, 2, false, ms);
    ruhig(&d, 3, 2, &ms);
    const uint8_t ok[] = {0x5A, 0x5A, 0xA5, 0x05, 0x82, 0x4F, 0x4B, 0xA5, 0xEF};
    ms += 5;
    m = schicken(&d, ok, sizeof ok, ms, 1, a);
    PRUEFE(m == sizeof ok && memcmp(a, ok, m) == 0, "OK-Rahmen verändert");
    PRUEFE(d.z.halten_anders >= 1 && d.anzahl == 1, "Taste beim OK-Rahmen verloren");
    antwort(f, 0, 2, 0);
    ms += 5;
    schicken(&d, f, sizeof f, ms, 0, a);
    PRUEFE(d.z.ersetzt == 1, "nach dem OK-Rahmen nicht ersetzt");

    // Antwort bleibt stecken: nach 5 ms gehen die gehaltenen Bytes unverändert weiter, Taste bleibt
    ndr_init(&d);
    ndr_erlauben(&d, true);
    ms = 1000;
    ndr_taste(&d, 26, 2, false, ms);
    ruhig(&d, 3, 2, &ms);
    antwort(f, 0, 2, 0);
    ms += 200;
    uint8_t ges[64];
    uint32_t g = schicken(&d, f, 8, ms, 0, ges);
    PRUEFE(g == 0 && ndr_haelt(&d), "hält nicht");
    g += ndr_schritt(&d, ms + 2, ges + g, NDR_ANTWORT_N);
    PRUEFE(g == 0, "zu früh losgelassen");
    g += ndr_schritt(&d, ms + NDR_HALTEN_MAX_MS + 1, ges + g, NDR_ANTWORT_N);
    PRUEFE(g == 8 && !ndr_haelt(&d), "nicht losgelassen (%u)", g);
    g += schicken(&d, f + 8, sizeof f - 8, ms + 7, 0, ges + g);
    PRUEFE(g == sizeof f && memcmp(ges, f, g) == 0, "Bytes nach dem Loslassen verändert");
    PRUEFE(d.z.halten_frist == 1 && d.anzahl == 1 && d.z.ersetzt == 0, "Haltefrist falsch gezählt");

    // Ohne Erlaubnis (kein Strom von der Maschine, sicherer Modus): nie ersetzen, Taste läuft ab
    ndr_init(&d);
    ms = 1000;
    ndr_taste(&d, 26, 2, false, ms);
    ruhig(&d, 10, 2, &ms);
    PRUEFE(d.z.ersetzt == 0, "ohne Erlaubnis ersetzt");
    ndr_schritt(&d, 1000 + NDR_WARTEN_MAX_MS + 1, a, sizeof a);
    PRUEFE(d.anzahl == 0 && d.z.verworfen_frist == 1, "Wartefrist greift nicht");

    // Schlange und Code 0
    ndr_init(&d);
    PRUEFE(!ndr_taste(&d, 0, 2, false, ms), "Code 0 angenommen");
    for (int i = 0; i < NDR_SCHLANGE; i++) ndr_taste(&d, 26, 2, false, ms);
    PRUEFE(!ndr_taste(&d, 26, 2, false, ms), "volle Schlange nimmt an");
}

// Eine Abfrage des Displays (steht auf echt_seite) durchreichen, Wort 0/1 der Ausgabe prüfen, CRC prüfen
static void abfrage_erwarten(ndr_t *d, int64_t *ms, uint16_t echt_seite, uint16_t code, uint16_t seite, const char *was)
{
    uint8_t f[NDR_ANTWORT_N], a[128];
    antwort(f, 0, echt_seite, 0x0042);
    *ms += 200;
    const uint32_t m = schicken(d, f, sizeof f, *ms, 0, a);
    PRUEFE(m == sizeof f, "%s: Länge %u", was, m);
    PRUEFE(a[7] == (code >> 8) && a[8] == (code & 0xFF), "%s: Code %02X%02X statt %u", was, a[7], a[8], code);
    PRUEFE(a[9] == (seite >> 8) && a[10] == (seite & 0xFF), "%s: Seite %02X%02X statt %u", was, a[9], a[10], seite);
    PRUEFE(a[11] == 0 && a[12] == 0x42, "%s: Wort 2 verändert", was);
    PRUEFE(dgus_crc16_modbus(a + 3, 10) == (uint16_t)(a[13] | (a[14] << 8)), "%s: CRC falsch", was);
}

static void seitenmeldungen(void)
{
    printf("Seitenmeldungen\n");
    ndr_t d;
    int64_t ms = 1000;
    ndr_init(&d);
    ndr_erlauben(&d, true);
    PRUEFE(!ndr_seite(&d, 0, ms), "Seite 0 angenommen");
    PRUEFE(ndr_seite(&d, 23, ms) && ndr_seite(&d, 4, ms) && ndr_taste(&d, 1, 4, false, ms), "Folge nicht angenommen");
    // das echte Display steht auf Seite 2; erst 3 ruhige Abfragen, dann die Meldung „23“
    ruhig(&d, 3, 2, &ms);
    abfrage_erwarten(&d, &ms, 2, 0, 23, "Meldung 23");
    PRUEFE(d.z.seitenmeldungen == 1 && d.anzahl == 2 && !d.ersetzt, "Meldung 23 falsch gezählt");
    for (int i = 0; i < 3; i++) abfrage_erwarten(&d, &ms, 2, 0, 23, "Überlagerung 23");
    abfrage_erwarten(&d, &ms, 2, 0, 4, "Meldung 4");
    for (int i = 0; i < 3; i++) abfrage_erwarten(&d, &ms, 2, 0, 4, "Überlagerung 4");
    abfrage_erwarten(&d, &ms, 2, 1, 4, "Taste 1 auf Seite 4");
    PRUEFE(d.z.ersetzt == 1 && d.z.seitenmeldungen == 2 && d.z.ueberlagert == 6, "Zähler %u/%u/%u", d.z.ersetzt,
           d.z.seitenmeldungen, d.z.ueberlagert);
    maschine_quittiert(&d, ms);
    PRUEFE(d.anzahl == 0 && !d.virt, "Folge nicht beendet");
    abfrage_erwarten(&d, &ms, 2, 0, 2, "danach wieder die echte Seite");

    // Die Maschine schaltet selbst um (Schreiben VP 0084 = 5A01 0005): die Überlagerung endet
    ndr_init(&d);
    ndr_erlauben(&d, true);
    ms = 1000;
    ndr_seite(&d, 23, ms);
    ndr_taste(&d, 1, 23, false, ms);
    ruhig(&d, 3, 2, &ms);
    abfrage_erwarten(&d, &ms, 2, 0, 23, "Meldung");
    PRUEFE(d.virt, "nicht überlagert");
    uint8_t w[12] = {0x5A, 0xA5, 0x09, 0x82, 0x00, 0x84, 0x5A, 0x01, 0x00, 0x05};
    const uint16_t wc = dgus_crc16_modbus(w + 3, 7);
    w[10] = (uint8_t)(wc & 0xFF);
    w[11] = (uint8_t)(wc >> 8);
    ndr_maschine_rahmen(&d, w, sizeof w, ms);
    PRUEFE(!d.virt, "Umschalten der Maschine beendet die Überlagerung nicht");
    abfrage_erwarten(&d, &ms, 2, 0, 2, "nach Umschalten");

    // Echte Berührung während der Folge: unverändert durch, alles verworfen, keine Überlagerung mehr
    ndr_init(&d);
    ndr_erlauben(&d, true);
    ms = 1000;
    ndr_seite(&d, 23, ms);
    ndr_taste(&d, 1, 23, false, ms);
    ruhig(&d, 3, 2, &ms);
    abfrage_erwarten(&d, &ms, 2, 0, 23, "Meldung");
    uint8_t f[NDR_ANTWORT_N], a[128];
    antwort(f, 9, 2, 0);
    ms += 200;
    const uint32_t m = schicken(&d, f, sizeof f, ms, 0, a);
    PRUEFE(m == sizeof f && memcmp(a, f, m) == 0 && d.anzahl == 0 && !d.virt, "Berührung nicht unverändert");

    // Ohne Erlaubnis keine Überlagerung
    ndr_init(&d);
    ms = 1000;
    ndr_seite(&d, 23, ms);
    ruhig(&d, 6, 2, &ms);
    PRUEFE(d.z.seitenmeldungen == 0 && !d.virt, "ohne Erlaubnis gemeldet");
}

// Mitschnitt: D→M-Rahmen als Strom (mit Störbytes und halben Rahmen), M→D-Rahmen zur Beobachtung
static void mitschnitt(const char *pfad)
{
    FILE *fp = fopen(pfad, "r");
    if (!fp) {
        printf("  FEHLER: %s nicht lesbar\n", pfad);
        g_fehler++;
        return;
    }
    const char *name = strrchr(pfad, '/') ? strrchr(pfad, '/') + 1 : pfad;
    ndr_t d;
    ndr_init(&d);
    ndr_erlauben(&d, true);   // erlaubt, aber keine Taste: nichts darf sich ändern
    static char z[16384];
    static uint8_t ein[1 << 20], aus[(1 << 20) + 64];
    uint32_t en = 0, an = 0, rahmen = 0;
    uint8_t fr[300];
    int64_t ms = 0;
    while (fgets(z, sizeof z, fp)) {
        const char *r = strstr(z, " RAHMEN ");
        const char *k = strchr(z, '[');
        if (!r || z[0] == '#' || !k) continue;
        const int64_t t = atoll(k + 1);
        if (t > ms) ms = t;
        const bool md = strstr(z, "M\xE2\x86\x92" "D RAHMEN") != NULL;
        const bool dm = strstr(z, "D\xE2\x86\x92" "M RAHMEN") != NULL;
        const char *b = strstr(r, " B: ");
        if (!b || (!md && !dm)) continue;
        const uint16_t n = hex(b + 4, fr, sizeof fr);
        if (n < 4) continue;
        if (md) {
            ndr_maschine_rahmen(&d, fr, n, ms);
            continue;
        }
        if (en + n + 8 > sizeof ein) break;
        uint32_t von = en;
        if (zufall() % 50 == 0) ein[en++] = 0x5A;                  // Störbyte, wie es auf der Leitung vorkommt
        memcpy(ein + en, fr, n);
        en += n;
        if (zufall() % 80 == 0 && n > 5) en -= 3;                  // abgebrochener Rahmen
        an += schicken(&d, ein + von, en - von, ms, 0, aus + an);
        an += ndr_schritt(&d, ms + 10, aus + an, NDR_ANTWORT_N);  // Pause zwischen den Rahmen
        rahmen++;
    }
    fclose(fp);
    PRUEFE(an == en && memcmp(ein, aus, en) == 0, "%s: Ausgabe weicht ab (%u statt %u Byte)", name, an, en);
    PRUEFE(d.z.ersetzt == 0 && d.z.halten_anders == 0 && d.z.halten_frist == 0, "%s: ohne Taste gehalten", name);
    printf("  %s: %u Rahmen D→M, %u Byte bytegleich, %u Abfragen VP 1000\n", name, rahmen, en, d.z.abfragen);
}

// Zufallsströme: echte Antworten, OK-Rahmen, Störbytes, halbe Rahmen, Kopf-Trümmer (5A A5 0C 83 …).
// Ohne Taste: Ausgabe bytegleich. Mit dauernd anstehenden Tasten: gleiche Länge, und jede Abweichung liegt
// in einer ersetzten Antwort mit gültiger CRC.
static void zufallsstrom(bool mit_tasten)
{
    static uint8_t ein[400000], aus[400000 + 64];
    ndr_t d;
    ndr_init(&d);
    ndr_erlauben(&d, true);
    uint32_t en = 0, an = 0;
    int64_t ms = 1000;
    while (en < sizeof ein - 64) {
        const uint32_t von = en;
        const uint32_t w = zufall() % 10;
        if (w < 5) {   // Antwort auf VP 1000 ×3, meist ruhig
            antwort(ein + en, zufall() % 20 == 0 ? (uint16_t)(1 + zufall() % 50) : 0, 2, (uint16_t)zufall());
            en += NDR_ANTWORT_N;
        } else if (w < 7) {
            const uint8_t ok[] = {0x5A, 0xA5, 0x05, 0x82, 0x4F, 0x4B, 0xA5, 0xEF};
            memcpy(ein + en, ok, sizeof ok);
            en += sizeof ok;
        } else if (w < 9) {   // Trümmer einer Antwort
            antwort(ein + en, 0, 2, 0);
            en += 1 + zufall() % (NDR_ANTWORT_N - 1);
        } else {
            for (uint32_t i = 0, k = 1 + zufall() % 6; i < k; i++) ein[en++] = (uint8_t)(zufall() % 3 ? zufall() : 0x5A);
        }
        if (mit_tasten && d.anzahl == 0) ndr_taste(&d, 26, 2, false, ms);
        an += schicken(&d, ein + von, en - von, ms, 0, aus + an);
        ms += zufall() % 3 == 0 ? 200 : 1;
        an += ndr_schritt(&d, ms, aus + an, NDR_ANTWORT_N);
        if (mit_tasten && zufall() % 4 == 0) maschine_quittiert(&d, ms);
    }
    an += ndr_schritt(&d, ms + 100, aus + an, NDR_ANTWORT_N);
    PRUEFE(an == en, "Zufallsstrom%s: %u statt %u Byte", mit_tasten ? " mit Tasten" : "", an, en);
    if (!mit_tasten) {
        PRUEFE(memcmp(ein, aus, en) == 0 && d.z.ersetzt == 0, "Zufallsstrom ohne Taste verändert");
    } else {
        // Jede Abweichung muss in einer gültigen, ersetzten Antwort liegen
        uint32_t abweichend = 0;
        for (uint32_t i = 0; i + NDR_ANTWORT_N <= en && an == en; i++) {
            if (memcmp(ein + i, aus + i, NDR_ANTWORT_N) == 0 || ein[i] != 0x5A || memcmp(ein + i, aus + i, 7) != 0)
                continue;
            const uint8_t *f = aus + i;
            if (f[2] == 0x0C && f[3] == 0x83 && f[4] == 0x10 && f[5] == 0x00 && f[6] == 0x03 && f[8] == 26 &&
                dgus_crc16_modbus(f + 3, 10) == (uint16_t)(f[13] | (f[14] << 8))) {
                abweichend++;
                i += NDR_ANTWORT_N - 1;
            }
        }
        uint32_t ungleich = 0;
        for (uint32_t i = 0; i < en && an == en; i++) ungleich += ein[i] != aus[i];
        PRUEFE(abweichend == d.z.ersetzt && d.z.ersetzt > 100, "ersetzt %u, gefunden %u", d.z.ersetzt, abweichend);
        PRUEFE(ungleich <= 4 * d.z.ersetzt, "Abweichungen außerhalb ersetzter Antworten (%u Byte)", ungleich);
        printf("  Zufallsstrom mit Tasten: %u Byte, %u ersetzt, %u quittiert, %u echte Tasten abgebrochen\n", en,
               d.z.ersetzt, d.z.quittiert, d.z.abbruch_taste);
    }
}

int main(int argc, char **argv)
{
    feste_faelle();
    seitenmeldungen();
    printf("Zufallsströme\n");
    zufallsstrom(false);
    zufallsstrom(true);
    printf("Mitschnitte (Byte-Treue ohne Taste)\n");
    for (int i = 1; i < argc; i++) mitschnitt(argv[i]);
    printf(g_fehler ? "durch_test: %d Fehler\n" : "durch_test: alles gut\n", g_fehler);
    return g_fehler ? 1 : 0;
}
