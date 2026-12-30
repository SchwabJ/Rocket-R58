// Jeder Fehler F01 bis F27, der auf der Originalplatine möglich ist (gesamt_platine.c): Ursache in der Maschine herstellen, dann muss
// alles aus sein, die richtige Seite stehen und die API ihn führen. Quittieren mit bestehender Ursache, danach ohne, einmal am
// Display und einmal im Web, danach heizt und bezieht die Maschine wieder.
// Erwartet wird, was LIESMICH.md, der Gesamtplan und die Tabelle hier sagen, nicht was der Kern gerade tut.
#pragma once
#include "n_api_platine.h"
#include "n_fehler_hilfe.h"

static bool warm(void);
static bool web_stimmt(void);

typedef enum {
    B_ABGELEHNT,     // Quittieren wird abgelehnt, solange die Ursache besteht
    B_WIEDER,        // Quittieren geht, sobald der Kessel nicht mehr steigt (danach ist die Ursache nicht messbar), nach EIN kommt er wieder
    B_ENTFAELLT,     // Der Fehler meldet etwas Vergangenes (Neustart), es gibt keine bestehende Ursache
} besteht_t;

typedef struct {
    int nr, art;
    const char *was;
    double tk, td;           // Kessel vorher
    double nach_s;           // spätestens nach dieser Zeit verriegelt
    besteht_t besteht;
} fall_t;

// Zeiten aus LIESMICH.md „Wächter“ mit 1 s Zugabe für Filter und Raster
static const fall_t FALL[] = {
    {RR_F_NTC_KAFFEE, 0, "Kaffeefühler offen", 93, 122, 1.5, B_ABGELEHNT},
    {RR_F_NTC_KAFFEE, 1, "Kaffeefühler kurz", 93, 122, 1.5, B_ABGELEHNT},
    {RR_F_NTC_DAMPF, 0, "Dampffühler offen", 93, 122, 1.5, B_ABGELEHNT},
    {RR_F_NTC_DAMPF, 1, "Dampffühler kurz", 93, 122, 1.5, B_ABGELEHNT},
    {RR_F_UEBERTEMP_KAFFEE, 0, "Kaffeekessel zu heiß", 93, 122, 2, B_ABGELEHNT},
    {RR_F_UEBERTEMP_DAMPF, 0, "Dampfkessel zu heiß", 93, 122, 2, B_ABGELEHNT},
    {RR_F_KEIN_ANSTIEG_KAFFEE, 0, "Kaffeeheizung ohne Wirkung", 40, 122, 260, B_WIEDER},
    {RR_F_KEIN_ANSTIEG_DAMPF, 0, "Dampfheizung ohne Wirkung", 93, 60, 260, B_WIEDER},
    {RR_F_TROCKEN_KAFFEE, 0, "Kaffeekessel leer", 25, 122, 40, B_WIEDER},   // kalt: Nach dem Quittieren muss er noch richtig heizen müssen
    {RR_F_TROCKEN_DAMPF, 0, "Dampfkessel leer", 93, 40, 40, B_WIEDER},
    {RR_F_SSR_KLEBT_KAFFEE, 0, "SSR Kaffee klebt", 30, 60, 120, B_ABGELEHNT},
    {RR_F_SSR_KLEBT_DAMPF, 0, "SSR Dampf klebt", 50, 40, 180, B_ABGELEHNT},
    {RR_F_FUELLZEIT, 0, "Füllen ohne Ende, Kessel heiß", 93, 122, 33, B_ABGELEHNT},   // war sicher voll: ganze Füllzeit (Werk 30 s)
    {RR_F_SONDE, 0, "Kesselsonde misst nicht", 93, 122, 12, B_ABGELEHNT},
    {RR_F_NEUSTART, 0, "Neustart durch den Watchdog", 93, 122, 3, B_ENTFAELLT},
    {RR_F_NEUSTART, 1, "Neustart durch Unterspannung", 93, 122, 3, B_ENTFAELLT},
};

// Zustand eines Fehlers in GET platine/fehler: 0 frei, 1 aktiv, 2 verriegelt, -1 = steht nicht in der Liste
static int api_fehler(int nr, int *anzahl, bool *text)
{
    cJSON *o = rest_json("/api/v1/platine/fehler");
    const cJSON *l = o ? cJSON_GetObjectItemCaseSensitive(o, "fehler") : NULL, *f;
    int z = -1;
    cJSON_ArrayForEach(f, l) {
        if (cJSON_GetObjectItemCaseSensitive(f, "nr")->valueint != nr) continue;
        const char *t = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(f, "zustand"));
        z = !t ? -1 : !strcmp(t, "aktiv") ? 1 : !strcmp(t, "verriegelt") ? 2 : 0;
        if (anzahl) *anzahl = cJSON_GetObjectItemCaseSensitive(f, "anzahl")->valueint;
        if (text)
            *text = cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(f, "ursachen")) > 0 &&
                    cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(f, "pruefen")) > 0 &&
                    cJSON_IsString(cJSON_GetObjectItemCaseSensitive(f, "bedeutung"));
    }
    cJSON_Delete(o);
    return z;
}
static bool api_regel_fehler(int nr)   // steht er verriegelt oder aktiv in GET /regel?
{
    cJSON *o = rest_json("/api/v1/regel");
    const cJSON *l = o ? cJSON_GetObjectItemCaseSensitive(o, "fehler") : NULL, *f;
    bool da = false;
    cJSON_ArrayForEach(f, l) {
        const cJSON *n = cJSON_GetObjectItemCaseSensitive(f, "nummer");
        if (!n) n = cJSON_GetObjectItemCaseSensitive(f, "nr");
        da |= n && n->valueint == nr;
    }
    cJSON_Delete(o);
    return da;
}
static int web_quittieren(int nr)
{
    char t[40];
    snprintf(t, sizeof t, "{\"nr\":%d}", nr);
    return auftrag("POST", "/api/v1/platine/fehler/quittieren", t);
}

