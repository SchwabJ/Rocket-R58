// Shot-Ziel im C-Kern: Reihenfolge von < bis < „zu lang ab“ am gesendeten Feld, Laden eines
// unstimmigen Stands, Neustart, Block „shot_ziel“ im Zustand, Rezept vor Regel, Wirkung im laufenden Bezug, Mitziehen beim
// Schritt ±. Dieselben Fälle prüft test_shot_ziel.py am Simulator.
//
//   ziel_test <protokoll.json> <ziel_faelle.json>     → letzte Zeile "ziel_test: N Prüfungen, 0 Fehler"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "n_dgus.h"
#include "n_intern.h"

#define T0 1796805720000LL
static int pruefungen, fehler;
#define PRUEFE(b, ...)                                                                                                \
    do {                                                                                                              \
        pruefungen++;                                                                                                 \
        if (!(b)) {                                                                                                   \
            fehler++;                                                                                                 \
            printf("FEHLER %s:%d: ", __FILE__, __LINE__);                                                             \
            printf(__VA_ARGS__);                                                                                      \
            printf("\n");                                                                                             \
        }                                                                                                             \
    } while (0)

static char *vertrag;
static size_t vertrag_len;
static char *gespeichert;   // zuletzt gespeicherte Einstellungen
static int64_t jetzt_ms;

static char *lesen(const char *pfad, size_t *len)
{
    FILE *f = fopen(pfad, "rb");
    if (!f) {
        printf("%s fehlt\n", pfad);
        exit(2);
    }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    char *p = malloc((size_t)n + 1);
    *len = fread(p, 1, (size_t)n, f);
    p[*len] = 0;
    fclose(f);
    return p;
}
static void speichern(void *c, const char *json)
{
    (void)c;
    free(gespeichert);
    gespeichert = strdup(json);
}
static void info(void *c, n_system_info_t *i)
{
    (void)c;
    memset(i, 0, sizeof *i);
    i->fw = "ziel_test";
    i->heap_frei = i->psram_frei = -1;
    i->ntp_letzte_ms = N_KEINE;
}
static n_kern_t *starten(const char *einst)
{
    static n_plattform_t pf;
    memset(&pf, 0, sizeof pf);
    pf.system_info = info;
    pf.einstellungen_speichern = speichern;
    char f[200] = "";
    n_kern_t *k = n_kern_neu(vertrag, vertrag_len, "1a", &pf, T0, f, sizeof f);
    if (!k) {
        printf("Kern startet nicht: %s\n", f);
        exit(2);
    }
    if (einst) n_kern_einstellungen_laden(k, einst);
    jetzt_ms = T0;
    return k;
}
static void takt(n_kern_t *k)
{
    jetzt_ms += 200;
    n_kern_schritt(k, jetzt_ms);
}
static void rahmen(n_kern_t *k, uint16_t vp, const uint16_t *w, int n)
{
    uint8_t f[64] = {0x5A, 0xA5, 0, 0x82, (uint8_t)(vp >> 8), (uint8_t)(vp & 0xFF)};
    int m = 6;
    for (int i = 0; i < n; i++) {
        f[m++] = (uint8_t)(w[i] >> 8);
        f[m++] = (uint8_t)(w[i] & 0xFF);
    }
    uint16_t c = dgus_crc16_modbus(f + 3, (size_t)(m - 3));
    f[m++] = (uint8_t)(c & 0xFF);
    f[m++] = (uint8_t)(c >> 8);
    f[2] = (uint8_t)(m - 3);
    n_kern_rahmen(k, N_RICHTUNG_M_D, f, (uint16_t)m, jetzt_ms);
}
// Maschine: Seite 3 (VP 1001) und Bezugszeit (VP 101E = 1000 + s) im laufenden Bezug, s < 0: Hauptseite, kein Bezug
static void maschine(n_kern_t *k, int s)
{
    uint16_t w[15] = {0}, seite = s < 0 ? 1 : 3;
    w[1] = 1093;
    w[2] = 1124;
    w[14] = (uint16_t)(1000 + (s < 0 ? 0 : s));
    rahmen(k, 0x1001, &seite, 1);
    rahmen(k, 0x1010, w, 15);
    takt(k);
}
// Ein Shot über dauer Sekunden (Takt 1 s), Ende offen lassen: laufend = true
static void shot(n_kern_t *k, int dauer, bool laufend)
{
    for (int s = 1; s <= dauer; s++) {
        maschine(k, s);
        jetzt_ms += 800;
    }
    if (laufend) return;
    maschine(k, -1);
    takt(k);
}

