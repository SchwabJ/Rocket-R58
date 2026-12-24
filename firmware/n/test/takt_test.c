// Host-Test der Taktmessung (n_takt.c) an einem nachgebildeten Chip: seine Uhr geht falsch, seine Rahmen kommen verspätet an.
// Geprüft: Genauigkeit bei Verzögerung, Güte, Neustart, Überlauf von laufzeit_ms, Lücken, Stau, Vorschlag und wann es keinen gibt.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "n_takt.h"

static int fehler, pruefungen;
static const char *g_wo = "";
#define PRUEFE(x)                                                                     \
    do {                                                                              \
        pruefungen++;                                                                 \
        if (!(x)) {                                                                   \
            fehler++;                                                                 \
            printf("FEHLER %s:%d (%s): %s\n", __FILE__, __LINE__, g_wo, #x);          \
        }                                                                             \
    } while (0)

static ntk_t T;
static ntk_ergebnis_t E;
// Der Chip: Uhr von N in µs, seine Laufzeit in ms als Kommazahl, Abweichung des Takts in Promille
static double g_n_ms, g_chip_ms, g_promille;
static unsigned g_zufall = 1;

static unsigned zufall(unsigned n)
{
    g_zufall = g_zufall * 1103515245u + 12345u;
    return (g_zufall >> 16) % n;
}

// Verzögerung: meist 0–2 ms, jeder zehnte Rahmen bis 40 ms, jeder hundertste bis 400 ms (Kern-Sperre, WLAN)
static double verzug(void)
{
    const unsigned w = zufall(100);
    return w == 0 ? zufall(400) : w < 10 ? zufall(40) : zufall(3);
}

static void status(double spaet) { ntk_status(&T, (uint32_t)(uint64_t)g_chip_ms, (int64_t)(g_n_ms + spaet)); }

static void laufen(double s)
{
    for (double t = 0; t < s * 1000; t += 100) {
        // Der Chip sendet alle 100 ms seiner eigenen Zeit
        g_n_ms += 100 / (1 + g_promille / 1000);
        g_chip_ms += 100;
        status(verzug());
    }
}

static void neu(double promille, double n_ms, double chip_ms)
{
    ntk_init(&T);
    g_promille = promille;
    g_n_ms = n_ms;
    g_chip_ms = chip_ms;
}

static void ergebnis(void) { ntk_ergebnis(&T, &E); }

static void test_genauigkeit(void)
{
    g_wo = "Genauigkeit";
    static const double WERTE[] = {0, 1, -1, 3, -4.6, 10, -20, 30, -35, 60};
    for (size_t i = 0; i < sizeof WERTE / sizeof *WERTE; i++) {
        neu(WERTE[i], 3000, 2500);
        ergebnis();
        PRUEFE(E.guete == NTK_G_KEINE && E.gemessen_s == 0 && !E.vorschlag_da);
        ntk_korrektur(&T, 0);
        laufen(60);
        ergebnis();
        PRUEFE(E.guete == NTK_G_MISST && !E.vorschlag_da);          // noch zu kurz
        laufen(90);
        ergebnis();
        PRUEFE(E.guete == NTK_G_GUT && fabs(E.abweichung - WERTE[i]) < 0.3);
        laufen(900);
        ergebnis();
        PRUEFE(E.guete == NTK_G_GUT && fabs(E.abweichung - WERTE[i]) < 0.05 && E.unsicherheit < 0.1);
        PRUEFE(E.gemessen_s >= 570 && E.gemessen_s <= 600);         // nur die letzten zehn Minuten
        PRUEFE(E.vorschlag_da && E.noetig == (fabs(WERTE[i]) >= NTK_NOETIG_PROMILLE - 0.01));
        PRUEFE(T.neustarts == 0);
        int s = -1;
        PRUEFE(ntk_abweichung_promille(&T, &s) == (int)lround(WERTE[i]) && s == E.gemessen_s);
        PRUEFE(ntk_abweichung_promille(&T, NULL) == (int)lround(WERTE[i]));
    }
}

static void test_erwaermung(void)
{
    g_wo = "Erwärmung";
    neu(0, 0, 0);
    ntk_korrektur(&T, 0);
    laufen(1200);
    // Der Takt verschiebt sich um 8 Promille: Das Ergebnis folgt innerhalb des Rückblicks, dazwischen ist es als unruhig markiert
    g_promille = 8;
    laufen(300);
    ergebnis();
    PRUEFE(E.guete == NTK_G_MISST && !E.vorschlag_da);
    laufen(400);
    ergebnis();
    PRUEFE(E.guete == NTK_G_GUT && fabs(E.abweichung - 8) < 0.1);
}

static void test_vorschlag(void)
{
    g_wo = "Vorschlag";
    // Chip läuft 1 % nach: Korrektur muss um +10 größer werden (M2: positiv = schneller)
    neu(-10, 2000, 1000);
    laufen(300);
    ergebnis();
    PRUEFE(E.guete == NTK_G_GUT && !E.korrektur_bekannt && !E.vorschlag_da);   // Einstellung noch nicht gelesen
    ntk_korrektur(&T, 0);
    ergebnis();
    PRUEFE(E.vorschlag_da && E.noetig && E.vorschlag == 10 && !E.neustart_offen && !E.ausserhalb);
    // geschrieben, wirkt aber erst nach dem Neustart: kein zweiter Vorschlag obendrauf
    ntk_korrektur(&T, 10);
    laufen(300);
    ergebnis();
    PRUEFE(E.neustart_offen && !E.vorschlag_da && E.korrektur == 10);
    // Neustart: Takt stimmt, nichts zu tun
    g_chip_ms = 0;
    g_n_ms += 1500;
    g_promille = 0.4;
    laufen(5);
    PRUEFE(T.neustarts == 1);
    ntk_korrektur(&T, 10);
    laufen(300);
    ergebnis();
    PRUEFE(E.vorschlag_da && !E.noetig && E.vorschlag == 10 && !E.neustart_offen);
    // Kälter: jetzt 5 Promille zu langsam, die Korrektur kommt zur alten dazu
    g_promille = -5;
    laufen(900);
    ergebnis();
    PRUEFE(E.vorschlag_da && E.noetig && E.vorschlag == 15);
    // zurückgenommen, bevor der Chip neu startet: wieder wie vorher
    ntk_korrektur(&T, 15);
    ntk_korrektur(&T, 10);
    ergebnis();
    PRUEFE(E.vorschlag_da && E.vorschlag == 15);
    // an den Grenzen der Einstellung
    neu(-45, 2000, 1000);
    ntk_korrektur(&T, 0);
    laufen(300);
    ergebnis();
    PRUEFE(E.ausserhalb && E.vorschlag == 30);
    neu(45, 2000, 1000);
    ntk_korrektur(&T, 0);
    laufen(300);
    ergebnis();
    PRUEFE(E.ausserhalb && E.vorschlag == -30);
}

static void test_verworfen(void)
{
    g_wo = "verworfen";
    // −30 war falsch und wurde vom Chip verworfen: Er läuft ohne Korrektur 4 Promille nach. Richtig ist +4, nicht −26
    neu(-34, 2000, 1000);
    ntk_korrektur(&T, -30);
    laufen(60);
    g_promille = -4;
    ntk_verworfen(&T, true);
    laufen(5);
    ergebnis();
    PRUEFE(E.gemessen_s == 0);                                      // die Messung davor zählt nicht
    laufen(300);
    ergebnis();
    PRUEFE(E.verworfen && E.vorschlag_da && E.noetig && E.vorschlag == 4);
    ntk_verworfen(&T, true);                                        // jede RR_DIAG meldet es wieder: nicht neu beginnen
    ergebnis();
    PRUEFE(E.guete == NTK_G_GUT);

    // Die Uhr stimmt ohne Korrektur: Der falsche Wert muss trotzdem weg, sonst stört er nach jedem Netz-Ein erneut
    neu(30, 2000, 1000);
    ntk_korrektur(&T, 30);
    laufen(60);
    g_promille = 0;
    ntk_verworfen(&T, true);
    laufen(300);
    ergebnis();
    PRUEFE(E.verworfen && E.vorschlag_da && E.noetig && E.vorschlag == 0);

    // Der Wert war richtig, nur die Leitung gestört: nichts zu korrigieren, nur neu starten
    neu(0, 2000, 1000);
    ntk_korrektur(&T, 10);
    laufen(60);
    g_promille = -10;
    ntk_verworfen(&T, true);
    laufen(300);
    ergebnis();
    PRUEFE(E.verworfen && !E.noetig && !E.vorschlag_da && E.neustart_offen);
}

static void test_n_neu(void)
{
    g_wo = "N neu gestartet";
    // Der Chip läuft seit einer Stunde, N erst seit 2 s. Im Speicher steht +10, der Takt weicht trotzdem um −10 ab: Entweder
    // wirkt sie noch nicht oder sie reicht nicht. Kein Vorschlag, sondern der Neustart des Chips
    neu(-10, 2000, 3600000);
    ntk_korrektur(&T, 10);
    laufen(300);
    ergebnis();
    PRUEFE(E.guete == NTK_G_GUT && !E.vorschlag_da && !E.noetig && E.neustart_offen);
    // stimmt der Takt, ist nichts unklar
    neu(1, 2000, 3600000);
    ntk_korrektur(&T, 10);
    laufen(300);
    ergebnis();
    PRUEFE(E.vorschlag_da && !E.noetig && E.vorschlag == 10 && !E.neustart_offen);
    // ohne Korrektur im Speicher gibt es nichts, was offen sein könnte
    neu(-10, 2000, 3600000);
    ntk_korrektur(&T, 0);
    laufen(300);
    ergebnis();
    PRUEFE(E.vorschlag_da && E.vorschlag == 10);
    // nach dem Neustart des Chips ist es klar
    neu(-10, 2000, 3600000);
    ntk_korrektur(&T, 10);
    laufen(300);
    g_chip_ms = 0;
    laufen(5);
    ntk_korrektur(&T, 10);
    laufen(300);
    ergebnis();
    PRUEFE(E.vorschlag_da && E.noetig && E.vorschlag == 20);
}

static void test_neustart(void)
{
    g_wo = "Neustart";
    neu(5, 2000, 1000);
    ntk_korrektur(&T, 3);
    laufen(300);
    // Watchdog: 300 ms weg, laufzeit_ms beginnt bei 0
    g_chip_ms = 0;
    g_n_ms += 300;
    laufen(1);
    ergebnis();
    PRUEFE(T.neustarts == 1 && E.guete == NTK_G_KEINE && !E.korrektur_bekannt);
    // Neustart nach mehr als 24,8 Tagen Laufzeit: Die Differenz ist als int32_t positiv
    neu(5, 2000, 2600000000.0);
    laufen(200);
    g_chip_ms = 0;
    g_n_ms += 300;
    laufen(1);
    PRUEFE(T.neustarts == 1 && T.n == 0);
    // Neustart, während die Leitung weg war, und der neue Lauf dauert schon länger als der alte
    neu(5, 2000, 0);
    laufen(60);
    g_n_ms += 3600000;
    g_chip_ms = 1800000;
    laufen(1);
    PRUEFE(T.neustarts == 1 && T.n == 0);
    // Gegenprobe: Leitung eine Stunde weg, der Chip lief durch
    neu(5, 2000, 0);
    laufen(60);
    g_n_ms += 3600000 / 1.005;
    g_chip_ms += 3600000;
    laufen(1);
    PRUEFE(T.neustarts == 0 && T.n == 0);
}

static void test_ueberlauf(void)
{
    g_wo = "Überlauf";
    neu(4, 2000, 4294967296.0 - 200000);
    ntk_korrektur(&T, 0);
    laufen(600);
    ergebnis();
    PRUEFE(T.neustarts == 0 && E.guete == NTK_G_GUT && fabs(E.abweichung - 4) < 0.05 && E.gemessen_s > 500);
}

// Bezugspunkt nachziehen: 60 Tage am Stück, grob abgetastet, ohne dass eine Zahl überläuft (UBSan) oder die Messung springt
static void test_dauer(void)
{
    g_wo = "60 Tage";
    neu(-7, 2000, 1000);
    ntk_korrektur(&T, 0);
    for (long i = 0; i < 60L * 24 * 3600; i++) {
        g_n_ms += 1000 / 0.993;
        g_chip_ms += 1000;
        status(0);
        if (i % 86400 == 80000) {
            ergebnis();
            PRUEFE(E.guete == NTK_G_GUT && fabs(E.abweichung + 7) < 0.05);
        }
    }
    PRUEFE(T.neustarts == 0);
}

static void test_luecken(void)
{
    g_wo = "Lücken";
    neu(4, 2000, 1000);
    ntk_korrektur(&T, 0);
    laufen(200);
    // 4 s nichts: Die Messung läuft weiter
    g_n_ms += 4000 / 1.004;
    g_chip_ms += 4000;
    laufen(60);
    ergebnis();
    PRUEFE(E.guete == NTK_G_GUT && E.gemessen_s > 230 && fabs(E.abweichung - 4) < 0.1);
    // Stau: N kommt 8 s nicht zum Lesen, dann liegen alle Rahmen auf einmal da. Kein Neustart
    for (int i = 0; i < 80; i++) {
        g_n_ms += 100 / 1.004;
        g_chip_ms += 100;
        if (i == 0) status(8000);
        else ntk_status(&T, (uint32_t)g_chip_ms, T.letzte_ms);
    }
    laufen(300);
    ergebnis();
    PRUEFE(T.neustarts == 0 && T.korr_da);
    PRUEFE(E.guete == NTK_G_GUT && fabs(E.abweichung - 4) < 0.3);
}

int main(void)
{
    test_genauigkeit();
    test_erwaermung();
    test_vorschlag();
    test_verworfen();
    test_n_neu();
    test_neustart();
    test_ueberlauf();
    test_dauer();
    test_luecken();
    printf("takt_test: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    return fehler ? 1 : 0;
}
