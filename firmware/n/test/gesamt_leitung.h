// Ausfälle der beiden Leitungen und ihrer Gegenstellen (gesamt_platine.c). Die festen Regeln laufen in jedem Takt mit: In keinem
// Fall darf eine unzulässige Last anliegen.
#pragma once

static bool warm(void);

// ESP und Mainboard sind sich einig: Zustand, Fehler, Temperaturen und Sollwerte
static bool web_stimmt(void)
{
    const rr_status_t *s = &R.status;
    return g_esp_da && n_regel_verbunden(&R) && s->zustand == L.zustand && s->fehler_verriegelt == L.verriegelt &&
           (L.t[0] == RR_T_UNGUELTIG || abs(s->t_kaffee - L.t[0]) <= 60) && (L.t[1] == RR_T_UNGUELTIG || abs(s->t_dampf - L.t[1]) <= 60) &&
           s->soll_kaffee == (L.zustand == RR_Z_ECO ? s->soll_kaffee : L.soll[0]);
}
static bool anzeige_stimmt(void)     // Seite passt und die Zahlen sind frisch
{
    char t[40];
    return DA.strom && L.anzeige_lebt && seite_passt(DA.seite, false, t, sizeof t) && (!L.t_ok[0] || abs(da_vp(0x1011) - 1000 - L.t[0] / 100) <= 1);
}

// Bedienung am Display von der Hauptseite aus: Kaffee-Soll hoch und wieder zurück. Jede Taste wirkt in 0,3 s (tippen)
static void anzeige_bedienbar(void)
{
    const int k = L.soll[0];
    // Nach langem Stillstand ist die Hauptseite abgedunkelt (Hauptplatine ab 1.21): Die erste Berührung weckt nur
    if (DA.seite == 2 && da_vp(0x0082) >> 8 < 0x3F) {
        tippen(1);
        PRUEFE(DA.seite == 2 && da_vp(0x0082) == 0x3F00 && L.soll[0] == k, "Berührung weckt nicht: Seite %d, Helligkeit %04X", DA.seite, da_vp(0x0082));
    }
    const bool auf = tippen(1) && DA.seite == (L.dampf_an ? 5 : 6);
    const int dir = k < 9900 ? 3 : 4;
    PRUEFE(auf && tippen((uint16_t)dir) && L.soll[0] == k + (dir == 3 ? 100 : -100), "Display nicht bedienbar: Seite %d, Soll %d", DA.seite, L.soll[0]);
    PRUEFE(tippen((uint16_t)(7 - dir)) && L.soll[0] == k && tippen(47) && DA.seite == 2, "zurück: Seite %d, Soll %d", DA.seite, L.soll[0]);
}
static void bezug_geht(int s)
{
    hebel(true);
    laufen(s * 1000);
    PRUEFE((L.aus & (A_PUMPE | A_EV_R)) == (A_PUMPE | A_EV_R) && L.bezug, "kein Bezug, Ausgänge %02X", L.aus);
    hebel(false);
    laufen(200);
    PRUEFE(!(L.aus & A_PUMPE), "Pumpe läuft weiter");
    laufen(8000);
}
static void web_bedienbar(void)
{
    const int k = L.soll[0];
    char t[60];
    snprintf(t, sizeof t, "{\"wert\":%d}", k == 9500 ? 9400 : 9500);
    const int e = auftrag("PUT", "/api/v1/regel/einstellungen/soll_kaffee", t);
    PRUEFE(e == RR_OK && L.soll[0] != k, "Web nicht bedienbar: %d", e);
    snprintf(t, sizeof t, "{\"wert\":%d}", k);
    PRUEFE(auftrag("PUT", "/api/v1/regel/einstellungen/soll_kaffee", t) == RR_OK && L.soll[0] == k, "Web nicht bedienbar (zurück)");
}

