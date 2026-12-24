// Prüfstand am Mac: steuert den Kern von N über Befehlszeilen auf stdin und schreibt die Ergebnisse
// nach stdout. test/vergleich.py rechnet dieselben Schritte im Python-Simulator und vergleicht.
// Bytes laufen durch denselben Byte-Parser wie auf dem Gerät (main/leitung.c).
//
//   V <pfad> <start_ms> <stufe>     Vertrag laden, Kern anlegen          → "V ok" | "V fehler <text>"
//   E <json>                        Einstellungen laden (wie aus dem NVS) → "E ok"
//   G                               zuletzt gespeicherte Einstellungen   → "G <json>"
//   B <r> <ms> <hex…>               Bytes der Richtung r (0 = M→D, 1 = D→M) in den Byte-Parser
//   S <ms> <verbindung|->           ein Schritt, Verbindung vorgegeben   → "Z <zustand_web>"
//   A <quelle> <methode> <pfad> <query|-> <körper|->   REST           → "R <status> <json>"
//   X <endpunkt> <0|1>              Matter-Befehl eines Controllers      → "X <status> <grund>"
//   M <diskriminator> <passcode>    Kopplungscodes                        → "M <manuell|-> <qr|->"
//   P <hex…>                        ein Rahmen allein zerlegen            → "P <gueltig> <crc> <adr> <wörter…>"
//   K                               Zähler beider Kanäle                  → "K <rahmen> <crc_ok> <crc_fehler> <brüche> …"
//   F <bytes>                       Flash für Daten über Neustarts (bleibt über V hinweg)  → "F ok"
//   D                               Daten jetzt sichern (n_kern_daten_sichern)             → "D ok"
//   T <bytes>                       Stromausfall: nach so vielen Bytes schreibt der Flash nichts mehr (bis V) → "T ok"
//   C <versatz> <hex…>              Bytes im Flash überschreiben (Müll, Bitfehler)         → "C ok"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "n_dgus.h"
#include "n_kern.h"

static n_kern_t *kern;
static dgus_parser_t parser[2];
static int64_t takt_ms;
static char *vertrag_text;

static void aus_parser(void *ctx, dgus_art_t art, const uint8_t *d, uint16_t n)
{
    n_richtung_t r = (n_richtung_t)(intptr_t)ctx;
    if (art == DGUS_ART_RAHMEN) n_kern_rahmen(kern, r, d, n, takt_ms);
    else if (art == DGUS_ART_ROH) n_kern_roh_bytes(kern, r, n);
    else n_kern_bruch(kern, r);
}

// Flash wie NOR: löschen setzt 0xFF, schreiben kann nur Bits löschen. Bleibt über V (Neustart) erhalten.
static uint8_t *flash;
static uint32_t flash_groesse;
static long flash_rest = -1;       // T: Bytes bis zum „Stromausfall“, -1 = unbegrenzt
static bool fl_lesen(void *ctx, uint32_t a, void *d, uint32_t n)
{
    (void)ctx;
    if (a + n > flash_groesse) return false;
    memcpy(d, flash + a, n);
    return true;
}
static bool fl_schreiben(void *ctx, uint32_t a, const void *d, uint32_t n)
{
    (void)ctx;
    if (a + n > flash_groesse) return false;
    uint32_t m = n;
    if (flash_rest >= 0 && (long)m > flash_rest) m = (uint32_t)flash_rest;
    for (uint32_t i = 0; i < m; i++) flash[a + i] &= ((const uint8_t *)d)[i];
    if (flash_rest >= 0) flash_rest -= m;
    return m == n;
}
static bool fl_loeschen(void *ctx, uint32_t a)
{
    (void)ctx;
    if (a % 4096 || a + 4096 > flash_groesse || flash_rest == 0) return false;
    memset(flash + a, 0xFF, 4096);
    return true;
}

static char gespeichert[8192];   // zuletzt gespeicherte Einstellungen (Befehl G)
static void speichern(void *ctx, const char *json)
{
    (void)ctx;
    snprintf(gespeichert, sizeof gespeichert, "%s", json);
}
static int zuruecksetzen(void *ctx) { (void)ctx; return 0; }
static void system_info(void *ctx, n_system_info_t *i)
{
    (void)ctx;
    memset(i, 0, sizeof *i);
    i->fw = "pruefstand";
    i->heap_frei = i->psram_frei = -1;
    i->ntp_letzte_ms = N_KEINE;
}

