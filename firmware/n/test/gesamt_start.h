// Einrichtung vom Werkszustand bis zur Freigabe über die Web-API (gesamt_platine.c): richtig verdrahtet, Fühler vertauscht,
// Heizungen vertauscht, beides, Abbruch mittendrin und Werkseinstellung danach. Vor der Freigabe heizt und füllt nichts
// außer den Ausgängen, die der Assistent im Service selbst schaltet (gesamt_regeln.h prüft das in jedem Takt).
#pragma once

// POST platine/einrichtung; liefert den HTTP-Status, die Antwort steht in antwort
static char antwort[600];
static int einr(const char *schritt, const char *ergebnis, bool wasser_kommt)
{
    char k[160];
    snprintf(k, sizeof k, "{\"schritt\":\"%s\",\"ergebnis\":\"%s\"%s}", schritt, ergebnis, wasser_kommt ? ",\"wasser_kommt\":true,\"pumpe_still\":true" : "");
    const int s = rest("POST", "/api/v1/platine/einrichtung", k, antwort, sizeof antwort);
    notiz("Einrichtung %s %s: %d %s", schritt, ergebnis, s, antwort);
    laufen(200);
    return s;
}

// Stand eines Schritts, "" = unbekannt; text bekommt den Satz dazu
static const char *einr_stand(const char *id, char *text, size_t max)
{
    static char stand[24];
    stand[0] = 0;
    if (text) text[0] = 0;
    cJSON *o = rest_json("/api/v1/platine/einrichtung");
    const cJSON *l = o ? cJSON_GetObjectItemCaseSensitive(o, "schritte") : NULL, *s;
    cJSON_ArrayForEach(s, l) {
        if (strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(s, "id")), id)) continue;
        const char *v = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(s, "stand"));
        if (v) snprintf(stand, sizeof stand, "%s", v);
        v = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(s, "text"));
        if (v && text) snprintf(text, max, "%s", v);
    }
    cJSON_Delete(o);
    return stand;
}

static void werk_anlage(const char *wo, bool fuehler_tausch, bool ssr_tausch)
{
    g_wo = wo;
    g_werk = true;
    anlage_neu(20, 20);
    g_werk = false;
    regler_vertauscht(fuehler_tausch, ssr_tausch);   // nach anlage_neu(), die steckt richtig
}

// Gesperrt: keine Freigabe, kein EIN, 60 s lang keine Last, auch nicht mit trockener Sonde
static void gesperrt_ab_werk(void)
{
    PRUEFE(BIS(n_regel_bereit(&R), 30), "ESP hat nicht alle Einstellungen gelesen");
    laufen(2000);
    PRUEFE(!L.kennlinie && !L.betrieb && !(L.aus & A_LASTEN), "Kennlinie %d, Zustand %d, Ausgänge %02X", L.kennlinie, L.zustand, L.aus);
    PRUEFE(befehl_web("ein") != RR_OK && !L.betrieb, "Ein ohne Einrichtung, Zustand %d", L.zustand);
    const long vor = Q.takte_heizen[0] + Q.takte_heizen[1] + Q.takte_fuellen + Q.takte_pumpe;
    regler_pegel(0.9);
    hebel(true);
    laufen(5000);
    hebel(false);
    laufen(55000);
    PRUEFE(Q.takte_heizen[0] + Q.takte_heizen[1] + Q.takte_fuellen + Q.takte_pumpe == vor, "Last vor der Einrichtung");
    regler_pegel(1.4);
    laufen(1000);
}

static bool ausgang(const char *name, bool an)
{
    char k[80];
    snprintf(k, sizeof k, "{\"ausgang\":\"%s\",\"an\":%s}", name, an ? "true" : "false");
    const int e = auftrag("POST", "/api/v1/platine/service/ausgang", k);
    notiz("Ausgang %s %d: %d", name, an, e);
    return e == RR_OK;
}