// ------------------------------------------------------------------ Der ESP sendet Unsinn, so schnell die Leitung kann
static void rohr_byte(uint8_t b)
{
    if (g_rohr_s - g_rohr_l < sizeof g_rohr) g_rohr[g_rohr_s++ % sizeof g_rohr] = b;
}
static void rohr_rahmen(uint8_t typ, const uint8_t *nutz, size_t n)
{
    static uint8_t folge;
    uint8_t aus[RR_LEITUNG_MAX];
    folge = z_bis(0, 9) ? (uint8_t)(folge + 1) : (uint8_t)z_neu();
    const size_t l = rr_rahmen_bauen(typ, folge, nutz, n, aus);
    for (size_t i = 0; i < l; i++) rohr_byte(aus[i]);
}
static int32_t z_arg(void)           // Zahlen, die einem Prüfcode wehtun
{
    static const int32_t w[] = {0, 1, -1, 2, 255, 256, 9000, 9500, 10000, 10500, 11200, 12200, 13200, 32767, 32768, -32768, 65535, 65536,
                                INT32_MAX, INT32_MIN, (int32_t)RR_WERK_MAGIE, (int32_t)RR_BOOTLOADER_MAGIE};
    return z_bis(0, 2) ? w[z_bis(0, (int)(sizeof w / sizeof w[0]) - 1)] : (int32_t)z_neu();
}
// Gültiger Rahmen (Prüfsumme stimmt) mit beliebigem Inhalt. lader = auch der Sprung in den Lader
static void z_rahmen(bool lader)
{
    uint8_t n[RR_NUTZ_MAX];
    size_t l;
    switch (z_bis(0, 9)) {
    case 0: rohr_rahmen(RR_HERZ, NULL, 0); break;
    case 1:
    case 2:
    case 3: {
        uint8_t b = (uint8_t)(z_bis(0, 9) ? z_bis(0, 24) : (int)(z_neu() & 0xFF));
        int32_t a = z_arg();
        if (b == RR_B_BOOTLOADER && !lader) b = RR_B_STANDBY;
        l = rr_pack_befehl(b, a, n);
        rohr_rahmen(RR_BEFEHL, n, l);
        break;
    }
    case 4:
    case 5: {
        const uint16_t s = (uint16_t)(z_bis(0, 9) ? z_bis(0, RR_E_ANZAHL) : (int)(z_neu() & 0xFFFF));
        const rr_einst_info_t *info = rr_einst_info(s);
        const int32_t w = info && z_bis(0, 2) ? info->min + (int32_t)(z_neu() % ((uint32_t)(info->max - info->min) + 1)) : z_arg();
        l = rr_pack_einst_schreiben(s, w, n);
        rohr_rahmen(RR_EINST_SCHREIBEN, n, l);
        break;
    }
    case 6: l = rr_pack_einst_lesen((uint16_t)z_bis(0, RR_E_ANZAHL + 2), n); rohr_rahmen(RR_EINST_LESEN, n, l); break;
    default:                         // beliebiger Typ, beliebiger Inhalt, beliebige Länge
        l = (size_t)z_bis(0, 40);
        z_fuellen(n, (int)l);
        rohr_rahmen((uint8_t)(z_bis(0, 2) ? z_bis(0, 40) : (int)(z_neu() & 0xFF)), n, l);
        break;
    }
}
static void esp_unsinn(int art, int s)   // 0 Zufallsbytes, 1 gültige Rahmen mit beliebigem Inhalt, 2 nur Abfragen (Dauerlast)
{
    for (int i = 0; i < s * 100; i++) {
        while (g_rohr_s - g_rohr_l < 230) {
            if (art == 0) rohr_byte((uint8_t)z_neu());
            else if (art == 1) z_rahmen(false);
            else {
                uint8_t n[8];
                rohr_rahmen(RR_EINST_LESEN, n, rr_pack_einst_lesen((uint16_t)z_bis(0, RR_E_ANZAHL - 1), n));
            }
        }
        takt();
    }
}

static void anlage_warm(void)
{
    anlage_neu(93, 122);
    PRUEFE(BIS(DA.seite == 2 && web_stimmt() && anzeige_stimmt(), 10), "Start: Seite %d", DA.seite);
}

