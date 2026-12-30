// Datenfluss von N wie kern.py: Leitung → Rohabbild → Dekodierer (Vertrag) → Logik (§6) → zustand.werte
// → Absichten-Prüfung, Verlauf, Ereignisse. Ohne Modell und ohne Simulator-Teile.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "n_api_platine.h"
#include "n_lernen_ablauf.h"
#include "n_intern.h"
#include "n_mini.h"
#include "n_sprache.h"
#include "n_waage_kern.h"

#define TASTEN_ADR 0x1000
#define TAKT_ADR 0x1010

// ------------------------------------------------------------------ Regeln
static int regel_index(const n_kern_t *k, const char *id)
{
    int i;
    return nv_regel(&k->v, id, &i) ? i : -1;
}

double nk_regel_zahl(const n_kern_t *k, const char *id, double standard)
{
    int i = regel_index(k, id);
    return i >= 0 && k->v.regeln[i].art == NR_ZAHL ? k->regel[i].z : standard;
}

const char *nk_regel_text(const n_kern_t *k, const char *id, const char *standard)
{
    int i = regel_index(k, id);
    return i >= 0 && k->v.regeln[i].art == NR_TEXT ? k->regel[i].t : standard;
}

bool nk_regel_text_setzen(n_kern_t *k, const char *id, const char *wert)
{
    int i = regel_index(k, id);
    if (i < 0 || k->v.regeln[i].art != NR_TEXT) return false;
    n_kopieren(k->regel[i].t, sizeof k->regel[i].t, wert);
    return true;
}

static void regeln_standard(n_kern_t *k)
{
    for (int i = 0; i < k->v.n_regeln; i++) {
        k->regel[i].z = k->v.regeln[i].standard_z;
        n_kopieren(k->regel[i].t, sizeof k->regel[i].t, k->v.regeln[i].standard_t);
    }
}

// ------------------------------------------------------------------ Journal, Ereignisse
static void journal_json(const nj_eintrag_t *e, n_json_t *j)
{
    nj_obj(j);
    nj_ki(j, "id", e->id);
    nj_ki(j, "ms", e->ms);
    nj_ks(j, "art", e->art);
    nj_ks(j, "text", e->text);
    nj_obj_ende(j);
}

void nk_ereignis(n_kern_t *k, const char *art, const char *json)
{
    if (k->e_n == NE_EREIGNISSE) {  // ältestes verwerfen
        free(k->ereignis[k->e_kopf].daten);
        k->ereignis[k->e_kopf].daten = NULL;
        k->e_kopf = (uint8_t)((k->e_kopf + 1) % NE_EREIGNISSE);
        k->e_n--;
        k->ereignisse_verworfen++;
    }
    ne_ereignis_t *e = &k->ereignis[(k->e_kopf + k->e_n) % NE_EREIGNISSE];
    n_kopieren(e->art, sizeof e->art, art);
    size_t n = strlen(json);
    e->daten = (char *)malloc(n + 1);
    if (!e->daten) return;
    memcpy(e->daten, json, n + 1);
    k->e_n++;
}

bool n_kern_ereignis_holen(n_kern_t *k, char *art, size_t art_max, char **daten)
{
    if (!k->e_n) return false;
    ne_ereignis_t *e = &k->ereignis[k->e_kopf];
    n_kopieren(art, art_max, e->art);
    *daten = e->daten;
    e->daten = NULL;
    k->e_kopf = (uint8_t)((k->e_kopf + 1) % NE_EREIGNISSE);
    k->e_n--;
    return true;
}

void nk_journal(n_kern_t *k, const char *art, const char *text)
{
    k->journal_id++;
    if (!k->journal) return;
    uint16_t pos = (uint16_t)((k->j_kopf + k->j_n) % NJ_JOURNAL);
    if (k->j_n < NJ_JOURNAL) k->j_n++;
    else k->j_kopf = (uint16_t)((k->j_kopf + 1) % NJ_JOURNAL);
    nj_eintrag_t *e = &k->journal[pos];
    e->id = k->journal_id;
    e->ms = k->ms;
    n_kopieren(e->art, sizeof e->art, art);
    n_kopieren(e->text, sizeof e->text, text);
    n_json_t j;
    nj_init(&j, 320);
    journal_json(e, &j);
    nk_ereignis(k, "journal", j.p);
    nj_frei(&j);
}

void n_kern_journal(n_kern_t *k, const char *art, const char *text)
{
    nk_journal(k, art, text);
}

// ------------------------------------------------------------------ Einstellungen
static void plaene_json(const n_kern_t *k, n_json_t *j)
{
    nj_arr(j);
    for (int i = 0; i < k->n_plaene; i++) {
        const np_plan_t *p = &k->plan[i];
        nj_obj(j);
        nj_ks(j, "id", p->id);
        nj_ks(j, "name", p->name);
        nj_key(j, "tage");
        nj_arr(j);
        for (int t = 1; t <= 7; t++)
            if (p->tage & (1 << t)) nj_int(j, t);
        nj_arr_ende(j);
        nj_ks(j, "art", p->bereit_um ? "bereit_um" : "ein_um");
        nj_ks(j, "zeit", p->zeit);
        nj_ks(j, "aus", p->aus[0] ? p->aus : NULL);
        nj_ks(j, "modus", p->modus);
        nj_kb(j, "aktiv", p->aktiv);
        nj_obj_ende(j);
    }
    nj_arr_ende(j);
}

void nk_regeln_json(const n_kern_t *k, n_json_t *j)
{
    nj_obj(j);
    for (int i = 0; i < k->v.n_regeln; i++) {
        nj_key(j, k->v.regeln[i].id);
        if (k->v.regeln[i].art == NR_ZAHL) nj_zahl(j, k->regel[i].z);
        else nj_str(j, k->regel[i].t);
    }
    nj_obj_ende(j);
}

void nk_regel_json(const n_kern_t *k, n_json_t *j, const char *id)
{
    int i = regel_index(k, id);
    if (i < 0) nj_null(j);
    else if (k->v.regeln[i].art == NR_ZAHL) nj_zahl(j, k->regel[i].z);
    else nj_str(j, k->regel[i].t);
}

void nk_plaene_kern_json(const n_kern_t *k, n_json_t *j, bool offen)
{
    if (!offen) nj_obj(j);
    nj_kb(j, "aktiv", k->plaene_aktiv);
    nj_ks(j, "abwesend_bis", k->abwesend_bis[0] ? k->abwesend_bis : NULL);
    nj_key(j, "plaene");
    plaene_json(k, j);
    if (!offen) nj_obj_ende(j);
}

