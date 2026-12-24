// Host-Test der Tastenfolgen (na_weg_bauen in n_absichten.c) gegen firmware/n/test/weg_faelle.json, dieselbe
// Tabelle prüft der Python-Simulator (tests/test_weg.py). Aufruf: weg_test <protokoll.json> <weg_faelle.json>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "n_intern.h"

static char *datei(const char *pfad)
{
    FILE *f = fopen(pfad, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *p = calloc((size_t)n + 1, 1);
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) {
        free(p);
        p = NULL;
    }
    fclose(f);
    return p;
}

int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    char *vt = datei(argv[1]), *ft = datei(argv[2]);
    if (!vt || !ft) {
        fprintf(stderr, "Dateien fehlen\n");
        return 2;
    }
    n_plattform_t pf;
    memset(&pf, 0, sizeof pf);
    char fehler[200] = "";
    n_kern_t *k = n_kern_neu(vt, strlen(vt), "1a", &pf, 1796805720000LL, fehler, sizeof fehler);
    if (!k) {
        fprintf(stderr, "Kern startet nicht: %s\n", fehler);
        return 2;
    }
    cJSON *wurzel = cJSON_Parse(ft);
    const cJSON *faelle = cJSON_GetObjectItemCaseSensitive(wurzel, "faelle"), *f;
    int fehl = 0, n = 0;
    cJSON_ArrayForEach(f, faelle)
    {
        const char *art = cJSON_GetObjectItemCaseSensitive(f, "art")->valuestring;
        const cJSON *w = cJSON_GetObjectItemCaseSensitive(f, "wert"), *ist = cJSON_GetObjectItemCaseSensitive(f, "ist"),
                    *erw = cJSON_GetObjectItemCaseSensitive(f, "erwartet");
        int idx = -1;
        for (int i = 0; i < RP_A_ANZAHL; i++)
            if (!strcmp(k->v.absichten[i].art, art)) idx = i;
        if (idx < 0) {
            printf("FEHLER %s: Absicht unbekannt\n", art);
            fehl++;
            continue;
        }
        const nv_absicht_t *a = &k->v.absichten[idx];
        n_wert_t wert = {0}, istw = {0};
        wert.art = cJSON_IsBool(w) ? NW_BOOL : (cJSON_IsNumber(w) ? NW_ZAHL : NW_NULL);
        wert.b = cJSON_IsTrue(w);
        wert.z = cJSON_IsNumber(w) ? w->valuedouble : 0;
        istw.art = cJSON_IsBool(ist) ? NW_BOOL : (cJSON_IsNumber(ist) ? NW_ZAHL : NW_NULL);
        istw.b = cJSON_IsTrue(ist);
        istw.z = cJSON_IsNumber(ist) ? ist->valuedouble : 0;
        if (a->n_ziel > 0) k->wert[a->ziel_wert[0]] = istw;
        {
            const cJSON *sj = cJSON_GetObjectItemCaseSensitive(f, "seite");   // Seite, auf der das Display steht (optional)
            memset(&k->wert[RP_W_MASCHINE_SEITE], 0, sizeof k->wert[0]);
            if (cJSON_IsNumber(sj)) {
                k->wert[RP_W_MASCHINE_SEITE].art = NW_ZAHL;
                k->wert[RP_W_MASCHINE_SEITE].z = sj->valuedouble;
            }
        }
        n_weg_t weg;
        const int r = na_weg_bauen(k, a, &wert, &weg);
        bool ok;
        if (cJSON_IsNull(erw)) {
            ok = r < 0;
        } else {
            n_weg_t soll;
            soll.n = 0;
            const cJSON *s;
            cJSON_ArrayForEach(s, erw)
            {
                const int mal = cJSON_GetArrayItem(s, 2)->valueint;
                for (int m = 0; m < mal; m++) {
                    soll.s[soll.n].taste = (uint16_t)cJSON_GetArrayItem(s, 0)->valueint;
                    soll.s[soll.n].seite = (uint16_t)cJSON_GetArrayItem(s, 1)->valueint;
                    soll.n++;
                }
            }
            ok = r == soll.n && weg.n == soll.n;
            for (int i = 0; ok && i < soll.n; i++)
                ok = weg.s[i].taste == soll.s[i].taste && weg.s[i].seite == soll.s[i].seite;
        }
        n++;
        if (!ok) {
            printf("FEHLER Fall %d (%s): Ergebnis %d Tasten\n", n, art, r);
            fehl++;
        }
    }
    printf("Tastenfolgen: %d Fälle, %d Fehler\n", n, fehl);
    cJSON_Delete(wurzel);
    n_kern_frei(k);
    free(vt);
    free(ft);
    return fehl ? 1 : 0;
}
