// Wartung und geführtes Rückspülen (gesamt_platine.c): echter Regelkern und or_anzeige.c, dazu der Satz mit den Seiten 35 und 36.
// Am Display getippt, am Hebel gezogen. Ohne diese Seiten im Satz (älterer Stand in B_T5_eigen) läuft der Teil nicht.
#pragma once
#include "n_glyphen.h"
#include "n_shots.h"

static int spuel_bild(void)                      // nsh_spuel_t der Anweisung auf Seite 36, −1 = keine, −2 = nur die Taste
{
    if (da_vp(NANZ_VP_SP_BILD) != NSH_G_KOPIE || !da_vp(NANZ_VP_SP_BILD + 1)) return -1;
    if (da_vp(NANZ_VP_SP_BILD + 2) == NSH_SPUEL_KNOPF) return -2;
    return (10 * (da_vp(NANZ_VP_SP_BILD + 9) - NSH_SPUEL_TEXT) + da_vp(NANZ_VP_SP_BILD + 11) / NSH_SPUEL_H) % NSH_SP_N;
}

static int spuel_tafel(void)                     // dieselbe Anweisung als Kopie über der Bezugsseite oder der Hauptseite, −1 = dort nicht zugedeckt
{
    const uint16_t vp = DA.seite == 3 ? NSH_VP_WAAGE : NSH_VP_LEISTE;
    if ((DA.seite != 3 && DA.seite != 2) || da_vp(vp) != NSH_G_KOPIE || da_vp(vp + 1) != 4 || da_vp(vp + 2) != 36) return -1;
    return (10 * (da_vp(vp + 16) - NSH_SPUEL_TEXT) + da_vp(vp + 18) / NSH_SPUEL_H) % NSH_SP_N;
}

// Die Pumpe läuft ab dem Hebel ohne Pause durch (Vorbrühen ist beim Rückspülen aus)
static int g_pumpe_stand;
static void spuel_zug(int s)
{
    hebel(true);
    g_pumpe_stand = 0;
    for (int i = 0; i < s * 10; i++) {
        laufen(100);
        if (i >= 5 && !(R.status.ausgaenge >> RR_A_PUMPE & 1)) g_pumpe_stand++;
    }
    hebel(false);
    laufen(12000);
}