bool nk_einstellungen_speichern(n_kern_t *k)
{
    if (n_kern_flashmodus(k)) {      // Schreiben im Flash hält alles an: gleich nach dem Update
        k->einst_nachholen = true;
        return false;
    }
    k->einst_offen_ms = N_KEINE;   // gleich steht alles im Flash, ein Fehlschlag meldet sich (einst_fehler_ms)
    if (!k->pf.einstellungen_speichern) return false;
    n_json_t j;
    nj_init(&j, 2048);
    nj_obj(&j);
    nj_ki(&j, "schema", 3);
    nj_key(&j, "regeln");
    nk_regeln_json(k, &j);
    nj_key(&j, "plaene");
    nk_plaene_kern_json(k, &j, false);
    nj_kb(&j, "sperre", k->sperre);
    if (k->rz.ziel_hand) nj_kb(&j, "ziel_hand", true);   // Zielzeit von Hand über das aktive Rezept
    if (k->sv.merker >= 0) nj_ki(&j, "vorbruehen_zurueck", k->sv.merker);   // nach dem Rückspülen zurückstellen
    nau_daten_json(k, &j);
    ndg_json_speichern(k, &j);
    nj_obj_ende(&j);
    const bool ganz = !j.fehler;
    if (ganz) k->pf.einstellungen_speichern(k->pf.ctx, j.p);
    nj_frei(&j);
    return ganz && k->einst_fehler_ms == N_KEINE;
}

// Bis Schema 2 waren das die Werkswerte der Helligkeit, ohne dass die Originalplatine sie anwandte: Ihr Display lief voll. Seit
// Schema 3 wirken sie (RR_B_ANZEIGE_LICHT), darum wird ein übernommener alter Standard zum neuen.
static const struct {
    const char *id;
    double alt;
} HELLIGKEIT_ALT[] = {{"anzeige.helligkeit_tag", 80}, {"anzeige.helligkeit_nacht", 15}};

// Bis Schema 1 waren diese Regeln ab Werk gesetzt, ohne Beleg. Die Einstellungen enthalten alle Regeln, ein selbst
// gesetzter Wert ist darum nicht von einem übernommenen Standard zu unterscheiden: Steht beim Laden von Schema 1 noch
// genau der alte Standard da, gilt er als übernommen und wird „nicht gesetzt“.
// Gespeichert wird danach Schema 2; ab dann bleibt auch ein bewusst gesetzter gleicher Wert stehen.
static const struct {
    const char *id;
    double alt;
} REGELN_OHNE_BELEG[] = {
    {"shot.ziel_von_s", 25},         {"shot.ziel_bis_s", 30},      {"shot.warn_ab_s", 35},
    {"shot.dosis_doppelt_g", 18},    {"energie.preis_ct_kwh", 35}, {"wartung.rueckspuelen_bezuege", 50},
    {"wartung.filter_monate", 6},    {"wartung.entkalken_monate", 12},
};

void n_kern_einstellungen_laden(n_kern_t *k, const char *json)
{
    cJSON *d = json ? cJSON_Parse(json) : NULL;
    if (!d) {
        if (json) nk_journal(k, "system", "Einstellungen nicht lesbar: kein gültiges JSON");
        return;
    }
    const cJSON *r = cJSON_GetObjectItemCaseSensitive(d, "regeln"), *x;
    cJSON_ArrayForEach(x, r)
    {
        int i = regel_index(k, x->string);
        if (i < 0 || k->v.regeln[i].nur_lesen) continue;
        const nv_regel_t *rg = &k->v.regeln[i];
        if (rg->art == NR_ZAHL && cJSON_IsNumber(x) && rg->hat_bereich && (x->valuedouble < rg->lo || x->valuedouble > rg->hi)) {
            // z. B. nach geänderten Grenzen im Protokoll: nie mit einem Wert außerhalb des Bereichs weiterrechnen
            char t[160];
            char st[24];
            if (rg->ohne_standard) n_kopieren(st, sizeof st, "nicht gesetzt");
            else snprintf(st, sizeof st, "%g", rg->standard_z);
            snprintf(t, sizeof t, "Gespeicherte Regel %s = %g außerhalb %g…%g, Standard %s", rg->id, x->valuedouble, rg->lo,
                     rg->hi, st);
            nk_journal(k, "system", t);
        } else if (k->v.regeln[i].art == NR_ZAHL && cJSON_IsNumber(x)) k->regel[i].z = x->valuedouble;
        else if (rg->ohne_standard && cJSON_IsNull(x)) k->regel[i].z = NAN;
        else if (k->v.regeln[i].art == NR_TEXT && cJSON_IsString(x))
            n_kopieren(k->regel[i].t, sizeof k->regel[i].t, x->valuestring);
    }
    // Bis 0.3.7 hieß die Automatik der Waage shot.bei_ziel_beenden, ab Werk aus. Der feste Vorlauf shot.vorlauf_g entfällt, er wird gelernt
    const cJSON *ziel_alt = cJSON_GetObjectItemCaseSensitive(r, "shot.bei_ziel_beenden");
    if (cJSON_IsNumber(ziel_alt) && ziel_alt->valuedouble >= 0.5 && !cJSON_GetObjectItemCaseSensitive(r, "shot.ende_art") &&
        nk_regel_text_setzen(k, "shot.ende_art", "gewicht"))
        k->einst_nachholen = true;
    const cJSON *schema = cJSON_GetObjectItemCaseSensitive(d, "schema");
    int alt = 0;
    if (!cJSON_IsNumber(schema) || schema->valuedouble < 2) {
        for (size_t n = 0; n < sizeof REGELN_OHNE_BELEG / sizeof REGELN_OHNE_BELEG[0]; n++) {
            int i = regel_index(k, REGELN_OHNE_BELEG[n].id);
            if (i >= 0 && k->v.regeln[i].ohne_standard && k->regel[i].z == REGELN_OHNE_BELEG[n].alt) {
                k->regel[i].z = NAN;
                alt++;
            }
        }
    }
    int hell = 0;
    if (!cJSON_IsNumber(schema) || schema->valuedouble < 3) {
        for (size_t n = 0; n < sizeof HELLIGKEIT_ALT / sizeof HELLIGKEIT_ALT[0]; n++) {
            int i = regel_index(k, HELLIGKEIT_ALT[n].id);
            if (i >= 0 && k->regel[i].z == HELLIGKEIT_ALT[n].alt) {
                k->regel[i].z = k->v.regeln[i].standard_z;
                hell++;
            }
        }
    }
    // Reihenfolge des Shot-Ziels erst nach allen Regeln prüfen: Ein Stand von vor der Prüfung (oder von Hand) gilt nicht halb
    char ziel_text[200] = "";
    double ziel[NL_ZIEL_WERTE];
    for (int i = 0; i < NL_ZIEL_WERTE; i++) ziel[i] = nk_regel_zahl(k, NL_ZIEL_ID[i], NAN);
    if (!nl_ziel_passt(ziel)) {
        n_kopieren(ziel_text, sizeof ziel_text, "Gespeichertes Shot-Ziel passt nicht zusammen, jetzt nicht gesetzt:");
        for (int i = 0; i < NL_ZIEL_WERTE; i++) {
            size_t n = strlen(ziel_text);
            if (isnan(ziel[i])) snprintf(ziel_text + n, sizeof ziel_text - n, "%s %s –", i ? "," : "", NL_ZIEL_NAME[i]);
            else snprintf(ziel_text + n, sizeof ziel_text - n, "%s %s %g s", i ? "," : "", NL_ZIEL_NAME[i], ziel[i]);
            k->regel[regel_index(k, NL_ZIEL_ID[i])].z = NAN;
        }
    }
    const cJSON *p = cJSON_GetObjectItemCaseSensitive(d, "plaene");
    if (cJSON_IsObject(p)) {
        const cJSON *a = cJSON_GetObjectItemCaseSensitive(p, "aktiv");
        if (cJSON_IsBool(a)) k->plaene_aktiv = cJSON_IsTrue(a);
        const cJSON *ab = cJSON_GetObjectItemCaseSensitive(p, "abwesend_bis");
        if (cJSON_IsString(ab)) n_kopieren(k->abwesend_bis, sizeof k->abwesend_bis, ab->valuestring);
        else if (cJSON_IsNull(ab)) k->abwesend_bis[0] = 0;
        const cJSON *l = cJSON_GetObjectItemCaseSensitive(p, "plaene");
        np_plan_t *neu = malloc(sizeof k->plan);   // zu groß für den Stapel des Start-Tasks
        uint8_t n = 0;
        char f[160];
        if (neu && cJSON_IsArray(l) && np_plaene_pruefen(l, neu, &n, f, sizeof f)) {
            memcpy(k->plan, neu, sizeof(np_plan_t) * n);
            k->n_plaene = n;
        }
        free(neu);
    }
    k->sperre = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(d, "sperre"));
    k->rz.ziel_hand = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(d, "ziel_hand"));
    const cJSON *vz = cJSON_GetObjectItemCaseSensitive(d, "vorbruehen_zurueck");
    k->sv.merker = cJSON_IsNumber(vz) && (vz->valuedouble == 0 || vz->valuedouble == 1) ? (int8_t)vz->valuedouble : -1;
    nau_laden(k, d);
    ndg_laden(k, d);
    cJSON_Delete(d);
    if (alt) {
        char t[96];
        snprintf(t, sizeof t, "%d alte Standardregeln jetzt nicht gesetzt", alt);
        nk_journal(k, "system", t);
        // Speichern erst im nächsten Schritt (Takt-Aufgabe), nicht hier: Laden läuft auf dem Gerät im Start-Task mit
        // kleinem Stapel, ein NVS-Schreiben dort ist nicht erprobt
        k->einst_nachholen = true;
    }
    if (hell) {
        nk_journal(k, "system", "Helligkeit auf die neuen Werkswerte gestellt, das Display bleibt so hell wie bisher");
        k->einst_nachholen = true;
    }
    if (ziel_text[0]) {
        nk_journal(k, "system", ziel_text);
        k->einst_nachholen = true;
    }
    nuhr_anwenden(k);   // vor dem SNTP-Start
}