static int api(n_kern_t *k, const char *methode, const char *pfad, const char *koerper, cJSON **antwort)
{
    char p[128];
    snprintf(p, sizeof p, "/api/v1/%s", pfad);
    n_json_t aus;
    nj_init(&aus, 256);
    int st = n_kern_api(k, methode, p, NULL, koerper, koerper ? strlen(koerper) : 0, "web", &aus);
    if (antwort) *antwort = cJSON_Parse(aus.p);
    nj_frei(&aus);
    return st;
}
static void setzen(n_kern_t *k, int zeile, const char *koerper, int st_soll, const char *feld, const char *text)
{
    cJSON *o = NULL;
    int st = api(k, "PUT", "regeln", koerper, &o);
    const cJSON *f = cJSON_GetObjectItemCaseSensitive(o, "felder");
    const char *t = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(f, feld ? feld : ""));
    PRUEFE(st == st_soll, "Zeile %d: %s → %d, erwartet %d", zeile, koerper, st, st_soll);
    if (feld) PRUEFE(t && strcmp(t, text) == 0 && cJSON_GetArraySize(f) == 1, "Zeile %d: %s → „%s“", zeile, koerper, t ? t : "–");
    cJSON_Delete(o);
}
#define SETZEN(k, koerper, st) setzen(k, __LINE__, koerper, st, NULL, NULL)
#define ABGELEHNT(k, koerper, feld, text) setzen(k, __LINE__, koerper, 400, feld, text)

// Block shot_ziel.<teil> gegen von, bis, warn, rezept (-1 = null); von -1 = kein Ziel
static void ziel(n_kern_t *k, int zeile, const char *teil, int von, int bis, int warn, int rezept)
{
    takt(k);
    cJSON *o = cJSON_Parse(n_kern_zustand_web(k));
    const cJSON *t = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(o, "shot_ziel"), teil);
    if (von < 0) {
        PRUEFE(cJSON_IsNull(t), "Zeile %d: %s nicht null", zeile, teil);
    } else {
        static const char *const N[4] = {"von_s", "bis_s", "zu_lang_ab_s", "rezept_id"};
        const int soll[4] = {von, bis, warn, rezept};
        for (int i = 0; i < 4; i++) {
            const cJSON *x = cJSON_GetObjectItemCaseSensitive(t, N[i]);
            PRUEFE(soll[i] < 0 ? cJSON_IsNull(x) : cJSON_IsNumber(x) && x->valuedouble == soll[i], "Zeile %d: %s.%s = %g, erwartet %d",
                   zeile, teil, N[i], cJSON_IsNumber(x) ? x->valuedouble : NAN, soll[i]);
        }
    }
    cJSON_Delete(o);
}
#define ZIEL(k, teil, von, bis, warn, rezept) ziel(k, __LINE__, teil, von, bis, warn, rezept)

