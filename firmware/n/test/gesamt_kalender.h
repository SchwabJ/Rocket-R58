// Kalender am Display und in der App (ein Zeitplan) und die übrigen Seiten des ESP, „WLAN und App“ und „Zustand“
// (gesamt_platine.c). Die Seiten liegen im ESP, das Mainboard reicht durch (rr_protokoll.h „Display an CN5“).
#pragma once

static bool seite(int s) { return BIS(DA.seite == s, 3); }
// Taste am Display und warten, bis die Seite steht und ihre Werte geschrieben sind
static bool auf(uint16_t code, int ziel)
{
    const bool da = tippen(code) && seite(ziel);
    laufen(700);
    return da;
}
static void kal_zeit(int uhrzeit, int *t)   // die vier Zahlen einer Uhrzeit am Display: h, min ein, h, min aus
{
    for (int i = 0; i < 4; i++) t[i] = da_vp((uint16_t)(0x1113 + 4 * uhrzeit + i)) - 100;
}

// An wie vielen Wochentagen steht in GET /plaene ein Plan „ein um h:mi, aus um h2:mi2“?
static int web_tage(int h, int mi, int h2, int mi2)
{
    char ein[8], aus[8];
    snprintf(ein, sizeof ein, "%02d:%02d", h, mi);
    snprintf(aus, sizeof aus, "%02d:%02d", h2, mi2);
    cJSON *o = rest_json("/api/v1/plaene");
    const cJSON *l = o ? cJSON_GetObjectItemCaseSensitive(o, "plaene") : NULL, *p;
    int n = 0;
    cJSON_ArrayForEach(p, l) {
        const char *z = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(p, "zeit"));
        const char *a = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(p, "aus"));
        if (z && a && !strcmp(z, ein) && !strcmp(a, aus)) n += cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(p, "tage"));
    }
    cJSON_Delete(o);
    return n;
}

static void web_plan(int h, int mi)   // täglich „ein um h:mi, aus um 23:00“; ohne Aus-Zeit zeigte ihn das Display nicht
{
    char b[200], t[600];
    snprintf(b, sizeof b, "{\"plaene\":[{\"tage\":[1,2,3,4,5,6,7],\"art\":\"ein_um\",\"zeit\":\"%02d:%02d\",\"aus\":\"23:00\"}]}", h, mi);
    const int s = rest("PUT", "/api/v1/plaene", b, t, sizeof t);
    PRUEFE(s == 200, "PUT /plaene: %d %s", s, t);
}