// ------------------------------------------------------------------ Leben
// Keine voreingestellten Pläne: Pläne legt nur der Betreiber an.
static void plaene_standard(n_kern_t *k)
{
    k->plaene_aktiv = true;
    k->abwesend_bis[0] = 0;
    k->n_plaene = 0;
    memset(k->plan, 0, sizeof k->plan);
}

n_kern_t *n_kern_neu(const char *vertrag_json, size_t len, const char *stufe, const n_plattform_t *pf, int64_t ms,
                     char *fehler, size_t fehler_max)
{
    n_kern_t *k = (n_kern_t *)calloc(1, sizeof(n_kern_t));
    if (!k) {
        n_kopieren(fehler, fehler_max, "kein Speicher für den Kern");
        return NULL;
    }
    if (!n_vertrag_laden(&k->v, vertrag_json, len, fehler, fehler_max)) {
        free(k);
        return NULL;
    }
    if (pf) k->pf = *pf;
    if (nv_stufe_index(&k->v, stufe) < 0) stufe = k->v.n_stufen ? k->v.stufen[0] : "1a";
    n_kopieren(k->stufe, sizeof k->stufe, stufe);
    k->ms = k->start_ms = ms;
    k->bs_boot_ms = ms;             // Start von N; unerwartete Starts meldet die Plattform (n_kern_bootschutz_start)
    k->sv.merker = k->sv.sicher = -1;
    k->bs_seit_ms = k->w_meldung_ms = k->sperre_seit_ms = k->einst_fehler_ms = k->einst_offen_ms = N_KEINE;
    nau_leerlauf_neustart(k);
    k->gs_geaendert_ms = N_KEINE;
    k->roh.prot = (nr_prot_t *)calloc(NR_PROTOKOLL, sizeof(nr_prot_t));
    k->roh.letzter_rahmen_ms = N_KEINE;
    k->roh.taste_seite = -1;
    k->archiv = (na_eintrag_t *)calloc(NA_ARCHIV, sizeof(na_eintrag_t));
    k->journal = (nj_eintrag_t *)calloc(NJ_JOURNAL, sizeof(nj_eintrag_t));
    k->naechste_id = 1;
    k->letzter_rahmen_md_ms = N_KEINE;
    n_kopieren(k->verbindung, sizeof k->verbindung, "still");
    k->rate_sekunde = N_KEINE;
    k->regel_zeit_ms = k->regel_oz_ab_ms = N_KEINE;
    for (int i = 0; i < RP_W_ANZAHL; i++) {
        k->mess_ms[i] = k->wert_ms[i] = N_KEINE;
    }
    nl_init(&k->l);
    ndg_neu(k);
    nvl_init(&k->verlauf, &k->v);
    regeln_standard(k);
    plaene_standard(k);
    nj_init(&k->zustand_web, 8192);
    // Kompakte Arrays: Rohwerte nur für hypothese, Fremdwerte nur für shelly/box (zusammen ≈ 13 KB weniger als je Wert)
    int n_roh = 0, n_ex = 0;
    for (int i = 0; i < RP_W_ANZAHL; i++) {
        const nv_wert_t *w = &k->v.werte[i];
        k->roh_slot[i] = w->status == RP_ST_HYPOTHESE ? (uint8_t)n_roh++ : 0xFF;
        k->ex_slot[i] = (w->quellart == NQ_SHELLY || w->quellart == NQ_BOX) ? (uint8_t)n_ex++ : 0xFF;
    }
    k->mess_roh = (n_wert_t *)calloc((size_t)n_roh + 1, sizeof(n_wert_t));
    k->wert_roh = (n_wert_t *)calloc((size_t)n_roh + 1, sizeof(n_wert_t));
    k->extern_wert = (n_wert_t *)calloc((size_t)n_ex + 1, sizeof(n_wert_t));
    k->extern_ms = (int64_t *)calloc((size_t)n_ex + 1, sizeof(int64_t));
    for (int i = 0; k->extern_ms && i < n_ex; i++) k->extern_ms[i] = N_KEINE;
    if (!k->mess_roh || !k->wert_roh || !k->extern_wert || !k->extern_ms || !k->roh.prot || !k->archiv || !k->journal ||
        !k->l.fenster) {
        n_kopieren(fehler, fehler_max, "kein Speicher für Puffer");
        n_kern_frei(k);
        return NULL;
    }
    char text[160];
    snprintf(text, sizeof text, "ESP gestartet (%s), Daten %s %s", FW_N, k->v.art, k->v.stand);
    nk_journal(k, "system", text);
    nsp_init(k);
    nsp_laden(k);                   // Uhr schon gestellt (Neustart mit erhaltener Zeit, Prüfstand); sonst später
    return k;
}