static void teil_wartung(void)
{
    bool da = false;
    for (int i = 0; i < da_tasten_n; i++) da = da || (da_tasten[i].seite == 4 && da_tasten[i].wert == 150);
    if (!da) {
        printf("  Satz ohne die Seite „Wartung“: nicht geprüft\n");
        return;
    }
    g_wo = "Geführtes Rückspülen";
    anlage_neu(94, 120);
    PRUEFE(BIS(n_regel_bereit(&R) && warm(), 2400), "nicht warm");
    laufen(5000);
    n_regel_einst_schreiben(&R, RR_E_VORBRUEHEN_AN, 1, 0);
    n_regel_einst_schreiben(&R, RR_E_VORBRUEHEN_MS, 3000, 0);
    n_regel_einst_schreiben(&R, RR_E_VORBRUEHEN_PAUSE, 5000, 0);
    laufen(2000);
    const nrg_einst_t *va = n_regel_einst(&R, RR_E_VORBRUEHEN_AN);
    const bool vorbr = va && va->max > va->min;
    PRUEFE(!vorbr || va->wert == 1, "Vorbrühen ist nicht an");
    spuel_zug(27);
    PRUEFE(!vorbr || (g_pumpe_stand >= 40 && g_pumpe_stand <= 60), "Vorbrühen im Shot: Pumpe steht %d00 ms", g_pumpe_stand);
    spuel_zug(27);
    const int32_t gesamt = K->l.gesamt;
    PRUEFE(gesamt == 2, "%d Bezüge", (int)gesamt);
    PRUEFE(wischen(4) && tippen(150), "Menü, Wartung");
    laufen(2000);
    PRUEFE(DA.seite == 35 && da_vp(0x3100) == 3, "Seite %d, Stand %u", DA.seite, da_vp(0x3100));
    PRUEFE(tippen(157), "geführt");
    laufen(2000);
    PRUEFE(DA.seite == 36 && spuel_bild() == -2 && !K->l.reinigung_an, "vor Start: Seite %d, Bild %d", DA.seite, spuel_bild());
    PRUEFE(tippen(NANZ_T_SP_START), "Start");
    laufen(2000);
    PRUEFE(DA.seite == 36 && spuel_bild() == NSH_SP_HOCH && K->l.reinigung_an, "Start: Seite %d, Bild %d", DA.seite, spuel_bild());
    PRUEFE(!n_regel_vorbr_an(&R) && (!vorbr || n_regel_einst(&R, RR_E_VORBRUEHEN_AN)->wert == 1), "Vorbrühen aus, nach außen an");

    hebel(true);
    laufen(3000);
    PRUEFE(DA.seite == 3 && !da_vp(0x3120) && spuel_tafel() == NSH_SP_SPUELEN && da_vp(NSH_VP_WAAGE + 11) / NSH_SPUEL_ZAHL_H >= 3,
           "Bezugsseite %d: Uhr %u, Anweisung %d, y %u", DA.seite, da_vp(0x3120), spuel_tafel(), da_vp(NSH_VP_WAAGE + 11));
    laufen(8000);
    PRUEFE(!da_vp(0x3120) && spuel_tafel() == NSH_SP_RUNTER, "bei 0: Uhr %u, Anweisung %d", da_vp(0x3120), spuel_tafel());
    hebel(false);
    // Das Mainboard hält die Bezugsseite noch 5 s und geht über die Hauptseite zurück: Überall steht „Pause“, nie eine Lücke
    int davon[37] = {0};
    for (int i = 0; i < 120; i++) {
        laufen(100);
        const int zeigt = DA.seite == 36 ? spuel_bild() : spuel_tafel();
        davon[DA.seite < 37 ? DA.seite : 0]++;
        PRUEFE(i < 5 || i > 95 || zeigt == NSH_SP_PAUSE, "%d00 ms nach dem Hebel, Seite %d: Anweisung %d", i + 1, DA.seite, zeigt);
    }
    printf("  Pause: %d00 ms auf 3, %d00 ms auf 2, %d00 ms auf 36\n", davon[3], davon[2], davon[36]);
    PRUEFE(davon[3] + davon[2] + davon[36] == 120 && davon[3] > 30, "andere Seite dazwischen");
    PRUEFE(DA.seite == 36 && da_vp(0x3126) == 2, "nach Zug 1: Seite %d, Zähler %u", DA.seite, da_vp(0x3126));
    laufen(90000);
    PRUEFE(DA.seite == 36, "die Seite bleibt: %d", DA.seite);
    for (int i = 2; i <= 10; i++) {
        spuel_zug(10);
        PRUEFE(!g_pumpe_stand, "Zug %d: Pumpe steht %d00 ms", i, g_pumpe_stand);
        if (i != 5) continue;
        PRUEFE(DA.seite == 36 && spuel_bild() == NSH_SP_SIEB, "nach fünf: Seite %d, Bild %d", DA.seite, spuel_bild());
        PRUEFE(tippen(NANZ_T_SP_START), "Weiter");
        laufen(2000);
        PRUEFE(spuel_bild() == NSH_SP_HOCH, "nach Weiter: Bild %d", spuel_bild());
    }
    PRUEFE(DA.seite == 36 && spuel_bild() == NSH_SP_FERTIG && !K->l.reinigung_an, "fertig: Seite %d, Bild %d", DA.seite, spuel_bild());
    PRUEFE(!vorbr || n_regel_vorbr_an(&R), "Vorbrühen nicht zurück");
    PRUEFE(K->l.gesamt == gesamt, "Statistik: %d", (int)K->l.gesamt);
    for (int i = 0; i < 10; i++) PRUEFE(nl_bezug_nr(&K->l, i)->klasse == NLK_REINIGUNG, "Bezug %d: Klasse %d", i, nl_bezug_nr(&K->l, i)->klasse);
    laufen(70000);                       // fertig: Ohne Taste führt das Mainboard wieder zur Hauptseite
    PRUEFE(DA.seite == 2, "nach dem Ende: Seite %d", DA.seite);
    PRUEFE(wischen(4) && tippen(150), "Menü, Wartung");
    laufen(2000);
    PRUEFE(DA.seite == 35 && da_vp(0x3100) == 1, "erledigt: Seite %d, Stand %u", DA.seite, da_vp(0x3100));
    PRUEFE(DA.seite == 35, "Wartung: %d", DA.seite);

    g_wo = "Rückspülen abgebrochen";
    PRUEFE(tippen(157), "geführt");
    laufen(2000);
    PRUEFE(tippen(NANZ_T_SP_START), "Start");
    laufen(2000);
    spuel_zug(10);
    PRUEFE(DA.seite == 36 && tippen(158), "zurück von Seite %d", DA.seite);
    laufen(2000);
    PRUEFE(!vorbr || n_regel_vorbr_an(&R), "Vorbrühen nicht zurück");
    spuel_zug(27);
    PRUEFE(DA.seite == 2 && K->l.gesamt == gesamt + 1 && nl_bezug_nr(&K->l, 0)->klasse == NLK_BEZUG, "Seite %d, %d Bezüge", DA.seite,
           (int)K->l.gesamt);

    g_wo = "Shot bei offener Anleitung";
    PRUEFE(wischen(4) && tippen(150), "Menü, Wartung");
    laufen(2000);
    PRUEFE(tippen(157), "geführt");
    laufen(2000);
    PRUEFE(tippen(NANZ_T_SP_START), "Start");
    laufen(2000);
    spuel_zug(27);
    PRUEFE(DA.seite == 2 && !K->l.reinigung_an && K->l.gesamt == gesamt + 2, "Seite %d, %d Bezüge", DA.seite, (int)K->l.gesamt);
}