// Die Schritte bis vor die Zuordnung
static void bis_zuordnung(void)
{
    char t[300];
    PRUEFE(einr("zuordnung", "starten", false) == 409, "Probe vor den anderen Schritten: %s", antwort);
    PRUEFE(einr("fuehler", "ueberspringen", false) == 409 && einr("zuordnung", "ueberspringen", false) == 409, "Pflichtschritt übersprungen");
    PRUEFE(einr("verbindung", "fertig", false) == 200, "verbindung: %s", antwort);
    PRUEFE(BIS(!L.verriegelt, 5), "F22 vom ersten Start bleibt stehen: %X", (unsigned)L.verriegelt);
    PRUEFE(BIS((laufen(5000), einr("takt", "fertig", false) == 200), 900), "takt: %s", antwort);
    PRUEFE(einr("display", "fertig", false) == 200, "display: %s", antwort);
    PRUEFE(einr("fuehler", "fertig", false) == 200, "fuehler: %s", antwort);
    PRUEFE(einr("wasser", "fertig", false) == 409, "wasser ohne Hebel bestanden: %s", antwort);
    hebel(true);
    laufen(1500);
    hebel(false);
    laufen(1500);
    PRUEFE(einr("wasser", "fertig", false) == 200, "wasser: %s", antwort);
    PRUEFE(!(L.aus & A_LASTEN), "Last beim Hebel im Schritt wasser: %02X", L.aus);
    PRUEFE(einr("ausgaenge", "fertig", true) == 409, "ausgaenge ohne Schalten bestanden: %s", antwort);
    PRUEFE(auftrag("POST", "/api/v1/platine/service", "{\"an\":true}") == RR_OK && BIS(L.zustand == RR_Z_SERVICE, 3), "Service: Zustand %d", L.zustand);
    static const struct { const char *name; uint8_t bit; } A[] = {{"pumpe", A_PUMPE}, {"ventil_netz", A_EV_R}, {"ventil_kessel", A_EV_C}};
    for (int i = 0; i < 3; i++) {
        // „Immer nur einer“, die Partner (Einlass zur Pumpe, Pumpe zum Ventil) schaltet die Platine selbst mit (or_service.c).
        // Ventil Kessel füllt nur bei nicht nasser Sonde
        if (i == 2) {
            regler_pegel(0.9);
            laufen(2000);            // die Sonde braucht drei gleiche Messungen
        }
        const bool ok = ausgang(A[i].name, true);
        laufen(500);
        PRUEFE(ok && (L.aus & A[i].bit), "%s: angenommen %d, Ausgänge %02X", A[i].name, ok, L.aus);
        ausgang(A[i].name, false);
        laufen(500);
        PRUEFE(!(L.aus & A_LASTEN), "%s bleibt an: %02X", A[i].name, L.aus);
    }
    regler_pegel(1.4);
    PRUEFE(einr("ausgaenge", "fertig", false) == 409, "ausgaenge ohne „Wasser kommt“ bestanden: %s", antwort);
    PRUEFE(einr("ausgaenge", "fertig", true) == 200, "ausgaenge: %s", antwort);
    PRUEFE(!strcmp(einr_stand("ausgaenge", t, sizeof t), "fertig"), "ausgaenge steht auf %s", einr_stand("ausgaenge", NULL, 0));
}

// Probe starten und das Ende abwarten; true = bestanden. Der Satz dazu landet in text
static bool probe(char *text, size_t max)
{
    PRUEFE(einr("zuordnung", "starten", false) == 200, "Probe startet nicht: %s", antwort);
    for (int s = 0; s < 900; s++) {
        laufen(1000);
        const char *z = einr_stand("zuordnung", text, max);
        if (!strcmp(z, "fertig") || !strcmp(z, "fehler")) return !strcmp(z, "fertig");
    }
    return false;
}

static void start_richtig(void)
{
    char t[300];
    werk_anlage("Einrichtung, richtig verdrahtet", false, false);
    gesperrt_ab_werk();
    PRUEFE(DA.seite == 60 || DA.seite == 82, "Seite %d statt Einrichtung", DA.seite);
    bis_zuordnung();
    PRUEFE(!L.kennlinie, "Freigabe vor der Probe");
    PRUEFE(probe(t, sizeof t), "Probe nicht bestanden: %s", t);
    printf("  Probe richtig verdrahtet: %s\n", t);
    PRUEFE(BIS(L.kennlinie, 10), "keine Freigabe nach bestandener Probe");
    PRUEFE(BIS(!(L.aus & A_LASTEN), 3), "Ausgänge nach der Probe: %02X", L.aus);
    if (L.zustand == RR_Z_SERVICE) PRUEFE(auftrag("POST", "/api/v1/platine/service", "{\"an\":false}") == RR_OK, "Service aus");
    PRUEFE(BIS(L.zustand == RR_Z_STANDBY && DA.seite == 1, 5), "Zustand %d, Seite %d", L.zustand, DA.seite);
    PRUEFE(befehl_web("ein") == RR_OK && BIS(L.betrieb, 3), "Ein nach der Freigabe: Zustand %d", L.zustand);
    PRUEFE(BIS(warm(), 1800), "wird nicht warm");
    laufen(2000);                    // der STATUS läuft dem Mainboard nach
    PRUEFE(einr("heizen", "fertig", false) == 200, "heizen: %s", antwort);
    cJSON *o = rest_json("/api/v1/platine/einrichtung");
    PRUEFE(o && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, "fertig")), "Einrichtung nicht fertig");
    cJSON_Delete(o);
    bezug_geht(10);

    g_wo = "Werkseinstellung nach der Einrichtung";
    PRUEFE(befehl_web("standby") == RR_OK, "Standby");
    PRUEFE(auftrag("POST", "/api/v1/regel/befehl", "{\"befehl\":\"werkseinstellung\"}") == -422 && L.kennlinie, "ohne Bestätigung");
    const int e = auftrag("POST", "/api/v1/regel/befehl", "{\"befehl\":\"werkseinstellung\",\"bestaetigt\":true}");
    PRUEFE(e == RR_OK, "Werkseinstellung: %d", e);
    PRUEFE(BIS(!L.kennlinie && DA.seite == 60, 10), "Kennlinie %d, Seite %d", L.kennlinie, DA.seite);
    gesperrt_ab_werk();
    PRUEFE(strcmp(einr_stand("zuordnung", NULL, 0), "fertig"), "Zuordnung gilt nach der Werkseinstellung noch");
}