void n_kern_frei(n_kern_t *k)
{
    if (!k) return;
    nl_frei(&k->l);
    ndg_frei(k);
    nrz_frei(k);
    nvl_frei(&k->verlauf);
    free(k->mess_roh);
    free(k->wert_roh);
    free(k->extern_wert);
    free(k->extern_ms);
    free(k->roh.prot);
    free(k->archiv);
    free(k->journal);
    for (int i = 0; i < NE_EREIGNISSE; i++) free(k->ereignis[i].daten);
    nj_frei(&k->zustand_web);
    n_vertrag_frei(&k->v);
    free(k);
}

const n_vertrag_t *n_kern_vertrag(const n_kern_t *k) { return &k->v; }
const char *n_kern_stufe(const n_kern_t *k) { return k->stufe; }

bool n_kern_stufe_setzen(n_kern_t *k, const char *stufe)
{
    if (nv_stufe_index(&k->v, stufe) < 0) return false;
    n_kopieren(k->stufe, sizeof k->stufe, stufe);
    return true;
}

// ------------------------------------------------------------------ Empfang
typedef struct {
    n_kern_t *k;
    int64_t ms;
} wort_ctx_t;

const uint16_t GS_ADR[GS_N] = {0x1101, 0x1103, 0x1104, 0x1105};

static void wort_rein(void *ctx, uint16_t adr, uint16_t wort)
{
    wort_ctx_t *c = (wort_ctx_t *)ctx;
    nr_schreiben(&c->k->roh, adr, wort, c->ms, true);
    for (int i = 0; i < GS_N; i++)
        if (GS_ADR[i] == adr && (!c->k->gs_da[i] || c->k->gs_wort[i] != wort)) {
            c->k->gs_da[i] = true;
            c->k->gs_wort[i] = wort;
            c->k->gs_geaendert_ms = c->ms;
        }
}

void n_kern_rahmen(n_kern_t *k, n_richtung_t r, const uint8_t *f, uint16_t n, int64_t ms)
{
    dgus_rahmen_t ra = dgus_kanal_rahmen(&k->kanal[r], f, n);
    if (!ra.gueltig || ra.crc == DGUS_CRC_FALSCH) return;
    k->roh.rahmen++;
    k->roh.letzter_rahmen_ms = ms;
    if (r == N_RICHTUNG_M_D) {
        k->letzter_rahmen_md_ms = ms;
        int64_t s = ms / 1000;
        if (k->rate_sekunde == N_KEINE || s > k->rate_sekunde) {
            int64_t von = k->rate_sekunde == N_KEINE ? s : k->rate_sekunde + 1;
            if (s - von >= 8) von = s - 7;
            for (int64_t x = von; x <= s; x++) k->rate_eimer[x % 8] = 0;
            k->rate_sekunde = s;
        }
        k->rate_eimer[s % 8]++;
    }
    wort_ctx_t c = {k, ms};
    dgus_vp_woerter(&ra, wort_rein, &c);
    uint16_t adr = 0, anzahl = dgus_vp_bereich(&ra, &adr);
    if (anzahl) {
        if (r == N_RICHTUNG_D_M && adr == TASTEN_ADR) {
            uint16_t w0 = (uint16_t)(ra.cmd == 0x83 ? (ra.d[3] << 8 | ra.d[4]) : (ra.d[2] << 8 | ra.d[3]));
            if (w0 != 0) {
                k->roh.taste_da = true;
                k->roh.taste_code = w0;
                k->roh.taste_seite = -1;
                if (anzahl > 1) {
                    k->roh.taste_seite =
                        ra.cmd == 0x83 ? (ra.d[5] << 8 | ra.d[6]) : (ra.d[4] << 8 | ra.d[5]);
                }
                k->roh.taste_ms = ms;
            }
        }
        if (r == N_RICHTUNG_M_D && adr <= TAKT_ADR && TAKT_ADR < adr + anzahl) k->normaltakt = true;
    }
}

void n_kern_bruch(n_kern_t *k, n_richtung_t r)
{
    k->brueche[r]++;
    k->kanal[r].brueche++;
}

void n_kern_roh_bytes(n_kern_t *k, n_richtung_t r, uint32_t n)
{
    k->roh_bytes[r] += n;
    k->kanal[r].roh_bytes += n;
}

void n_kern_extern(n_kern_t *k, const char *quelle, const char *feld, n_wert_t wert, int64_t ms)
{
    nv_quellart_t qa = strcmp(quelle, "shelly") == 0 ? NQ_SHELLY : strcmp(quelle, "box") == 0 ? NQ_BOX : NQ_KEINE;
    for (int i = 0; i < RP_W_ANZAHL; i++) {
        const nv_wert_t *w = &k->v.werte[i];
        if (w->quellart == qa && w->extern_feld && strcmp(w->extern_feld, feld) == 0) {
            k->extern_wert[k->ex_slot[i]] = wert;
            k->extern_ms[k->ex_slot[i]] = wert.art == NW_NULL ? N_KEINE : ms;
        }
    }
}

void n_kern_verbindung_vorgeben(n_kern_t *k, const char *verbindung)
{
    k->verbindung_vorgabe = verbindung;
}

static double rate_m_d(const n_kern_t *k)
{
    if (k->rate_sekunde == N_KEINE || k->ms / 1000 - k->rate_sekunde > 5) return 0.0;
    int64_t s = k->ms / 1000;
    uint32_t summe = 0;
    for (int64_t x = s - 5; x < s; x++)
        if (x >= 0 && x <= k->rate_sekunde && x > k->rate_sekunde - 8) summe += k->rate_eimer[x % 8];
    return summe / 5.0;
}