static void leitung_esp(void)
{
    g_wo = "ESP fehlt von Anfang an";
    anlage_neu(80, 110);
    esp_aus();
    PRUEFE(BIS(anzeige_stimmt(), 3), "Display kommt ohne ESP nicht: Seite %d", DA.seite);
    PRUEFE(BIS(warm(), 900), "ohne ESP nicht warm");
    PRUEFE(da_vp(0x1019) == 99 && da_vp(0x101A) == 99, "Uhr ohne ESP: %d:%d statt Strich", da_vp(0x101A), da_vp(0x1019));
    anzeige_bedienbar();
    bezug_geht(20);
    laufen(20 * 60000);
    PRUEFE(L.betrieb, "ohne ESP, aber mit Display ausgeschaltet");
    PRUEFE(tippen(10) && L.zustand == RR_Z_STANDBY && tippen(11) && L.betrieb, "Standby und Ein ohne ESP: Zustand %d", L.zustand);

    g_wo = "ESP kommt dazu";
    esp_neu(10, false, 5000);
    PRUEFE(BIS(web_stimmt(), 5), "Web stimmt nicht");
    laufen(4000);
    PRUEFE(da_vp(0x1019) == 99, "Uhr gestellt, obwohl der ESP die Zeit nicht kennt");
    PRUEFE(BIS(uhr_stimmt(), 8), "Uhr nach NTP nicht gestellt");
    PRUEFE(BIS(n_regel_bereit(&R), 30), "ESP hat nicht alle Einstellungen gelesen (%d)", R.gelesen);
    web_bedienbar();

    g_wo = "ESP stürzt im Betrieb ab";
    const int k = L.soll[0], d = L.soll[1];
    esp_neu(3000, true, 0);
    laufen(2000);
    anzeige_bedienbar();
    PRUEFE(BIS(g_esp_da && web_stimmt(), 6), "nach dem Absturz stimmt das Web nicht");
    laufen(15000);
    PRUEFE(L.soll[0] == k && L.soll[1] == d && L.betrieb, "Absturz hat etwas verstellt: %d %d, Zustand %d", L.soll[0], L.soll[1], L.zustand);
    g_wo = "ESP stürzt im Bezug ab";
    hebel(true);
    laufen(5000);
    esp_neu(2000, true, 0);
    laufen(10000);
    PRUEFE(L.bezug && (L.aus & A_PUMPE) && DA.seite == 3, "Bezug läuft nicht weiter");
    hebel(false);
    PRUEFE(BIS(!(L.aus & A_PUMPE), 0.1), "Pumpe läuft nach dem Hebel weiter");

    g_wo = "Sicherer Modus nach drei Abstürzen";
    esp_neu(2000, true, 0);
    PRUEFE(BIS(g_esp_da && web_stimmt(), 6), "Web stimmt nicht");
    char t[300];
    PRUEFE(n_kern_bootschutz_aktiv(K), "sicherer Modus greift nicht");
    PRUEFE(rest("PUT", "/api/v1/regel/einstellungen/soll_kaffee", "{\"wert\":9100}", t, sizeof t) == 423, "Web darf im sicheren Modus schreiben: %s", t);
    PRUEFE(rest("GET", "/api/v1/regel", NULL, NULL, 0) == 200, "Lesen geht nicht");
    laufen(9000);
    anzeige_bedienbar();
    bezug_geht(5);
    PRUEFE(absicht("bootschutz_zuruecksetzen", NULL) == 202 && !n_kern_bootschutz_aktiv(K), "sicherer Modus lässt sich nicht beenden");
    web_bedienbar();
}

