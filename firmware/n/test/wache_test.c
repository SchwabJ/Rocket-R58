// Selbstüberwachung des ESP (n_wache.c): Wer meldet sich nicht mehr? Nur wenn niemand hängt, bekommt der Hardware-Watchdog sein Zeichen
// (main/wache.c). Anlass: Am 23.12.2026 blieb der ESP nach dem Einschalten der Maschine stehen und kam nicht von allein wieder.
#include <stdio.h>

#include "n_abbild.h"
#include "n_wache.h"

static int g_ok, g_schlecht;
#define PRUEFE(b, ...)                                                  \
    do {                                                                \
        if (b) g_ok++;                                                  \
        else g_schlecht++, printf("FEHLER Zeile %d: ", __LINE__), printf(__VA_ARGS__), printf("\n"); \
    } while (0)

static void lauf(uint32_t t0)   // t0: auch kurz vor dem Überlauf der 32-Bit-Uhr (alle 49 Tage)
{
    n_wache_t w;
    n_wache_neu(&w, t0);
    PRUEFE(n_wache_haengt(&w, t0) == NWA_KEINER, "direkt nach dem Start gilt nichts als hängend");

    // Nicht jedes Board hat eine Leitung: Ohne erstes Zeichen wird niemand erwartet
    PRUEFE(n_wache_haengt(&w, t0 + 10 * NWA_MATTER_MS) == NWA_KEINER, "wird erwartet, obwohl es das Board nicht hat");
    // Das erste Zeichen gibt, wer die Aufgabe anlegt. Läuft sie dann nie an, fällt es auf
    n_wache_puls(&w, NWA_LEITUNG, t0);
    PRUEFE(n_wache_haengt(&w, t0 + NWA_LEITUNG_MS) == NWA_KEINER, "Leitung: Frist noch nicht um");
    PRUEFE(n_wache_haengt(&w, t0 + NWA_LEITUNG_MS + 1) == NWA_LEITUNG, "Leitung läuft nie an und fällt nicht auf");

    // Eine lange, aber lebende Pause löst nicht aus
    uint32_t t = t0;
    for (int i = 0; i < 1000; i++) {
        t += NWA_LEITUNG_MS - 1;
        n_wache_puls(&w, NWA_LEITUNG, t);
        PRUEFE(n_wache_haengt(&w, t) == NWA_KEINER, "Leitung meldet sich und gilt als hängend");
    }

    // Matter zählt erst ab seinem ersten Zeichen: Startet es nicht, laufen Display und Leitung weiter
    n_wache_puls(&w, NWA_MATTER, t);
    const uint32_t m0 = t;
    while (t - m0 < NWA_MATTER_MS) {
        t += 1000;
        n_wache_puls(&w, NWA_LEITUNG, t);
        PRUEFE(n_wache_haengt(&w, t) == NWA_KEINER, "Matter: Frist noch nicht um (%u ms)", (unsigned)(t - m0));
    }
    t += 1000;
    n_wache_puls(&w, NWA_LEITUNG, t);
    PRUEFE(n_wache_haengt(&w, t) == NWA_MATTER, "Matter hängt und fällt nicht auf");
    n_wache_puls(&w, NWA_MATTER, t);
    PRUEFE(n_wache_haengt(&w, t) == NWA_KEINER, "Matter meldet sich wieder");

    // Zeitstempel einer anderen Aufgabe darf einen Tick neuer sein als die Uhr des Prüfers
    n_wache_puls(&w, NWA_LEITUNG, t + 5);
    PRUEFE(n_wache_haengt(&w, t) == NWA_KEINER, "Zeichen aus der nahen Zukunft gilt als hängend");
}

static void abbild(void)     // OTA: nur ein Abbild für dieses Board
{
    const nab_kennung_t zero = {NAB_MARKE, "Zero"}, xiao = {NAB_MARKE, "XIAO"}, zero2 = {NAB_MARKE, "Zero2"};
    nab_kennung_t ohne;
    memset(&ohne, 0xFF, sizeof ohne);
    PRUEFE(nab_passt(&zero, &zero, false), "eigenes Abbild abgelehnt");
    PRUEFE(!nab_passt(&xiao, &zero, true), "Abbild für den XIAO auf dem Zero angenommen");
    PRUEFE(!nab_passt(&zero, &xiao, false), "Abbild für den Zero auf dem XIAO angenommen");
    PRUEFE(!nab_passt(&zero2, &zero, true), "ähnlicher Name angenommen");
    PRUEFE(nab_passt(&ohne, &zero, true), "älteres Abbild ohne Kennung auf dem Zero abgelehnt");
    PRUEFE(!nab_passt(&ohne, &xiao, false), "Abbild ohne Kennung auf dem XIAO angenommen");
}

int main(void)
{
    abbild();
    lauf(0);
    lauf(12345);
    lauf(UINT32_MAX - 7000);
    lauf(UINT32_MAX - NWA_MATTER_MS / 2);
    printf("wache: %d Prüfungen, %d Fehler\n", g_ok + g_schlecht, g_schlecht);
    return g_schlecht != 0;
}