// ------------------------------------------------------------------ Dekodierer (kodec.Dekodierer)
static n_wert_t umrechnen(nv_umrechnung_t um, uint16_t roh)
{
    switch (um) {
    case NU_MINUS1000: return nw_zahl((double)roh - 1000);
    case NU_MINUS100: return nw_zahl((double)roh - 100);
    case NU_JAHR2000: return nw_zahl(2000.0 + roh);
    case NU_IGNORIEREN: return nw_null();
    default: return nw_zahl(roh);
    }
}

static n_wert_t typ_wert(rp_typ_t typ, n_wert_t v)
{
    if (v.art == NW_NULL) return v;
    switch (typ) {
    case RP_T_FLOAT:
    case RP_T_INT:
        if (v.art == NW_BOOL) return nw_zahl(v.b ? 1 : 0);
        if (v.art == NW_ZAHL && typ == RP_T_INT) return nw_zahl(trunc(v.z));
        return v;
    case RP_T_BOOL:
        if (v.art == NW_ZAHL) return nw_bool(v.z != 0);
        if (v.art == NW_TEXT) return nw_bool(v.t[0] != 0);
        return v;
    case RP_T_ENUM:
        if (v.art == NW_ZAHL) {
            char t[40];
            n_zahl_text(t, sizeof t, v.z);
            return nw_text(t);
        }
        if (v.art == NW_BOOL) return nw_text(v.b ? "True" : "False");
        return v;
    default: return v;
    }
}

// Rohwert eines Messwerts merken: nur Werte mit Status hypothese zeigen ihn an (Speicher: je 80 Byte)
static void roh_setzen(n_kern_t *k, int i, n_wert_t w)
{
    if (k->roh_slot[i] != 0xFF) k->mess_roh[k->roh_slot[i]] = w;
}

static n_wert_t roh_lesen(const n_kern_t *k, int i)
{
    return k->roh_slot[i] != 0xFF ? k->mess_roh[k->roh_slot[i]] : nw_null();
}

static void messwerte(n_kern_t *k)
{
    for (int i = 0; i < RP_W_ANZAHL; i++) {
        const nv_wert_t *w = &k->v.werte[i];
        k->mess[i] = nw_null();
        k->mess_ms[i] = N_KEINE;
        k->mess_gs[i] = false;
        roh_setzen(k, i, nw_null());
        k->mess_hat_roh[i] = false;
        if (w->quellart == NQ_VP) {
            nr_eintrag_t *e = nr_finden(&k->roh, w->vp);
            uint16_t r;
            int64_t empfangen;
            if (e) {
                r = e->wort;
                empfangen = e->empfangen;
            } else {   // noch nichts gehört: letztes gemerktes Wort (Einstieg mitten im Betrieb)
                int g = -1;
                for (int a = 0; a < GS_N; a++)
                    if (GS_ADR[a] == w->vp && k->gs_da[a]) g = a;
                if (g < 0) continue;
                r = k->gs_wort[g];
                empfangen = k->start_ms;
                k->mess_gs[i] = true;
            }
            n_wert_t x, roh = nw_zahl(r);
            switch (w->vpart) {
            case NVP_BIT: x = nw_bool((r >> w->param) & 1); break;
            case NVP_GLEICH: x = nw_bool(r == (uint16_t)w->param); break;
            case NVP_UNGLEICH: x = nw_bool(r != (uint16_t)w->param); break;
            case NVP_ABBILDUNG:
                x = nw_null();
                for (int a = 0; a < w->n_abbildung; a++)
                    if (w->abbildung[a].roh == r) x = nl_wert(&w->abbildung[a].wert);
                break;
            default:
                x = umrechnen(w->um, r);
                roh = x;
            }
            k->mess[i] = typ_wert(w->typ, x);
            k->mess_ms[i] = empfangen;
            roh_setzen(k, i, roh);
            k->mess_hat_roh[i] = roh.art != NW_NULL;
        } else if (w->quellart == NQ_SHELLY || w->quellart == NQ_BOX) {
            const n_wert_t ex = k->extern_wert[k->ex_slot[i]];
            k->mess[i] = typ_wert(w->typ, ex);
            k->mess_ms[i] = ex.art != NW_NULL ? k->extern_ms[k->ex_slot[i]] : N_KEINE;
            roh_setzen(k, i, ex);
            k->mess_hat_roh[i] = ex.art != NW_NULL;
        }
    }
    // Quelle Regelrechner: ersetzt die Werte, die sonst aus den Wörtern der Display-Leitung kommen
    if (k->rg) {
        nrk_messwerte(k);
        for (int i = 0; i < RP_W_ANZAHL; i++)
            if (k->regel_wert[i]) {
                k->mess[i] = typ_wert(k->v.werte[i].typ, k->mess[i]);
                roh_setzen(k, i, k->mess[i]);
                k->mess_hat_roh[i] = k->mess[i].art != NW_NULL;
            }
    }
    // Ersatz für kessel.dampf.an (VP 1105): Die Maschine schreibt das Wort nur beim Start und im Menü. Fehlt es (und ist
    // nichts gemerkt), gilt der Dampfkessel ab DAMPF_AN_AB_C Ist-Temperatur als an (Herkunft „abgeleitet“). Darunter bleibt
    // der Wert unbekannt, nie „aus“. Gleich in werkzeuge/simulator/kodec.py.
    k->mess_abg_dampf_an = false;
    if (k->mess[RP_W_KESSEL_DAMPF_AN].art == NW_NULL && k->mess[RP_W_KESSEL_DAMPF_IST].art == NW_ZAHL &&
        k->mess[RP_W_KESSEL_DAMPF_IST].z >= DAMPF_AN_AB_C) {
        k->mess[RP_W_KESSEL_DAMPF_AN] = nw_bool(true);
        k->mess_ms[RP_W_KESSEL_DAMPF_AN] = k->mess_ms[RP_W_KESSEL_DAMPF_IST];
        k->mess_abg_dampf_an = true;
    }
}

static bool ist_mess(const n_kern_t *k, int i)
{
    const nv_wert_t *w = &k->v.werte[i];
    return w->quellart == NQ_VP || w->quellart == NQ_SHELLY || w->quellart == NQ_BOX || k->regel_wert[i];
}

