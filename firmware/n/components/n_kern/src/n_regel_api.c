// REST-Grundlage des Regelrechners (STM32 der Ersatzplatine, eigene Software der Originalplatine): Regel-Einstellungen,
// Befehle, Status und Rohwerte. Das STM32-Update gibt es nur auf der Ersatzplatine.
// Pfade unter /api/v1/regel, Beschreibung in firmware/n/LIESMICH.md. Im Stil von n_api.c.
//
// Aufträge an den STM32 (PUT einstellung, POST befehl) sind asynchron: Der Kern läuft unter einer Sperre und darf nicht
// auf die Antwort warten. n_kern_api antwortet 202 mit der Job-Nummer und merkt sie sich (n_kern_regel_job). Die
// Plattform wartet außerhalb der Sperre und holt das Ergebnis mit n_kern_regel_job_antwort; wer nicht wartet, fragt
// GET /api/v1/regel/job/<nr> ab. Das Ergebnis ist die Antwort des STM32 (Ergebnis, bei Einstellungen Wert und Grenzen).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "n_api_flash.h"
#include "cJSON.h"
#include "n_api_platine.h"
#include "n_intern.h"

static int fehler(n_json_t *aus, int status, const char *text, const char *code)
{
    nj_leeren(aus);
    nj_obj(aus);
    nj_ks(aus, "fehler", text);
    nj_ks(aus, "code", code);
    nj_obj_ende(aus);
    return status;
}

// ------------------------------------------------------------------ Namen
typedef struct {
    const char *name;
    uint8_t befehl;
} befehl_name_t;

static const befehl_name_t BEFEHLE[] = {
    {"ein", RR_B_EIN},           {"standby", RR_B_STANDBY},     {"eco", RR_B_ECO},
    {"quittieren", RR_B_QUITTIEREN}, {"spuelen", RR_B_SPUELEN}, {"entkalken", RR_B_ENTKALKEN},
    {"abbruch", RR_B_ABBRUCH},   {"einrichtung", RR_B_EINRICHTUNG}, {"eingabe", RR_B_EINGABE},
    {"service", RR_B_SERVICE},   {"ausgang", RR_B_AUSGANG},     {"tara", RR_B_TARA},
    {"abstimmen", RR_B_ABSTIMMEN}, {"neustart", RR_B_NEUSTART}, {"werkseinstellung", RR_B_WERKSEINSTELLUNG},
    {"bezug_stop", RR_B_BEZUG_STOP},
};

static const char *const SCHRITT_NAME[] = {"keiner",   "anschluesse", "ntc_kalt", "ntc_sieden", "manometer", "fuellen",
                                           "entlueften", "heizstrom",  "aufheizen", "abstimmen", "fertig"};

static const char *befehl_name(int b)
{
    for (size_t i = 0; i < sizeof BEFEHLE / sizeof BEFEHLE[0]; i++)
        if (BEFEHLE[i].befehl == b) return BEFEHLE[i].name;
    return "?";
}

static int status_zu_ergebnis(int e)
{
    switch (e) {
    case RR_OK: return 200;
    case RR_GRENZE: return 422;
    case RR_UNBEKANNT: return 400;
    case RR_FLASH: return 500;
    case NRG_E_ZEIT: return 503;
    default: return 409;   // abgelehnt, falscher Zustand, Fehler aktiv, Ursache besteht, keine Kennlinie
    }
}

// ------------------------------------------------------------------ Aufträge
uint32_t n_kern_regel_job(n_kern_t *k)
{
    uint32_t j = k->regel_job;
    k->regel_job = 0;
    return j;
}