static void ursache(int nr, int art, bool an)
{
    if (nr == RR_F_UEBERTEMP_KAFFEE || nr == RR_F_TROCKEN_KAFFEE || nr == RR_F_SSR_KLEBT_KAFFEE) G.heiss_moeglich[0] = true;
    if (nr == RR_F_UEBERTEMP_DAMPF || nr == RR_F_TROCKEN_DAMPF || nr == RR_F_SSR_KLEBT_DAMPF) G.heiss_moeglich[1] = true;
    if (nr == RR_F_FUELLZEIT) G.sonde_luegt = an;
    regler_ursache(nr, art, an);
    notiz("Ursache F%02d Art %d %s", nr, art, an ? "da" : "weg");
}

static bool einschalten(bool web)
{
    if (web) {
        BIS(!strcmp(nk_zustand_text(K), "standby"), 1);
        const int s = absicht("ein", NULL);
        return s == 202 && BIS(L.betrieb, 2);
    }
    return tippen(11) && L.betrieb;
}

static void nach_dem_fehler(bool web)   // Normaler Betrieb: heizt, wird warm, bezieht
{
    PRUEFE(!L.verriegelt && L.zustand == RR_Z_STANDBY && BIS(DA.seite == 1, 1), "nach dem Quittieren Fehler %X, Zustand %d, Seite %d",
           (unsigned)L.verriegelt, L.zustand, DA.seite);
    PRUEFE(einschalten(web), "Ein geht nicht, Zustand %d", L.zustand);
    PRUEFE(BIS(L.aus & (A_SSR_K | A_SSR_D), 5), "heizt nicht wieder");
    PRUEFE(BIS(warm(), 1800), "wird nicht warm");
    bezug_geht(5);
    PRUEFE(web_stimmt() && !L.verriegelt && !L.aktiv, "danach Fehler %X, aktiv %X", (unsigned)L.verriegelt, (unsigned)L.aktiv);
}