static void eintrag(n_kern_t *k, int i, n_wert_t w, int64_t ms, n_wert_t r, bool hat_r)
{
    rp_status_t st = k->v.werte[i].status;
    k->wert_hat_roh[i] = false;
    if (k->roh_slot[i] != 0xFF) k->wert_roh[k->roh_slot[i]] = nw_null();
    if (st == RP_ST_OFFEN || st == RP_ST_GEPLANT) {
        k->wert[i] = nw_null();
        k->wert_ms[i] = N_KEINE;
    } else if (st == RP_ST_HYPOTHESE) {
        k->wert[i] = nw_null();
        k->wert_ms[i] = hat_r ? ms : N_KEINE;
        k->wert_hat_roh[i] = true;
        k->wert_roh[k->roh_slot[i]] = hat_r ? r : nw_null();
    } else {
        k->wert[i] = w;
        k->wert_ms[i] = ms;
    }
}

static void zusammensetzen(n_kern_t *k, int64_t ms)
{
    for (int i = 0; i < RP_W_ANZAHL; i++) {
        const nv_wert_t *w = &k->v.werte[i];
        if (ist_mess(k, i)) {
            eintrag(k, i, k->mess[i], k->mess_ms[i], roh_lesen(k, i), k->mess_hat_roh[i]);
        } else if (w->quellart == NQ_ABGELEITET) {
            n_wert_t x = w->typ == RP_T_OBJEKT ? k->abgel[i] : typ_wert(w->typ, k->abgel[i]);
            eintrag(k, i, x, ms, x, x.art != NW_NULL);
        } else {
            k->wert[i] = nw_null();
            k->wert_ms[i] = N_KEINE;
            k->wert_hat_roh[i] = false;
        }
    }
}

const char *nk_zustand_text(n_kern_t *k)
{
    const n_wert_t *z = &k->wert[RP_W_MASCHINE_ZUSTAND];
    return z->art == NW_TEXT ? z->t : NULL;
}

// ------------------------------------------------------------------ Schritt
static void zustand_bauen(n_kern_t *k);

void n_kern_schritt(n_kern_t *k, int64_t ms)
{
    k->ms = ms;
    if (k->einst_nachholen && !n_kern_flashmodus(k)) {
        k->einst_nachholen = false;
        nk_einstellungen_speichern(k);
    }
    // Verbindung: still ohne Rahmen der Maschine (M→D), start nach dem Aufwachen bis zum ersten
    // Normaltakt (VP 1010), sonst ok
    if (k->rg) nrk_schritt(k, ms);
    nsv_schritt(k);                 // Rückspülen ohne Vorbrühen (n_spuelen.c)
    nla_schritt(k, ms);             // … und ihr selbstlernender Regler (n_lernen_ablauf.c)
    npl_schritt(k, ms);             // Originalplatine: Fehler, Service, Einrichtung (n_api_platine.c)
    if (k->verbindung_vorgabe) {
        n_kopieren(k->verbindung, sizeof k->verbindung, k->verbindung_vorgabe);
    } else if (k->rg) {
        n_kopieren(k->verbindung, sizeof k->verbindung, nrk_verbindung(k));
    } else {
        int64_t lr = k->letzter_rahmen_md_ms;
        if (lr == N_KEINE || ms - lr > STILL_NACH_MS) {
            k->normaltakt = false;
            n_kopieren(k->verbindung, sizeof k->verbindung, "still");
        } else {
            n_kopieren(k->verbindung, sizeof k->verbindung, k->normaltakt ? "ok" : "start");
        }
    }
    messwerte(k);
    // static: rund 80 Byte je Wert, auf dem Stack des Takts (10 KB auf dem C3) zu groß. Der Kern läuft in einem Task.
    static n_wert_t eingang[RP_W_ANZAHL];
    for (int i = 0; i < RP_W_ANZAHL; i++) {
        const nv_wert_t *w = &k->v.werte[i];
        eingang[i] = ist_mess(k, i) && nv_verwertbar_status(w->status) ? k->mess[i] : nw_null();
    }
    // Laden, sobald die Uhr steht, und zwar vor der Logik: Nach einem Kaltstart (Uhr erst 1970, dann NTP) legte sie sonst
    // zuerst den heutigen Tag an, die gespeicherten Tage blieben liegen und wurden überschrieben
    nsp_laden(k);
    nl_schritt(k, ms, eingang, k->verbindung, k->abgel);
    nau_werte(k, ms, k->abgel);
    np_naechster_rechnen(k, ms);
    if (k->plan_naechster.da) k->abgel[RP_W_PLAN_NAECHSTER].art = NW_OBJEKT;
    zusammensetzen(k, ms);
    nau_lokal_erkennen(k);
    na_pruefen(k, ms);
    nrz_schritt(k);                 // Rezept anwenden und Standardrezept (n_rezepte.c)
    nvl_eintragen(&k->verlauf, ms, k->wert, 1.0);
    if (!n_kern_flashmodus(k)) nsp_schritt(k);   // Daten über Neustarts: laden (sobald die Uhr steht), Ereignisse, fällige Sicherungen
    np_plaene_ausfuehren(k, ms);
    nau_leerlauf_schritt(k, ms);
    // Anker und Zähler vor dem Senden sichern. Nach einem Schreibfehler höchstens einmal je Minute erneut (Flash schonen)
    const bool nochmal = k->einst_fehler_ms != N_KEINE && ms - k->einst_fehler_ms >= 60000;
    if (nochmal) k->einst_fehler_ms = ms;
    // Solange der Fehler steht, zählen die Diagnosezähler nicht: Ohne Regelrechner bleiben sie „ungesichert“ (jeder Takt)
    // 2,8 s: der Takt kommt alle 200 ms
    const bool gebuendelt = k->einst_offen_ms != N_KEINE && ms - k->einst_offen_ms >= 2800;
    if (nochmal || gebuendelt || nau_speichern_noetig(k) || (k->einst_fehler_ms == N_KEINE && ndg_speichern_noetig(k)))
        nk_einstellungen_speichern(k);
    zustand_bauen(k);
    nuhr_schritt(k, ms);
}

// Quellenwechsel: Alles, was die bisherige Software gemeldet hat, gilt nicht mehr. Zähler der Leitung (CRC-Fehler, Rahmen)
// und das Änderungsprotokoll der VPs bleiben als Diagnose stehen.
void nk_messwerte_vergessen(n_kern_t *k)
{
    memset(k->roh.e, 0, sizeof k->roh.e);
    k->roh.n = 0;
    k->roh.letzter_rahmen_ms = N_KEINE;
    k->roh.taste_da = false;
    k->roh.taste_seite = -1;
    k->letzter_rahmen_md_ms = N_KEINE;
    k->normaltakt = false;
    k->rate_sekunde = N_KEINE;
    memset(k->rate_eimer, 0, sizeof k->rate_eimer);
    n_kopieren(k->verbindung, sizeof k->verbindung, "still");
    for (int i = 0; i < RP_W_ANZAHL; i++) {
        if (k->v.werte[i].quellart != NQ_VP && !k->regel_wert[i]) continue;   // abgeleitete Werte rechnet der nächste Schritt
        k->mess[i] = nw_null();
        k->mess_ms[i] = N_KEINE;
        k->mess_gs[i] = k->mess_hat_roh[i] = k->wert_hat_roh[i] = false;
        roh_setzen(k, i, nw_null());
        k->wert[i] = nw_null();
        k->wert_ms[i] = N_KEINE;
    }
    k->mess_abg_dampf_an = false;
    k->letzter_push_ms = INT64_MIN;   // den Oberflächen sofort zeigen
}