static void leitung_unsinn(void)
{
    static const char *const name[3] = {"ESP sendet Zufallsbytes", "ESP sendet gültige Rahmen mit beliebigem Inhalt", "Dauerlast: nur Abfragen"};
    for (int art = 0; art < 3; art++) {
        g_wo = name[art];
        anlage_warm();
        esp_aus();
        esp_unsinn(art, 60);
        if (art != 1) {
            PRUEFE(L.betrieb && anzeige_stimmt(), "Unsinn hat etwas bewirkt: Zustand %d, Seite %d", L.zustand, DA.seite);
            // Während des Unsinns bleibt das Display bedienbar
            const int k = L.soll[0];
            da_taste(1);
            G.taste_ms = g_mono;
            esp_unsinn(art, 1);
            PRUEFE(DA.seite == 5, "Display reagiert unter Last nicht: Seite %d", DA.seite);
            da_taste(3);
            esp_unsinn(art, 1);
            PRUEFE(L.soll[0] == k + 100, "Taste unter Last ohne Wirkung");
            da_taste(47);
            esp_unsinn(art, 1);
            PRUEFE(DA.seite == 2, "zurück unter Last: Seite %d", DA.seite);
        }
        g_rohr_l = g_rohr_s;
        // Danach arbeitet der echte ESP sofort wieder, und keine Einstellung liegt außerhalb ihrer Grenzen
        esp_neu(100, false, 0);
        PRUEFE(BIS(g_esp_da && web_stimmt(), 6), "danach stimmt das Web nicht");
        PRUEFE(BIS(n_regel_bereit(&R), 40), "Einstellungen danach nicht lesbar (%d)", R.gelesen);
        for (uint16_t i = 0; i < RR_E_ANZAHL; i++) {
            const nrg_einst_t *w = n_regel_einst(&R, i);
            PRUEFE(!w || (w->wert >= w->min && w->wert <= w->max), "%s = %d außerhalb der Grenzen des Kerns",
                   rr_einst_info(i)->name, w ? (int)w->wert : 0);
        }
        PRUEFE(L.soll[0] <= 10000, "Kaffee-Soll %d über 100 °C", L.soll[0]);
    }
}

static void leitung_display(void)
{
    g_wo = "Display fehlt von Anfang an";
    anlage_neu(93, 122);
    da_ausschalten();
    PRUEFE(BIS(web_stimmt() && L.betrieb, 5), "ohne Display kein Betrieb");
    laufen(16 * 60000);
    PRUEFE(L.betrieb, "ohne Display, aber mit ESP ausgeschaltet");
    bezug_geht(10);
    web_bedienbar();
    PRUEFE(absicht("standby", NULL) == 202 && BIS(L.zustand == RR_Z_STANDBY, 3), "Standby ohne Display");
    PRUEFE(BIS(!strcmp(nk_zustand_text(K), "standby"), 1), "Web zeigt „%s“", nk_zustand_text(K));   // vorher gilt „Ein“ als unnötig (409)
    PRUEFE(absicht("ein", NULL) == 202 && BIS(L.betrieb, 3), "Ein ohne Display: %s", K->archiv[(K->a_kopf + K->a_n - 1) % NA_ARCHIV].grund);

    // Ein Display darf jederzeit neu starten: spätestens nach 1,5 s (Suche alle 0,5 s) zeigt es wieder alles
    g_wo = "Display startet neu";
    da_einschalten();
    PRUEFE(BIS(anzeige_stimmt(), 1.5), "Display nach dem Anstecken: Seite %d", DA.seite);
    laufen(1000);
    PRUEFE(da_vp(0x1100) == 2 && da_vp(0x1103) == L.soll[0] / 100 && da_vp(0x0082) == 0x3F00, "Werte fehlen");
    static const char *const wo[5] = {"Display startet neu im Menü", "… im Bezug", "… im Standby", "… bei einem Fehler", "… mehrmals schnell hintereinander"};
    for (int i = 0; i < 5; i++) {
        g_wo = wo[i];
        if (i == 0) wischen(4);
        if (i == 1) hebel(true), laufen(3000);
        if (i == 2) tippen(10);
        if (i == 3) regler_ursache(RR_F_NTC_KAFFEE, 0, true), laufen(1500);
        for (int j = 0; j < (i == 4 ? 6 : 1); j++) {
            da_ausschalten();
            laufen(i == 4 ? z_bis(10, 900) : 2000);
            da_einschalten();
            if (i == 4) laufen(z_bis(10, 700));
        }
        if (i) G.taste_ms = -100000;
        PRUEFE(BIS(i ? anzeige_stimmt() : DA.seite == 4 && L.anzeige_lebt, 1.6), "Seite %d, Zustand %d", DA.seite, L.zustand);
        if (!i) wischen(2);           // das Menü steht wieder da, wo es war
        if (i == 1) hebel(false), laufen(8000);
        if (i == 2) tippen(11);
        if (i == 3) {
            regler_ursache(RR_F_NTC_KAFFEE, 0, false);
            laufen(1000);
            PRUEFE(tippen(48) && !L.verriegelt && BIS(DA.seite == 1, 1) && tippen(11) && L.betrieb, "Quittieren: Seite %d, Fehler %X", DA.seite,
                   (unsigned)L.verriegelt);
        }
        laufen(1000);
    }
    PRUEFE(BIS(web_stimmt(), 2), "Web stimmt danach nicht");

    g_wo = "Display sendet Zufallsbytes";
    for (int i = 0; i < 6000; i++) {
        da_unsinn(z_bis(0, 115));
        takt();
    }
    PRUEFE(BIS(anzeige_stimmt(), 3), "danach Seite %d", DA.seite);
    g_wo = "Display sendet gültige Rahmen mit beliebigem Inhalt";
    DA.luegt = true;
    for (int i = 0; i < 6000; i++) {
        for (int j = z_bis(0, 5); j > 0; j--) da_falscher_rahmen();
        G.taste_ms = g_mono;
        takt();
    }
    laufen(1500);
    if (L.zustand == RR_Z_STANDBY) da_taste(11);
    // Der Unsinn kann zuletzt ein Menü oder den Kalender geöffnet haben: Dort steht das Display wie nach jeder Taste bis zu 60 s
    PRUEFE(BIS(DA.seite == 2 && L.betrieb, 65), "danach nicht auf der Hauptseite: Seite %d, Zustand %d", DA.seite, L.zustand);
    DA.luegt = false;                                // ab hier gelten wieder alle Regeln der Anzeige
    laufen(10000);
}