static void reihenfolge(void)
{
    n_kern_t *k = starten(NULL);
    ZIEL(k, "jetzt", -1, 0, 0, 0);
    ZIEL(k, "letzter", -1, 0, 0, 0);
    SETZEN(k, "{\"shot.ziel_von_s\":25,\"shot.ziel_bis_s\":30,\"shot.warn_ab_s\":35}", 200);
    ZIEL(k, "jetzt", 25, 30, 35, -1);
    SETZEN(k, "{\"shot.ziel_von_s\":29}", 200);
    ABGELEHNT(k, "{\"shot.ziel_von_s\":30}", "shot.ziel_von_s", "muss kleiner sein als „Ziel bis“ (30 s)");
    ABGELEHNT(k, "{\"shot.ziel_bis_s\":35}", "shot.ziel_bis_s", "muss kleiner sein als „Zu lang ab“ (35 s)");
    ABGELEHNT(k, "{\"shot.warn_ab_s\":30}", "shot.warn_ab_s", "muss größer sein als „Ziel bis“ (30 s)");
    ABGELEHNT(k, "{\"shot.ziel_bis_s\":20}", "shot.ziel_bis_s", "muss größer sein als „Ziel von“ (29 s)");
    ZIEL(k, "jetzt", 29, 30, 35, -1);   // abgelehnt ändert nichts
    ABGELEHNT(k, "{\"shot.ziel_von_s\":9}", "shot.ziel_von_s", "erlaubt 10…60 s");
    ABGELEHNT(k, "{\"shot.warn_ab_s\":91}", "shot.warn_ab_s", "erlaubt 15…90 s");
    // nur gesetzte Werte zählen, auch von gegen „zu lang ab“ ohne bis
    SETZEN(k, "{\"shot.ziel_von_s\":null,\"shot.ziel_bis_s\":null,\"shot.warn_ab_s\":20}", 200);
    ABGELEHNT(k, "{\"shot.ziel_von_s\":20}", "shot.ziel_von_s", "muss kleiner sein als „Zu lang ab“ (20 s)");
    SETZEN(k, "{\"shot.ziel_von_s\":12}", 200);
    ZIEL(k, "jetzt", -1, 0, 0, 0);   // von ohne bis ist kein Ziel
    // ein unstimmiger Stand sperrt keine andere Regel
    int i;
    nv_regel(&k->v, "shot.ziel_von_s", &i);
    k->regel[i].z = 40;
    SETZEN(k, "{\"web.aussehen\":\"B\"}", 200);
    // Sicherung: gleiche Prüfung, danach ein Ereignis „regeln“, damit offene Oberflächen neu lesen
    PRUEFE(api(k, "POST", "admin/sicherung", "{\"regeln\":{\"shot.ziel_von_s\":30,\"shot.ziel_bis_s\":25}}", NULL) == 400, "Sicherung ungültig");
    uint32_t vorher = k->j_n;
    PRUEFE(api(k, "POST", "admin/sicherung", "{\"regeln\":{\"shot.ziel_von_s\":16,\"shot.ziel_bis_s\":18}}", NULL) == 200, "Sicherung");
    cJSON *o = NULL;
    api(k, "GET", "journal", NULL, &o);
    char *t = cJSON_PrintUnformatted(o);
    PRUEFE(k->j_n == vorher + 2 && strstr(t, "Regeln geändert: shot.ziel_von_s, shot.ziel_bis_s\""), "Sicherung meldet nur die geänderten Regeln");
    free(t);
    cJSON_Delete(o);
    n_kern_frei(k);
}

static void neustart(void)
{
    n_kern_t *k = starten(NULL);
    SETZEN(k, "{\"shot.ziel_von_s\":24,\"shot.ziel_bis_s\":31,\"shot.warn_ab_s\":38}", 200);
    n_kern_frei(k);
    char *e = strdup(gespeichert ? gespeichert : "{}");
    k = starten(e);
    ZIEL(k, "jetzt", 24, 31, 38, -1);
    n_kern_frei(k);
    free(e);
    k = starten("{\"schema\":2,\"regeln\":{\"shot.ziel_von_s\":30,\"shot.ziel_bis_s\":25,\"shot.warn_ab_s\":40,\"shot.dosis_doppelt_g\":17}}");
    free(gespeichert);
    gespeichert = NULL;
    ZIEL(k, "jetzt", -1, 0, 0, 0);
    PRUEFE(isnan(nk_regel_zahl(k, "shot.warn_ab_s", NAN)) && nk_regel_zahl(k, "shot.dosis_doppelt_g", NAN) == 17, "nur das Ziel fällt weg");
    PRUEFE(gespeichert && strstr(gespeichert, "\"shot.ziel_von_s\":null"), "unstimmiger Stand steht noch im Speicher");
    n_kern_frei(k);
}