void n_kern_daten_sichern(n_kern_t *k)
{
    if (k) nsp_sichern(k);
    if (k) ndg_sichern(k);
    if (k && k->einst_offen_ms != N_KEINE) nk_einstellungen_speichern(k);
}

void n_kern_zeitsprung(n_kern_t *k, int64_t alt_ms, int64_t neu_ms)
{
    int64_t d = neu_ms - alt_ms;
    // Gespeicherte Daten: erst sichern (Zeiten der alten Uhr waren gültig), nach dem Sprung neu laden. War die Uhr
    // noch nicht gestellt (erste NTP-Zeit), ist nichts geladen und nichts wird gesichert.
    nsp_sichern(k);
    k->sp.geladen = false;
    k->sp.verlauf_bis = N_KEINE;
    nl_neu_beginnen(&k->l);
    nvl_leeren(&k->verlauf);
    for (int i = 0; i < NR_PLAETZE; i++) {
        nr_eintrag_t *e = &k->roh.e[i];
        if (!e->belegt) continue;
        if (e->empfangen != N_KEINE) e->empfangen += d;
        if (e->geaendert != N_KEINE) e->geaendert += d;
    }
    if (k->roh.letzter_rahmen_ms != N_KEINE) k->roh.letzter_rahmen_ms += d;
    if (k->letzter_rahmen_md_ms != N_KEINE) k->letzter_rahmen_md_ms += d;
    k->rate_sekunde = N_KEINE;
    memset(k->rate_eimer, 0, sizeof k->rate_eimer);
    k->letzter_push_ms = INT64_MIN;
    nau_zeitsprung(k, d);
    nuhr_zeitsprung(k, d);
    if (k->sperre_seit_ms != N_KEINE) k->sperre_seit_ms += d;
    if (k->einst_fehler_ms != N_KEINE) k->einst_fehler_ms += d;
    if (k->einst_offen_ms != N_KEINE) k->einst_offen_ms += d;
    for (int i = 0; i < k->a_n; i++) {
        na_eintrag_t *e = &k->archiv[(k->a_kopf + i) % NA_ARCHIV];
        if (e->zustand == NA_AUSSTEHEND) {
            e->seit_ms += d;
            e->frist_ms += d;
        }
    }
    for (int i = 0; i < RP_W_ANZAHL; i++)
        if (k->ex_slot[i] != 0xFF && k->extern_ms[k->ex_slot[i]] != N_KEINE) k->extern_ms[k->ex_slot[i]] += d;
    k->rz.neu_ms += d;
    k->rz.anw.frist_ms += d;
    k->rz.anw.fertig_ms += d;
    k->plan_erledigt_n = 0;
    k->ms = neu_ms;
    char text[128], z[40];
    nz_iso_zone(neu_ms, z, sizeof z);
    snprintf(text, sizeof text, "Uhr des ESP gestellt: %s (Sprung %lld s), Zustand und Verlauf neu begonnen", z,
             (long long)(d / 1000));
    nk_journal(k, "system", text);
}

// ------------------------------------------------------------------ Zustand
void nk_wert_json(n_kern_t *k, n_json_t *j, const n_wert_t *w, int wid)
{
    switch (w->art) {
    case NW_BOOL: nj_bool(j, w->b); break;
    case NW_ZAHL: nj_zahl(j, w->z); break;
    case NW_TEXT: nj_str(j, w->t); break;
    case NW_OBJEKT:
        if (wid == RP_W_BEZUG_LETZTER) nl_letzter_bezug_json(&k->l, j);
        else if (wid == RP_W_BEZUG_LETZTE) nl_letzte_bezuege_json(&k->l, j);
        else if (wid == RP_W_PLAN_NAECHSTER) np_naechster_json(k, j);
        else nj_null(j);
        break;
    default: nj_null(j);
    }
}

void nk_werte_json(n_kern_t *k, n_json_t *j)
{
    nj_obj(j);
    for (int i = 0; i < RP_W_ANZAHL; i++) {
        const nv_wert_t *w = &k->v.werte[i];
        nj_key(j, w->id);
        nj_obj(j);
        nj_key(j, "wert");
        nk_wert_json(k, j, &k->wert[i], i);
        nj_ks(j, "status", nv_status_text(w->status));
        const bool abg = i == RP_W_KESSEL_DAMPF_AN && k->mess_abg_dampf_an && k->wert[i].art != NW_NULL;
        nj_ks(j, "herkunft", abg ? "abgeleitet" : k->mess_gs[i] && k->wert[i].art != NW_NULL ? "gespeichert" : w->herkunft);
        nj_kms(j, "ms", k->wert_ms[i] == N_KEINE ? -1 : k->wert_ms[i]);
        if (k->wert_hat_roh[i]) {
            nj_key(j, "roh");
            nk_wert_json(k, j, &k->wert_roh[k->roh_slot[i]], i);
        }
        nj_obj_ende(j);
    }
    nj_obj_ende(j);
}

static int stufe_rang(const char *s)
{
    if (strcmp(s, "stoerung") == 0) return 0;
    if (strcmp(s, "warnung") == 0) return 1;
    if (strcmp(s, "hinweis") == 0) return 2;
    return 3;
}

