// Uhr des ESP (n_uhr.h): Quelle und Zeitzone an die Plattform geben, von Hand stellen, GET/POST /api/v1/uhr.
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "n_intern.h"
#include "n_uhr.h"

// Zonen nach gemeinsamer Regel, Namen durch Leerzeichen getrennt. Die POSIX-Texte sind die Fußzeilen der tzdata 2026f;
// „<+03>“ und Ähnliches versteht newlib nicht, dort steht LOC. Geprüft gegen die Zonen des Mac (test/uhr_test.c).
static const struct {
    const char *posix, *namen;
} ZONEN[] = {
    {"CET-1CEST,M3.5.0,M10.5.0/3",
     "Europe/Berlin Europe/Vienna Europe/Zurich Europe/Amsterdam Europe/Brussels Europe/Paris Europe/Madrid Europe/Rome "
     "Europe/Stockholm Europe/Oslo Europe/Copenhagen Europe/Warsaw Europe/Prague Europe/Bratislava Europe/Budapest "
     "Europe/Ljubljana Europe/Zagreb Europe/Belgrade Europe/Sarajevo Europe/Skopje Europe/Tirane Europe/Luxembourg "
     "Europe/Monaco Europe/Vaduz Europe/Andorra Europe/Malta Europe/Gibraltar"},
    {"GMT0BST,M3.5.0/1,M10.5.0", "Europe/London"},
    {"GMT0IST,M3.5.0/1,M10.5.0", "Europe/Dublin"},
    {"WET0WEST,M3.5.0/1,M10.5.0", "Europe/Lisbon Atlantic/Canary"},
    {"EET-2EEST,M3.5.0/3,M10.5.0/4",
     "Europe/Helsinki Europe/Tallinn Europe/Riga Europe/Vilnius Europe/Athens Europe/Sofia Europe/Bucharest Europe/Kyiv "
     "Europe/Kiev Europe/Chisinau"},
    {"LOC-3", "Europe/Istanbul Europe/Minsk Asia/Riyadh"},
    {"MSK-3", "Europe/Moscow"},
    {"GMT0", "Atlantic/Reykjavik"},
    {"UTC0", "UTC Etc/UTC"},
    {"EST5EDT,M3.2.0,M11.1.0", "America/New_York America/Toronto America/Indianapolis America/Detroit"},
    {"CST6CDT,M3.2.0,M11.1.0", "America/Chicago"},
    {"MST7MDT,M3.2.0,M11.1.0", "America/Denver"},
    {"PST8PDT,M3.2.0,M11.1.0", "America/Los_Angeles"},
    {"AKST9AKDT,M3.2.0,M11.1.0", "America/Anchorage"},
    {"AST4ADT,M3.2.0,M11.1.0", "America/Halifax"},
    {"MST7", "America/Phoenix America/Vancouver"},
    {"CST6", "America/Edmonton America/Mexico_City"},
    {"EST5", "America/Winnipeg"},
    {"HST10", "Pacific/Honolulu"},
    {"LOC5", "America/Bogota America/Lima"},
    {"LOC4", "America/Caracas"},
    {"LOC3", "America/Sao_Paulo America/Buenos_Aires America/Montevideo"},
    {"CLT4CLST,M9.1.6/24,M4.1.6/24", "America/Santiago"},
    {"NZST-12NZDT,M9.5.0,M4.1.0/3", "Pacific/Auckland"},
    {"LOC-4", "Asia/Dubai Asia/Tbilisi Asia/Yerevan Asia/Baku"},
    {"IST-2IDT,M3.4.4/26,M10.5.0", "Asia/Jerusalem"},
    {"LOC-3:30", "Asia/Tehran"},
    {"PKT-5", "Asia/Karachi"},
    {"IST-5:30", "Asia/Kolkata Asia/Calcutta"},
    {"LOC-7", "Asia/Bangkok Asia/Ho_Chi_Minh Asia/Saigon"},
    {"WIB-7", "Asia/Jakarta"},
    {"LOC-8", "Asia/Singapore Asia/Kuala_Lumpur"},
    {"CST-8", "Asia/Shanghai Asia/Taipei"},
    {"HKT-8", "Asia/Hong_Kong"},
    {"PST-8", "Asia/Manila"},
    {"JST-9", "Asia/Tokyo"},
    {"KST-9", "Asia/Seoul"},
    {"AEST-10AEDT,M10.1.0,M4.1.0/3", "Australia/Sydney Australia/Melbourne Australia/Hobart"},
    {"AEST-10", "Australia/Brisbane"},
    {"ACST-9:30ACDT,M10.1.0,M4.1.0/3", "Australia/Adelaide"},
    {"ACST-9:30", "Australia/Darwin"},
    {"AWST-8", "Australia/Perth"},
    {"EET-2EEST,M4.5.5/0,M10.5.4/24", "Africa/Cairo"},
    {"SAST-2", "Africa/Johannesburg"},
    {"WAT-1", "Africa/Lagos"},
    {"EAT-3", "Africa/Nairobi"},
};
#define N_ZONEN ((int)(sizeof ZONEN / sizeof *ZONEN))

