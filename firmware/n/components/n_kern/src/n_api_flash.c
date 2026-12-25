// REST für die Software der Originalplatine und Ablage eines hochgeladenen Abbilds, siehe include/n_api_flash.h
#include "n_api_flash.h"
#include "n_display_roh.h"
#include "n_mini.h"

#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "n_intern.h"

// ------------------------------------------------------------------ Ablage
#define NFA_KENNUNG 0x3141464Eu        // "NFA1"

typedef struct {
    uint32_t kennung, folge, laenge, daten_crc;
    char name[NFA_NAME_MAX];
    uint32_t kopf_crc;                 // über alles davor
} nfa_kopf_t;

static uint32_t kopf_crc(const nfa_kopf_t *k) { return rr_crc32(0, (const uint8_t *)k, offsetof(nfa_kopf_t, kopf_crc)); }

static bool flash_crc(const nfa_flash_t *f, uint32_t ab, uint32_t n, uint32_t *crc)
{
    uint8_t b[256];
    *crc = 0;
    for (uint32_t i = 0; i < n; i += sizeof b) {
        const uint32_t teil = n - i < sizeof b ? n - i : (uint32_t)sizeof b;
        if (!f->lesen(f->ctx, ab + i, b, teil)) return false;
        *crc = rr_crc32(*crc, b, teil);
    }
    return true;
}

// Gültige Bank mit der höchsten Folge, -1 = keine
static int gilt(const nfa_flash_t *f, nfa_kopf_t *k)
{
    int beste = -1;
    if (!f || f->groesse < NFA_GROESSE) return -1;
    for (int i = 0; i < 2; i++) {
        nfa_kopf_t x;
        uint32_t crc;
        if (!f->lesen(f->ctx, (uint32_t)i * NFA_BANK, &x, sizeof x) || x.kennung != NFA_KENNUNG || x.kopf_crc != kopf_crc(&x) ||
            !x.laenge || x.laenge > NLA_ABBILD_MAX || (beste >= 0 && x.folge <= k->folge) ||
            !flash_crc(f, (uint32_t)i * NFA_BANK + NFA_SEKTOR, x.laenge, &crc) || crc != x.daten_crc)
            continue;
        *k = x;
        beste = i;
    }
    return beste;
}

bool nfa_laden(const nfa_flash_t *f, uint8_t *d, uint32_t *n, char name[NFA_NAME_MAX])
{
    nfa_kopf_t k;
    *n = 0;
    name[0] = 0;
    if (!f || f->groesse < NFA_GROESSE) return false;
    const int b = gilt(f, &k);
    if (b < 0) return true;                       // nichts abgelegt
    if (!f->lesen(f->ctx, (uint32_t)b * NFA_BANK + NFA_SEKTOR, d, k.laenge)) return false;
    *n = k.laenge;
    memcpy(name, k.name, NFA_NAME_MAX);
    name[NFA_NAME_MAX - 1] = 0;
    return true;
}

bool nfa_ablegen(const nfa_flash_t *f, const uint8_t *d, uint32_t n, const char *name)
{
    if (!f || f->groesse < NFA_GROESSE || !n || n > NLA_ABBILD_MAX) return false;
    nfa_kopf_t alt, neu, da;
    const int b = gilt(f, &alt);
    const uint32_t bank = b == 0 ? NFA_BANK : 0;
    memset(&neu, 0, sizeof neu);
    neu.kennung = NFA_KENNUNG;
    neu.folge = b < 0 ? 1 : alt.folge + 1;
    neu.laenge = n;
    neu.daten_crc = rr_crc32(0, d, n);
    snprintf(neu.name, sizeof neu.name, "%s", name);
    neu.kopf_crc = kopf_crc(&neu);
    for (uint32_t v = 0; v < NFA_SEKTOR + n; v += NFA_SEKTOR)       // der Kopf zuerst: Ab hier gilt diese Bank nicht
        if (!f->loeschen(f->ctx, bank + v)) return false;
    uint32_t crc;
    if (!f->schreiben(f->ctx, bank + NFA_SEKTOR, d, n) || !flash_crc(f, bank + NFA_SEKTOR, n, &crc) || crc != neu.daten_crc)
        return false;
    return f->schreiben(f->ctx, bank, &neu, sizeof neu) && f->lesen(f->ctx, bank, &da, sizeof da) && !memcmp(&da, &neu, sizeof da);
}