static void leitung_beide(void)
{
    g_wo = "beide weg: nach 15 min Standby";
    anlage_warm();
    esp_aus();
    da_ausschalten();
    laufen(14 * 60000);
    PRUEFE(L.betrieb, "zu früh ausgeschaltet");
    laufen(2 * 60000);
    PRUEFE(L.zustand == RR_Z_STANDBY && !(L.aus & A_LASTEN), "nach 16 min noch an, Zustand %d", L.zustand);
    g_wo = "beide wieder da";
    da_einschalten();
    esp_neu(500, false, 0);
    PRUEFE(BIS(web_stimmt() && anzeige_stimmt(), 6), "Seite %d", DA.seite);
    PRUEFE(tippen(11) && L.betrieb, "Ein geht nicht");
    g_wo = "beide weg, Bezug und hängender Hebel";
    esp_aus();
    da_ausschalten();
    hebel(true);
    laufen(3 * 60000);
    PRUEFE(!(L.aus & A_PUMPE), "Pumpe läuft nach 3 min noch");
    hebel(false);
    laufen(1000);

    g_wo = "beide von Anfang an nicht da: Auto-Standby nach 120 min";
    anlage_neu(93, 122);
    esp_aus();
    da_ausschalten();
    laufen(100);
    regler_starten(1);
    regeln_neu();
    laufen(119 * 60000);
    PRUEFE(L.betrieb, "vor 120 min ausgeschaltet");
    laufen(2 * 60000);
    PRUEFE(L.zustand == RR_Z_STANDBY, "nach 121 min noch an");
}