// Lange Namen: Die Regel fasst 23 Zeichen
static const char *const LANG[][2] = {
    {"America/Argentina/Buenos_Aires", "America/Buenos_Aires"},
    {"America/Indiana/Indianapolis", "America/Indianapolis"},
};

static int zone_nr(const char *name)
{
    const size_t n = strlen(name);
    if (!n || strchr(name, ' ')) return -1;
    for (int i = 0; i < N_ZONEN; i++)
        for (const char *p = ZONEN[i].namen; (p = strstr(p, name)) != NULL; p += n)
            if ((p == ZONEN[i].namen || p[-1] == ' ') && (p[n] == 0 || p[n] == ' ')) return i;
    return -1;
}

bool n_uhr_zone(const char *iana, char *name, size_t max, const char **posix)
{
    if (!iana) return false;
    for (size_t i = 0; i < sizeof LANG / sizeof *LANG; i++)
        if (!strcmp(iana, LANG[i][0])) iana = LANG[i][1];
    const int i = zone_nr(iana);
    if (i < 0) return false;
    if (name) n_kopieren(name, max, iana);
    if (posix) *posix = ZONEN[i].posix;
    return true;
}

// ------------------------------------------------------------------ Quelle und Zone
static bool manuell(const n_kern_t *k) { return !strcmp(nk_regel_text(k, "uhr.quelle", "internet"), "manuell"); }

// Nur Änderungen an die Plattform: beim Start ist sie auf „internet“ und hat ihre Zone gesetzt (main.cpp)
void nuhr_anwenden(n_kern_t *k)
{
    const bool m = manuell(k);
    if (m != k->uhr_manuell && k->pf.uhr_quelle) k->pf.uhr_quelle(k->pf.ctx, m);
    k->uhr_manuell = m;
    if (!m && k->ms >= NSP_UHR_AB_MS) k->uhr_entwurf.da = false;   // internet: ein offener Entwurf gilt sofort nicht mehr
    const int z = zone_nr(nk_regel_text(k, "uhr.zone", ""));
    if (z >= 0 && z + 1 != k->uhr_zone && k->pf.uhr_zone) {
        k->pf.uhr_zone(k->pf.ctx, ZONEN[z].posix);
        k->uhr_zone = (uint8_t)(z + 1);
        k->letzter_push_ms = INT64_MIN;
    }
}

// ------------------------------------------------------------------ Von Hand stellen
static bool gueltig(int64_t ms) { return ms >= NSP_UHR_AB_MS; }
static bool stellbar(const n_kern_t *k, int64_t ms) { return manuell(k) || !gueltig(ms); }

