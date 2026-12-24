// Wasser im Dampfkessel (gesamt_platine.c): Hinweise des ESP, wenn das Füllventil offen hängt oder die Sonde immer nass meldet
//. Der echte Regelkern merkt beides nicht. Kessel mit den Werten vom 23.12.2026.
#pragma once

static bool hinweis(const char *id)
{
    cJSON *o = rest_json("/api/v1/regel/diagnose");
    const cJSON *w;
    bool da = false;
    cJSON_ArrayForEach(w, cJSON_GetObjectItemCaseSensitive(o, "warnungen"))
        if (!strcmp(cJSON_GetObjectItemCaseSensitive(w, "id")->valuestring, id)) da = true;
    cJSON_Delete(o);
    return da;
}
static double wasser_wert(const char *name)
{
    cJSON *o = rest_json("/api/v1/regel/diagnose");
    const cJSON *w = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(o, "dampfwasser"), name);
    const double z = cJSON_IsNumber(w) ? w->valuedouble : NAN;
    cJSON_Delete(o);
    return z;
}
static void wasser_neu(double pegel)
{
    anlage_neu(94, 120);
    regler_kessel(0, 0.33, 6, 2);
    regler_kessel(1, 0.42, 4, 6.2);
    regler_pegel(pegel);
    PRUEFE(BIS(n_regel_bereit(&R) && warm(), 900), "nicht warm");
    laufen(120000);
}
static void wasser_bezug(int s)
{
    hebel(true);
    laufen(s * 1000);
    hebel(false);
    laufen(90000);
}

static void teil_wasser(void)
{
    g_wo = "Dampfkessel ohne Fehler";
    wasser_neu(1.1);
    for (int i = 0; i < 5; i++) wasser_bezug(28);
    PRUEFE(wasser_wert("bezuege_kalt") == 0 && !hinweis("diag_fuellventil"), "gewöhnliche Bezüge fallen auf: %.1f K/min", wasser_wert("bezug_k_min"));
    int milch = 0;
    for (; milch < 20; milch++) {    // Milch schäumen, während der Kaffee läuft
        hebel(true);
        laufen(6000);
        regler_dampf(1.5);
        laufen(20000);
        regler_dampf(0);
        laufen(3000);
        hebel(false);
        laufen(90000);
    }
    PRUEFE(Q.fuellungen > 0, "nie nachgefüllt");
    PRUEFE(!hinweis("diag_fuellventil") && !hinweis("diag_nachfuellen"), "Fehlalarm beim Schäumen: %.0f Bezüge, %.0f ml",
           wasser_wert("bezuege_kalt"), wasser_wert("verdampft_ml"));

    g_wo = "Füllventil hängt offen";
    wasser_neu(1.1);
    regler_ventil_haengt(5);
    wasser_bezug(28);
    wasser_bezug(28);
    PRUEFE(!hinweis("diag_fuellventil"), "Hinweis schon nach zwei Bezügen");
    wasser_bezug(28);
    PRUEFE(hinweis("diag_fuellventil") && !hinweis("diag_nachfuellen"), "kein Hinweis nach drei Bezügen: %.1f K/min, %.0f in Folge",
           wasser_wert("bezug_k_min"), wasser_wert("bezuege_kalt"));
    PRUEFE(!L.verriegelt && L.betrieb, "der Hinweis schaltet etwas ab");
    printf("  Füllventil: %.1f K/min, Pegel %.2f l beim Hinweis\n", wasser_wert("bezug_k_min"), L.pegel);

    g_wo = "Sonde meldet immer nass";
    wasser_neu(0.82);                // so viel Wasser passt zu 1400 W und 0,42 K/s
    regler_sonde_nass(true);
    const double voll = L.pegel;
    int n = 0;
    for (; n < 40 && !hinweis("diag_nachfuellen"); n++) {
        regler_dampf(1.5);
        laufen(25000);
        regler_dampf(0);
        laufen(120000);
    }
    const double weg = (voll - L.pegel) * 1000;
    printf("  Sonde immer nass: Hinweis nach %d Kännchen, %.0f ml verdampft\n", n, weg);
    PRUEFE(hinweis("diag_nachfuellen") && !hinweis("diag_fuellventil") && weg > 300 && weg < 550, "Hinweis nach %.0f ml", weg);
    PRUEFE(!L.verriegelt && L.betrieb, "der Hinweis schaltet etwas ab");
    esp_neu(3000, false, 0);
    laufen(3000);
    PRUEFE(BIS(g_esp_da && n_regel_bereit(&R), 60) && BIS(hinweis("diag_nachfuellen"), 60), "nach dem Neustart des ESP weg: %.0f ml",
           wasser_wert("verdampft_ml"));
    regler_sonde_nass(false);        // Sonde sauber: Die Platine füllt nach, der Hinweis geht von selbst
    PRUEFE(BIS(!hinweis("diag_nachfuellen"), 60), "Hinweis bleibt nach dem Nachfüllen");
}