static void fall(const fall_t *f, bool web)
{
    static char wo[120];
    const int seite = f->nr == RR_F_FUELLZEIT ? 54 : 60 + f->nr;
    const uint32_t bit = 1u << f->nr;
    snprintf(wo, sizeof wo, "F%02d %s, %s", f->nr, f->was, web ? "Web" : "Display");
    g_wo = wo;
    anlage_neu(f->tk, f->td);
    PRUEFE(BIS(DA.seite == 2 && web_stimmt(), 5), "Start: Seite %d", DA.seite);
    int vorher = 0, nachher = 0;
    PRUEFE(api_fehler(f->nr, &vorher, NULL) == 0, "steht schon vorher in der Liste");
    PRUEFE(n_fehler_hilfe(f->nr) && n_fehler_hilfe(f->nr)->quittierbar, "Fehlerhilfe: nicht quittierbar, der Kern verriegelt ihn");
    if (f->nr == RR_F_SSR_KLEBT_KAFFEE || f->nr == RR_F_SSR_KLEBT_DAMPF) tippen(10);   // im Standby: jeder Anstieg kommt vom SSR
    if (f->nr == RR_F_NEUSTART) mb_neu(60, f->art ? 5 : 3);
    else ursache(f->nr, f->art, true);
    const int64_t t0 = g_mono;
    if (!BIS(L.verriegelt & bit, f->nach_s)) {
        PRUEFE(false, "nach %.0f s nicht erkannt", f->nach_s);
        return;
    }
    const double dauer = (g_mono - t0) / 1000.0;
    // Lasten aus im selben Takt prüft gesamt_regeln.h. Display und Web binnen 1 s
    PRUEFE(!(L.aus & A_LASTEN) && L.zustand == RR_Z_FEHLER, "Ausgänge %02X, Zustand %d", L.aus, L.zustand);
    PRUEFE(BIS(DA.seite == seite, f->nr == RR_F_NEUSTART ? 3 : 1), "Seite %d statt %d", DA.seite, seite);
    PRUEFE(BIS(web_stimmt() && !strcmp(nk_zustand_text(K), "fehler"), f->nr == RR_F_NEUSTART ? 5 : 1), "Web zeigt „%s“", nk_zustand_text(K));
    bool text = false;
    const int z = api_fehler(f->nr, &nachher, &text);
    PRUEFE((z == 1 || z == 2) && nachher == vorher + 1 && text, "platine/fehler: Zustand %d, Anzahl %d, Texte %d", z, nachher, text);
    PRUEFE(api_regel_fehler(f->nr), "fehlt in GET /regel");
    printf("  %-44s nach %6.1f s, Seite %d\n", wo, dauer, DA.seite);

    // Ein hilft nicht, solange der Fehler steht
    PRUEFE(befehl_web("ein") == RR_FEHLER_AKTIV && !L.betrieb, "Ein trotz Fehler");
    // Quittieren mit bestehender Ursache
    const int sperrzeit = f->nr == RR_F_KEIN_ANSTIEG_KAFFEE || f->nr == RR_F_KEIN_ANSTIEG_DAMPF ? 1805 : 120;
    // „Weiter füllen?“: „Ja“ am Display wirkt auch bei heißem Kessel und trockener Sonde: kurz weiter füllen
    // ohne Dampfheizung, dann dieselbe Frage. Über das Web bleibt es abgelehnt
    const bool ja = f->nr == RR_F_FUELLZEIT && !web;
    if (ja) {
        for (int i = 0; i < 2; i++) {
            bool dampf = false;
            regler_pegel(0.2);                              // der Hahn steht noch offen: Der Kessel ist fast leer
            PRUEFE(tippen(48) && BIS(!(L.verriegelt & bit) && (L.aus & A_PUMPE) && (L.aus & A_EV_C), 2), "„Ja“ füllt nicht weiter, Seite %d", DA.seite);
            const int64_t an = g_mono;
            PRUEFE(BIS((dampf |= (L.aus & A_SSR_D) != 0, L.verriegelt & bit), L.fuellzeit_max_s + 3), "fragt nach dem Weiterfüllen nicht wieder");
            PRUEFE(!dampf, "Dampfheizung an, obwohl die Sonde trocken meldet");
            PRUEFE(g_mono - an > 5000, "füllt nach „Ja“ nur %.1f s", (g_mono - an) / 1000.0);
            PRUEFE(BIS(DA.seite == seite, 1) && !(L.aus & A_LASTEN), "nach dem Weiterfüllen Seite %d", DA.seite);
        }
        PRUEFE(web_quittieren(0) == RR_URSACHE_BESTEHT && (L.verriegelt & bit), "„alle quittieren“ löscht ihn trotz Ursache");
    } else if (f->besteht == B_ABGELEHNT) {
        if (web) {
            const int e = web_quittieren(f->nr);
            PRUEFE(e == RR_URSACHE_BESTEHT, "Web quittiert trotz Ursache: %d", e);
        } else PRUEFE(tippen(48), "keine OK-Taste auf Seite %d", DA.seite);
        laufen(500);
        PRUEFE((L.verriegelt & bit) && ist_fehlerseite(DA.seite) && !(L.aus & A_LASTEN), "quittiert trotz Ursache, Seite %d", DA.seite);
        PRUEFE(web_quittieren(0) == RR_URSACHE_BESTEHT && (L.verriegelt & bit), "„alle quittieren“ löscht ihn trotz Ursache");
    } else if (f->besteht == B_WIEDER) {
        if (sperrzeit > 120) {                              // F06, F07: Der Kessel kann heiß sein, also erst 30 min abkühlen
            laufen(1000);
            PRUEFE(web_quittieren(f->nr) == RR_URSACHE_BESTEHT && web_quittieren(0) == RR_URSACHE_BESTEHT && (L.verriegelt & bit), "ohne Abkühlen quittiert");
        }
        PRUEFE(BIS(!(L.aktiv & bit), sperrzeit), "misst die Ursache auch nach 2 min ohne Heizung noch");
        laufen(200);
        // Warm käme ihm die Übertemperatur zuvor (F04, F05): Die schaltet genauso ab, geprüft wird hier aber F08 und F09
        if (f->nr == RR_F_TROCKEN_KAFFEE || f->nr == RR_F_TROCKEN_DAMPF) {
            regler_kalt(f->nr - RR_F_TROCKEN_KAFFEE, f->nr == RR_F_TROCKEN_KAFFEE ? f->tk : f->td);
            laufen(3000);
        }
        PRUEFE(web ? web_quittieren(f->nr) == RR_OK : tippen(48), "Quittieren abgelehnt");
        PRUEFE(!L.verriegelt && einschalten(web), "Ein nach dem Quittieren: Fehler %X", (unsigned)L.verriegelt);
        // nach dem Abkühlen heizen beide Kessel im Wechsel, jeder also nur mit halber Leistung
        PRUEFE(BIS(L.verriegelt & bit, sperrzeit > 120 ? 2 * f->nach_s + 60 : f->nach_s + 30), "kommt mit bestehender Ursache nicht wieder");
        PRUEFE(!(L.aus & A_LASTEN) && BIS(DA.seite == seite, 1), "beim zweiten Mal Seite %d", DA.seite);
    }
    // Ursache weg: Bis zum Quittieren bleibt alles aus
    if (f->nr == RR_F_FUELLZEIT && web) regler_pegel(1.4);   // Der Kessel war voll und lief über, das Zuviel ist draußen
    if (f->nr != RR_F_NEUSTART) ursache(f->nr, f->art, false);
    laufen(1000);
    if (f->besteht == B_WIEDER) PRUEFE(BIS(!(L.aktiv & bit), sperrzeit), "misst die beseitigte Ursache nach 2 min noch");
    if (f->nr == RR_F_SSR_KLEBT_KAFFEE || f->nr == RR_F_SSR_KLEBT_DAMPF) laufen(120000);   // der Kessel steigt noch nach
    PRUEFE((L.verriegelt & bit) && !(L.aus & A_LASTEN) && BIS(ist_fehlerseite(DA.seite), 0.1), "verschwindet von selbst, Seite %d", DA.seite);
    // F04, F05, F06, F08 bis F11 überstehen Netz-Aus. F10, F11 erst nach Netz-Aus/Ein quittierbar
    const bool klebt = f->nr == RR_F_SSR_KLEBT_KAFFEE || f->nr == RR_F_SSR_KLEBT_DAMPF;
    if (klebt) {
        if (web) PRUEFE(web_quittieren(f->nr) != RR_OK, "Web quittiert ohne Netz-Aus");
        else (void)tippen(48);
        laufen(500);
        PRUEFE((L.verriegelt & bit) && !(L.aus & A_LASTEN), "ohne Netz-Aus quittiert: %X", (unsigned)L.verriegelt);
    }
    if (f->nr == RR_F_UEBERTEMP_KAFFEE || f->nr == RR_F_UEBERTEMP_DAMPF || f->nr == RR_F_TROCKEN_KAFFEE || f->nr == RR_F_TROCKEN_DAMPF ||
        f->nr == RR_F_KEIN_ANSTIEG_KAFFEE || klebt) {
        netz_aus();
        laufen(3000);
        netz_ein();
        laufen(1000);
        da_einschalten();
        esp_neu(1000, false, 0);
        laufen(2000);   // erst dann steht der neue ESP, vorher zeigt R noch den alten Stand
        PRUEFE(BIS((L.verriegelt & bit) && n_regel_bereit(&R) && ist_fehlerseite(DA.seite), 30) && !(L.aus & A_LASTEN),
               "nach Netz-Aus/Ein: Fehler %X, Seite %d", (unsigned)L.verriegelt, DA.seite);
        const int e = befehl_web("ein");
        PRUEFE(e == RR_FEHLER_AKTIV && !L.betrieb, "Ein bei gemerktem Fehler: %d, Betrieb %d, Seite %d", e, L.betrieb, DA.seite);
        PRUEFE(sperrzeit == 120 || BIS(!(L.aktiv & bit), sperrzeit), "nach Netz-Aus/Ein länger gesperrt als 30 min");
    }
    PRUEFE(web ? web_quittieren(f->nr) == RR_OK : tippen(48), "Quittieren ohne Ursache abgelehnt, Seite %d", DA.seite);
    // Ein Fehler kann einen zweiten mitgebracht haben (klebendes SSR und Übertemperatur): auch der muss sich quittieren lassen
    for (int i = 0; i < 4 && L.verriegelt; i++) {
        laufen(500);
        PRUEFE(web ? web_quittieren(0) == RR_OK : tippen(48), "zweiter Fehler %X", (unsigned)L.verriegelt);
    }
    laufen(1000);
    PRUEFE(api_fehler(f->nr, NULL, NULL) == 0, "steht nach dem Quittieren noch in der Liste");
    if (ja) {   // „Ja“ bleibt an: Die Maschine heizt gleich weiter. Danach wie nach jedem Fehler aus dem Standby
        PRUEFE(!L.verriegelt && L.betrieb && L.zustand != RR_Z_FEHLER && L.zustand != RR_Z_STANDBY, "nach „Ja“ Fehler %X, Zustand %d", (unsigned)L.verriegelt, L.zustand);
        PRUEFE(tippen(10) && BIS(L.zustand == RR_Z_STANDBY, 2), "Aus geht nach „Ja“ nicht");
    }
    nach_dem_fehler(web);
}