static void felder(int64_t ms, n_uhr_entwurf_t *e)
{
    if (!gueltig(ms)) {
        *e = (n_uhr_entwurf_t){.jahr = N_UHR_JAHR_VON, .monat = 1, .tag = 1};
        return;
    }
    struct tm tm;
    nz_lokal(ms, &tm);
    *e = (n_uhr_entwurf_t){.jahr = (uint16_t)(tm.tm_year + 1900), .monat = (uint8_t)(tm.tm_mon + 1), .tag = (uint8_t)tm.tm_mday,
                           .stunde = (uint8_t)tm.tm_hour, .minute = (uint8_t)tm.tm_min};
}

void n_uhr_lage(const n_kern_t *k, int64_t ms, n_uhr_lage_t *aus)
{
    n_uhr_entwurf_t e = k->uhr_entwurf;
    if (!e.da) felder(ms, &e);
    *aus = (n_uhr_lage_t){.manuell = manuell(k), .gueltig = gueltig(ms), .entwurf = k->uhr_entwurf.da, .jahr = e.jahr,
                          .monat = e.monat, .tag = e.tag, .stunde = e.stunde, .minute = e.minute};
}

static int um(int wert, int von, int bis) { return wert < von ? bis : wert > bis ? von : wert; }

bool n_uhr_aendern(n_kern_t *k, int64_t ms, n_uhr_feld_t feld, int delta)
{
    if (!stellbar(k, ms) || (delta != 1 && delta != -1)) return false;
    n_uhr_entwurf_t e = k->uhr_entwurf;
    if (!e.da) felder(ms, &e);
    switch (feld) {
    case N_UHR_STUNDE: e.stunde = (uint8_t)um(e.stunde + delta, 0, 23); break;
    case N_UHR_MINUTE: e.minute = (uint8_t)um(e.minute + delta, 0, 59); break;
    case N_UHR_TAG: {
        int max = 31;
        while (!nz_datum_gueltig(e.jahr, e.monat, max)) max--;
        e.tag = (uint8_t)um(e.tag + delta, 1, max);
        break;
    }
    case N_UHR_MONAT: e.monat = (uint8_t)um(e.monat + delta, 1, 12); break;
    case N_UHR_JAHR: e.jahr = (uint16_t)um(e.jahr + delta, N_UHR_JAHR_VON, N_UHR_JAHR_BIS); break;
    default: return false;
    }
    while (e.tag > 28 && !nz_datum_gueltig(e.jahr, e.monat, e.tag)) e.tag--;
    e.da = true;
    e.ms = ms;
    k->uhr_entwurf = e;
    return true;
}

static void stellen(n_kern_t *k, int64_t neu_ms, const char *text)
{
    k->uhr_entwurf.da = false;
    if (!k->pf.uhr_stellen) return;
    nk_journal(k, "system", text);
    k->pf.uhr_stellen(k->pf.ctx, neu_ms);   // den Sprung meldet np_ms() (n_kern_zeitsprung)
}

void n_uhr_uebernehmen(n_kern_t *k, int64_t ms)
{
    const n_uhr_entwurf_t e = k->uhr_entwurf;
    if (!e.da) return;
    if (!stellbar(k, ms)) {
        k->uhr_entwurf.da = false;
        return;
    }
    stellen(k, nz_ms_aus_lokal(e.jahr, e.monat, e.tag, e.stunde, e.minute, 0) + (ms - e.ms), "Uhr von Hand gestellt");
}

void nuhr_schritt(n_kern_t *k, int64_t ms)
{
    nuhr_anwenden(k);
    if (k->uhr_entwurf.da && (ms - k->uhr_entwurf.ms >= N_UHR_UEBERNAHME_MS || ms < k->uhr_entwurf.ms)) n_uhr_uebernehmen(k, ms);
}

void nuhr_zeitsprung(n_kern_t *k, int64_t d)
{
    k->uhr_entwurf.ms += d;
    // Die Hauptplatine bekommt die neue Zeit sofort, nicht erst beim nächsten Zehn-Minuten-Takt
    k->regel_zeit_ms = N_KEINE;
    k->regel_oz_ab_ms = N_KEINE;
}