// ------------------------------------------------------------------ Kern
static int fehler(n_json_t *aus, int status, const char *text, const char *code)
{
    nj_leeren(aus);
    nj_obj(aus);
    nj_ks(aus, "fehler", text);
    nj_ks(aus, "code", code);
    nj_obj_ende(aus);
    return status;
}

static bool cnp_laeuft(const n_flash_t *f) { return f->cnp.laeuft && f->cnp.laeuft(f->cnp.ctx); }

bool n_flash_belegt(const n_flash_t *f) { return f && ((f->lader && nla_laeuft(f->lader)) || cnp_laeuft(f)); }

const char *n_kern_belegt(const n_kern_t *k)
{
    if (!k) return NULL;
    if (n_flash_belegt(k->fl)) return N_FLASH_BELEGT_GRUND;
    if (ndp_laeuft(k->display_roh)) return N_ROH_BELEGT_GRUND;
    return nmi_update(k->mini) ? N_MINI_BELEGT_GRUND : NULL;
}

// wunsch_da folgt dem Speicher: Ließ er sich nicht löschen, versucht es das nächste Ende noch einmal
static bool wunsch(n_flash_t *f, const nfl_wunsch_t *w)
{
    if (!f->wunsch_schreiben || (!w && !f->wunsch_da)) return true;
    if (!f->wunsch_schreiben(f->wunsch_ctx, w)) return false;
    f->wunsch_da = w != NULL;
    return true;
}

static void lauf_ende(void *ctx, bool ok, const char *text)
{
    n_flash_t *f = (n_flash_t *)ctx;
    wunsch(f, NULL);
    f->letztes_da = true;
    f->letztes_ok = ok;
    f->letztes_ms = f->k->ms;
    snprintf(f->letztes_text, sizeof f->letztes_text, "%s", text);
    char t[128];
    snprintf(t, sizeof t, "Update der Hauptplatine: %s", text);
    nk_journal(f->k, "platine", t);
}

void n_flash_anbinden(n_kern_t *k, n_flash_t *f)
{
    f->k = k;
    k->fl = f;
    if (f->lader) {
        f->lader->ende = lauf_ende;
        f->lader->ende_ctx = f;
    }
}

bool n_flash_cnp_am_zug(const n_kern_t *k) { return k->fl && cnp_laeuft(k->fl); }

static void kopf_json(n_json_t *j, uint16_t version, uint32_t crc)
{
    char t[16];
    snprintf(t, sizeof t, "%u.%u", version >> 8, version & 0xFF);
    nj_ks(j, "version", t);
    snprintf(t, sizeof t, "%08X", (unsigned)crc);
    nj_ks(j, "crc", t);
}

// Was gerade auf dem Chip steht, soweit mitgehört. false = unbekannt oder leer
static bool laufend(const n_flash_t *f, uint16_t *version, uint32_t *crc)
{
    const nla_t *l = f->lader;
    if (!l) return false;
    switch (nla_modus(l)) {
    case NLA_M_PROGRAMM:
        *version = l->hallo.fw_version;
        *crc = l->hallo.bild_crc;
        return l->hallo_da;
    case NLA_M_LADER:
        *version = l->lader.prog_version;
        *crc = l->lader.prog_crc;
        return l->lader.zustand == RR_LZ_GUELTIG;
    default: return false;
    }
}

bool n_flash_neuer(const n_kern_t *k)
{
    const n_flash_t *f = k->fl;
    uint16_t v = 0;
    uint32_t crc = 0;
    return f && f->lader && f->eingebaut.d && laufend(f, &v, &crc) && f->eingebaut.version > v;
}

// Alles, was unabhängig von der Datei gegen ein Update spricht
static const char *hindernis(const n_kern_t *k)
{
    const n_flash_t *f = k->fl;
    if (!f->lader) return "Die Platine hängt nicht an CN4";
    if (k->pf.ohne_senden) return NA_SENDEN_GRUND;
    if (cnp_laeuft(f)) return "Über CNP läuft gerade etwas";
    if (nla_laeuft(f->lader)) return "Es läuft schon ein Update";
    if (f->legt_ab) return "Eine Datei wird gerade gespeichert";
    const char *belegt = n_kern_belegt(k);   // Roh-Modus und kleines Display, das Update über CN4 ist oben
    if (belegt) return belegt;
    return nla_sperre(f->lader);
}