int n_kern_regel_job_antwort(n_kern_t *k, uint32_t id, n_json_t *aus)
{
    nj_leeren(aus);
    const int p = npl_job_antwort(k, id, aus);   // Aufträge aus platine/* (n_api_platine.c), < 0 = nicht von dort
    if (p >= 0) return p;
    const nrg_job_t *j = k->rg ? n_regel_job(k->rg, id) : NULL;
    if (!j) return fehler(aus, 404, "Auftrag unbekannt oder schon verdrängt", "nicht_gefunden");
    // Bis zum Bezugsende zurückgehalten: gleich „angenommen“ antworten, die App gäbe sonst nach 10 s mit Fehler auf
    if (n_regel_job_nach_bezug(k->rg, j)) {
        const rr_einst_info_t *i = rr_einst_info(j->schluessel);
        nj_obj(aus);
        nj_ki(aus, "job", j->id);
        nj_kb(aus, "ok", true);
        nj_kb(aus, "nach_bezug", true);
        nj_ks(aus, "name", i ? i->name : NULL);
        nj_ki(aus, "gewuenscht", j->arg);
        nj_ki(aus, "wert", j->arg);
        nj_obj_ende(aus);
        return 202;
    }
    if (j->stand != NRG_J_FERTIG) return 0;
    const bool ok = j->ergebnis == RR_OK;
    nj_obj(aus);
    nj_ki(aus, "job", j->id);
    nj_kb(aus, "ok", ok);
    nj_ki(aus, "code", j->ergebnis);
    nj_ks(aus, "ergebnis", n_regel_ergebnis_text(j->ergebnis));
    if (j->art == NRG_A_BEFEHL) {
        nj_ks(aus, "befehl", befehl_name(j->befehl));
        nj_ki(aus, "arg", j->arg);
    } else {
        const rr_einst_info_t *i = rr_einst_info(j->schluessel);
        nj_ks(aus, "name", i ? i->name : NULL);
        nj_ki(aus, "gewuenscht", j->arg);
        if (j->ergebnis != NRG_E_ZEIT) {
            nj_ki(aus, "wert", j->wert);
            nj_ki(aus, "min", j->min);
            nj_ki(aus, "max", j->max);
        }
        nj_ks(aus, "einheit", i ? i->einheit : NULL);
    }
    nj_obj_ende(aus);
    return status_zu_ergebnis(j->ergebnis);
}

// Auftrag eingereiht: 202 mit Job-Nummer
static int angenommen(n_kern_t *k, n_json_t *aus, uint32_t id)
{
    if (!id) return fehler(aus, 503, "Warteschlange zum Regelrechner voll, gleich nochmal", "voll");
    k->regel_job = id;
    nj_leeren(aus);
    nj_obj(aus);
    nj_ki(aus, "job", id);
    nj_kn(aus, "ok");
    nj_ks(aus, "ergebnis", "wartet auf den Regelrechner");
    nj_obj_ende(aus);
    return 202;
}

// ------------------------------------------------------------------ Einstellungen
static void einst_json(const n_regel_t *r, int i, n_json_t *j)
{
    const rr_einst_info_t *info = rr_einst_info((uint16_t)i);
    const nrg_einst_t *e = n_regel_einst(r, (uint16_t)i);
    nj_obj(j);
    nj_ki(j, "schluessel", i);
    nj_ks(j, "name", info->name);
    nj_key(j, "wert");
    if (e) nj_int(j, e->wert);
    else nj_null(j);
    nj_ki(j, "min", e ? e->min : info->min);
    nj_ki(j, "max", e ? e->max : info->max);
    nj_ki(j, "werk", info->werk);
    nj_ks(j, "einheit", info->einheit);
    nj_kb(j, "sicher", info->sicher);
    nj_kb(j, "gelesen", e != NULL);
    nj_obj_ende(j);
}

static int get_einstellungen(n_kern_t *k, n_json_t *aus)
{
    const n_regel_t *r = k->rg;
    nj_obj(aus);
    nj_kb(aus, "komplett", n_regel_bereit(r));
    nj_ki(aus, "gelesen", r->gelesen);
    nj_ki(aus, "gesamt", RR_E_ANZAHL);
    nj_key(aus, "einstellungen");
    nj_arr(aus);
    for (int i = 0; i < RR_E_ANZAHL; i++) einst_json(r, i, aus);
    nj_arr_ende(aus);
    nj_obj_ende(aus);
    return 200;
}

// Ohne Sendefreigabe geht kein Byte zur Maschine: sofort mit Grund ablehnen, statt den Auftrag in die Zeitüberschreitung
// laufen zu lassen. 0 = N darf senden.
static int ohne_senden(const n_kern_t *k, n_json_t *aus)
{
    if (n_flash_cnp_am_zug(k)) return fehler(aus, 409, "Gerade läuft das Aufspielen über CNP. Bitte warten", "cnp");
    if (!k->rg->ohne_senden) return 0;
    return fehler(aus, 409, NA_SENDEN_GRUND, "sendefreigabe");
}