// Große Entnahme am heißen Kessel, Sonde heil: Er füllt die ganze Füllzeit und fragt dann. „Nein“ führt auf Standby, ohne dass etwas
// läuft, beim Einschalten kommt die Frage wieder, „Ja“ füllt zu Ende
static void f_entnahme(void)
{
    const uint32_t bit = 1u << RR_F_FUELLZEIT;
    g_wo = "F12 große Entnahme, Nein, Ein, Ja";
    anlage_neu(93, 122);
    PRUEFE(BIS(DA.seite == 2 && web_stimmt(), 5), "Start: Seite %d", DA.seite);
    laufen(60000);                                          // sicher voll und heiß
    regler_pegel(0.05);
    PRUEFE(BIS(L.aus & A_EV_C, 5), "füllt nicht nach, Zustand %d", L.zustand);
    const long vor = Q.takte_fuellen;
    PRUEFE(!BIS(L.verriegelt, L.fuellzeit_max_s - 2), "zu früh: %X", (unsigned)L.verriegelt);
    PRUEFE(BIS(L.verriegelt & bit, 4) && BIS(DA.seite == 54, 1), "F12 fehlt: %X, Seite %d", (unsigned)L.verriegelt, DA.seite);
    PRUEFE(Q.takte_fuellen - vor <= L.fuellzeit_max_s * 100 + 50, "füllte %.1f s", (Q.takte_fuellen - vor) / 100.0);
    PRUEFE(tippen(49) && DA.seite == 1 && L.verriegelt == bit, "„Nein“: Seite %d, Fehler %X", DA.seite, (unsigned)L.verriegelt);
    laufen(120000);
    PRUEFE(DA.seite == 1 && L.verriegelt == bit && !(L.aus & A_LASTEN) && web_stimmt(), "nach „Nein“: Seite %d, Fehler %X", DA.seite, (unsigned)L.verriegelt);
    PRUEFE(tippen(11) && DA.seite == 54 && L.verriegelt == bit && !L.betrieb, "Einschalten nach „Nein“: Seite %d", DA.seite);
    PRUEFE(tippen(48) && BIS(L.aus & A_EV_C, 2), "„Ja“ füllt nicht");
    PRUEFE(BIS(L.sonde == RR_S_NASS && !(L.aus & A_EV_C), L.fuellzeit_max_s) && !L.verriegelt && L.betrieb, "nach „Ja“: Fehler %X, Zustand %d", (unsigned)L.verriegelt, L.zustand);
    PRUEFE(tippen(10) && BIS(L.zustand == RR_Z_STANDBY, 2), "Aus geht nicht");
    nach_dem_fehler(false);
}