static void abbild_json(const n_flash_t *f, const nla_abbild_t *a, bool datei, n_json_t *j)
{
    nj_key(j, datei ? "datei" : "mitgeliefert");
    if (!a->d) {
        nj_null(j);
        return;
    }
    nj_obj(j);
    if (datei) nj_ks(j, "name", f->datei_name);
    kopf_json(j, a->version, a->crc);
    if (datei) {
        nj_ki(j, "bytes", a->n);
    } else {
        uint16_t v;
        uint32_t crc;
        bool neuer = f->lader && nla_modus(f->lader) == NLA_M_LADER && f->lader->lader.zustand != RR_LZ_GUELTIG;
        if (laufend(f, &v, &crc)) neuer = a->version >= v && a->crc != crc;
        nj_kb(j, "neuer", neuer);
    }
    nj_obj_ende(j);
}

static void update_lauf_json(const nla_t *l, n_json_t *j)
{
    static const char *const SCHRITT[] = {NULL, "vorbereiten", "einstieg", "loeschen", "schreiben", "pruefen", "starten", "fertig", "fehler"};
    nj_obj(j);
    nj_ks(j, "art", "update");
    nj_ks(j, "schritt", SCHRITT[l->schritt]);
    nj_ki(j, "prozent", nla_prozent(l));
    nj_ks(j, "text", nla_text(l));
    nj_ks(j, "fehler", nla_fehler(l));
    nj_ki(j, "seit_s", nla_seit_ms(l) / 1000);
    nj_kb(j, "einschalten", nla_wartet(l));
    nj_obj_ende(j);
}

// „lauf“ und „letztes“ teilen sich CN4 und CNP: Was läuft, geht vor, sonst das jüngere Ergebnis
static void laeufe_json(const n_flash_t *f, n_json_t *j)
{
    const nla_t *l = f->lader;
    const bool meiner_laeuft = l && nla_laeuft(l);
    n_json_t cnp;
    nj_init(&cnp, 256);
    const bool cnp_juenger = !meiner_laeuft && f->cnp.letztes_json &&
                             f->cnp.letztes_json(f->cnp.ctx, &cnp, f->letztes_da ? f->letztes_ms : 0);
    n_json_t lauf;
    nj_init(&lauf, 256);
    const bool meiner_da = l && l->schritt != NLA_RUHE;
    const bool cnp_lauf = !meiner_laeuft && (cnp_laeuft(f) || cnp_juenger || !meiner_da) && f->cnp.lauf_json &&
                          f->cnp.lauf_json(f->cnp.ctx, &lauf);
    nj_key(j, "lauf");
    if (cnp_lauf) nj_roh(j, lauf.p);
    else if (meiner_da) update_lauf_json(l, j);
    else nj_null(j);
    nj_key(j, "letztes");
    if (cnp_juenger) {
        nj_roh(j, cnp.p);
    } else if (f->letztes_da) {
        nj_obj(j);
        nj_ks(j, "art", "update");
        nj_kb(j, "ok", f->letztes_ok);
        nj_ki(j, "zeit", f->letztes_ms / 1000);
        nj_ks(j, "text", f->letztes_text);
        nj_obj_ende(j);
    } else {
        nj_null(j);
    }
    nj_frei(&lauf);
    nj_frei(&cnp);
}