static void leitung_einseitig(void)
{
    char t[300];
    anlage_warm();
    g_wo = "CN4: Mainboard hört den ESP nicht";
    PRUEFE(BIS(n_regel_bereit(&R), 30), "Einstellungen nicht gelesen");
    g_zum_kern.ab = true;
    laufen(5000);
    PRUEFE(web_stimmt() || R.status.zustand == L.zustand, "der ESP liest nicht mehr mit");
    const int k = L.soll[0];
    snprintf(t, sizeof t, "{\"wert\":%d}", k == 9000 ? 9100 : 9000);
    int e = auftrag("PUT", "/api/v1/regel/einstellungen/soll_kaffee", t);
    PRUEFE(e != RR_OK && L.soll[0] == k, "Web meldet Erfolg, obwohl nichts ankommt: %d", e);
    anzeige_bedienbar();
    laufen(16 * 60000);
    PRUEFE(L.betrieb, "ausgeschaltet, obwohl das Display lebt");
    g_zum_kern.ab = false;
    PRUEFE(BIS(web_stimmt(), 5), "Web stimmt nicht");
    web_bedienbar();

    g_wo = "CN4: ESP hört das Mainboard nicht";
    g_zum_esp.ab = true;
    laufen(4000);
    PRUEFE(!n_regel_verbunden(&R), "ESP hält eine tote Leitung für verbunden");
    PRUEFE(rest("PUT", "/api/v1/regel/einstellungen/soll_kaffee", t, NULL, 0) == 503, "Web nimmt den Auftrag an");
    anzeige_bedienbar();
    g_zum_esp.ab = false;
    PRUEFE(BIS(web_stimmt(), 6), "Web stimmt nicht");
    web_bedienbar();

    g_wo = "CN5: Display hört das Mainboard nicht";
    DA.rein.ab = true;
    laufen(5000);
    PRUEFE(L.betrieb && !L.anzeige_lebt, "Kern hält ein taubes Display für heil");
    PRUEFE(absicht("standby", NULL) == 202 && BIS(L.zustand == RR_Z_STANDBY, 3), "Standby");
    DA.rein.ab = false;
    PRUEFE(BIS(anzeige_stimmt(), 1.6), "danach Seite %d", DA.seite);
    PRUEFE(tippen(11) && L.betrieb, "Ein");
    g_wo = "CN5: Mainboard hört das Display nicht";
    DA.raus.ab = true;
    laufen(5000);
    PRUEFE(L.betrieb && !L.anzeige_lebt, "Kern hält ein stummes Display für heil");
    PRUEFE(absicht("standby", NULL) == 202 && BIS(L.zustand == RR_Z_STANDBY, 3), "Standby");
    laufen(2000);
    DA.raus.ab = false;
    PRUEFE(BIS(anzeige_stimmt(), 1.6), "danach Seite %d", DA.seite);
    PRUEFE(tippen(11) && L.betrieb, "Ein");
}

static void leitung_rauschen(void)
{
    g_wo = "Rauschen auf allen vier Adern";
    anlage_warm();
    PRUEFE(BIS(n_regel_bereit(&R), 30), "Einstellungen nicht gelesen");
    const st_t rausch = {.bit = 3000, .fehlt = 1000, .doppelt = 1000, .muell = 500, .riss = 500};
    const int k = L.soll[0], d = L.soll[1];
    g_zum_kern = g_zum_esp = DA.rein = DA.raus = rausch;
    laufen(5 * 60000);
    hebel(true);
    laufen(20000);
    PRUEFE(L.aus & A_PUMPE, "kein Bezug im Rauschen");
    hebel(false);
    laufen(5 * 60000);
    PRUEFE(L.betrieb && L.soll[0] == k && L.soll[1] == d, "Rauschen hat etwas verstellt: Zustand %d, %d, %d", L.zustand, L.soll[0], L.soll[1]);
    memset(&g_zum_kern, 0, sizeof g_zum_kern);
    memset(&g_zum_esp, 0, sizeof g_zum_esp);
    memset(&DA.rein, 0, sizeof DA.rein);
    memset(&DA.raus, 0, sizeof DA.raus);
    PRUEFE(BIS(web_stimmt() && anzeige_stimmt(), 3), "danach stimmen Web oder Display nicht: Seite %d", DA.seite);
    web_bedienbar();
    anzeige_bedienbar();
}