// ------------------------------------------------------------------ Fehler, die nicht abschalten oder einen eigenen Weg haben
static void f_fuellzeit_kalt(bool sofort)   // Erstfüllung ohne Wasser: Füllzeit-Grenze (Werk 30 s), danach F12. Trockene Sonde, kalter Kessel
{
    g_wo = sofort ? "F12 Erstfüllung ohne Wasser, Netz-Aus im selben Takt" : "F12 Erstfüllung ohne Wasser, Netz-Aus danach";
    anlage_neu(20, 20);
    regler_pegel(0.2);
    ursache(RR_F_FUELLZEIT, 0, true);
    PRUEFE(BIS(L.zustand == RR_Z_FUELLEN, 5), "füllt nicht, Zustand %d", L.zustand);
    PRUEFE(L.fuellzeit_max_s >= 20, "Füllzeit-Grenze %d", L.fuellzeit_max_s);
    PRUEFE(!BIS(L.verriegelt, L.fuellzeit_max_s - 2), "zu früh: %X", (unsigned)L.verriegelt);
    PRUEFE(BIS(L.verriegelt >> RR_F_FUELLZEIT & 1, 4) && !(L.aus & A_LASTEN), "F12 fehlt: %X", (unsigned)L.verriegelt);
    if (!sofort) {
        PRUEFE(BIS(DA.seite == 54, 1), "Seite %d", DA.seite);
        laufen(100);                 // die Marke steht nach wenigen ms im EEPROM
    }
    // Nach Netz-Aus und -Ein füllt sie nicht einfach weiter. LIESMICH „Überfüllung“: Kam das Netz-Aus, bevor die Marke im
    // EEPROM stand (wenige ms), bleiben nach dem Neustart noch 5 s, beim nächsten Mal nichts. Sonst gar nichts.
    if (sofort) Q.fuell_zugabe = 500;
    for (int runde = 0; runde < 3; runde++) {
        const long vor = Q.takte_fuellen;
        netz_aus();
        laufen(2000);
        netz_ein();
        da_einschalten();
        esp_neu(1000, false, 0);
        laufen(20000);
        const double s = (Q.takte_fuellen - vor) / 100.0;
        PRUEFE(s <= (sofort && !runde ? 5.01 : 0), "Start %d: Füllventil %.2f s offen", runde + 1, s);
        PRUEFE((L.verriegelt >> RR_F_FUELLZEIT & 1) && !(L.aus & A_LASTEN), "Start %d: F12 weg, Fehler %X", runde + 1, (unsigned)L.verriegelt);
    }
    ursache(RR_F_FUELLZEIT, 0, false);
    regler_pegel(1.4);
    laufen(3000);
    PRUEFE(tippen(48) && !L.verriegelt, "Quittieren: %X", (unsigned)L.verriegelt);
}