static void software_json(const n_kern_t *k, n_json_t *j)
{
    static const char *const MODUS[] = {"unbekannt", "programm", "lader", "original"};
    const n_flash_t *f = k->fl;
    const nla_t *l = f->lader;
    const nla_modus_t m = l ? nla_modus(l) : NLA_M_UNBEKANNT;
    uint16_t v;
    uint32_t crc;
    nj_obj(j);
    nj_key(j, "geraet");
    if (m == NLA_M_LADER) nj_int(j, RR_G_ORIGINALPLATINE);       // nur sie hat den Lader
    else if (m == NLA_M_PROGRAMM && l->hallo_da) nj_int(j, l->hallo.geraet);
    else nj_null(j);
    nj_kb(j, "verbunden", m != NLA_M_UNBEKANNT);
    nj_ks(j, "modus", MODUS[m]);
    nj_key(j, "laeuft");
    if (laufend(f, &v, &crc)) {
        nj_obj(j);
        kopf_json(j, v, crc);
        nj_key(j, "lader");
        if (l->lader_version) nj_int(j, l->lader_version);
        else nj_null(j);
        nj_obj_ende(j);
    } else {
        nj_null(j);
    }
    abbild_json(f, &f->eingebaut, false, j);
    abbild_json(f, &f->datei, true, j);
    laeufe_json(f, j);
    const char *g = hindernis(k);
    if (!g && !f->eingebaut.d && !f->datei.d) g = "Es gibt keine Datei zum Aufspielen";
    nj_key(j, "update");
    nj_obj(j);
    nj_kb(j, "moeglich", !g);
    nj_ks(j, "grund", g);
    nj_obj_ende(j);
    nj_key(j, "cnp");
    if (f->cnp.json) {
        f->cnp.json(f->cnp.ctx, j);
    } else {
        nj_obj(j);
        nj_kb(j, "eingebaut", false);
        nj_kb(j, "moeglich", false);
        nj_ks(j, "grund", "Dieses Board hat keinen Anschluss an CNP");
        nj_obj_ende(j);
    }
    nj_obj_ende(j);
}

static int ja(n_json_t *aus, const char *was, int status)
{
    nj_obj(aus);
    nj_kb(aus, was, true);
    nj_obj_ende(aus);
    return status;
}

static int aktualisieren(n_kern_t *k, const cJSON *b, n_json_t *aus)
{
    n_flash_t *f = k->fl;
    const cJSON *q = cJSON_IsObject(b) ? cJSON_GetObjectItemCaseSensitive(b, "quelle") : NULL;
    const nla_abbild_t *a = NULL;
    if (cJSON_IsString(q) && strcmp(q->valuestring, "mitgeliefert") == 0) a = &f->eingebaut;
    else if (cJSON_IsString(q) && strcmp(q->valuestring, "datei") == 0) a = &f->datei;
    if (!a) return fehler(aus, 400, "quelle: mitgeliefert oder datei", "quelle");
    const char *g = hindernis(k);
    if (g) return fehler(aus, 409, g, "nicht_moeglich");
    if (!a->d) return fehler(aus, 409, "Es gibt keine Datei zum Aufspielen", "kein_abbild");
    g = nla_starten(f->lader, a);
    if (g) return fehler(aus, 409, g, "nicht_moeglich");
    if (!nla_wartet(f->lader)) wunsch(f, NULL);
    else if (!wunsch(f, &(nfl_wunsch_t){.crc = a->crc})) {   // Nach dem Ausschalten wüsste er nichts mehr davon
        nla_abbrechen(f->lader);
        return fehler(aus, 500, "Der ESP kann sich den Auftrag nicht merken", "speicher");
    }
    nk_journal(k, "platine", "Update der Hauptplatine gestartet");
    return ja(aus, "gestartet", 200);      // nicht 202: Das hieße für web.c „auf den Regelrechner warten“
}

void n_flash_fortsetzen(n_kern_t *k)
{
    n_flash_t *f = k->fl;
    nfl_wunsch_t w;
    if (!f || !f->wunsch_lesen || !f->wunsch_lesen(f->wunsch_ctx, &w)) return;
    f->wunsch_da = true;
    const nla_abbild_t *a = f->datei.d && f->datei.crc == w.crc ? &f->datei : f->eingebaut.d && f->eingebaut.crc == w.crc ? &f->eingebaut : NULL;
    const char *g = w.starts >= NFL_WUNSCH_STARTS ? "Dreimal eingeschaltet, der Lader hat sich nie gemeldet"
                    : !a                          ? "Im ESP liegt jetzt eine andere Software"
                    : k->bs_aktiv                 ? "Der ESP läuft im sicheren Modus"
                                                  : hindernis(k);
    w.starts++;                            // vor dem Lauf: Stürzt er dabei ab, zählt dieser Start mit
    if (!g && !wunsch(f, &w)) g = "Der ESP kann sich den Auftrag nicht merken";
    if (!g) g = nla_starten(f->lader, a);
    if (g) lauf_ende(f, false, g);         // die Oberfläche hatte versprochen, dass es von selbst weitergeht
    else nk_journal(k, "platine", "Update der Hauptplatine wird nach dem Einschalten fortgesetzt");
}