static void kalender_display(void)
{
    g_wo = "Kalender am Display";
    anlage_neu(93, 122);
    PRUEFE(BIS(DA.seite == 2 && web_stimmt() && n_regel_bereit(&R), 30), "Start: Seite %d", DA.seite);
    PRUEFE(wischen(4) && auf(26, 21), "Kalender öffnen: Seite %d", DA.seite);
    PRUEFE(auf(30, 10), "Uhrzeit 1 einschalten: Seite %d", DA.seite);
    int t[4], u[4];
    kal_zeit(0, t);
    for (int i = 0; i < 3; i++) tippen(41);                       // Stunde Ein + 3
    PRUEFE(tippen(33) && tippen(40), "Feld Minute, Minus");       // Minute Ein − 1
    PRUEFE(auf(34, 18), "Feld Aus: Seite %d", DA.seite);
    for (int i = 0; i < 5; i++) tippen(41);                       // Stunde Aus + 5
    laufen(700);
    kal_zeit(0, u);
    PRUEFE(u[0] == (t[0] + 3) % 24 && u[1] == (t[1] + 59) % 60 && u[2] == (t[2] + 5) % 24 && u[3] == t[3],
           "Display zeigt %d:%02d bis %d:%02d, vorher %d:%02d bis %d:%02d", u[0], u[1], u[2], u[3], t[0], t[1], t[2], t[3]);
    PRUEFE(auf(43, 4), "zurück und speichern: Seite %d", DA.seite);
    PRUEFE(web_tage(u[0], u[1], u[2], u[3]) == 1, "App kennt die Zeiten vom Montag nicht: %d Tage", web_tage(u[0], u[1], u[2], u[3]));

    g_wo = "Kalender kopieren";
    PRUEFE(auf(26, 10), "Seite %d", DA.seite);
    PRUEFE(auf(42, 9) && auf(46, 8), "Rückfrage und „kopiert“: Seite %d", DA.seite);
    PRUEFE(BIS(DA.seite == 10, 8), "nach „kopiert“ Seite %d", DA.seite);
    PRUEFE(auf(43, 4), "speichern: Seite %d", DA.seite);
    PRUEFE(web_tage(u[0], u[1], u[2], u[3]) == 7, "nicht auf alle Tage kopiert: %d Tage", web_tage(u[0], u[1], u[2], u[3]));

    g_wo = "Zeitplan aus der App am Display";
    web_plan(6, 15);
    int w[4];
    PRUEFE(auf(26, 10), "Seite %d", DA.seite);
    kal_zeit(0, w);
    PRUEFE(w[0] == 6 && w[1] == 15, "Display zeigt %d:%02d statt 6:15", w[0], w[1]);
    PRUEFE(auf(43, 4), "zurück: Seite %d", DA.seite);
    cJSON *o = rest_json("/api/v1/plaene");
    const cJSON *l = o ? cJSON_GetObjectItemCaseSensitive(o, "plaene") : NULL;
    const cJSON *p0 = cJSON_GetArrayItem(l, 0);
    PRUEFE(cJSON_GetArraySize(l) == 1 && p0 && !strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(p0, "zeit")), "06:15") &&
           cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(p0, "tage")) == 7, "Öffnen und Schließen ändert den Plan");
    cJSON_Delete(o);

    g_wo = "Kalender ein und aus";
    PRUEFE(BIS(da_vp(0x1102) == K->plaene_aktiv, 3), "Display %d, App %d", da_vp(0x1102), K->plaene_aktiv);
    if (K->plaene_aktiv) PRUEFE(auf(44, 4) && BIS(!K->plaene_aktiv && da_vp(0x1102) == 0, 3), "Kalender aus: %d", K->plaene_aktiv);
    PRUEFE(auf(44, 24) && auf(27, 4), "Hinweis und OK: Seite %d", DA.seite);
    PRUEFE(BIS(K->plaene_aktiv && da_vp(0x1102) == 1, 3), "Kalender nicht an: ESP %d, Display %d", K->plaene_aktiv, da_vp(0x1102));
    PRUEFE(wischen(2), "Hauptseite");
    // Der Kalender schaltet ein und aus, zur Ortszeit
    PRUEFE(tippen(10) && L.zustand == RR_Z_STANDBY, "Standby: %d", L.zustand);
    const time_t s = (time_t)(g_echt / 1000) + 120;
    struct tm z;
    localtime_r(&s, &z);
    web_plan(z.tm_hour, z.tm_min);
    PRUEFE(BIS(L.betrieb, 180), "der Plan schaltet nicht ein");
    PRUEFE(!L.betrieb || BIS(DA.seite == 2, 2), "Seite %d", DA.seite);
    PRUEFE(wischen(4) && auf(44, 4), "Kalender aus: Seite %d", DA.seite);
    PRUEFE(BIS(!K->plaene_aktiv && da_vp(0x1102) == 0, 3), "bleibt an");
    PRUEFE(wischen(2) && tippen(10) && L.zustand == RR_Z_STANDBY, "Standby");
    const time_t s2 = (time_t)(g_echt / 1000) + 120;
    localtime_r(&s2, &z);
    web_plan(z.tm_hour, z.tm_min);
    PRUEFE(!BIS(L.betrieb, 180), "der ausgeschaltete Kalender schaltet ein");
}

// Der ⓘ im Menü führt auf „Weitere Einstellungen“ (37), von dort wechselt das Display selbst zu „Zustand“ (53)
static bool zum_zustand(void) { return auf(101, 37) && wischen(53); }

static void esp_seiten(void)
{
    g_wo = "Seite WLAN und App";
    anlage_neu(93, 122);
    PRUEFE(BIS(DA.seite == 2 && web_stimmt() && n_regel_bereit(&R), 30), "Start: Seite %d", DA.seite);
    PRUEFE(wischen(4) && auf(100, 28), "ohne WLAN: Seite %d statt 28", DA.seite);
    PRUEFE(auf(102, 4), "zurück: Seite %d", DA.seite);
    g_wo = "Seite Zustand";
    PRUEFE(zum_zustand(), "Seite %d", DA.seite);
    PRUEFE(da_vp(0x3020) != 0 && da_vp(0x3028) != 0, "keine Versionen: %d, %d", da_vp(0x3020), da_vp(0x3028));
    PRUEFE(wischen(37) && wischen(53), "zurück und wieder hin: Seite %d", DA.seite);
    hebel(true);
    PRUEFE(BIS(DA.seite == 3 && (L.aus & A_PUMPE), 1), "Bezug von der ESP-Seite: Seite %d", DA.seite);
    laufen(5000);
    hebel(false);
    PRUEFE(BIS(DA.seite == 2, 8), "nach dem Bezug Seite %d", DA.seite);
    g_wo = "ESP-Seite fällt zurück";
    PRUEFE(wischen(4) && zum_zustand(), "Seite %d", DA.seite);
    PRUEFE(BIS(DA.seite == 2, 63), "nach 60 s noch Seite %d", DA.seite);
    g_wo = "Fehler verdrängt die ESP-Seite";
    PRUEFE(wischen(4) && zum_zustand(), "Seite %d", DA.seite);
    ursache(RR_F_NTC_KAFFEE, 0, true);
    PRUEFE(BIS(DA.seite == 61, 2), "Seite %d", DA.seite);
    ursache(RR_F_NTC_KAFFEE, 0, false);
    laufen(1000);
    PRUEFE(tippen(48) && !L.verriegelt, "Quittieren: %X", (unsigned)L.verriegelt);
    PRUEFE(tippen(11) && L.betrieb && wischen(4) && zum_zustand(), "Seite %d", DA.seite);
    PRUEFE(da_vp(0x3030) != 0, "Seite Zustand nennt den letzten Fehler nicht");
    PRUEFE(wischen(37) && auf(102, 4), "zurück: Seite %d", DA.seite);
    g_wo = "ohne ESP";
    esp_aus();
    laufen(3000);
    PRUEFE(auf(101, 39), "ohne ESP Seite %d statt Hinweis 39", DA.seite);
    PRUEFE(wischen(4) && seite(4), "vom Hinweis zurück: Seite %d", DA.seite);
    esp_neu(1000, false, 0);
    laufen(8000);
    PRUEFE(zum_zustand() && da_vp(0x3020) != 0, "ESP wieder da: Seite %d", DA.seite);
    PRUEFE(wischen(37) && auf(102, 4) && wischen(2) && DA.seite == 2, "Seite %d", DA.seite);
}