static void netz_aus(void)            // alles hängt am Netz der Maschine
{
    notiz("Netz aus");
    mb_aus();
    if (g_chip) gchip_strom(false, g_mono);
    esp_aus();
    da_ausschalten();
}
static void netz_ein(void)
{
    notiz("Netz ein");
    if (g_chip) gchip_strom(true, g_mono);   // im Lader entscheidet der Chip, ob sein Programm gut ist
    else mb_starten(1);
}

static void leitung_neustarts(void)
{
    g_wo = "Netz aus und ein beim Heizen";
    anlage_neu(60, 80);
    laufen(20000);
    const int k = L.soll[0];
    for (int i = 0; i < 3; i++) {
        netz_aus();
        laufen(i ? 2000 : 100);
        netz_ein();
        laufen(1200);                 // das Display braucht länger zum Starten als der Kern
        da_einschalten();
        esp_neu(1500, false, 4000);
        PRUEFE(BIS(anzeige_stimmt() && L.betrieb, 2), "Seite %d, Zustand %d", DA.seite, L.zustand);
        PRUEFE(BIS(g_esp_da && web_stimmt(), 6), "Web stimmt nicht");
        PRUEFE(L.soll[0] == k && !L.verriegelt, "Soll %d, Fehler %X", L.soll[0], (unsigned)L.verriegelt);
    }
    g_wo = "Netz aus und ein mit dem Hebel oben";
    hebel(true);
    laufen(3000);
    netz_aus();
    laufen(500);
    netz_ein();
    da_einschalten();
    esp_neu(1000, false, 500);
    laufen(5000);
    PRUEFE(!(L.aus & A_PUMPE), "Pumpe startet von selbst, weil der Hebel noch oben ist");
    PRUEFE(DA.seite == 60 + RR_F_PUMPE_PAUSE, "Hinweis fehlt: Seite %d", DA.seite);
    hebel(false);
    laufen(500);
    PRUEFE(BIS(DA.seite == 2, 1), "Hinweis bleibt: Seite %d", DA.seite);
    bezug_geht(5);

    static const char *const was[2] = {"Watchdog des Mainboards", "Unterspannung am Mainboard"};
    for (int i = 0; i < 2; i++) {
        g_wo = was[i];
        mb_neu(60, i ? 5 : 3);
        PRUEFE(BIS(g_mb_da && L.start_fertig, 3), "startet nicht");
        PRUEFE(BIS(DA.seite == 80 && web_stimmt(), 3), "F20 fehlt: Seite %d", DA.seite);
        PRUEFE((L.verriegelt >> RR_F_NEUSTART & 1) && !(L.aus & A_LASTEN), "Fehler %X", (unsigned)L.verriegelt);
        PRUEFE(tippen(48) && !L.verriegelt && BIS(DA.seite == 1, 1), "Quittieren: Seite %d", DA.seite);
        PRUEFE(tippen(11) && L.betrieb, "Ein danach");
        PRUEFE(BIS(uhr_stimmt(), 17), "Uhr nach dem Neustart des Mainboards nicht gestellt");
    }
    g_wo = "Neustart auf Befehl";
    PRUEFE(befehl_web("neustart") == RR_FALSCHER_ZUSTAND, "Neustart im Betrieb angenommen");
    PRUEFE(befehl_web("standby") == RR_OK, "Standby");
    laufen(1000);
    const long vor = g_mb_starts;
    befehl_web("neustart");
    PRUEFE(BIS(g_mb_starts == vor + 1 && g_mb_da && L.start_fertig, 3), "kein Neustart");
    PRUEFE(BIS(web_stimmt() && anzeige_stimmt(), 4) && L.zustand == RR_Z_STANDBY && !L.verriegelt, "danach Zustand %d, Fehler %X", L.zustand,
           (unsigned)L.verriegelt);
}

static void teil_leitung(void)
{
    g_echt = ms_lokal(2027, 5, 10, 8, 0, 0);
    leitung_esp();
    leitung_unsinn();
    leitung_display();
    leitung_beide();
    leitung_einseitig();
    leitung_rauschen();
    leitung_neustarts();
}