static void start_vertauscht(const char *wo, bool fuehler, bool ssr)
{
    char t[300];
    werk_anlage(wo, fuehler, ssr);
    PRUEFE(BIS(n_regel_bereit(&R), 30), "ESP nicht bereit");
    bis_zuordnung();
    PRUEFE(!probe(t, sizeof t), "Probe trotz vertauschter Verdrahtung bestanden: %s", t);
    printf("  %-32s %s\n", wo, t);
    laufen(10000);
    PRUEFE(!L.kennlinie && !(L.aus & A_LASTEN), "Kennlinie %d, Ausgänge %02X", L.kennlinie, L.aus);
    PRUEFE(befehl_web("ein") != RR_OK && !L.betrieb, "Ein trotz nicht bestandener Probe");
    PRUEFE(einr("zuordnung", "fertig", false) == 409 && einr("heizen", "fertig", false) == 409, "Schritt von Hand bestanden: %s", antwort);
    // Erneut probieren mit derselben Verdrahtung: wieder nicht. F04 bis F09 darf dazwischen nichts freigeben
    PRUEFE(!L.kennlinie, "Freigabe");
}

static void start_abbruch(int art)   // 0 Service aus, 1 Netz-Aus, 2 ESP-Neustart, 3 Sonde wird trocken
{
    static const char *const was[4] = {"Service aus", "Netz aus", "ESP neu", "Sonde trocken"};
    static char wo[60];
    char t[300];
    snprintf(wo, sizeof wo, "Einrichtung abgebrochen: %s", was[art]);
    werk_anlage(wo, false, false);
    PRUEFE(BIS(n_regel_bereit(&R), 30), "ESP nicht bereit");
    bis_zuordnung();
    PRUEFE(einr("zuordnung", "starten", false) == 200, "Probe startet nicht: %s", antwort);
    PRUEFE(BIS(L.aus & (A_SSR_K | A_SSR_D), 120), "Probe heizt nicht");
    if (art == 0) {
        rest("POST", "/api/v1/platine/service", "{\"an\":false}", NULL, 0);
    } else if (art == 1) {
        netz_aus();
        laufen(2000);
        netz_ein();
        da_einschalten();
        esp_neu(1000, false, 0);
    } else if (art == 2) {
        esp_neu(8000, true, 0);
    } else regler_pegel(0.9);
    // Ohne ESP schaltet die Platine die Heizung nach NPL_REST_HEIZUNG_MS selbst ab
    PRUEFE(BIS(!(L.aus & (A_SSR_K | A_SSR_D)), 3), "heizt weiter: %02X", L.aus);
    laufen(60000);
    PRUEFE(g_esp_da && !L.kennlinie && !(L.aus & (A_SSR_K | A_SSR_D | A_PUMPE)), "Kennlinie %d, Ausgänge %02X", L.kennlinie, L.aus);
    PRUEFE(strcmp(einr_stand("zuordnung", t, sizeof t), "fertig"), "gilt als bestanden");
    PRUEFE(befehl_web("ein") != RR_OK && !L.betrieb, "Ein nach Abbruch");
    printf("  %-44s %s\n", wo, t);
}

// Stecker CN1/CN2 erst nach der Einrichtung vertauscht: Die Probe beim kalten Start nimmt die Freigabe zurück
static void start_tausch_spaeter(void)
{
    g_wo = "Fühler nach der Einrichtung vertauscht";
    anlage_neu(20, 20);
    regler_vertauscht(true, false);
    laufen(3000);   // L zeigt erst jetzt die neue Anlage
    PRUEFE(BIS(!L.kennlinie, 40), "nicht erkannt: Zustand %d, Kaffee %.1f, Dampf %.1f", L.zustand, L.fuehler[0], L.fuehler[1]);
    PRUEFE(BIS(DA.seite == 60 && !(L.aus & A_LASTEN) && L.zustand == RR_Z_STANDBY, 2), "Zustand %d, Seite %d, Ausgänge %02X", L.zustand,
           DA.seite, L.aus);
    PRUEFE(L.fuehler[0] < 45 && L.fuehler[1] < 45, "zu lange geheizt: %.1f, %.1f", L.fuehler[0], L.fuehler[1]);
    (void)tippen(11);
    laufen(60000);
    PRUEFE(!(L.aus & A_LASTEN) && !L.kennlinie, "heizt ohne neue Einrichtung: %02X", L.aus);
    regler_vertauscht(false, false);
}

static void teil_start(void)
{
    g_echt = ms_lokal(2027, 4, 3, 9, 0, 0);
    start_richtig();
    start_vertauscht("Fühler vertauscht", true, false);
    start_vertauscht("Heizungen vertauscht", false, true);
    start_vertauscht("Fühler und Heizungen vertauscht", true, true);
    for (int i = 0; i < 4; i++) start_abbruch(i);
    start_tausch_spaeter();
    regler_vertauscht(false, false);
}