static int put_einstellung(n_kern_t *k, const char *name, const cJSON *b, n_json_t *aus)
{
    const int i = rr_einst_suchen(name);
    if (i < 0) return fehler(aus, 404, "Einstellung unbekannt", "nicht_gefunden");
    // Die Freigabe fürs Heizen gibt nur der bestandene Einrichtungsassistent (n_api_platine.c), nie eine einzelne Anfrage
    if (i == RR_E_KENNLINIE_BELEGT && n_regel_geraet(k->rg) == RR_G_ORIGINALPLATINE)
        return fehler(aus, 409, "Die Freigabe kommt aus dem Einrichtungsassistenten", "einrichtung");
    const cJSON *w = cJSON_IsObject(b) ? cJSON_GetObjectItemCaseSensitive(b, "wert") : NULL;
    if (!cJSON_IsNumber(w) || w->valuedouble != (double)(int32_t)w->valuedouble)
        return fehler(aus, 400, "wert muss eine ganze Zahl sein", "wert");
    const rr_einst_info_t *info = rr_einst_info((uint16_t)i);
    const int32_t v = (int32_t)w->valuedouble;
    // Die Grenzen der Platine, sobald gelesen: Die eigene Software ist enger als rr_einst.h (Dampf-Soll, Aufheizraten)
    const nrg_einst_t *e = n_regel_einst(k->rg, (uint16_t)i);
    const int32_t min = e ? e->min : info->min, max = e ? e->max : info->max;
    if (v < min || v > max) {   // der Chip prüft es selbst noch einmal; so kommt die Ablehnung ohne Umweg
        char t[120];
        snprintf(t, sizeof t, "Wert außerhalb %d…%d %s", (int)min, (int)max, info->einheit);
        return fehler(aus, 422, t, "grenze");
    }
    const int os = ohne_senden(k, aus);
    if (os) return os;
    if (!n_regel_verbunden(k->rg)) return fehler(aus, 503, "Regelrechner nicht verbunden", "nicht_verbunden");
    return angenommen(k, aus, n_regel_einst_schreiben(k->rg, (uint16_t)i, v, 0));
}

// ------------------------------------------------------------------ Befehle
static bool arg_zahl(const cJSON *b, const char *name, int32_t *aus)
{
    const cJSON *x = cJSON_IsObject(b) ? cJSON_GetObjectItemCaseSensitive(b, name) : NULL;
    if (!cJSON_IsNumber(x) || x->valuedouble != (double)(int32_t)x->valuedouble) return false;
    *aus = (int32_t)x->valuedouble;
    return true;
}

static bool arg_an(const cJSON *b, bool standard)
{
    const cJSON *x = cJSON_IsObject(b) ? cJSON_GetObjectItemCaseSensitive(b, "an") : NULL;
    return cJSON_IsBool(x) ? cJSON_IsTrue(x) : standard;
}