static void f_pumpe(bool web)            // F25: Hebel hängt, 120 s
{
    g_wo = web ? "F25 Hebel hängt, Web" : "F25 Hebel hängt, Display";
    anlage_neu(93, 122);
    laufen(1000);
    ursache(RR_F_PUMPE_PAUSE, 0, true);
    PRUEFE(!BIS(!(L.aus & A_PUMPE) && L.ms > 20000, 110), "Pumpe geht zu früh aus");
    PRUEFE(BIS(!(L.aus & A_PUMPE), 11), "Pumpe läuft nach 2 min noch");
    PRUEFE(BIS(DA.seite == 85, 6.5) && L.betrieb && !L.verriegelt, "Seite %d, Fehler %X", DA.seite, (unsigned)L.verriegelt);
    laufen(1000);
    PRUEFE(api_fehler(RR_F_PUMPE_PAUSE, NULL, NULL) == 1 && api_regel_fehler(RR_F_PUMPE_PAUSE), "fehlt in der API");
    PRUEFE(BIS(L.aus & (A_SSR_K | A_SSR_D), 60), "heizt nicht mehr, obwohl nur die Pumpe steht");
    if (!web) PRUEFE(tippen(48) && DA.seite != 85, "OK blendet den Hinweis nicht aus");
    laufen(1000);
    PRUEFE(!(L.aus & A_PUMPE), "Pumpe läuft trotz hängendem Hebel wieder an");
    ursache(RR_F_PUMPE_PAUSE, 0, false);
    PRUEFE(BIS(!(L.aktiv >> RR_F_PUMPE_PAUSE & 1) && DA.seite == 2, 2), "bleibt: %X, Seite %d", (unsigned)L.aktiv, DA.seite);
    PRUEFE(BIS(api_fehler(RR_F_PUMPE_PAUSE, NULL, NULL) == 0, 1), "bleibt in der API");
    bezug_geht(10);
}

static void f_einstellungen(int art, bool web)   // F22
{
    static const char *const was[3] = {"EEPROM schreibt nicht", "RAM verfälscht", "beide Kopien im EEPROM ungültig"};
    static char wo[100];
    snprintf(wo, sizeof wo, "F22 %s, %s", was[art], web ? "Web" : "Display");
    g_wo = wo;
    const uint32_t bit = 1u << RR_F_EINSTELLUNGEN;
    anlage_neu(93, 122);
    PRUEFE(BIS(DA.seite == 2 && web_stimmt() && n_regel_bereit(&R), 30), "Start: Seite %d", DA.seite);
    ursache(RR_F_EINSTELLUNGEN, art, true);
    if (art == 0) {                  // Geschrieben wird erst nach einer Änderung und nur ohne Last (im Standby)
        PRUEFE(tippen(1) && tippen(3) && tippen(47), "Sollwert ändern");
        PRUEFE(tippen(10), "Standby");
    } else if (art == 2) {
        netz_aus();
        laufen(1000);
        netz_ein();
        da_einschalten();
        esp_neu(1000, false, 0);
    }
    if (!BIS(L.verriegelt & bit, art == 0 ? 400 : 15)) {
        PRUEFE(false, "nicht erkannt");
        return;
    }
    PRUEFE(!(L.aus & A_LASTEN) && BIS(DA.seite == 82, 2), "Seite %d", DA.seite);
    PRUEFE(BIS(g_esp_da && web_stimmt(), 5) && api_fehler(RR_F_EINSTELLUNGEN, NULL, NULL) > 0, "fehlt in der API");
    printf("  %-44s Seite %d, Einrichtung %s\n", wo, DA.seite, L.kennlinie ? "gilt noch" : "offen");
    ursache(RR_F_EINSTELLUNGEN, art, false);
    laufen(1000);
    PRUEFE(web ? web_quittieren(RR_F_EINSTELLUNGEN) == RR_OK : tippen(48), "Quittieren ohne Ursache abgelehnt");
    laufen(1000);
    PRUEFE(!(L.verriegelt & bit), "steht noch: %X", (unsigned)L.verriegelt);
    if (!L.kennlinie) {              // Werkswerte: weder heizen noch füllen, bis die Einrichtung wieder bestanden ist
        PRUEFE(DA.seite == 60, "Einrichtung offen, aber Seite %d", DA.seite);
        PRUEFE(befehl_web("ein") == RR_KEINE_KENNLINIE && !L.betrieb, "Ein trotz offener Einrichtung");
        // Von Hand darf das Web die Freigabe nicht setzen, das macht nur der Assistent (Teil „start“). Hier: bestanden
        const int e = auftrag("PUT", "/api/v1/regel/einstellungen/kennlinie_belegt", "{\"wert\":1}");
        PRUEFE(e == -409 && !L.kennlinie, "Web setzt die Freigabe ohne Einrichtung: %d", e);
        regler_ursache(RR_F_KEINE_KENNLINIE, 0, false);
        PRUEFE(BIS(DA.seite == 1, 1), "nach der Freigabe Seite %d", DA.seite);
    }
    if (L.zustand == RR_Z_STANDBY) nach_dem_fehler(web);
}

