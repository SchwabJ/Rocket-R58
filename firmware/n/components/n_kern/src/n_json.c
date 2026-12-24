#include "n_json.h"

#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void nj_init(n_json_t *j, size_t start)
{
    memset(j, 0, sizeof(*j));
    j->kap = start < 64 ? 64 : start;
    j->p = (char *)malloc(j->kap);
    if (!j->p) {
        j->kap = 0;
        j->fehler = true;
        return;
    }
    j->p[0] = 0;
    j->erstes = 1;
}

void nj_frei(n_json_t *j)
{
    free(j->p);
    memset(j, 0, sizeof(*j));
}

void nj_leeren(n_json_t *j)
{
    j->n = 0;
    if (j->p) j->p[0] = 0;
    j->fehler = j->p == NULL;
    j->tiefe = 0;
    j->erstes = 1;
    j->nach_schluessel = false;
}

static bool platz(n_json_t *j, size_t mehr)
{
    if (j->fehler) return false;
    if (j->n + mehr + 1 <= j->kap) return true;
    // Um die Hälfte wachsen statt doppelt: realloc hält kurz alten und neuen Block, und der Zustand für die Oberfläche
    // (rund 8,5 KB, Startgröße 8 KB) belegte so dauerhaft 16 statt 12 KB (C3)
    size_t neu = j->kap ? j->kap : 64;
    while (neu < j->n + mehr + 1) neu += neu / 2;
    char *q = (char *)realloc(j->p, neu);
    if (!q) {
        j->fehler = true;
        return false;
    }
    j->p = q;
    j->kap = neu;
    return true;
}

void nj_text(n_json_t *j, const char *s, size_t n)
{
    if (!platz(j, n)) return;
    memcpy(j->p + j->n, s, n);
    j->n += n;
    j->p[j->n] = 0;
}

static void zeichen(n_json_t *j, char c)
{
    nj_text(j, &c, 1);
}

static void vor_wert(n_json_t *j)
{
    if (j->nach_schluessel) {
        j->nach_schluessel = false;
        return;
    }
    uint32_t bit = 1u << j->tiefe;
    if (j->erstes & bit) {
        j->erstes &= ~bit;
    } else {
        zeichen(j, ',');
    }
}

static void auf(n_json_t *j, char c)
{
    vor_wert(j);
    zeichen(j, c);
    if (j->tiefe < 31) j->tiefe++;
    j->erstes |= 1u << j->tiefe;
}

static void zu(n_json_t *j, char c)
{
    if (j->tiefe > 0) j->tiefe--;
    zeichen(j, c);
}

void nj_obj(n_json_t *j) { auf(j, '{'); }
void nj_obj_ende(n_json_t *j) { zu(j, '}'); }
void nj_arr(n_json_t *j) { auf(j, '['); }
void nj_arr_ende(n_json_t *j) { zu(j, ']'); }

static void text_maskiert(n_json_t *j, const char *s, size_t n)
{
    zeichen(j, '"');
    size_t von = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\' || c < 0x20) {
            if (i > von) nj_text(j, s + von, i - von);
            char m[8];
            switch (c) {
            case '"': nj_text(j, "\\\"", 2); break;
            case '\\': nj_text(j, "\\\\", 2); break;
            case '\n': nj_text(j, "\\n", 2); break;
            case '\r': nj_text(j, "\\r", 2); break;
            case '\t': nj_text(j, "\\t", 2); break;
            default:
                snprintf(m, sizeof m, "\\u%04x", c);
                nj_text(j, m, 6);
            }
            von = i + 1;
        }
    }
    if (n > von) nj_text(j, s + von, n - von);
    zeichen(j, '"');
}

void nj_key(n_json_t *j, const char *k)
{
    vor_wert(j);
    text_maskiert(j, k, strlen(k));
    zeichen(j, ':');
    j->nach_schluessel = true;
}

void nj_strn(n_json_t *j, const char *s, size_t n)
{
    vor_wert(j);
    text_maskiert(j, s, n);
}

void nj_str(n_json_t *j, const char *s)
{
    if (!s) {
        nj_null(j);
        return;
    }
    nj_strn(j, s, strlen(s));
}

void nj_int(n_json_t *j, int64_t v)
{
    char b[24];
    int k = snprintf(b, sizeof b, "%" PRId64, v);
    vor_wert(j);
    nj_text(j, b, (size_t)k);
}

void n_zahl_text(char *aus, size_t max, double v)
{
    if (v == floor(v) && fabs(v) < 1e15) {
        snprintf(aus, max, "%.0f", v);
        if (strcmp(aus, "-0") == 0) snprintf(aus, max, "0");
        return;
    }
    for (int p = 15; p <= 17; p++) {
        snprintf(aus, max, "%.*g", p, v);
        if (strtod(aus, NULL) == v) return;
    }
}

void nj_zahl(n_json_t *j, double v)
{
    if (isnan(v) || isinf(v)) {
        nj_null(j);
        return;
    }
    char b[40];
    n_zahl_text(b, sizeof b, v);
    vor_wert(j);
    nj_text(j, b, strlen(b));
}

double n_runden(double v, int stellen)
{
    if (isnan(v) || isinf(v)) return v;
    char b[64];
    snprintf(b, sizeof b, "%.*f", stellen, v);
    double r = strtod(b, NULL);
    return r == 0 ? 0.0 : r;  // kein -0
}

void nj_rund(n_json_t *j, double v, int stellen)
{
    nj_zahl(j, n_runden(v, stellen));
}

void nj_bool(n_json_t *j, bool b)
{
    vor_wert(j);
    if (b) nj_text(j, "true", 4);
    else nj_text(j, "false", 5);
}

void nj_null(n_json_t *j)
{
    vor_wert(j);
    nj_text(j, "null", 4);
}

void nj_roh(n_json_t *j, const char *json)
{
    vor_wert(j);
    nj_text(j, json, strlen(json));
}

void nj_ks(n_json_t *j, const char *k, const char *s) { nj_key(j, k); nj_str(j, s); }
void nj_ki(n_json_t *j, const char *k, int64_t v) { nj_key(j, k); nj_int(j, v); }
void nj_kz(n_json_t *j, const char *k, double v) { nj_key(j, k); nj_zahl(j, v); }
void nj_kb(n_json_t *j, const char *k, bool b) { nj_key(j, k); nj_bool(j, b); }
void nj_kn(n_json_t *j, const char *k) { nj_key(j, k); nj_null(j); }

void nj_kms(n_json_t *j, const char *k, int64_t ms)
{
    nj_key(j, k);
    if (ms < 0) nj_null(j);
    else nj_int(j, ms);
}