static int post_befehl(n_kern_t *k, const cJSON *b, const char *quelle, n_json_t *aus)
{
    const cJSON *bn = cJSON_IsObject(b) ? cJSON_GetObjectItemCaseSensitive(b, "befehl") : NULL;
    if (!cJSON_IsString(bn)) return fehler(aus, 400, "befehl fehlt", "befehl");
    int cmd = -1;
    for (size_t i = 0; i < sizeof BEFEHLE / sizeof BEFEHLE[0]; i++)
        if (strcmp(BEFEHLE[i].name, bn->valuestring) == 0) cmd = BEFEHLE[i].befehl;
    if (cmd < 0) return fehler(aus, 400, "befehl unbekannt", "befehl");
    int32_t arg = 0, x;
    switch (cmd) {
    case RR_B_QUITTIEREN: {   // fehler: Nummer, oder weglassen = alle quittierbaren
        if (arg_zahl(b, "fehler", &x)) {
            if (x < 1 || x >= RR_F_ANZAHL) return fehler(aus, 422, "fehler: Nummer 1…27", "fehler");
            arg = x;
        }
        break;
    }
    case RR_B_ECO:
    case RR_B_SERVICE: arg = arg_an(b, true) ? 1 : 0; break;
    case RR_B_AUSGANG: {
        const cJSON *a = cJSON_GetObjectItemCaseSensitive(b, "ausgang");
        int nr = -1;
        if (cJSON_IsNumber(a)) nr = (int)a->valuedouble;
        else if (cJSON_IsString(a))
            for (int i = 0; i < RR_A_ANZAHL; i++)
                if (strcmp(nrk_ausgang_name(i), a->valuestring) == 0) nr = i;
        if (nr < 0 || nr >= RR_A_ANZAHL) return fehler(aus, 422, "ausgang unbekannt (pumpe, fuellventil, festwasser, tankventil, ssr_kaffee, ssr_dampf, lebenszeichen, status_led)", "ausgang");
        arg = (nr << 8) | (arg_an(b, false) ? 1 : 0);
        break;
    }
    case RR_B_EINRICHTUNG: {
        const cJSON *s = cJSON_GetObjectItemCaseSensitive(b, "schritt");
        int nr = -1;
        if (cJSON_IsNumber(s)) nr = (int)s->valuedouble;
        else if (cJSON_IsString(s))
            for (int i = 0; i < (int)(sizeof SCHRITT_NAME / sizeof SCHRITT_NAME[0]); i++)
                if (strcmp(SCHRITT_NAME[i], s->valuestring) == 0) nr = i;
        if (nr < RR_ES_ANSCHLUESSE || nr > RR_ES_FERTIG) return fehler(aus, 422, "schritt unbekannt (1…10 oder Name: anschluesse, ntc_kalt, ntc_sieden, manometer, fuellen, entlueften, heizstrom, aufheizen, abstimmen, fertig)", "schritt");
        arg = nr;
        break;
    }
    case RR_B_EINGABE:
        if (!arg_zahl(b, "wert", &arg)) return fehler(aus, 400, "wert fehlt (ganze Zahl, z. B. Manometer in mbar)", "wert");
        break;
    case RR_B_ABSTIMMEN: {
        const cJSON *kc = cJSON_GetObjectItemCaseSensitive(b, "kessel");
        if (cJSON_IsString(kc) && strcmp(kc->valuestring, "kaffee") == 0) arg = 0;
        else if (cJSON_IsString(kc) && strcmp(kc->valuestring, "dampf") == 0) arg = 1;
        else if (cJSON_IsNumber(kc) && (kc->valuedouble == 0 || kc->valuedouble == 1)) arg = (int32_t)kc->valuedouble;
        else return fehler(aus, 422, "kessel muss kaffee oder dampf sein", "kessel");
        break;
    }
    case RR_B_WERKSEINSTELLUNG: {
        const cJSON *c = cJSON_GetObjectItemCaseSensitive(b, "bestaetigt");
        if (!cJSON_IsTrue(c)) return fehler(aus, 422, "Werkseinstellung löscht die Kennlinien: bestaetigt=true nötig", "bestaetigung");
        arg = RR_WERK_MAGIE;
        break;
    }
    default: break;
    }
    // Was Heizung, Pumpe oder Ausgänge startet, gilt wie die Absicht „ein“ als Fern-Ein (gleiche Regel,
    // na_fern_ein_erlaubt). Ausschalten, Abbrechen, Quittieren und Lesen bleiben immer möglich.
    bool startet = cmd == RR_B_EIN || (cmd == RR_B_ECO && arg == 0) || cmd == RR_B_SPUELEN ||
                   cmd == RR_B_ENTKALKEN || cmd == RR_B_EINRICHTUNG || cmd == RR_B_EINGABE ||
                   cmd == RR_B_ABSTIMMEN || (cmd == RR_B_SERVICE && arg == 1) || (cmd == RR_B_AUSGANG && (arg & 1));
    char grund[96];
    if (startet && !na_fern_ein_erlaubt(k, quelle, grund, sizeof grund)) return fehler(aus, 403, grund, "fern_ein");
    const int os = ohne_senden(k, aus);
    if (os) return os;
    if (!n_regel_verbunden(k->rg)) return fehler(aus, 503, "Regelrechner nicht verbunden", "nicht_verbunden");
    // Reglerwerte vor einer Selbstabstimmung merken (Schritt „Regler abstimmen“ stimmt beide Kessel ab)
    if (cmd == RR_B_ABSTIMMEN) n_regel_at_merken(k->rg, arg);
    if (cmd == RR_B_EINRICHTUNG && arg == RR_ES_ABSTIMMEN) { n_regel_at_merken(k->rg, 0); n_regel_at_merken(k->rg, 1); }
    return angenommen(k, aus, n_regel_befehl(k->rg, (uint8_t)cmd, arg, 0));
}