void n_uhr_quelle(n_kern_t *k, bool m)
{
    if (m == manuell(k)) return;
    if (!nk_regel_text_setzen(k, "uhr.quelle", m ? "manuell" : "internet")) return;
    nk_einstellungen_speichern(k);
    nk_journal(k, "regeln", "Regeln geändert: uhr.quelle");
    nuhr_anwenden(k);
}

// ------------------------------------------------------------------ API
static void api_json(const n_kern_t *k, int64_t ms, n_json_t *aus)
{
    nj_obj(aus);
    nj_ks(aus, "quelle", manuell(k) ? "manuell" : "internet");
    nj_ks(aus, "zone", nk_regel_text(k, "uhr.zone", "Europe/Berlin"));
    nj_kb(aus, "gueltig", gueltig(ms));
    char zeit[24] = "";
    if (gueltig(ms)) nz_iso_lokal(ms, zeit, sizeof zeit);
    zeit[16] = 0;                                   // ohne Sekunden: so nehmen es die Eingabefelder
    nj_ks(aus, "zeit", zeit[0] ? zeit : NULL);
    nj_obj_ende(aus);
}

static int nein(n_json_t *aus, int status, const char *text, const char *code)
{
    nj_obj(aus);
    nj_ks(aus, "fehler", text);
    nj_ks(aus, "code", code);
    nj_obj_ende(aus);
    return status;
}

int nuhr_api(n_kern_t *k, bool post, const cJSON *b, n_json_t *aus)
{
    if (!post) {
        api_json(k, k->ms, aus);
        return 200;
    }
    const cJSON *zeit = cJSON_GetObjectItemCaseSensitive(b, "zeit"), *handy = cJSON_GetObjectItemCaseSensitive(b, "ms");
    if (!zeit == !handy) return nein(aus, 400, "Entweder „zeit“ oder „ms“ angeben", "ungueltig");
    // Die Zeit des Handys („ms“) nur, solange der ESP bei Quelle internet noch keine hat: SNTP geht vor
    if (handy ? manuell(k) || gueltig(k->ms) : !stellbar(k, k->ms))
        return nein(aus, 409, "Die Uhr kommt aus dem Internet", "quelle");
    int64_t neu = 0;
    bool ok = false;
    if (handy) {
        ok = cJSON_IsNumber(handy) && handy->valuedouble > 0 && handy->valuedouble < 3e12;
        if (ok) neu = (int64_t)handy->valuedouble;
    } else if (cJSON_IsString(zeit) && strlen(zeit->valuestring) == 16 && zeit->valuestring[10] == 'T') {
        ok = nz_iso_lesen(zeit->valuestring, &neu);
    }
    if (ok) {
        struct tm tm;
        nz_lokal(neu, &tm);
        ok = tm.tm_year + 1900 >= N_UHR_JAHR_VON && tm.tm_year + 1900 <= N_UHR_JAHR_BIS;
    }
    if (!ok) return nein(aus, 400, "Ungültige Zeit (2026 bis 2037)", "ungueltig");
    stellen(k, neu, handy ? "Uhr vom Handy übernommen (noch keine Zeit aus dem Internet)" : "Uhr von Hand gestellt");
    api_json(k, neu, aus);
    return 200;
}

// ------------------------------------------------------------------ SNTP
bool n_uhr_sntp_meldung(n_uhr_sntp_t *s, int64_t sntp_ms, int64_t lauf_ms)
{
    s->da = true;
    s->sntp_ms = sntp_ms;
    s->lauf_ms = lauf_ms;
    return !s->manuell;
}

bool n_uhr_sntp_quelle(n_uhr_sntp_t *s, bool m, int64_t lauf_ms, int64_t *stellen_ms)
{
    const bool zurueck = s->manuell && !m && s->da;
    s->manuell = m;
    if (zurueck) *stellen_ms = s->sntp_ms + (lauf_ms - s->lauf_ms);
    return zurueck;
}