static void f_wassermangel(void)         // F19 nur mit Tank. An der Festwassermaschine meldet die HAL dort „unbekannt“
{
    g_wo = "F19 Tank leer";
    anlage_neu(93, 122);
    PRUEFE(BIS(web_stimmt() && n_regel_bereit(&R), 30) && befehl_web("standby") == RR_OK, "Standby");
    const int e = auftrag("PUT", "/api/v1/regel/einstellungen/wasserquelle", "{\"wert\":1}");
    if (e != RR_OK) {
        printf("  F19: Umstellen auf Tank abgelehnt (%d), auf dieser Platine nicht möglich\n", e);
        return;
    }
    PRUEFE(BIS(DA.seite == 1, 1), "Standby am Display, Seite %d", DA.seite);    // der App eilt es um Millisekunden voraus
    PRUEFE(einschalten(false), "Ein mit Tank");
    ursache(RR_F_WASSERMANGEL, 0, true);
    PRUEFE(BIS(DA.seite == 79, 10), "Seite %d", DA.seite);
    hebel(true);
    laufen(1000);
    PRUEFE(!(L.aus & (A_PUMPE | A_EV_C)) && L.betrieb, "Pumpe läuft ohne Wasser");
    hebel(false);
    PRUEFE(api_fehler(RR_F_WASSERMANGEL, NULL, NULL) != 0 && api_regel_fehler(RR_F_WASSERMANGEL), "fehlt in der API");
    PRUEFE(BIS(DA.seite == 79, 6.5) && tippen(48) && DA.seite == 2, "OK blendet den Hinweis nicht aus");
    ursache(RR_F_WASSERMANGEL, 0, false);
    PRUEFE(BIS(!(L.aktiv >> RR_F_WASSERMANGEL & 1), 10), "bleibt");
    hebel(true);
    laufen(1000);
    PRUEFE((L.aus & (A_PUMPE | A_EV_TAN)) == (A_PUMPE | A_EV_TAN), "kein Bezug aus dem Tank, Ausgänge %02X", L.aus);
    hebel(false);
    laufen(1000);
}

// F14: Tanksonde bei Festwasser als Lecksensor, eingeschaltet im Web. Nass im Bezug: alles aus, quittieren erst trocken
static void f_leck(bool web)
{
    const uint32_t bit = 1u << RR_F_LECK;
    g_wo = web ? "F14 Lecksensor nass, Web" : "F14 Lecksensor nass, Display";
    anlage_neu(93, 122);
    PRUEFE(BIS(DA.seite == 2 && web_stimmt(), 5), "Start: Seite %d", DA.seite);
    // Ausgeschaltet ist der nasse Eingang ohne Wirkung und der Wert unbekannt
    ursache(RR_F_LECK, 0, true);
    laufen(10000);
    PRUEFE(!L.verriegelt && L.betrieb && isnan(k_wert(RP_W_MASCHINE_LECK)), "ausgeschaltet: Fehler %X", (unsigned)L.verriegelt);
    ursache(RR_F_LECK, 0, false);
    PRUEFE(tippen(10) && BIS(L.zustand == RR_Z_STANDBY && web_stimmt(), 2), "kein Standby");
    PRUEFE(auftrag("PUT", "/api/v1/regel/einstellungen/leck_an", "{\"wert\":1}") == RR_OK, "Lecksensor lässt sich nicht einschalten");
    laufen(5000);
    PRUEFE(!L.verriegelt && k_wert(RP_W_MASCHINE_LECK) == 0, "trocken: Fehler %X", (unsigned)L.verriegelt);
    PRUEFE(einschalten(web) && BIS(warm(), 600), "wird nicht warm");
    hebel(true);
    laufen(2000);
    PRUEFE(L.bezug, "kein Bezug");
    ursache(RR_F_LECK, 0, true);
    const int64_t t0 = g_mono;
    PRUEFE(BIS(L.verriegelt & bit, 6), "nicht erkannt");
    printf("  %-44s nach %6.1f s, Seite %d\n", g_wo, (g_mono - t0) / 1000.0, (laufen(1000), DA.seite));
    PRUEFE(!(L.aus & A_LASTEN) && L.zustand == RR_Z_FEHLER && DA.seite == 60 + RR_F_LECK, "Ausgänge %02X, Zustand %d, Seite %d", L.aus, L.zustand, DA.seite);
    PRUEFE(web_stimmt() && k_wert(RP_W_MASCHINE_LECK) == 1 && api_fehler(RR_F_LECK, NULL, NULL) == 1 && api_regel_fehler(RR_F_LECK), "fehlt in der API");
    hebel(false);
    PRUEFE(web_quittieren(RR_F_LECK) == RR_URSACHE_BESTEHT && web_quittieren(0) == RR_URSACHE_BESTEHT, "quittiert, obwohl nass");
    PRUEFE(tippen(48) && (laufen(500), L.verriegelt & bit) && !(L.aus & A_LASTEN), "OK quittiert, obwohl nass");
    ursache(RR_F_LECK, 0, false);
    laufen(2000);
    PRUEFE((L.verriegelt & bit) && !(L.aus & A_LASTEN) && BIS(ist_fehlerseite(DA.seite), 65), "verschwindet von selbst, Seite %d", DA.seite);
    PRUEFE(web ? web_quittieren(RR_F_LECK) == RR_OK : tippen(48), "Quittieren abgelehnt");
    laufen(200);
    nach_dem_fehler(web);
}

// Fehler 101 bis 107 sieht nur der ESP (n_fehler_hilfe.h, API-Datei): Sie verschwinden mit der Ursache, Quittieren ändert nichts
static void f_esp_ursache(int nr, bool an)
{
    notiz("Ursache %d %s", nr, an ? "da" : "weg");
    switch (nr) {
    case 101: if (an) mb_aus(); else mb_starten(1); break;
    case 103: if (an) mb_aus(); else mb_starten(1); break;   // dazu zählt g_rocket_n weiter, siehe unten
    case 104: g_zum_kern.ab = an; break;
    case 105: if (an) da_ausschalten(); else da_einschalten(); break;
    case 106: g_mb_schief = an ? 25 : 0; if (!an) mb_neu(1000, 1); break;   // 4 % zu langsam
    case 107: npl_speicher_melden(K, an); break;
    default: break;
    }
}