// ------------------------------------------------------------------ STM32-Update
static int get_stm32(n_kern_t *k, n_json_t *aus)
{
    const n_regel_t *r = k->rg;
    nj_obj(aus);
    nj_kb(aus, "hallo", r->hallo_da);
    nj_key(aus, "laeuft");
    if (r->hallo_da) {
        nj_obj(aus);
        char v[16];
        snprintf(v, sizeof v, "%u.%u", (unsigned)(r->hallo.fw_version >> 8), (unsigned)(r->hallo.fw_version & 0xFF));
        nj_ks(aus, "firmware", v);
        nj_ki(aus, "bild_crc", r->hallo.bild_crc);
        nj_obj_ende(aus);
    } else {
        nj_null(aus);
    }
    nj_key(aus, "abbild");
    if (r->abbild_da) {
        nj_obj(aus);
        nj_ki(aus, "groesse", r->abbild_groesse);
        nj_ki(aus, "crc", r->abbild_crc);
        nj_kb(aus, "abweichend", r->hallo_da && r->hallo.bild_crc != r->abbild_crc);
        nj_obj_ende(aus);
    } else {
        nj_null(aus);
        nj_ks(aus, "hinweis", "kein STM32-Abbild eingebettet");
    }
    nj_ki(aus, "update_prozent", r->flash_prozent);
    nj_ks(aus, "update_text", r->flash_text[0] ? r->flash_text : NULL);
    nj_kb(aus, "update_angefordert", r->flash_wunsch);
    nj_obj_ende(aus);
    return 200;
}

static int post_stm32_update(n_kern_t *k, const cJSON *b, n_json_t *aus)
{
    n_regel_t *r = k->rg;
    if (!r->abbild_da) return fehler(aus, 409, "kein STM32-Abbild eingebettet", "kein_abbild");
    if (r->flash_wunsch || r->flash_prozent >= 0) return fehler(aus, 409, "Update läuft schon oder ist angefordert", "laeuft");
    const bool erzwingen = cJSON_IsObject(b) && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(b, "erzwingen"));
    if (!erzwingen && !r->status_da) return fehler(aus, 409, "Regelrechner meldet nichts: erzwingen=true setzt das Update trotzdem an", "keine_daten");
    if (r->status_da && n_regel_verbunden(r)) {
        const int z = r->status.zustand;
        if (z == RR_Z_BEZUG || z == RR_Z_SPUELEN || z == RR_Z_ENTKALKEN || z == RR_Z_FUELLEN)
            return fehler(aus, 409, "Maschine arbeitet gerade (Bezug, Spülen, Entkalken, Füllen)", "arbeitet");
        if (!erzwingen && z != RR_Z_STANDBY && z != RR_Z_EINRICHTUNG && z != RR_Z_FEHLER)
            return fehler(aus, 409, "Update nur im Standby (erzwingen=true setzt den Regelrechner dafür trotzdem zurück)", "nicht_standby");
    }
    uint8_t start = 0;
    const cJSON *st = cJSON_IsObject(b) ? cJSON_GetObjectItemCaseSensitive(b, "start") : NULL;
    if (cJSON_IsString(st) && st->valuestring) {
        if (strcmp(st->valuestring, "ohne_reset") == 0) start = 1;
        else if (strcmp(st->valuestring, "reset") == 0) start = 2;
        else if (strcmp(st->valuestring, "befehl") == 0) start = 3;
        else if (strcmp(st->valuestring, "auto") != 0) return fehler(aus, 400, "start: auto, ohne_reset, reset oder befehl", "start");
    } else if (st) {
        return fehler(aus, 400, "start: auto, ohne_reset, reset oder befehl", "start");
    }
    r->flash_wunsch = true;
    r->flash_erzwingen = erzwingen;
    r->flash_start = start;
    nk_journal(k, "regel", "Update des Regelrechners angefordert");
    nj_obj(aus);
    nj_kb(aus, "ok", true);
    nj_ks(aus, "text", "Update angefordert, Stand unter GET /api/v1/regel/stm32");
    nj_obj_ende(aus);
    return 202;
}

