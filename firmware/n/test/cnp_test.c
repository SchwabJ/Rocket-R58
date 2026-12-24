// Erstes Aufspielen über CNP: REST und Freigabe (n_cnp.c) und der ganze Lauf (components/n_cnp/n_cnp_lauf.c) am nachgebildeten Chip
// aus werkzeuge/bdm_schreiber/test. Aufruf: cnp_test [-1], -1 = beim ersten Fehler aufhören (cnp_gegenproben.py)
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "n_cnp.h"
#include "n_intern.h"
#include "pa32_modell.h"

static uint32_t crc32(const uint8_t *w, uint32_t n)
{
    uint32_t c = UINT32_MAX;
    while (n--) {
        c ^= *w++;
        for (int k = 0; k < 8; k++) c = c & 1u ? c >> 1 ^ 0xEDB88320u : c >> 1;
    }
    return ~c;
}
#include "bild.h"

static int fehler, pruefungen;
static bool nur_erster;
#define PRUEFE(x, ...)                                          \
    do {                                                        \
        pruefungen++;                                           \
        if (!(x)) {                                             \
            fehler++;                                           \
            printf("  FEHLER Zeile %d: %s  ", __LINE__, #x);    \
            printf("" __VA_ARGS__);                             \
            printf("\n");                                       \
            if (nur_erster) exit(1);                            \
        }                                                       \
    } while (0)

#define CHIP "1122334455667788"
static n_cnp_t C;
static n_kern_t *K;
static uint8_t datei[NC_DATEI], rocket[32768];
static jmp_buf weg;
static n_flash_t fl;
static bool belegt;
bool n_flash_belegt(const n_flash_t *f) { return f == &fl && belegt; }   // statt n_api_flash.c: das Update über CN4
static bool versorgt, nvs_kaputt;
static int geweckt, gemerkt;
static uint32_t starts;   // Flash-Befehle bis zum letzten Start des ESP
static char merk[NC_CHIP], probe[NC_CHIP];
static int64_t uhr = 5000;

static bool p_versorgt(void *x) { (void)x; return versorgt; }
static void p_anstossen(void *x) { (void)x; geweckt++; }
static int64_t p_uhr(void *x) { (void)x; return uhr; }
static void p_leer(void *x) { (void)x; }
static bool p_merken(void *x, const char *chip)
{
    (void)x;
    if (nvs_kaputt) return false;
    gemerkt++;
    if (chip) PRUEFE(B.starts == starts, "erst löschen, dann merken");
    snprintf(merk, sizeof merk, "%s", chip ? chip : "");
    return true;
}
static bool p_probe(void *x, const char *chip, int64_t zeit)
{
    (void)x;
    PRUEFE(zeit > 0);
    if (nvs_kaputt) return false;
    snprintf(probe, sizeof probe, "%s", chip ? chip : "");
    return true;
}
static void ausfall(bool strom) { longjmp(weg, strom ? 1 : 2); }

static void siegeln(void)
{
    uint16_t c = 0xFFFF;
    for (size_t i = NC_KOPF; i < NC_DATEI; i++) {
        c ^= (uint16_t)(datei[i] << 8);
        for (int k = 0; k < 8; k++) c = (uint16_t)(c & 0x8000 ? c << 1 ^ 0x1021 : c << 1);
    }
    datei[6] = (uint8_t)(c >> 8);
    datei[7] = (uint8_t)c;
}

// Der ESP startet: nur, was im NVS steht, ist noch da
static void esp_start(void)
{
    const nc_plattform_t pf = {.versorgt = p_versorgt, .anstossen = p_anstossen, .wanduhr_ms = p_uhr, .sperren = p_leer, .freigeben = p_leer,
                               .atmen = p_leer, .merken = p_merken, .probe_merken = p_probe};
    nc_abbild_t a;
    PRUEFE(nc_abbild_lesen(datei, sizeof datei, &a));
    n_cnp_neu(&C, &pf, &a, merk, probe);
    n_cnp_anbinden(K, &C);
    geweckt = 0;
    starts = B.starts;
}

static void einschalten(void)
{
    E.bruecke = true;
    sim_einschalten();
    E.bruecke = false;
}

static void anfang(void)
{
    sim_ausfall = ausfall;
    sim_grundwerte();
    E.loeschbar = E.schutz_loesbar = true;
    rocket_bauen(rocket);
    memcpy(sim_flash, rocket, sizeof rocket);
    memset(sim_eeprom, 0x55, sizeof sim_eeprom);
    merk[0] = 0;
    strcpy(probe, CHIP);
    versorgt = nvs_kaputt = false;
    gemerkt = 0;
    einschalten();
    esp_start();
}

static char antwort[2000];
static int api(const char *methode, const char *pfad, const char *koerper)
{
    n_json_t aus;
    nj_init(&aus, 256);
    cJSON *b = koerper ? cJSON_Parse(koerper) : NULL;
    const int s = nc_api(K, pfad, strcmp(methode, "GET") == 0, strcmp(methode, "POST") == 0, "web", b, &aus);
    cJSON_Delete(b);
    snprintf(antwort, sizeof antwort, "%s", aus.p);
    nj_frei(&aus);
    return s;
}
static bool steht(const char *t) { return strstr(antwort, t) != NULL; }
static bool stand(const char *t)
{
    PRUEFE(api("GET", "platine/cnp", NULL) == 200);
    return steht(t);
}
static void lauf(void) { uhr += 1500; nc_lauf(&C); uhr += 700; }
static bool ansehen(void)
{
    if (api("POST", "platine/cnp/ansehen", "{}") != 200) return false;
    lauf();
    return C.zustand == NC_FERTIG && C.da;
}
#define AUF(chip) "{\"chip\":\"" chip "\",\"bestaetigung\":\"ENDGÜLTIG LÖSCHEN\"}"
static int aufspielen(void)
{
    const int s = api("POST", "platine/cnp/aufspielen", AUF(CHIP));
    if (s == 200) lauf();
    return s;
}
static bool unberuehrt(void) { return memcmp(sim_flash, rocket, sizeof rocket) == 0 && B.starts == 0 && sim_eeprom[0] == 0x55; }
static bool richtig(void)
{
    sim_ruhe();
    return memcmp(sim_flash, datei + NC_KOPF, NC_FLASH) == 0 && memcmp(sim_eeprom, datei + NC_KOPF + NC_FLASH, NC_EEPROM) == 0 && sim_verstoesse() == 0;
}

static void fall_abbild(void)
{
    nc_abbild_t a;
    PRUEFE(nc_abbild_lesen(datei, sizeof datei, &a) && strcmp(a.version, "1.0") == 0 && strcmp(a.trimm_chip, "7788") == 0 && a.bild == datei + NC_KOPF);
    PRUEFE(!nc_abbild_lesen(NULL, 0, &a) && !nc_abbild_lesen(datei, sizeof datei - 1, &a) && !a.bild);
    for (size_t i = 0; i < 3; i++) {
        const size_t wo = (size_t[]){0, NC_KOPF + 1000, NC_DATEI - 1}[i];
        datei[wo] ^= 1;
        PRUEFE(!nc_abbild_lesen(datei, sizeof datei, &a) && !a.bild);
        datei[wo] ^= 1;
    }
}

static void fall_sperren(void)
{
    n_cnp_anbinden(K, NULL);
    PRUEFE(api("GET", "platine/cnp", NULL) == 404 && api("GET", "platine/cnpx", NULL) == -1 && api("GET", "platine", NULL) == -1);
    anfang();
    PRUEFE(stand("\"zustand\": \"leer\"") || steht("\"zustand\":\"leer\""), "%s", antwort);
    PRUEFE(api("POST", "platine/cnp", "{}") == 405 && api("GET", "platine/cnp/aufspielen", NULL) == 405 && api("POST", "platine/cnp/x", "{}") == 404);
    PRUEFE(aufspielen() == 409);  // nicht angesehen
    versorgt = true;
    PRUEFE(api("POST", "platine/cnp/ansehen", "{}") == 409 && aufspielen() == 409 && geweckt == 0);
    versorgt = false;
    belegt = true;
    PRUEFE(api("POST", "platine/cnp/ansehen", "{}") == 409 && steht("CN4") && geweckt == 0);
    belegt = false;
    PRUEFE(fl.cnp.ctx == &C && fl.cnp.json && fl.cnp.lauf_json && fl.cnp.letztes_json && !fl.cnp.laeuft(&C));
    K->sperre = true;
    PRUEFE(api("POST", "platine/cnp/ansehen", "{}") == 423 && api("POST", "platine/cnp/schutzprobe", "{}") == 423);
    K->sperre = false;
    PRUEFE(ansehen() && stand("rocket") && steht(CHIP) && steht("gut") && steht("\"FC\"") && B.schreibbefehle == 0, "%s", antwort);
    geweckt = 0;
    static const char *const falsch[] = {
        NULL, "{}", "{\"chip\":\"" CHIP "\"}", "{\"chip\":\"" CHIP "\",\"bestaetigung\":\"ja\"}", "{\"chip\":\"1122\",\"bestaetigung\":\"ENDGÜLTIG LÖSCHEN\"}"};
    for (size_t i = 0; i < sizeof falsch / sizeof falsch[0]; i++) PRUEFE(api("POST", "platine/cnp/aufspielen", falsch[i]) == 400, "%zu", i);
    PRUEFE(api("POST", "platine/cnp/aufspielen", AUF("1122334455667789")) == 409 && steht("anderer_chip"));
    memcpy(C.abbild.trimm_chip, "0000", 5);
    PRUEFE(aufspielen() == 409 && steht("taktabgleich"));
    C.abbild.trimm_chip[0] = 0;  // künstliches Abbild
    PRUEFE(aufspielen() == 409);
    memcpy(C.abbild.trimm_chip, "7788", 5);
    const uint8_t *b = C.abbild.bild;
    C.abbild.bild = NULL;
    PRUEFE(aufspielen() == 409 && steht("kein_abbild"));
    C.abbild.bild = b;
    C.ansicht.software = NC_SW_FREMD;
    PRUEFE(aufspielen() == 409 && steht("fremd"));
    PRUEFE(geweckt == 0 && unberuehrt());
}

static void fall_schutzprobe(void)
{
    anfang();
    probe[0] = 0;
    esp_start();
    PRUEFE(ansehen() && stand("\"offen\"") && aufspielen() == 409 && steht("schutzprobe") && geweckt == 1);
    static const char *const falsch[] = {"{}", "{\"chip\":\"" CHIP "\"}", "{\"chip\":\"" CHIP "\",\"ergebnis\":\"GUT\"}", "{\"chip\":\"12\",\"ergebnis\":\"GUT\",\"zeit\":1}",
                                         "{\"chip\":\"" CHIP "\",\"ergebnis\":\"GUT\",\"zeit\":0}"};
    for (size_t i = 0; i < sizeof falsch / sizeof falsch[0]; i++) PRUEFE(api("POST", "platine/cnp/schutzprobe", falsch[i]) == 400 && !probe[0], "%zu", i);
    PRUEFE(api("POST", "platine/cnp/schutzprobe", "{\"chip\":\"" CHIP "\",\"ergebnis\":\"FPROT_BLEIBT\",\"zeit\":1798040000}") == 409 && !probe[0]);
    PRUEFE(api("POST", "platine/cnp/schutzprobe", "{\"chip\":\"AA22334455667788\",\"ergebnis\":\"GUT\",\"zeit\":1798040000}") == 200);
    PRUEFE(stand("anderer_chip") && aufspielen() == 409);
    nvs_kaputt = true;
    PRUEFE(api("POST", "platine/cnp/schutzprobe", "{\"chip\":\"" CHIP "\",\"ergebnis\":\"GUT\",\"zeit\":1798040000}") == 500 && aufspielen() == 409);
    nvs_kaputt = false;
    PRUEFE(api("POST", "platine/cnp/schutzprobe", "{\"chip\":\"" CHIP "\",\"ergebnis\":\"GUT\",\"zeit\":1798040000}") == 200 && stand("\"gut\""));
    PRUEFE(strcmp(probe, CHIP) == 0);
    esp_start();  // über einen Neustart hinweg
    PRUEFE(stand("\"offen\"") && ansehen() && stand("\"gut\""));
    PRUEFE(api("POST", "platine/cnp/schutzprobe", "{\"chip\":\"" CHIP "\",\"ergebnis\":\"KEIN_ERGEBNIS\",\"zeit\":1798040000}") == 409);
    PRUEFE(!probe[0] && stand("\"offen\"") && aufspielen() == 409 && unberuehrt());

    // Zwischen Anfrage und Löschen: Es zählt der Chip, der dann wirklich dranhängt
    for (int i = 0; i < 4; i++) {
        anfang();
        PRUEFE(ansehen() && api("POST", "platine/cnp/aufspielen", AUF(CHIP)) == 200);
        if (i == 0) E.uuid[7] ^= 1;                      // umgesteckt
        if (i == 1) C.probe[15] ^= 1;
        if (i == 2) C.probe[0] = 0;
        if (i == 3) versorgt = true;
        lauf();
        PRUEFE(i != 0 || strstr(C.text, "anderer Chip"), "%s", C.text);
        PRUEFE(C.zustand == NC_FEHLER && unberuehrt() && !merk[0] && !C.da && C.letztes_da && !C.letztes_ok, "%d %s", i, C.text);
    }
}

static void fall_ablauf(void)
{
    anfang();
    PRUEFE(ansehen());
    const int64_t zeit = C.zeit_s;
    PRUEFE(aufspielen() == 200 && C.zustand == NC_FERTIG && richtig() && B.alles == 1, "%s", C.text);
    PRUEFE(gemerkt == 2 && !merk[0] && C.letztes_ok && C.zeit_s > zeit && !C.da && strstr(C.text, "1.0"));
    PRUEFE(aufspielen() == 409);  // erst wieder ansehen
    sim_ausschalten();
    einschalten();
    esp_start();
    PRUEFE(ansehen() && stand("eigene") && aufspielen() == 200 && richtig());
    PRUEFE(!strstr(C.text, "noch einmal"));
    // Der Vergleich am Ende scheiterte: Kopf und Resetvektor stehen, trotzdem ist der Chip nicht fertig
    strcpy(merk, CHIP);
    esp_start();
    PRUEFE(ansehen() && stand("unlesbar") && !stand("eigene") && steht("nicht fertig"), "%s", C.text);
    PRUEFE(aufspielen() == 200 && richtig() && !merk[0]);
    // Eine Zelle ohne Reserve: Der Inhalt stimmt, der Chip gleicht aber beim Lesen ein Bit aus
    anfang();
    E.korrigiert = 0x9000;
    PRUEFE(ansehen() && aufspielen() == 200 && C.zustand == NC_FERTIG && richtig() && strstr(C.text, "noch einmal aufspielen") && strstr(C.letztes_text, "ausgleichen"), "%s", C.text);
    // zu wenig Spannung: nichts verändert
    anfang();
    E.vdd = 2.75;
    PRUEFE(ansehen() && aufspielen() == 200 && C.zustand == NC_FEHLER && strstr(C.text, "Spannung") && strstr(C.text, "Nichts verändert") && unberuehrt() && !merk[0], "%s", C.text);
    // ebenso, aber ein früherer Lauf hatte schon gelöscht: Dann darf die Meldung nicht beruhigen
    anfang();
    E.vdd = 2.75;
    strcpy(merk, CHIP);
    esp_start();
    PRUEFE(ansehen() && aufspielen() == 200 && C.zustand == NC_FEHLER && strstr(C.text, "Spannung") && strstr(C.text, "noch kein vollständiges Programm") &&
               !strstr(C.text, "Nichts verändert") && strstr(C.text, "Brücke stecken") && merk[0], "%s", C.text);
    // Ein früherer Lauf löschte, jetzt lässt sich der Schutz nicht aufheben: Nur Aus- und Einschalten hilft, auch wenn der Chip warm ist
    anfang();
    sim_flash[0x7F7C] = 0x7F;
    E.schutz_loesbar = false;
    einschalten();
    strcpy(merk, CHIP);
    esp_start();
    for (int n = 0; n < 2; n++)
        PRUEFE(ansehen() && aufspielen() == 200 && C.zustand == NC_FEHLER && strstr(C.text, "zehnmal") && !strstr(C.text, "stecken lassen") && merk[0] && B.alles == 0, "%s", C.text);
    // Der ESP kann sich nicht merken, dass er anfängt: Dann löscht er nicht
    anfang();
    PRUEFE(ansehen());
    nvs_kaputt = true;
    PRUEFE(aufspielen() == 200 && C.zustand == NC_FEHLER && strstr(C.text, "Nichts verändert") && unberuehrt() && B.alles == 0, "%s", C.text);
    // Reset bei anliegender Spannung mitten im Schreiben: aufhören und stromlos neu einsteigen, danach geht es
    anfang();
    E.reset_start = 20;
    E.reset_hart = true;
    PRUEFE(ansehen() && aufspielen() == 200 && C.zustand == NC_FEHLER && strstr(C.text, "stromlos") == NULL && strstr(C.text, "Brücke") && merk[0], "%s", C.text);
    sim_ausschalten();
    E.reset_start = 0;
    einschalten();
    esp_start();
    PRUEFE(ansehen() && aufspielen() == 200 && richtig() && !merk[0], "%s", C.text);
}

static void fall_bruecke(void)
{
    anfang();
    nc_start(&C, true);
    PRUEFE(stand("bruecke_ziehen") && C.text[0] == 0);
    sim_ausschalten();
    E.ohne_spannung = true;  // die Leitung bleibt low, wie mit steckender Brücke
    einschalten();
    PRUEFE(!ansehen() && stand("bruecke_ziehen") && steht("Brücke steckt noch") && aufspielen() == 409);
    nc_start(&C, false);
    PRUEFE(stand("fehler") && steht("Drahtbrücke fehlt"));
    strcpy(merk, CHIP);
    esp_start();
    nc_start(&C, true);
    PRUEFE(stand("bruecke_ziehen") && steht("unterbrochen"));
}

// Strom weg oder ESP neu gestartet, an jeder Stelle des Löschens und an vielen des Schreibens: ansehen, aufspielen, fertig
static void fall_ausfall(void)
{
    // Bis zum letzten Start: Fällt er in der Phrase mit dem Resetvektor aus, ist der Chip offen und sieht aus wie fremde Software
    uint32_t n = 0;
    anfang();
    PRUEFE(ansehen() && aufspielen() == 200 && richtig());
    const uint32_t letzter = B.starts;
    for (uint32_t strom = 0; strom < 3; strom++)          // 2 = Strom weg, und FF7F liest danach irgendetwas
        for (uint32_t i = 1; i <= letzter; i += i < 6 || i + 8 > letzter ? 1 : 7)
            for (uint32_t phase = 0; phase < (strom == 2 ? 40 : 3); phase++) {
                if (strom == 2 && i > 5) break;
                anfang();
                E.fsec_teils = strom == 2;
                if (strom == 2) sim_wuerfel(phase * 7919 + i);
                if (strom) E.strom_start = i, E.strom_phase = phase % 3;
                else E.esp_start = i, E.esp_phase = phase;
                PRUEFE(ansehen());
                if (setjmp(weg) == 0) {
                    aufspielen();
                    PRUEFE(false, "kein Ausfall bei %u", i);
                    continue;
                }
                n++;
                E.strom_start = E.esp_start = 0;
                if (strom) {
                    sim_ausschalten();
                    einschalten();
                } else sim_esp_weg();
                PRUEFE(strcmp(merk, CHIP) == 0);
                esp_start();
                PRUEFE(ansehen() && C.ansicht.software != NC_SW_FREMD && C.ansicht.software != NC_SW_ROCKET, "%u, %u.%u: %s", strom, i, phase, C.text);
                PRUEFE(aufspielen() == 200 && C.zustand == NC_FERTIG && richtig() && !merk[0], "strom %u, %u.%u: %s", strom, i, phase, C.text);
            }
    printf("  %u Ausfälle, jedes Mal danach vollständig aufgespielt\n", n);
}

int main(int argc, char **argv)
{
    nur_erster = argc > 1 && strcmp(argv[1], "-1") == 0;
    K = calloc(1, sizeof *K);
    K->fl = &fl;
    memcpy(datei, "R58C\0\1", 6);
    strcpy((char *)datei + 8, "1.0");
    strcpy((char *)datei + 20, "7A31C5E2");
    strcpy((char *)datei + 29, "7788");
    bild_bauen(datei + NC_KOPF, datei + NC_KOPF + NC_FLASH);
    siegeln();
    fall_abbild();
    fall_sperren();
    fall_schutzprobe();
    fall_ablauf();
    fall_bruecke();
    fall_ausfall();
    free(K);
    printf("CNP: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    return fehler != 0;
}