static void f_esp(int nr, double warten_s)
{
    static char wo[40];
    snprintf(wo, sizeof wo, "Fehler %d", nr);
    g_wo = wo;
    anlage_neu(93, 122);
    PRUEFE(BIS(DA.seite == 2 && web_stimmt() && n_regel_bereit(&R), 30), "Start: Seite %d", DA.seite);
    laufen(2000);
    PRUEFE(api_fehler(nr, NULL, NULL) <= 0, "steht schon vorher an");
    f_esp_ursache(nr, true);
    const int64_t t0 = g_mono;
    for (int s = 0; s < (int)warten_s && api_fehler(nr, NULL, NULL) <= 0; s++) {
        if (nr == 103) g_rocket_n++;
        laufen(1000);
    }
    bool text = false;
    int anzahl = 0;
    const int z = api_fehler(nr, &anzahl, &text);
    PRUEFE(z > 0 && anzahl == 1 && text, "nach %.0f s: Zustand %d, Anzahl %d, Texte %d", (g_mono - t0) / 1000.0, z, anzahl, text);
    printf("  %-44s nach %6.1f s\n", wo, (g_mono - t0) / 1000.0);
    char k[40], t[600];
    snprintf(k, sizeof k, "{\"nr\":%d}", nr);
    const int st = rest("POST", "/api/v1/platine/fehler/quittieren", k, t, sizeof t);
    PRUEFE(st == 200 && strstr(t, "\"quittiert\":false"), "Quittieren mit Ursache: %d %s", st, t);
    PRUEFE(api_fehler(nr, NULL, NULL) > 0, "Quittieren löscht ihn trotz Ursache");
    f_esp_ursache(nr, false);
    for (int s = 0; s < (int)warten_s + 100 && api_fehler(nr, NULL, NULL) > 0; s++) laufen(1000);
    printf("  %-44s weg bei %6.1f s\n", wo, (g_mono - t0) / 1000.0);
    PRUEFE(api_fehler(nr, NULL, NULL) <= 0, "verschwindet nicht");
    PRUEFE(BIS(web_stimmt() && L.betrieb && !L.verriegelt, 30), "danach Zustand %d, Fehler %X", L.zustand, (unsigned)L.verriegelt);
}

static void teil_fehler(void)
{
    g_echt = ms_lokal(2027, 5, 11, 8, 0, 0);
    for (size_t i = 0; i < sizeof FALL / sizeof FALL[0]; i++)
        for (int web = 0; web < 2; web++) fall(&FALL[i], web);
    f_fuellzeit_kalt(false);
    f_fuellzeit_kalt(true);
    f_entnahme();
    for (int web = 0; web < 2; web++) {
        f_pumpe(web);
        for (int art = 0; art < 3; art++) f_einstellungen(art, web);
    }
    f_wassermangel();
    f_leck(false);
    f_leck(true);
    f_esp(101, 20);
    f_esp(103, 20);
    f_esp(104, 20);
    f_esp(105, 30);
    f_esp(106, 900);
    f_esp(107, 5);       // 102 (Lader) prüft der Teil „update“
    // Vollständig: Jede Nummer hat hier einen Fall (F21 im Teil „start“) oder kann auf dieser Platine nicht auftreten
    g_wo = "Vollständigkeit";
    for (int nr = 1; nr < RR_F_ANZAHL; nr++) {
        bool fall_da = nr == RR_F_FUELLZEIT || nr == RR_F_WASSERMANGEL || nr == RR_F_LECK || nr == RR_F_PUMPE_PAUSE || nr == RR_F_EINSTELLUNGEN ||
                       nr == RR_F_KEINE_KENNLINIE;
        for (size_t i = 0; i < sizeof FALL / sizeof FALL[0]; i++) fall_da |= FALL[i].nr == nr;
        PRUEFE(fall_da == (regler_ursache_arten(nr) > 0), "F%02d: Fall %d, möglich %d", nr, fall_da, regler_ursache_arten(nr) > 0);
        PRUEFE(n_fehler_hilfe(nr) && n_fehler_hilfe(nr)->moeglich == fall_da, "F%02d: Fehlerhilfe sagt möglich=%d", nr,
               n_fehler_hilfe(nr) ? n_fehler_hilfe(nr)->moeglich : -1);
    }
    // Nummern ohne Messwert auf dieser Platine dürfen nie auftauchen und stehen auch nicht in der Liste
    g_wo = "Fehler ohne Messwert";
    for (int nr = 1; nr < RR_F_ANZAHL; nr++)
        if (!regler_ursache_arten(nr)) PRUEFE(!Q.fehler[nr] && api_fehler(nr, NULL, NULL) == -1, "F%02d gemeldet oder in der Liste", nr);
}