// ------------------------------------------------------------------ Zugang
int nrg_api(n_kern_t *k, const char *r, bool get, bool post, bool put, const char *quelle, const cJSON *b, n_json_t *aus)
{
    if (strncmp(r, "regel", 5) != 0 || (r[5] != 0 && r[5] != '/')) return -1;
    if (!k->rg) return fehler(aus, 404, "keine Ersatzplatine: kein Regelrechner", "kein_regel");
    const char *p = r[5] ? r + 6 : "";
    // Der Flasher (BOOT0, NRST, Bootloader nach AN3155) gehört zum STM32 der Ersatzplatine
    if ((strcmp(p, "stm32") == 0 || strcmp(p, "stm32/update") == 0) && !nrk_ersatz(k))
        return fehler(aus, 404, "keine Ersatzplatine: kein STM32", "kein_stm32");
    if (!get && k->sperre && strcmp(quelle, "lokal") != 0) return fehler(aus, 423, "gesperrt", "gesperrt");
    if (get) {
        if (!*p) {
            nrk_json(k, aus);
            return 200;
        }
        if (strcmp(p, "status") == 0) {
            nrk_status_roh_json(k->rg, aus);
            return 200;
        }
        if (strcmp(p, "roh") == 0) {
            nrk_roh_json(k->rg, aus);
            return 200;
        }
        if (strcmp(p, "einstellungen") == 0) return get_einstellungen(k, aus);
        if (strncmp(p, "einstellungen/", 14) == 0) {
            const int i = rr_einst_suchen(p + 14);
            if (i < 0) return fehler(aus, 404, "Einstellung unbekannt", "nicht_gefunden");
            einst_json(k->rg, i, aus);
            return 200;
        }
        if (strncmp(p, "job/", 4) == 0) {
            char *e;
            const unsigned long id = strtoul(p + 4, &e, 10);
            if (!p[4] || *e) return fehler(aus, 404, "Auftrag unbekannt", "nicht_gefunden");
            const int s = n_kern_regel_job_antwort(k, (uint32_t)id, aus);
            if (s) return s;
            nj_leeren(aus);
            nj_obj(aus);
            nj_ki(aus, "job", (int64_t)id);
            nj_kn(aus, "ok");
            nj_ks(aus, "ergebnis", "wartet auf den Regelrechner");
            nj_obj_ende(aus);
            return 202;
        }
        if (strcmp(p, "ereignisse") == 0) {
            const n_regel_t *rg = k->rg;
            nj_obj(aus);
            nj_ki(aus, "anzahl", rg->ereignis_n);
            nj_key(aus, "ereignisse");
            nj_arr(aus);
            uint32_t von = rg->ereignis_n > NRG_EREIGNISSE ? rg->ereignis_n - NRG_EREIGNISSE + 1 : 1;
            for (uint32_t n = von; n <= rg->ereignis_n; n++) {
                const nrg_ereignis_t *z = n_regel_ereignis(rg, n);
                if (!z) continue;
                nj_obj(aus);
                nj_ki(aus, "nr", z->nr);
                nj_ki(aus, "art", z->e.art);
                nj_ki(aus, "laufzeit_ms", z->e.laufzeit_ms);
                nj_ki(aus, "a", z->e.a);
                nj_ki(aus, "b", z->e.b);
                nj_ki(aus, "c", z->e.c);
                nj_obj_ende(aus);
            }
            nj_arr_ende(aus);
            nj_obj_ende(aus);
            return 200;
        }
        if (strcmp(p, "stm32") == 0) return get_stm32(k, aus);
        const int dn = ndg_api(k, p, true, false, b, aus);
        if (dn >= 0) return dn;
        return fehler(aus, 404, "unbekannter Pfad", "pfad");
    }
    if (put) {
        if (strncmp(p, "einstellungen/", 14) == 0) return put_einstellung(k, p + 14, b, aus);
        return fehler(aus, 404, "unbekannter Pfad", "pfad");
    }
    if (post) {
        if (strcmp(p, "befehl") == 0) return post_befehl(k, b, quelle, aus);
        if (strcmp(p, "stm32/update") == 0) return post_stm32_update(k, b, aus);
        const int dn = ndg_api(k, p, false, true, b, aus);
        if (dn >= 0) return dn;
        return fehler(aus, 404, "unbekannter Pfad", "pfad");
    }
    return fehler(aus, 405, "Methode nicht erlaubt", "methode");
}

n_sendeweg_t n_kern_regel_sendeweg(n_regel_t *r)
{
    n_sendeweg_t w = {0};
    w.ctx = r;
    w.direkt = true;
    w.ausfuehren = nrk_sendeweg;
    return w;
}