static void bezug(void)
{
    n_kern_t *k = starten(NULL);
    SETZEN(k, "{\"shot.ziel_von_s\":25,\"shot.ziel_bis_s\":30}", 200);
    static const uint8_t SOLL[5] = {NLB_KURZ, NLB_ZIEL, NLB_ZIEL, NLB_LANG, NLB_LANG};
    static const int D[5] = {24, 25, 30, 31, 80};
    for (int i = 0; i < 5; i++) PRUEFE(nl_bewertung(k, 0, D[i]) == SOLL[i], "ohne „zu lang ab“: %d s → %d", D[i], nl_bewertung(k, 0, D[i]));
    // Beide Displays zeigen ganze, abgeschnittene Sekunden: Das Urteil gilt für die gezeigte Zahl
    PRUEFE(nl_bewertung(k, 0, 30.6) == NLB_ZIEL && nl_bewertung(k, 0, 31) == NLB_LANG && nl_bewertung(k, 0, 24.9) == NLB_KURZ,
           "30,6 s: %d, 24,9 s: %d", nl_bewertung(k, 0, 30.6), nl_bewertung(k, 0, 24.9));
    SETZEN(k, "{\"shot.warn_ab_s\":35}", 200);
    PRUEFE(nl_bewertung(k, 0, 34) == NLB_LANG && nl_bewertung(k, 0, 35) == NLB_WARNUNG, "ab 35 s Warnung");
    // im laufenden Bezug: neues Ziel sofort im Zustand, sofort fällig zum Verschicken, und der Bezug wird danach bewertet
    shot(k, 12, true);
    PRUEFE(k->l.bezug_aktiv, "Bezug läuft");
    n_kern_push_faellig(k, jetzt_ms);
    PRUEFE(!n_kern_push_faellig(k, jetzt_ms), "nichts Neues");
    SETZEN(k, "{\"shot.ziel_von_s\":12,\"shot.ziel_bis_s\":15}", 200);
    ZIEL(k, "jetzt", 12, 15, 35, -1);
    PRUEFE(n_kern_push_faellig(k, jetzt_ms), "neues Ziel geht sofort hinaus");
    maschine(k, 13);
    maschine(k, -1);
    takt(k);
    const nl_bezug_t *b = nl_letzter_bezug(&k->l);
    PRUEFE(b && b->klasse == NLK_BEZUG && b->bewertung == NLB_ZIEL, "13 s im neuen Ziel 12–15 s (%d)", b ? b->bewertung : -1);
    ZIEL(k, "letzter", 12, 15, 35, -1);
    // Rezept vor Regel; ein Wechsel im Bezug gilt erst für den nächsten
    PRUEFE(api(k, "POST", "rezepte", "{\"kurzname\":\"Kurz\",\"ziel_von_s\":18,\"ziel_bis_s\":22}", NULL) == 201, "Rezept");
    ZIEL(k, "jetzt", 12, 15, 35, -1);
    shot(k, 9, true);
    PRUEFE(api(k, "PUT", "rezepte/aktiv", "{\"id\":1}", NULL) == 200, "aktiv");
    ZIEL(k, "jetzt", 12, 15, 35, -1);
    maschine(k, -1);
    ZIEL(k, "jetzt", 18, 22, 35, 1);
    ZIEL(k, "letzter", 12, 15, 35, -1);
    jetzt_ms += 300000;
    shot(k, 20, false);
    ZIEL(k, "letzter", 18, 22, 35, 1);
    PRUEFE(nl_letzter_bezug(&k->l)->bewertung == NLB_ZIEL, "20 s im Rezeptziel");
    // Aktivsetzen hat die Regeln auf das Rezept gestellt (Speicherplatz), deshalb liegt 21 s jetzt vor „bis“
    SETZEN(k, "{\"shot.warn_ab_s\":21}", 400);
    // Von Hand geändert gilt bis zum nächsten Anwenden; der letzte Shot bleibt nach seinem Ziel bewertet
    SETZEN(k, "{\"shot.ziel_von_s\":12,\"shot.ziel_bis_s\":15,\"shot.warn_ab_s\":21}", 200);
    ZIEL(k, "jetzt", 12, 15, 21, -1);
    ZIEL(k, "letzter", 18, 22, -1, 1);   // „zu lang“ kommt immer aus der Regel, 21 s liegt im Fenster
    PRUEFE(api(k, "PUT", "rezepte/aktiv", "{\"id\":1}", NULL) == 200, "erneut anwenden");
    ZIEL(k, "jetzt", 18, 22, 28, 1);
    PRUEFE(api(k, "PUT", "rezepte/1", "{\"ziel_von_s\":30,\"ziel_bis_s\":40}", NULL) == 200, "Rezeptziel ändern");
    ZIEL(k, "jetzt", 30, 40, -1, 1);   // Regel „zu lang“ liegt im Fenster des Rezepts: gilt dort nicht
    PRUEFE(api(k, "PUT", "rezepte/1", "{\"ziel_von_s\":18,\"ziel_bis_s\":22}", NULL) == 200, "zurück");
    // Ein Shot unter von Hand gesetztem Fenster wird danach bewertet und behält es
    SETZEN(k, "{\"shot.ziel_von_s\":24,\"shot.ziel_bis_s\":30,\"shot.warn_ab_s\":38}", 200);
    jetzt_ms += 300000;
    shot(k, 29, false);
    for (int i = 0; i < 3; i++) {
        PRUEFE(nl_letzter_bezug(&k->l)->bewertung == NLB_ZIEL, "29 s im Fenster von Hand (%d)", nl_letzter_bezug(&k->l)->bewertung);
        ZIEL(k, "letzter", 24, 30, 38, -1);
        jetzt_ms += 60000;
        takt(k);
    }
    // Der Handgriff überlebt den Neustart, das Anwenden nimmt ihn zurück
    PRUEFE(gespeichert && strstr(gespeichert, "\"ziel_hand\":true"), "Handgriff nicht gespeichert: %s", gespeichert);
    {
        char *e = strdup(gespeichert);
        n_kern_t *k2 = starten(e);
        PRUEFE(k2->rz.ziel_hand, "nach dem Neustart weg");
        n_kern_frei(k2);
        free(e);
    }
    PRUEFE(api(k, "PUT", "rezepte/aktiv", "{\"id\":1}", NULL) == 200, "wieder anwenden");
    PRUEFE(gespeichert && !strstr(gespeichert, "ziel_hand"), "nach dem Anwenden noch gespeichert");
    // „Aktuelle Werte übernehmen“ am Display nimmt den Handgriff ebenso zurück, auch nach einem Neustart
    SETZEN(k, "{\"shot.ziel_von_s\":19}", 200);
    PRUEFE(gespeichert && strstr(gespeichert, "\"ziel_hand\":true"), "zweiter Handgriff nicht gespeichert");
    PRUEFE(nrz_shots_uebernehmen(k, 1), "übernehmen");
    PRUEFE(!k->rz.ziel_hand && gespeichert && !strstr(gespeichert, "ziel_hand"), "nach dem Übernehmen noch gespeichert: %s", gespeichert);
    PRUEFE(api(k, "PUT", "rezepte/aktiv", "{\"id\":1}", NULL) == 200, "noch einmal anwenden");
    // Zielzeit im Rezept in denselben Grenzen und derselben Reihenfolge wie die Regel
    PRUEFE(api(k, "PUT", "rezepte/1", "{\"ziel_von_s\":22}", NULL) == 400, "von = bis im Rezept");
    PRUEFE(api(k, "PUT", "rezepte/1", "{\"ziel_bis_s\":61}", NULL) == 400, "über 60 s im Rezept");
    n_kern_frei(k);
}