static size_t hex_lesen(char *s, uint8_t *b, size_t max)
{
    size_t n = 0;
    for (char *t = strtok(s, " \t\n"); t && n < max; t = strtok(NULL, " \t\n")) b[n++] = (uint8_t)strtoul(t, NULL, 16);
    return n;
}

static char *datei_lesen(const char *pfad, size_t *len)
{
    FILE *f = fopen(pfad, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *p = malloc((size_t)n + 1);
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) { free(p); p = NULL; }
    fclose(f);
    if (p) { p[n] = 0; *len = (size_t)n; }
    return p;
}

static void zeile(char *z)
{
    static uint8_t b[4096];
    char *rest = NULL;
    char *cmd = strtok_r(z, " \n", &rest);
    if (!cmd) return;
    if (!strcmp(cmd, "V")) {
        char *pfad = strtok_r(NULL, " \n", &rest), *start = strtok_r(NULL, " \n", &rest);
        char *stufe = strtok_r(NULL, " \n", &rest);
        size_t len = 0;
        flash_rest = -1;              // neuer Start (V ein zweites Mal = Neustart von N): Strom wieder da
        n_kern_frei(kern);
        kern = NULL;
        free(vertrag_text);
        vertrag_text = datei_lesen(pfad, &len);
        static n_plattform_t pf;
        pf.einstellungen_speichern = speichern;
        pf.matter_zuruecksetzen = zuruecksetzen;
        pf.system_info = system_info;
        pf.speicher_groesse = flash_groesse;
        pf.speicher_lesen = fl_lesen;
        pf.speicher_schreiben = fl_schreiben;
        pf.speicher_loeschen = fl_loeschen;
        char f[200] = "";
        kern = vertrag_text ? n_kern_neu(vertrag_text, len, stufe, &pf, strtoll(start, NULL, 10), f, sizeof f) : NULL;
        for (int r = 0; r < 2; r++) dgus_parser_init(&parser[r], aus_parser, (void *)(intptr_t)r);
        if (kern) printf("V ok\n");
        else printf("V fehler %s\n", vertrag_text ? f : "Datei fehlt");
    } else if (!strcmp(cmd, "E")) {   // Einstellungen laden (JSON wie im NVS) → "E ok"
        n_kern_einstellungen_laden(kern, rest);
        printf("E ok\n");
    } else if (!strcmp(cmd, "G")) {   // zuletzt gespeicherte Einstellungen → "G <json>" (eine Zeile)
        for (char *q = gespeichert; *q; q++)
            if (*q == '\n' || *q == '\r') *q = ' ';
        printf("G %s\n", gespeichert[0] ? gespeichert : "{}");
    } else if (!strcmp(cmd, "B")) {
        int r = atoi(strtok_r(NULL, " \n", &rest));
        takt_ms = strtoll(strtok_r(NULL, " \n", &rest), NULL, 10);
        size_t n = hex_lesen(rest, b, sizeof b);
        for (size_t i = 0; i < n; i++) dgus_parser_rein(&parser[r], b[i], (uint32_t)(takt_ms * 1000));
        dgus_parser_ruhe(&parser[r], (uint32_t)(takt_ms * 1000) + 100000, 3000);   // Rahmenende wie nach einer Pause
    } else if (!strcmp(cmd, "S")) {
        int64_t ms = strtoll(strtok_r(NULL, " \n", &rest), NULL, 10);
        char *vb = strtok_r(NULL, " \n", &rest);
        n_kern_verbindung_vorgeben(kern, strcmp(vb, "-") ? vb : NULL);
        n_kern_schritt(kern, ms);
        printf("Z %s\n", n_kern_zustand_web(kern));
    } else if (!strcmp(cmd, "A")) {
        char *quelle = strtok_r(NULL, " \n", &rest), *methode = strtok_r(NULL, " \n", &rest);
        char *pfad = strtok_r(NULL, " \n", &rest), *query = strtok_r(NULL, " \n", &rest);
        char *koerper = rest;
        size_t kl = strlen(koerper);
        while (kl && (koerper[kl - 1] == '\n')) koerper[--kl] = 0;
        n_json_t j;
        nj_init(&j, 1024);
        int st = n_kern_api(kern, methode, pfad, strcmp(query, "-") ? query : NULL, strcmp(koerper, "-") ? koerper : NULL,
                            strcmp(koerper, "-") ? kl : 0, quelle, &j);
        for (char *q = j.p; *q; q++)
            if (*q == '\n' || *q == '\r') *q = ' ';   // Vertrag kommt mit Zeilen (JSON erlaubt das)
        printf("R %d %s\n", st, j.p);
        nj_frei(&j);
    } else if (!strcmp(cmd, "U")) {   // unerwarteter Neustart wie nach einem Absturz (sicherer Modus, §11.3)
        int64_t ms = strtoll(strtok_r(NULL, " \n", &rest), NULL, 10);
        printf("U %d\n", n_kern_bootschutz_start(kern, ms, true, "Prüfstand") ? 1 : 0);
    } else if (!strcmp(cmd, "X")) {
        int e = atoi(strtok_r(NULL, " \n", &rest));
        int an = atoi(strtok_r(NULL, " \n", &rest));
        char grund[300] = "";
        int st = n_kern_matter_befehl(kern, e, an != 0, grund, sizeof grund);
        printf("X %d %s\n", st, grund);
    } else if (!strcmp(cmd, "M")) {
        unsigned d = (unsigned)strtoul(strtok_r(NULL, " \n", &rest), NULL, 10);
        unsigned long p = strtoul(strtok_r(NULL, " \n", &rest), NULL, 10);
        char manuell[12], qr[40];
        bool ok1 = nm_manueller_code((uint16_t)d, (uint32_t)p, manuell);
        bool ok2 = nm_qr_nutzlast(0xFFF1, 0x8000, (uint16_t)d, (uint32_t)p, 2, qr, sizeof qr);
        printf("M %s %s\n", ok1 ? manuell : "-", ok2 ? qr : "-");
    } else if (!strcmp(cmd, "P")) {
        size_t n = hex_lesen(rest, b, sizeof b);
        dgus_rahmen_t r = dgus_zerlegen(b, (uint16_t)n, false, 2);
        uint16_t adr = 0, anzahl = dgus_vp_bereich(&r, &adr);
        printf("P %d %d %04X", r.gueltig, r.crc, adr);
        uint16_t off = r.cmd == 0x83 ? 3 : 2;
        for (uint16_t i = 0; i < anzahl; i++) printf(" %04X", (unsigned)(r.d[off + 2 * i] << 8 | r.d[off + 2 * i + 1]));
        printf("\n");
    } else if (!strcmp(cmd, "F")) {
        flash_groesse = (uint32_t)strtoul(strtok_r(NULL, " \n", &rest), NULL, 10);
        free(flash);
        flash = malloc(flash_groesse ? flash_groesse : 1);
        memset(flash, 0xFF, flash_groesse);
        printf("F ok\n");
    } else if (!strcmp(cmd, "D")) {
        n_kern_daten_sichern(kern);
        printf("D ok\n");
    } else if (!strcmp(cmd, "T")) {
        flash_rest = strtol(strtok_r(NULL, " \n", &rest), NULL, 10);
        printf("T ok\n");
    } else if (!strcmp(cmd, "C")) {
        uint32_t a = (uint32_t)strtoul(strtok_r(NULL, " \n", &rest), NULL, 10);
        size_t n = hex_lesen(rest, b, sizeof b);
        for (size_t i = 0; i < n && a + i < flash_groesse; i++) flash[a + i] = b[i];
        printf("C ok\n");
    } else if (!strcmp(cmd, "K")) {
        printf("K");
        n_json_t j;
        nj_init(&j, 4096);
        n_kern_api(kern, "GET", "/api/v1/system", NULL, NULL, 0, "web", &j);
        printf(" %s\n", j.p);
        nj_frei(&j);
    }
    fflush(stdout);
}

int main(void)
{
    static char z[1 << 16];
    while (fgets(z, sizeof z, stdin)) zeile(z);
    n_kern_frei(kern);
    free(vertrag_text);
    free(flash);
    return 0;
}