// „Geräte“ und „Region“ gegen den echten Kern. „Geräte“ (55) und seine Unterseiten wechselt das Display selbst. „Region“ (34, im Menü): °C/°F setzen die
// Regel und gehen an die Hauptplatine; die Sprachwahl wechselt das Display selbst, ihr Pfeil führt ins Menü, der ESP holt 34 zurück
static void geraete_display(void)
{
    g_wo = "Geräte am Display";
    anlage_neu(93, 122);
    PRUEFE(BIS(DA.seite == 2 && web_stimmt() && n_regel_bereit(&R), 30), "Start: Seite %d", DA.seite);
    PRUEFE(wischen(4) && wischen(55), "Geräte: Seite %d", DA.seite);
    PRUEFE(wischen(32) && wischen(55), "Großes Display und zurück: Seite %d", DA.seite);
    g_wo = "Status-LED am Display";
    PRUEFE(wischen(51), "Zeile Status-LED: Seite %d", DA.seite);
    laufen(2000);
    const uint16_t led = da_vp(0x3054);
    PRUEFE(DA.seite == 51 && tippen(136), "Schalter auf Seite %d", DA.seite);
    laufen(2000);
    PRUEFE(DA.seite == 51 && da_vp(0x3054) == !led, "LED %u → %u", led, da_vp(0x3054));
    PRUEFE(tippen(136), "zurückschalten");
    laufen(2000);
    PRUEFE(da_vp(0x3054) == led && wischen(55), "Pfeil zurück: Seite %d", DA.seite);
    laufen(2000);
    g_wo = "Region am Display";
    PRUEFE(wischen(4) && wischen(34), "Region: Seite %d", DA.seite);
    laufen(2000);
    PRUEFE(da_vp(0x3058) == 1, "Marke %u", da_vp(0x3058));
    PRUEFE(tippen(143), "°F");
    laufen(3000);
    PRUEFE(DA.seite == 34 && da_vp(0x3058) == 2 && da_vp(0x1010) == 1 && !strcmp(nk_regel_text(K, "anzeige.temperatur", ""), "F"),
           "°F: Seite %d, Marke %u, Platine %u", DA.seite, da_vp(0x3058), da_vp(0x1010));
    PRUEFE(tippen(142), "°C");
    laufen(3000);
    PRUEFE(da_vp(0x3058) == 1 && da_vp(0x1010) == 0 && !strcmp(nk_regel_text(K, "anzeige.temperatur", ""), "C"), "°C: %u %u",
           da_vp(0x3058), da_vp(0x1010));
    g_wo = "Sprache am Display";
    PRUEFE(wischen(11), "Sprache: Seite %d", DA.seite);
    laufen(1000);
    PRUEFE(da_schreiben(0x1100, 1), "English");
    laufen(1000);
    PRUEFE(tippen(12) && seite(34), "zurück von der Sprache: Seite %d", DA.seite);
    laufen(3000);
    PRUEFE(wischen(4), "Pfeil: Seite %d", DA.seite);
    // Gespeichert hat die Hauptplatine: Ein neu gestarteter ESP liest die Sprache von ihr
    esp_aus();
    laufen(3000);
    esp_neu(1000, false, 0);
    laufen(8000);
    PRUEFE(n_regel_bereit(&R), "ESP wieder da");
    const nrg_einst_t *sp = n_regel_einst(&R, RR_E_SPRACHE);
    PRUEFE(sp && sp->wert == 1 && da_vp(0x1100) == 1, "Sprache gespeichert: %d, Display %u", sp ? (int)sp->wert : -1, da_vp(0x1100));
}

static void teil_kalender(void)
{
    g_echt = ms_lokal(2027, 6, 7, 10, 0, 0);   // ein Montag
    kalender_display();
    geraete_display();
    esp_seiten();
}