static void schritt(const char *pfad)
{
    size_t len;
    char *txt = lesen(pfad, &len);
    cJSON *o = cJSON_Parse(txt);
    const cJSON *f, *l = cJSON_GetObjectItemCaseSensitive(o, "faelle");
    PRUEFE(cJSON_GetArraySize(l) >= 14, "Fälle fehlen");
    cJSON_ArrayForEach(f, l)
    {
        const char *name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(f, "name"));
        double w[3], alt[3], bereich[3][2];
        for (int i = 0; i < 3; i++) {
            const cJSON *x = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(f, "ist"), i);
            alt[i] = w[i] = cJSON_IsNumber(x) ? x->valuedouble : NAN;
            for (int j = 0; j < 2; j++)
                bereich[i][j] = cJSON_GetArrayItem(cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(f, "bereich"), i), j)->valuedouble;
        }
        uint8_t mit = 0xFF;
        int grenze = 9;
        bool ok = nl_ziel_schritt(w, cJSON_GetObjectItemCaseSensitive(f, "feld")->valueint,
                                  cJSON_GetObjectItemCaseSensitive(f, "richtung")->valueint, bereich, &mit, &grenze);
        const cJSON *neu = cJSON_GetObjectItemCaseSensitive(f, "neu");
        PRUEFE(ok == cJSON_IsArray(neu), "%s: %s", name, ok ? "nicht gesperrt" : "gesperrt");
        for (int i = 0; i < 3; i++) {
            const cJSON *x = ok ? cJSON_GetArrayItem(neu, i) : NULL;
            double soll = !ok ? alt[i] : cJSON_IsNumber(x) ? x->valuedouble : NAN;
            PRUEFE((isnan(soll) && isnan(w[i])) || soll == w[i], "%s: Feld %d = %g, erwartet %g", name, i, w[i], soll);
        }
        uint8_t mit_soll = 0;
        const cJSON *m;
        cJSON_ArrayForEach(m, cJSON_GetObjectItemCaseSensitive(f, "mit")) mit_soll |= (uint8_t)(1u << m->valueint);
        PRUEFE(mit == mit_soll, "%s: mitgezogen %u, erwartet %u", name, mit, mit_soll);
        if (!ok) PRUEFE(grenze == cJSON_GetObjectItemCaseSensitive(f, "grund_feld")->valueint, "%s: Grenze %d", name, grenze);
        else PRUEFE(nl_ziel_passt(w), "%s: Reihenfolge verletzt", name);
    }
    cJSON_Delete(o);
    free(txt);
}

int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    vertrag = lesen(argv[1], &vertrag_len);
    reihenfolge();
    neustart();
    bezug();
    schritt(argv[2]);
    free(vertrag);
    free(gespeichert);
    printf("ziel_test: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    return fehler ? 1 : 0;
}