// Vorbrühen steht im Rezept (Seite 99 ohne eigene Menüzeile). Ohne aktives Rezept gilt es direkt an der Maschine: Shots ›
// „Ohne Rezept“ › Bearbeiten. Auf 99 wechselt das Display selbst, der echte Kern muss die Seite übernehmen und die Tasten weiterreichen
static int g_vorbr_taste;                       // letzte Taste, die der ESP von Seite 99 bekam
static void vorbr_horcher(void *ctx, uint8_t typ, const uint8_t *nutz, size_t n, int64_t ms)
{
    (void)ctx;
    (void)ms;
    rr_anzeige_t m;
    if (typ == RR_ANZEIGE && rr_unpack_anzeige(nutz, n, &m) && m.art == RR_ANZ_TASTE && m.seite == 99) g_vorbr_taste = m.taste;
}

static bool auf_rezept(void)
{
    if (!wischen(4) || !tippen(NSH_T_MENUE_REZEPTE)) return false;
    laufen(3000);
    if (DA.seite != 26 || !tippen(NSH_T_ZEILE)) return false;
    laufen(3000);
    return DA.seite == 31 && wischen(99);
}

static void teil_vorbruehen(void)
{
    g_wo = "Vorbrühen";
    anlage_neu(94, 120);
    PRUEFE(n_regel_zusatz(&R, vorbr_horcher, NULL), "kein Platz für den Horcher");
    PRUEFE(BIS(n_regel_bereit(&R) && warm(), 2400), "nicht warm");
    laufen(5000);
    PRUEFE(auf_rezept(), "Menü, Shots, Ohne Rezept, Bearbeiten: Seite %d", DA.seite);
    laufen(5000);
    PRUEFE(DA.seite == 99, "die Seite bleibt nicht: %d", DA.seite);
    const nrg_einst_t *e = n_regel_einst(&R, RR_E_VORBRUEHEN_MS), *an = n_regel_einst(&R, RR_E_VORBRUEHEN_AN);
    const bool kann = e && e->max > e->min;
    PRUEFE(!an || !an->wert, "Vorbrühen ist schon an");
    g_vorbr_taste = 0;
    PRUEFE(tippen(NSH_T_WERT + 2 * NSH_W_VORBR + 1), "Plus");
    laufen(4000);
    PRUEFE(g_vorbr_taste == NSH_T_WERT + 2 * NSH_W_VORBR + 1, "beim ESP kam %d an", g_vorbr_taste);
    PRUEFE(DA.seite == 99, "Seite %d", DA.seite);
    PRUEFE(kann ? an->wert == 1 && e->wert == e->min : !an || !an->wert, "an %d, %d ms", an ? (int)an->wert : -1, e ? (int)e->wert : -1);
    printf("  Vorbrühen: Hauptplatine %s\n", kann ? "kann es, Wert geschrieben" : "kann es nicht");
    PRUEFE(wischen(31), "Pfeil zurück");
    laufen(2000);
    PRUEFE(DA.seite == 31, "zurück: %d", DA.seite);
    PRUEFE(wischen(99), "noch einmal");
    laufen(70000);                              // ohne Taste führt das Mainboard wieder zur Hauptseite
    PRUEFE(DA.seite == 2, "nach der Ruhe: %d", DA.seite);
    PRUEFE(auf_rezept(), "noch einmal von vorn: Seite %d", DA.seite);
    laufen(2000);
    esp_aus();
    laufen(20000);
    tippen(NSH_T_WERT + 2 * NSH_W_VORBR + 1);
    laufen(2000);
    PRUEFE(DA.seite == 39, "ohne ESP getippt: Seite %d", DA.seite);
}