static bool gesperrt(const n_kern_t *k, const char *quelle) { return k->sperre && strcmp(quelle, "lokal") != 0; }

int nfl_api(n_kern_t *k, const char *r, bool get, bool post, bool put, const char *quelle, const cJSON *b, n_json_t *aus)
{
    (void)put;
    if (strncmp(r, "platine/software", 16) != 0 || (r[16] != 0 && r[16] != '/')) return -1;
    const char *p = r[16] ? r + 17 : "";
    if (*p && strcmp(p, "aktualisieren") != 0 && strcmp(p, "abbrechen") != 0) return -1;
    if (!k->fl) return fehler(aus, 404, "keine Originalplatine", "keine_platine");
    if (!*p) {
        if (!get) return fehler(aus, 405, "Methode nicht erlaubt", "methode");
        software_json(k, aus);
        return 200;
    }
    if (!post) return fehler(aus, 405, "Methode nicht erlaubt", "methode");
    if (gesperrt(k, quelle)) return fehler(aus, 423, "gesperrt", "gesperrt");
    if (strcmp(p, "aktualisieren") == 0) return aktualisieren(k, b, aus);
    if (!k->fl->lader || !nla_abbrechen(k->fl->lader))
        return fehler(aus, 409, "Es läuft kein Update, das sich abbrechen lässt", "kein_update");
    nk_journal(k, "platine", "Update der Hauptplatine: Abbruch angefordert");
    return ja(aus, "abgebrochen", 200);
}

// ------------------------------------------------------------------ Hochladen
int n_flash_datei_vor(n_kern_t *k, const char *name, const uint8_t *d, size_t n, const char *quelle, n_json_t *aus)
{
    n_flash_t *f = k->fl;
    if (!f) return fehler(aus, 404, "keine Originalplatine", "keine_platine");
    if (gesperrt(k, quelle)) return fehler(aus, 423, "gesperrt", "gesperrt");
    if (k->bs_aktiv && strcmp(quelle, "lokal") != 0) return fehler(aus, 423, NA_SICHER_GRUND, "sicherer_modus");
    if (n_flash_belegt(f)) return fehler(aus, 409, "Während eines Updates geht kein Hochladen", "laeuft");
    if (f->legt_ab) return fehler(aus, 409, "Eine Datei wird gerade gespeichert", "laeuft");
    if (!f->ablage) return fehler(aus, 409, "Auf diesem ESP ist kein Platz für eine Datei. Einmal per USB neu aufspielen", "keine_ablage");
    bool ok = strlen(name) < NFA_NAME_MAX;
    for (const char *c = name; ok && *c; c++) ok = *c >= 0x20 && *c < 0x7F;
    if (!ok) return fehler(aus, 400, "Der Dateiname ist zu lang oder enthält Sonderzeichen", "name");
    nla_abbild_t a;
    const char *g = "";
    if (!nla_abbild_pruefen(d, n, &a, &g)) return fehler(aus, 400, g, "datei");
    f->legt_ab = true;
    return 0;
}

int n_flash_datei_nach(n_kern_t *k, const char *name, const uint8_t *d, size_t n, bool abgelegt, const uint8_t **frei, n_json_t *aus)
{
    n_flash_t *f = k->fl;
    nla_abbild_t a;
    const char *g = "";
    f->legt_ab = false;
    *frei = d;
    if (!abgelegt || !nla_abbild_pruefen(d, n, &a, &g))
        return fehler(aus, 500, "Die Datei ließ sich nicht speichern", "speichern");
    *frei = f->datei.d;
    f->datei = a;
    snprintf(f->datei_name, sizeof f->datei_name, "%s", *name ? name : "rocket_app.bin");
    nk_journal(k, "platine", "Datei für die Hauptplatine hochgeladen");
    nj_obj(aus);
    nj_ks(aus, "name", f->datei_name);
    kopf_json(aus, a.version, a.crc);
    nj_ki(aus, "bytes", a.n);
    nj_obj_ende(aus);
    return 200;
}