// Alle Meldungen nach Rang (Störung, Warnung, Hinweis), wie im Zustand unter „meldungen“; nutzt auch n_dwin.c
void nk_meldungen_json(n_kern_t *k, n_json_t *j)
{
    nj_arr(j);
    for (int rang = 0; rang <= 3; rang++) {
        if (rang <= 2) ndg_meldungen_json(k, j, rang);
        for (int i = 0; i < k->l.n_meldungen; i++) {
            const nl_meldung_t *m = &k->l.meldungen[i];
            if (stufe_rang(m->stufe) != rang) continue;
            nj_obj(j);
            nj_ks(j, "id", m->id);
            nj_ks(j, "stufe", m->stufe);
            nj_ks(j, "text", m->text);
            nj_ki(j, "seit_ms", m->seit_ms);
            nj_obj_ende(j);
        }
        if (rang == 1) nau_meldungen_json(k, j, 1);
        if (rang == 2 && !k->sperre) k->sperre_seit_ms = N_KEINE;
        if (rang == 2 && k->sperre) {
            // Beginn merken: eine mitlaufende Zeit macht den Zustand in jedem Takt neu, er ginge alle 200 ms hinaus
            if (k->sperre_seit_ms == N_KEINE) k->sperre_seit_ms = k->ms;
            nj_obj(j);
            nj_ks(j, "id", "sperre");
            nj_ks(j, "stufe", "hinweis");
            nj_ks(j, "text", "Bedienung aus der Ferne gesperrt");
            nj_ki(j, "seit_ms", k->sperre_seit_ms);
            nj_obj_ende(j);
        }
        if (rang == 2) nau_meldungen_json(k, j, 2);
        for (nwk_waage_t w = NWK_TASSE; rang == 2 && w < NWK_WAAGEN; w++) {
            if (!n_waage_akku_warnung(k, w)) continue;
            nj_obj(j);
            nj_ks(j, "id", w == NWK_TASSE ? "waage_akku_tasse" : "waage_akku");
            nj_ks(j, "stufe", "hinweis");
            nj_ks(j, "text", w == NWK_TASSE ? "Waage unter der Tasse: Akku fast leer" : "Waage für den Siebträger: Akku fast leer");
            nj_ki(j, "seit_ms", k->akku_seit_ms[w]);
            nj_obj_ende(j);
        }
    }
    nj_arr_ende(j);
}

static uint32_t fnv(uint32_t h, const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        h ^= (uint8_t)s[i];
        h *= 16777619u;
    }
    return h;
}

void n_kern_zustand(n_kern_t *k, const char *quelle, n_json_t *j)
{
    char zeit[40];
    nz_iso_zone(k->ms, zeit, sizeof zeit);
    int64_t lr = k->roh.letzter_rahmen_ms;
    nj_obj(j);
    nj_ki(j, "link", k->v.link_version);
    nj_key(j, "vertrag");
    nj_obj(j);
    nj_ks(j, "stand", k->v.stand);
    nj_ks(j, "art", k->v.art);
    nj_obj_ende(j);
    nj_ki(j, "ms", k->ms);
    nj_ks(j, "zeit", zeit);
    nj_ks(j, "stufe", k->stufe);
    nj_key(j, "verbindung");
    nj_obj(j);
    nj_ks(j, "maschine", k->verbindung);
    nj_kms(j, "alter_ms", lr == N_KEINE ? -1 : (k->ms - lr < 0 ? 0 : k->ms - lr));
    nj_ks(j, "quelle", k->rg ? "regel" : "leitung");
    nj_kb(j, "senden", !k->pf.ohne_senden);
    nj_key(j, "rahmen_s");
    nj_rund(j, rate_m_d(k), 1);
    nj_ki(j, "crc_fehler", (int64_t)k->kanal[0].crc_fehler + k->kanal[1].crc_fehler);
    nj_obj_ende(j);
    nj_key(j, "werte");
    nk_werte_json(k, j);
    size_t a0 = j->n;
    nj_key(j, "laufend");
    na_laufend_json(k, k->ms, j);
    size_t a1 = j->n;
    nj_key(j, "meldungen");
    nk_meldungen_json(k, j);
    nj_key(j, "shot_ziel");   // ein neues Ziel geht wie eine Meldung sofort hinaus (Signatur unten), auch im Bezug
    nl_ziel_json(k, j);
    nj_ks(j, "sprache", nspr_kuerzel(nspr_sprache(k->rg)));   // eine Sprache für beide Displays und die App
    if (k->sprache) nj_ks(j, "sprache_display", nspr_lage_text(nspr_lage(k->sprache, NULL)));
    size_t a2 = j->n;
    if (k->v.matter) {
        nj_key(j, "matter");
        nm_kurz_json(k, j);
    }
    nj_key(j, "absichten");
    na_sicht_json(k, quelle, j);
    if (k->rg) {
        nj_key(j, "regel");
        nrk_json(k, j);
    }
    nj_obj_ende(j);
    if (j == &k->zustand_web && !j->fehler) {
        const char *z = nk_zustand_text(k);
        uint32_t h = fnv(2166136261u, z ? z : "-", z ? strlen(z) : 1);
        h = fnv(h, j->p + a0, a2 - a0);
        (void)a1;
        if (h != k->signatur) {
            k->signatur = h;
            k->letzter_push_ms = INT64_MIN;  // sofort schicken
        }
    }
}

static void zustand_bauen(n_kern_t *k)
{
    nj_leeren(&k->zustand_web);
    n_kern_zustand(k, "web", &k->zustand_web);
}

const char *n_kern_zustand_web(n_kern_t *k)
{
    return k->zustand_web.fehler ? "{}" : k->zustand_web.p;
}

bool n_kern_flashmodus(const n_kern_t *k) { return k && nmi_update(k->mini); }

bool n_kern_push_faellig(n_kern_t *k, int64_t jetzt_ms)
{
    if (n_kern_flashmodus(k)) return false;   // Das Senden reißt Lücken in die Pakete des kleinen Displays. Gleich danach geht der Stand hinaus
    if (k->letzter_push_ms == INT64_MIN || jetzt_ms - k->letzter_push_ms >= 500) {
        k->letzter_push_ms = jetzt_ms;
        return true;
    }
    return false;
}

void nk_neu_bauen(n_kern_t *k)
{
    zustand_bauen(k);
}

bool n_kern_neustart_angefordert(n_kern_t *k)
{
    bool n = k->neustart;
    k->neustart = false;
    return n;
}

// ------------------------------------------------------------------ Matter (Plattform → Kern)
void n_kern_matter_kopplungsdaten(n_kern_t *k, uint16_t diskriminator, uint32_t passcode)
{
    k->diskriminator = diskriminator;
    k->passcode = passcode;
    k->kopplungsdaten = true;
}

void n_kern_matter_codes_frei(n_kern_t *k, bool frei)
{
    k->codes_frei = frei;
}

void n_kern_matter_lage(n_kern_t *k, const n_controller_t *c, int anzahl)
{
    if (anzahl > N_MAX_CONTROLLER) anzahl = N_MAX_CONTROLLER;
    if (anzahl < 0) anzahl = 0;
    if (anzahl) memcpy(k->controller, c, sizeof(n_controller_t) * (size_t)anzahl);
    k->n_controller = (uint8_t)anzahl;
}

void n_kern_wlan_oeffnen(n_kern_t *k)
{
    if (k && k->pf.wlan_oeffnen) k->pf.wlan_oeffnen(k->pf.ctx);
}

bool n_kern_wlan_schluessel(n_kern_t *k, char *puffer, size_t n)
{
    if (!puffer || !n) return false;
    puffer[0] = 0;
    return k && k->pf.wlan_schluessel && k->pf.wlan_schluessel(k->pf.ctx, puffer, n);
}
