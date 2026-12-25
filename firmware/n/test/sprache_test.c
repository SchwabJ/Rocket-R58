// Sprache am großen Display (n_sprache.c, n_seitenbild.c) mit der echten Leitung (n_regel.c, n_display_roh.c) und den echten Seitenbildern
// (protokoll/erzeugt/seitenbilder.bin) gegen eine nachgebaute Hauptplatine mit nachgebautem DWIN T5:
//   Hauptplatine  STATUS alle 100 ms, Einstellungen, Befehle, Roh-Modus wie or_anzeige.c: nur im Standby, lehnt darin Befehle ab, endet auf leere
//                 Nachricht oder nach 5 s, beschreibt dann das Display neu (VP 1100) und meldet RR_ANZ_DA
//   Display       115200 Baud, Rahmen mit CRC, 0x82/0x83, Auftrag 0xA6 dauert 700 ms, packt aus, was dann im RAM steht
// Alle JPEG vergleicht nsb_bauen() mit der CRC, die der Bau aus display_update.jpeg() gerechnet hat: Jede Seite in jeder Sprache Byte für Byte.
//
//   sprache_test <protokoll.json> <seitenbilder.bin>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "n_api_flash.h"
#include "n_display_roh.h"
#include "n_intern.h"
#include "n_kern.h"
#include "n_regel.h"
#include "n_sprache.h"
#include "st_crc.h"
#include "n_mini.h"
#include "cJSON.h"

static int g_ok, g_schlecht;
#define PRUEFE(b, ...)                                                              \
    do {                                                                            \
        if (b) g_ok++;                                                              \
        else g_schlecht++, printf("FEHLER Zeile %d: ", __LINE__), printf(__VA_ARGS__), printf("\n"); \
    } while (0)

#define DE 2
#define KAPUTT 1u                       // Seitenbild halb geschrieben, falsch ausgepackt oder etwas anderes als aus der Datei

static uint8_t g_datei[1 << 20];
static size_t g_datei_n;
static char g_vertrag[1 << 20];

static n_kern_t *K;
static n_regel_t R;
static ndp_t *D;
static nspr_t *S;
static int64_t T = 1000;

// ------------------------------------------------------------------ Display
static struct {
    uint16_t vp[0x10000];
    uint8_t rein[400], zum[4096], von[4096];   // Rahmen im Bau, Leitung zum und vom Display
    size_t rein_n, zum_n, von_n;
    int64_t a6_fertig;                         // 0 = kein Auftrag
    uint32_t bild[256];                        // CRC-32 des JPEG, aus dem es entstand
    int geschrieben[256];
    long rahmen, muell;
    uint16_t zeigt;
    // Störungen
    long verliere_ab;                          // dieses Byte zum Display geht verloren, 0 = keins
    long bytes;
    int falsch_mal;                            // so viele Schreibaufträge landen mit einem falschen Byte im RAM, trotz OK
    bool stumm;
} DW;

static uint16_t crc(const uint8_t *p, size_t n)
{
    uint16_t c = 0xFFFF;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++) c = (uint16_t)(c & 1 ? c >> 1 ^ 0xA001 : c >> 1);
    }
    return c;
}

static void dw_antwort(const uint8_t *d, size_t n)
{
    uint8_t b[300] = {0x5A, 0xA5, (uint8_t)(n + 2)};
    memcpy(b + 3, d, n);
    const uint16_t c = crc(d, n);
    b[3 + n] = (uint8_t)c;
    b[4 + n] = (uint8_t)(c >> 8);
    if (DW.stumm || DW.von_n + n + 5 > sizeof DW.von) return;
    memcpy(DW.von + DW.von_n, b, n + 5);
    DW.von_n += n + 5;
}

static void dw_rahmen(const uint8_t *f, size_t n)      // Inhalt ohne CRC
{
    const uint16_t vp = (uint16_t)(f[1] << 8 | f[2]);
    DW.rahmen++;
    if (f[0] == 0x82) {
        for (size_t i = 3; i + 1 < n; i += 2) DW.vp[(uint16_t)(vp + (i - 3) / 2)] = (uint16_t)(f[i] << 8 | f[i + 1]);
        if (DW.falsch_mal && vp >= 0x8000 && n > 60) DW.falsch_mal--, DW.vp[vp + 7] ^= 0x0100;
        if (vp == 0x84 && DW.vp[0x84] == 0x5A01) DW.zeigt = DW.vp[0x85];
        if (vp == 0xA6 && DW.vp[0xA6] == 0x5A02) {
            DW.a6_fertig = T + 700;
            DW.bild[DW.vp[0xA8] & 255] = KAPUTT;       // fällt jetzt der Strom aus, steht dort ein halbes Bild
        }
        dw_antwort((const uint8_t *)"\x82OK", 3);
    } else if (f[0] == 0x83 && n == 4) {
        uint8_t a[260] = {0x83, f[1], f[2], f[3]};
        for (int i = 0; i < f[3]; i++) {
            a[4 + 2 * i] = (uint8_t)(DW.vp[(uint16_t)(vp + i)] >> 8);
            a[5 + 2 * i] = (uint8_t)DW.vp[(uint16_t)(vp + i)];
        }
        dw_antwort(a, 4 + 2 * (size_t)f[3]);
    }
}

static void dw_byte(uint8_t b)
{
    if (++DW.bytes == DW.verliere_ab) return;
    if ((DW.rein_n == 0 && b != 0x5A) || (DW.rein_n == 1 && b != 0xA5)) {
        DW.rein_n = 0;
        return;
    }
    DW.rein[DW.rein_n++] = b;
    if (DW.rein_n < 3 || DW.rein_n < 3u + DW.rein[2]) return;
    const size_t l = DW.rein[2];
    if (l > 5 && crc(DW.rein + 3, l - 2) == (DW.rein[1 + l] | DW.rein[2 + l] << 8)) dw_rahmen(DW.rein + 3, l - 2);
    else DW.muell++;
    DW.rein_n = 0;
}

static void dw_a6(void)
{
    if (!DW.a6_fertig || T < DW.a6_fertig) return;
    static uint8_t b[NSB_JPEG_MAX];
    const int seite = DW.vp[0xA8] & 255;
    DW.a6_fertig = 0;
    DW.vp[0xA6] &= 0x00FF;
    DW.geschrieben[seite]++;
    for (size_t i = 0; i < sizeof b; i += 2) b[i] = (uint8_t)(DW.vp[DW.vp[0xA7] + i / 2] >> 8), b[i + 1] = (uint8_t)DW.vp[DW.vp[0xA7] + i / 2];
    DW.bild[seite] = KAPUTT;
    for (int i = 0; i < nsb_anzahl(g_datei); i++) {
        const nsb_seite_t s = nsb_seite(g_datei, i);
        for (int k = 0; s.seite == seite && k < NSB_SPRACHEN; k++)
            if (nsb_crc(b, s.laenge[k]) == s.crc[k]) DW.bild[seite] = s.crc[k];
    }
}

static void dw_satz(uint32_t kennung)                  // frisch bespielt und eingeschaltet
{
    memset(DW.vp, 0, sizeof DW.vp);
    for (int i = 0; i < nsb_anzahl(g_datei); i++) DW.bild[nsb_seite(g_datei, i).seite] = nsb_seite(g_datei, i).crc[DE];
    DW.vp[NSB_VP_KENNUNG] = (uint16_t)(kennung >> 16);
    DW.vp[NSB_VP_KENNUNG + 1] = (uint16_t)kennung;
}

// ------------------------------------------------------------------ Hauptplatine
static struct {
    rr_empfang_t emp;
    rr_status_t st;
    int32_t sprache;
    bool stumm, roh, eco_schlaf;
    int64_t roh_ms, da_ms, seite_ms;
    uint8_t seite;
    int roh_nachrichten, roh_enden, befehle_abgelehnt, ein;
    int64_t ein_ms;
    struct { int64_t ms; uint8_t typ, folge, nutz[RR_NUTZ_MAX]; size_t n; } q[64];
    int q_n;
    uint8_t folge;
} HP;

static void hp_senden(int ms, uint8_t typ, uint8_t folge, const uint8_t *p, size_t n)
{
    if (HP.q_n >= 64) return;
    HP.q[HP.q_n].ms = T + ms;
    HP.q[HP.q_n].typ = typ;
    HP.q[HP.q_n].folge = folge;
    HP.q[HP.q_n].n = n;
    if (n) memcpy(HP.q[HP.q_n].nutz, p, n);
    HP.q_n++;
}

static void hp_quittung(uint8_t typ, uint8_t folge, uint8_t ergebnis)
{
    uint8_t p[8];
    const rr_antwort_t a = {.auf_typ = typ, .auf_folge = folge, .ergebnis = ergebnis};
    hp_senden(10, RR_ANTWORT, ++HP.folge, p, rr_pack_antwort(&a, p));
}

static void hp_melden(uint8_t art, uint8_t seite)
{
    uint8_t p[8];
    const rr_anzeige_t a = {.art = art, .seite = seite};
    hp_senden(10, RR_ANZEIGE, ++HP.folge, p, rr_pack_anzeige(&a, p));
}

static void hp_roh_ende(void)
{
    if (!HP.roh) return;
    HP.roh = false;
    HP.roh_enden++;
    HP.da_ms = T + 120;
}

static void hp_beschreiben(void)                       // A_START: alles neu, auch VP 1100
{
    DW.vp[0x1100] = (uint16_t)HP.sprache;
    DW.zeigt = HP.seite;
    HP.da_ms = 0;
    hp_melden(RR_ANZ_DA, HP.seite);
    hp_melden(RR_ANZ_SEITE, HP.seite);
}

static void hp_einst(uint16_t schluessel, int32_t wert)
{
    uint8_t p[24];
    const rr_einst_info_t *i = rr_einst_info(schluessel);
    const rr_einst_wert_t w = {.schluessel = schluessel, .wert = wert, .min = i->min, .max = i->max, .ergebnis = RR_OK};
    hp_senden(10, RR_EINST, ++HP.folge, p, rr_pack_einst_wert(&w, p));
}

static void leitung(void *ctx, const uint8_t *d, size_t n)
{
    (void)ctx;
    if (HP.stumm) return;
    for (size_t i = 0; i < n; i++) {
        if (!rr_empfang_byte(&HP.emp, d[i])) continue;
        const uint8_t *p = HP.emp.nutz, typ = HP.emp.typ, folge = HP.emp.folge;
        const size_t l = HP.emp.nutz_n;
        if (typ == RR_ANZ_ROH) {
            if (!l) {
                hp_roh_ende();
                hp_quittung(typ, folge, RR_OK);
            } else if (HP.st.zustand != RR_Z_STANDBY) {
                hp_quittung(typ, folge, RR_FALSCHER_ZUSTAND);
            } else if (DW.zum_n + l > 380) {
                hp_quittung(typ, folge, RR_GRENZE);
            } else {
                HP.roh_nachrichten++;
                HP.roh = true;
                HP.eco_schlaf = false;                 // or_kern.c: or_ende löscht ihn
                HP.roh_ms = T;
                HP.da_ms = 0;
                memcpy(DW.zum + DW.zum_n, p, l);
                DW.zum_n += l;
                hp_quittung(typ, folge, RR_OK);
            }
        } else if (typ == RR_HALLO) {
            const rr_hallo_antwort_t h = {.fw_version = 0x010C, .protokoll = RR_VERSION, .geraet = RR_G_ORIGINALPLATINE};
            uint8_t a[16];
            hp_senden(10, RR_HALLO_ANTWORT, ++HP.folge, a, rr_pack_hallo_antwort(&h, a));
        } else if (typ == RR_BEFEHL) {
            uint8_t b;
            int32_t arg;
            if (!rr_unpack_befehl(p, l, &b, &arg)) continue;
            if (HP.roh) HP.befehle_abgelehnt++;
            else if (b == RR_B_EIN) HP.st.zustand = RR_Z_AUFHEIZEN, HP.ein++, HP.ein_ms = T;
            else if (b == RR_B_STANDBY) HP.st.zustand = RR_Z_STANDBY;
            hp_quittung(typ, folge, HP.roh ? RR_FALSCHER_ZUSTAND : RR_OK);
        } else if (typ == RR_EINST_LESEN) {
            uint16_t s;
            if (rr_unpack_einst_lesen(p, l, &s) && rr_einst_info(s)) hp_einst(s, s == RR_E_SPRACHE ? HP.sprache : rr_einst_info(s)->werk);
        } else if (typ == RR_EINST_SCHREIBEN) {
            uint16_t s;
            int32_t w;
            if (!rr_unpack_einst_schreiben(p, l, &s, &w)) continue;
            if (s == RR_E_SPRACHE) HP.sprache = w;
            hp_einst(s, w);
        }
    }
}

static void hp_takt(void)                              // alle 5 ms
{
    if (HP.stumm) return;
    uint8_t p[RR_NUTZ_MAX];
    if (T % 100 == 0) {
        HP.st.laufzeit_ms = (uint32_t)T;
        HP.st.flags = RR_FL_VERBINDUNG | (HP.roh ? 0 : RR_FL_ANZEIGE);
        hp_senden(0, RR_STATUS, ++HP.folge, p, rr_pack_status(&HP.st, p));
    }
    if (HP.roh && T - HP.roh_ms >= 4500) hp_roh_ende();
    if (HP.da_ms && T >= HP.da_ms) hp_beschreiben();
    // 115200 Baud: 57 Byte je 5 ms und Richtung
    size_t n = DW.zum_n < 57 ? DW.zum_n : 57;
    for (size_t i = 0; i < n; i++) dw_byte(DW.zum[i]);
    memmove(DW.zum, DW.zum + n, DW.zum_n -= n);
    if (HP.roh && DW.von_n) {
        n = DW.von_n < 57 ? DW.von_n : 57;
        hp_senden(10, RR_ANZ_ROH_ANTWORT, ++HP.folge, DW.von, n);
        memmove(DW.von, DW.von + n, DW.von_n -= n);
    } else if (!HP.roh) DW.von_n = 0;
    dw_a6();
    for (int i = 0; i < HP.q_n;) {
        if (HP.q[i].ms > T) {
            i++;
            continue;
        }
        uint8_t b[RR_LEITUNG_MAX];
        const size_t l = rr_rahmen_bauen(HP.q[i].typ, HP.q[i].folge, HP.q[i].nutz, HP.q[i].n, b);
        memmove(&HP.q[i], &HP.q[i + 1], (size_t)(--HP.q_n - i) * sizeof HP.q[0]);
        n_regel_rein(&R, b, l, T);
    }
}

// ------------------------------------------------------------------ ESP
static nspr_merk_t g_nvs;
static bool g_nvs_da, g_nvs_kaputt, g_rechner_steht;
static int g_nvs_schreiben, g_geholt;

static bool merk_lesen(void *c, nspr_merk_t *m) { (void)c; if (g_nvs_da) *m = g_nvs; return g_nvs_da; }
static bool merk_schreiben(void *c, const nspr_merk_t *m)
{
    (void)c;
    if (g_nvs_kaputt) return false;
    g_nvs = *m;
    g_nvs_da = true;
    g_nvs_schreiben++;
    return true;
}
static void *holen(void *c, size_t n) { (void)c; g_geholt++; return malloc(n); }
static void geben(void *c, void *p) { (void)c; g_geholt--; free(p); }

static void esp_an(bool mit_bildern)
{
    n_regel_init(&R, leitung, NULL, 0x0100, (uint8_t)T);
    rr_empfang_init(&HP.emp);
    n_plattform_t pf = {.sendeweg = n_kern_regel_sendeweg(&R)};
    char grund[200] = "";
    K = n_kern_neu(g_vertrag, strlen(g_vertrag), "3", &pf, 0, grund, sizeof grund);
    if (!K) exit(2);
    n_kern_regel_anbinden(K, &R);
    R.geraet_vorgabe = RR_G_ORIGINALPLATINE;
    D = ndp_neu(K, &R);
    const nspr_anbindung_t a = {.bilder = mit_bildern ? g_datei : NULL, .bilder_n = g_datei_n, .merk_lesen = merk_lesen,
                                .merk_schreiben = merk_schreiben, .holen = holen, .geben = geben};
    S = nspr_neu(K, &R, D, &a);
    if (!S) exit(2);
}
static void esp_aus(void)
{
    nspr_frei(S);
    ndp_frei(D);
    n_kern_frei(K);
    HP.q_n = 0;
}

static void warte(int64_t ms)
{
    for (const int64_t bis = T + ms; T < bis;) {
        T += 5;
        hp_takt();
        n_regel_schritt(&R, T);
        nspr_takt(S, T);
        if (T % 200 == 0 && !g_rechner_steht) nspr_arbeiten(S);
    }
}
static bool warte_auf(nspr_lage_t l, int64_t ms)
{
    for (const int64_t bis = T + ms; T < bis && nspr_lage(S, NULL) != l;) warte(5);
    return nspr_lage(S, NULL) == l;
}
static bool fertig(int64_t ms)                          // Lauf zu Ende, das Display ist wieder beschrieben
{
    warte(9000);                                        // bis der ESP die neue Einstellung kennt, auch nach einem Neustart
    const bool gut = warte_auf(NSPR_FERTIG, ms);
    warte(500);
    return gut && nspr_lage(S, NULL) == NSPR_FERTIG && !HP.roh;
}

static bool alle_auf(int sprache)
{
    for (int i = 0; i < nsb_anzahl(g_datei); i++)
        if (DW.bild[nsb_seite(g_datei, i).seite] != nsb_seite(g_datei, i).crc[sprache]) return false;
    return DW.vp[0x1100] == sprache;
}
static int verschieden(int a, int b)                    // so viele Seiten sehen in den beiden Sprachen anders aus
{
    int n = 0;
    for (int i = 0; i < nsb_anzahl(g_datei); i++) n += nsb_seite(g_datei, i).crc[a] != nsb_seite(g_datei, i).crc[b];
    return n;
}
static int gesamt(void)
{
    int n = 0;
    for (int i = 0; i < 256; i++) n += DW.geschrieben[i];
    return n;
}
static void zaehler_null(void) { memset(DW.geschrieben, 0, sizeof DW.geschrieben); HP.roh_nachrichten = HP.roh_enden = HP.befehle_abgelehnt = 0; }

static void app(int sprache) { n_regel_einst_schreiben(&R, RR_E_SPRACHE, sprache, 0); }
static void display_waehlt(int sprache)                 // Seite 11, Zeile, OK: Die Hauptplatine übernimmt und beschreibt VP 1100 selbst
{
    HP.seite = 11;
    hp_melden(RR_ANZ_SEITE, 11);
    warte(1000);
    HP.seite = 4;
    hp_melden(RR_ANZ_SEITE, 4);
    HP.sprache = sprache;
    DW.vp[0x1100] = (uint16_t)sprache;
}
static void alles_neu(int sprache)                      // neuer Tag: Satz deutsch, nichts gemerkt
{
    if (S) esp_aus();
    memset(&HP, 0, sizeof HP);
    memset(&DW, 0, sizeof DW);
    g_nvs_da = g_nvs_kaputt = g_rechner_steht = false;
    dw_satz(nsb_kennung(g_datei));
    HP.sprache = sprache;
    HP.st.zustand = RR_Z_STANDBY;
    esp_an(true);
    hp_beschreiben();
    warte(8000);
}

// Das Werkzeug am Mac: Portion über das Netz, wie main/anzeige_roh.c
static ndp_lage_t netz(const uint8_t *b, size_t n)
{
    static uint8_t rein[1024];
    const ndp_lage_t l = ndp_portion(D, rein, sizeof rein, 1);
    if (l != NDP_OK) return l;
    for (size_t i = 0; i < n;) {
        const size_t m = n - i < 100 ? n - i : 100;     // Grenzen mitten im Rahmen
        while (!ndp_senden(D, b + i, m)) warte(5);
        i += m;
    }
    while (!ndp_fertig(D)) warte(5);
    warte(100);
    ndp_portion_ende(D);
    return NDP_OK;
}
static size_t rahmen_bauen(uint8_t *b, uint16_t vp, const uint8_t *d, size_t n)
{
    b[0] = 0x5A, b[1] = 0xA5, b[2] = (uint8_t)(n + 5), b[3] = 0x82, b[4] = (uint8_t)(vp >> 8), b[5] = (uint8_t)vp;
    memcpy(b + 6, d, n);
    const uint16_t c = crc(b + 3, n + 3);
    b[6 + n] = (uint8_t)c, b[7 + n] = (uint8_t)(c >> 8);
    return n + 8;
}

// ------------------------------------------------------------------ Tests
static void t_seitenbilder(void)
{
    static uint8_t aus[NSB_JPEG_MAX];
    void *w = malloc(NSB_ARBEIT);
    PRUEFE(nsb_pruefen(g_datei, g_datei_n), "Datei gültig");
    uint32_t summe = 0;
    for (int i = 0; i < nsb_anzahl(g_datei); i++) {
        const nsb_seite_t s = nsb_seite(g_datei, i);
        for (int k = 0; k < NSB_SPRACHEN; k++) {
            memset(aus, 0xEE, sizeof aus);
            PRUEFE(nsb_bauen(g_datei, i, k, w, aus), "Seite %d %s: JPEG wie display_update.jpeg()", s.seite, nspr_kuerzel(k));
            PRUEFE(aus[s.laenge[k]] == 0xEE && aus[0] == 0xFF && aus[1] == 0xD8, "Seite %d %s: Ende", s.seite, nspr_kuerzel(k));
            summe += s.laenge[k];
        }
    }
    printf("  %d Seiten × %d Sprachen: %u Byte JPEG aus %zu Byte Datei\n", nsb_anzahl(g_datei), NSB_SPRACHEN, (unsigned)summe, g_datei_n);
    // Kaputte Datei: jedes gekippte Byte fällt auf, eine kurze auch
    for (size_t i = 0; i < g_datei_n; i += g_datei_n / 37) {
        g_datei[i] ^= 0x10;
        PRUEFE(!nsb_pruefen(g_datei, g_datei_n), "Byte %zu gekippt", i);
        g_datei[i] ^= 0x10;
    }
    PRUEFE(!nsb_pruefen(g_datei, g_datei_n - 1) && !nsb_pruefen(g_datei, 5) && !nsb_pruefen(NULL, 0), "kurze Datei");
    // Gepackte Daten falsch, obwohl die Datei gilt: kein Bild
    g_datei[g_datei_n - 100] ^= 1;
    PRUEFE(!nsb_bauen(g_datei, nsb_anzahl(g_datei) - 1, 4, w, aus) || !nsb_bauen(g_datei, nsb_anzahl(g_datei) - 1, 3, w, aus), "falsch ausgepackt fällt auf");
    g_datei[g_datei_n - 100] ^= 1;
    free(w);
}

static void t_app(void)
{
    const int seiten = nsb_anzahl(g_datei);
    alles_neu(DE);
    warte(120000);
    PRUEFE(!HP.roh_nachrichten && nspr_lage(S, NULL) == NSPR_FERTIG && !g_nvs_schreiben, "deutsch: kein Wort im Roh-Modus (%d), nichts gespeichert (%d)",
           HP.roh_nachrichten, g_nvs_schreiben);
    app(3);
    warte(1000);
    int offen = 0;
    PRUEFE(nspr_lage(S, &offen) == NSPR_WARTET && offen == seiten, "wartet, %d Seiten offen", offen);
    PRUEFE(warte_auf(NSPR_LAEUFT, 20000), "beginnt");
    const int64_t ab = T;
    warte(3000);
    PRUEFE(DW.zeigt == 88 && DW.vp[0x1100] == 3, "Meldung auf Seite %d in Sprache %d", DW.zeigt, DW.vp[0x1100]);
    PRUEFE(n_kern_belegt(K) != NULL, "solange kein Neustart und kein Update");
    PRUEFE(fertig(300000) && alle_auf(3), "alles französisch");
    printf("  %d Seiten in %.1f s, %ld Rahmen\n", seiten, (double)(T - ab) / 1000, DW.rahmen);
    for (int i = 0; i < seiten; i++) PRUEFE(DW.geschrieben[nsb_seite(g_datei, i).seite] == 1, "Seite %d genau einmal", nsb_seite(g_datei, i).seite);
    PRUEFE(gesamt() == seiten && HP.roh_enden == 1 && DW.zeigt == HP.seite && !g_geholt && !n_kern_belegt(K), "nur diese, in einem Lauf, Speicher zurück");
    zaehler_null();
    warte(1800000);
    PRUEFE(!HP.roh_nachrichten, "danach Ruhe");
    // ESP neu gestartet: Er weiß es noch. Er sieht einmal nach, welcher Satz da ist, und schreibt nichts
    esp_aus();
    esp_an(true);
    warte(60000);
    PRUEFE(!gesamt() && nspr_lage(S, NULL) == NSPR_FERTIG && HP.roh_enden <= 1, "Neustart: nichts geschrieben, %d Läufe", HP.roh_enden);
    PRUEFE(alle_auf(3), "weiter französisch");
    // Zurück auf Deutsch: dieselben Bilder wie im Satz, danach kein Eintrag mehr
    app(DE);
    PRUEFE(fertig(300000) && alle_auf(DE) && gesamt() == seiten && g_nvs.n == 0, "zurück auf Deutsch, %u gemerkt", g_nvs.n);
    // Durch die Sprachen getippt: ein Lauf, nur die letzte
    zaehler_null();
    for (int i = 0; i < 5; i++) app(i), warte(1200);
    app(1);
    PRUEFE(fertig(300000) && alle_auf(1) && gesamt() == seiten, "getippt: %d Seiten", gesamt());
    PRUEFE(verschieden(0, 1) < seiten, "keine Seite, die in zwei Sprachen gleich aussieht: Der Fall unten prüft nichts");
    for (int k = 0; k < NSB_SPRACHEN; k++) {
        zaehler_null();
        app(k);
        PRUEFE(fertig(300000) && alle_auf(k), "Sprache %s: VP 1100 = %d, Hauptplatine %d, ESP %d", nspr_kuerzel(k), DW.vp[0x1100], (int)HP.sprache, nspr_sprache(&R));
        PRUEFE(gesamt() == verschieden(k ? k - 1 : 1, k), "Sprache %s: %d Seiten, gleiche bleiben stehen", nspr_kuerzel(k), gesamt());
    }
}

static void t_betrieb_und_display(void)
{
    alles_neu(DE);
    HP.st.zustand = RR_Z_BEREIT;
    warte(1000);
    app(1);
    warte(300000);
    PRUEFE(!HP.roh_nachrichten && nspr_lage(S, NULL) == NSPR_WARTET, "im Betrieb nichts");
    HP.st.zustand = RR_Z_STANDBY;
    warte(NSPR_RUHE_MS - 2000);
    PRUEFE(!HP.roh_nachrichten, "erst Ruhe");
    PRUEFE(fertig(300000) && alle_auf(1), "im Standby nachgeholt");
    // Am Display umgestellt: Der ESP erfährt es in Sekunden, ohne Zutun der App
    HP.st.zustand = RR_Z_BEREIT;
    warte(1000);
    zaehler_null();
    display_waehlt(4);
    warte(1500);
    PRUEFE(nspr_sprache(&R) == 4, "am Display gewählt, der ESP weiß %d", nspr_sprache(&R));
    warte(60000);
    PRUEFE(!HP.roh_nachrichten, "im Betrieb nichts");
    HP.st.zustand = RR_Z_STANDBY;
    HP.seite = 1;
    PRUEFE(fertig(300000) && alle_auf(4) && gesamt() == verschieden(1, 4), "schwedisch: %d", gesamt());
    // Ohne Seitenbilder in der Firmware: Nur VP 1100, das geht gleich
    esp_aus();
    esp_an(false);
    warte(8000);
    zaehler_null();
    app(0);
    warte(5000);
    PRUEFE(HP.roh_enden == 1 && DW.vp[0x1100] == 0 && !gesamt(), "nur VP 1100: %d, %d Läufe, Hauptplatine %d, ESP %d", DW.vp[0x1100], HP.roh_enden, (int)HP.sprache, nspr_sprache(&R));
    display_waehlt(1);
    warte(60000);
    PRUEFE(HP.roh_enden == 1, "am Display gewählt: VP 1100 stimmt schon");
    // Sprachseite geöffnet und nichts gewählt, später stellt die App um: Das ist keine Wahl am Display
    display_waehlt(1);
    warte(10000);
    app(3);
    warte(8000);
    PRUEFE(HP.roh_enden == 2 && DW.vp[0x1100] == 3, "App nach einem Blick auf die Sprachseite: VP 1100 = %d", DW.vp[0x1100]);
    // Jemand blättert im Standby am Display: Erst wenn er fertig ist
    esp_aus();
    esp_an(true);
    warte(9000);
    zaehler_null();
    for (int i = 0; i < 12; i++) hp_melden(RR_ANZ_SEITE, (uint8_t)(4 + i % 2)), warte(5000);
    PRUEFE(!HP.roh_nachrichten, "nicht, solange jemand am Display blättert");
    PRUEFE(fertig(300000) && alle_auf(3), "danach");
}

static void t_stoerungen(void)
{
    const int seiten = nsb_anzahl(g_datei);
    // Ein falsches Byte im RAM trotz OK: Zurücklesen findet es, danach steht das richtige Bild
    alles_neu(DE);
    app(1);
    warte_auf(NSPR_LAEUFT, 20000);
    DW.falsch_mal = 3;
    PRUEFE(fertig(300000) && alle_auf(1) && gesamt() == seiten && !DW.falsch_mal, "falsche Bytes nachgebessert");
    // Verlorene Bytes mitten im Rahmen, an vielen Stellen
    for (int i = 0; i < 6; i++) {
        app(i % 2 ? 1 : 3);
        warte_auf(NSPR_LAEUFT, 20000);
        DW.verliere_ab = DW.bytes + 1 + 9001 * i;
        PRUEFE(fertig(300000) && alle_auf(i % 2 ? 1 : 3), "Byte %d verloren", 9001 * i);
    }
    // Immer falsch: Er gibt auf, ohne einen Auftrag 0xA6, und versucht es selten wieder
    alles_neu(DE);
    app(1);
    warte_auf(NSPR_LAEUFT, 20000);
    DW.falsch_mal = 1 << 30;
    warte(200000);
    PRUEFE(!gesamt() && nspr_lage(S, NULL) == NSPR_WARTET && HP.roh_enden == 1, "immer falsch: %d geschrieben, %d Läufe", gesamt(), HP.roh_enden);
    warte(3600000);
    PRUEFE(!gesamt() && HP.roh_enden >= 3 && HP.roh_enden <= 6, "seltene Versuche: %d in einer Stunde", HP.roh_enden);
    DW.falsch_mal = 0;
    PRUEFE(fertig(7200000) && alle_auf(1), "danach vollständig");
    // Speicher (NVS) nimmt nichts an: nie ein Seitenbild ohne Merkzettel
    alles_neu(DE);
    g_nvs_kaputt = true;
    app(1);
    warte(300000);
    PRUEFE(!gesamt() && HP.roh_enden >= 1, "NVS kaputt: %d geschrieben", gesamt());
    // Das Rechnen dauert: Der Roh-Modus bleibt wach
    alles_neu(DE);
    app(1);
    warte_auf(NSPR_LAEUFT, 20000);
    g_rechner_steht = true;
    warte(20000);
    PRUEFE(HP.roh && !HP.roh_enden, "wach gehalten");
    g_rechner_steht = false;
    PRUEFE(fertig(300000) && alle_auf(1), "dann weiter");
    // Display antwortet nicht mehr
    alles_neu(DE);
    app(1);
    warte_auf(NSPR_LAEUFT, 20000);
    warte(6000);
    DW.stumm = true;
    warte(30000);
    PRUEFE(!HP.roh && nspr_lage(S, NULL) == NSPR_WARTET && !g_geholt, "Display stumm: aufgehört");
    DW.stumm = false;
    PRUEFE(fertig(1200000) && alle_auf(1), "Display wieder da");
    // Leitung zur Hauptplatine weg
    app(3);
    warte_auf(NSPR_LAEUFT, 20000);
    warte(6000);
    HP.stumm = true;
    warte(10000);
    PRUEFE(nspr_lage(S, NULL) == NSPR_WARTET && !g_geholt, "Leitung weg: aufgehört");
    HP.stumm = false, HP.roh = false;
    PRUEFE(fertig(1200000) && alle_auf(3), "Leitung wieder da: %s, VP 1100 = %d, Roh %d", nspr_lage_text(nspr_lage(S, NULL)), DW.vp[0x1100], HP.roh);
}

static void t_abbruch(void)
{
    const int seiten = nsb_anzahl(g_datei);
    // Zu jeder Zeit des Laufs: Hebel hoch oder EIN aus App, Zeitplan, Home. Beides geht sofort durch, kein Befehl wird abgelehnt
    for (int i = 0; i < 24; i++) {
        alles_neu(DE);
        app(1);
        warte_auf(NSPR_LAEUFT, 20000);
        warte(50 + 1731 * i);
        if (nspr_lage(S, NULL) != NSPR_LAEUFT) break;
        const int64_t ab = T;
        if (i % 2) {
            n_regel_befehl(&R, RR_B_EIN, 0, 0);
            warte(400);
            PRUEFE(HP.ein == 1 && !HP.befehle_abgelehnt && HP.ein_ms - ab <= 120, "EIN nach %d ms im Lauf: %d, %d abgelehnt, %lld ms", 50 + 1731 * i,
                   HP.ein, HP.befehle_abgelehnt, (long long)(HP.ein_ms - ab));
        } else {
            HP.st.eingaenge |= 1u << RR_I_HEBEL;
            warte(400);
        }
        PRUEFE(!HP.roh, "Roh-Modus aus");
        warte(60000);
        const int bis = gesamt();
        PRUEFE(!HP.roh, "solange nichts mehr");
        HP.st.eingaenge = 0;
        HP.st.zustand = RR_Z_STANDBY;
        PRUEFE(fertig(300000) && alle_auf(1), "im nächsten Standby vollendet");
        PRUEFE(gesamt() <= seiten + 1 && gesamt() >= bis, "höchstens eine Seite doppelt: %d", gesamt());
        PRUEFE(!g_geholt, "Speicher zurück");
    }
    // Strom weg zu jeder Zeit, auch mitten im Auftrag 0xA6: Dort steht dann ein halbes Bild
    int halb = 0;
    for (int i = 0; i < 40; i++) {
        alles_neu(DE);
        app(4);
        warte_auf(NSPR_LAEUFT, 20000);
        warte(100 + 977 * i);
        if (nspr_lage(S, NULL) != NSPR_LAEUFT) break;
        const bool mitten = DW.a6_fertig != 0;
        halb += mitten;
        esp_aus();
        DW.a6_fertig = 0;
        DW.rein_n = DW.zum_n = DW.von_n = 0;
        HP.roh = false;
        uint16_t kennung[2] = {DW.vp[NSB_VP_KENNUNG], DW.vp[NSB_VP_KENNUNG + 1]};
        memset(DW.vp, 0, sizeof DW.vp);
        memcpy(&DW.vp[NSB_VP_KENNUNG], kennung, sizeof kennung);
        const int will = mitten && halb % 2 ? DE : 4;    // mal wieder die alte Sprache: Auch dann muss das halbe Bild weg
        HP.sprache = will;
        esp_an(true);
        hp_beschreiben();
        PRUEFE(fertig(400000) && alle_auf(will), "Strom weg nach %d ms: vollendet", 100 + 977 * i);
        PRUEFE(gesamt() <= seiten + 1, "höchstens eine doppelt: %d", gesamt());
    }
    PRUEFE(halb >= 2, "auch mitten im Auftrag: %d mal", halb);
}

static void t_werkzeug(void)
{
    uint8_t b[64];
    const int seiten = nsb_anzahl(g_datei);
    alles_neu(DE);
    app(3);
    PRUEFE(fertig(300000) && alle_auf(3), "französisch");
    zaehler_null();
    // Das Werkzeug schreibt Seite 35 neu, deutsch wie immer: Nur die folgt danach wieder
    const uint8_t a6[8] = {0x5A, 0x02, 0x80, 0x00, 0, 35, 0, 0};
    uint8_t strom[200];
    memset(strom, 0x11, sizeof strom);                  // vorweg Müll, damit der Auftrag über eine Nachrichtengrenze läuft
    const size_t n = rahmen_bauen(b, 0x00A6, a6, sizeof a6);
    memcpy(strom + 92, b, n);
    PRUEFE(netz(strom, 92 + n) == NDP_OK, "Werkzeug");
    PRUEFE(ndp_laeuft(D) && ndp_eigen(D, true) == false, "solange kein eigener Lauf");
    warte(1500);
    for (int i = 0; i < nsb_anzahl(g_datei); i++)
        if (nsb_seite(g_datei, i).seite == 35) DW.bild[35] = nsb_seite(g_datei, i).crc[DE];
    warte(2000);
    PRUEFE(ndp_beenden(D), "Werkzeug beendet");
    warte(300);
    zaehler_null();
    PRUEFE(warte_auf(NSPR_LAEUFT, 40000), "eigener Lauf");
    // Jetzt kommt das Werkzeug dazwischen: Es muss warten und kann den Lauf nicht beenden
    PRUEFE(netz(b, n) == NDP_SPRACHE && !ndp_beenden(D) && *ndp_text(NDP_SPRACHE), "Werkzeug muss warten");
    PRUEFE(fertig(300000) && alle_auf(3) && gesamt() == 1 && DW.geschrieben[35] == 1, "nur Seite 35: %d", gesamt());
    // Umgekehrt: Das Netz hat eine Portion offen, der ESP wartet
    static uint8_t rein[64];
    PRUEFE(ndp_portion(D, rein, sizeof rein, 1) == NDP_OK, "Portion offen");
    app(1);
    warte(60000);
    PRUEFE(!HP.roh && nspr_lage(S, NULL) == NSPR_WARTET, "ESP wartet auf das Netz");
    ndp_portion_ende(D);
    PRUEFE(fertig(300000) && alle_auf(1), "dann englisch");
    // Neuer Satz mit der SD-Karte: andere Kennung, die nicht zur Firmware passt. Kein Seitenbild, aber VP 1100
    dw_satz(0xDEADBEEF);
    esp_aus();
    esp_an(true);
    hp_beschreiben();
    zaehler_null();
    warte(60000);
    PRUEFE(!gesamt() && nspr_lage(S, NULL) == NSPR_SATZ_ANDERS, "anderer Satz: %d geschrieben, %s", gesamt(), nspr_lage_text(nspr_lage(S, NULL)));
    app(3);
    warte(30000);
    PRUEFE(!gesamt() && DW.vp[0x1100] == 3, "die Icons folgen trotzdem");
    zaehler_null();
    warte(3600000);
    PRUEFE(!HP.roh_nachrichten, "und dann Ruhe");
    // Passender Satz: alles wieder von selbst
    dw_satz(nsb_kennung(g_datei));
    esp_aus();
    esp_an(true);
    hp_beschreiben();
    PRUEFE(fertig(300000) && alle_auf(3) && gesamt() == seiten, "passender Satz: %d", gesamt());
}

static void t_hebel_nach_eco(void)
{
    // Aus Eco in Standby: Hebel hoch und wieder herunter weckt. Der Roh-Modus nimmt der Hauptplatine das weg, der ESP holt es nach
    alles_neu(DE);
    HP.st.zustand = RR_Z_ECO;
    warte(1000);
    app(1);
    HP.st.zustand = RR_Z_STANDBY;
    PRUEFE(fertig(300000) && alle_auf(1), "englisch");
    HP.st.eingaenge |= 1u << RR_I_HEBEL;
    warte(500);
    PRUEFE(!HP.ein, "oben noch nicht");
    HP.st.eingaenge = 0;
    warte(500);
    PRUEFE(HP.ein == 1, "Hebel weckt nach Eco");
    // Aus dem Betrieb in Standby: Der Hebel weckt nicht, auch hier nicht
    HP.st.zustand = RR_Z_STANDBY;
    app(3);
    PRUEFE(fertig(300000), "französisch");
    HP.st.eingaenge |= 1u << RR_I_HEBEL;
    warte(500);
    HP.st.eingaenge = 0;
    warte(500);
    PRUEFE(HP.ein == 1, "ohne Eco weckt er nicht");
}

// Kleines Display wird bespielt (rund 5,5 min, höchstens 15 ms Lücke): Die Sprache wartet, auch der erste Blick nach einem Neustart des ESP.
// Umgekehrt startet dessen Update nicht, solange die Sprache geschrieben wird
static bool nichts_raus(void *c, const uint8_t *d, size_t n) { (void)c; (void)d; (void)n; return false; }
static int mini(nmi_t *m, const char *aktion)
{
    n_json_t j;
    nj_init(&j, 512);
    cJSON *b = cJSON_CreateObject();
    cJSON_AddStringToObject(b, "aktion", aktion);
    const int s = nmi_post(m, b, &j);
    cJSON_Delete(b);
    nj_frei(&j);
    return s;
}
static void t_kleines_display(void)
{
    static uint8_t datei[2000];
    memset(datei, 0x5A, sizeof datei);
    datei[0] = 'S', datei[1] = 'T', datei[2] = sizeof datei >> 8, datei[3] = sizeof datei & 255, datei[6] = 0, datei[7] = 2;
    memset(&datei[8], 0xFF, 8);
    const uint16_t c = st_crc(&datei[16], sizeof datei - 16);
    datei[4] = (uint8_t)(c >> 8), datei[5] = (uint8_t)c;
    alles_neu(DE);
    esp_aus();
    esp_an(true);
    zaehler_null();
    nmi_t *m = nmi_neu(K, &R);
    nmi_datei(m, datei, sizeof datei);
    warte(9000);
    app(3);
    warte(2000);
    PRUEFE(nspr_sprache(&R) == 3 && !HP.roh_nachrichten && mini(m, "starten") == 200 && nmi_update(m), "Update des kleinen Displays läuft");
    warte(400000);
    PRUEFE(!HP.roh_nachrichten && !gesamt() && nspr_lage(S, NULL) == NSPR_WARTET, "solange %d Nachrichten ans große Display", HP.roh_nachrichten);
    mini(m, "abbrechen");
    nmi_schnell(m, NULL, 0, T * 1000, 0, nichts_raus, NULL);
    PRUEFE(!nmi_update(m) && warte_auf(NSPR_LAEUFT, 30000), "danach ist die Sprache dran");
    int abgelehnt = 0, versuche = 0;
    while (nspr_lage(S, NULL) == NSPR_LAEUFT) warte(100), versuche += nspr_lage(S, NULL) == NSPR_LAEUFT, abgelehnt += nspr_lage(S, NULL) == NSPR_LAEUFT && mini(m, "starten") == 409;
    PRUEFE(versuche > 300 && abgelehnt == versuche, "%d von %d Starts abgelehnt", abgelehnt, versuche);
    PRUEFE(fertig(300000) && alle_auf(3), "alles französisch");
    nmi_frei(m);
    // Neustart mit gemerkten Seiten: Sonst sähe der ESP jetzt nach, welcher Satz da ist
    esp_aus();
    esp_an(true);
    zaehler_null();
    m = nmi_neu(K, &R);
    nmi_datei(m, datei, sizeof datei);
    warte(5000);
    PRUEFE(!HP.roh_nachrichten && mini(m, "starten") == 200, "Update gleich nach dem Neustart");
    warte(400000);
    PRUEFE(!HP.roh_nachrichten, "kein Blick, solange es läuft: %d", HP.roh_nachrichten);
    mini(m, "abbrechen");
    nmi_schnell(m, NULL, 0, T * 1000, 0, nichts_raus, NULL);
    warte(60000);
    PRUEFE(HP.roh_nachrichten && !gesamt() && alle_auf(3), "danach nur nachgesehen, nichts geschrieben");
    nmi_frei(m);
}

int main(int argc, char **argv)
{
    FILE *f = argc > 2 ? fopen(argv[1], "rb") : NULL;
    if (!f || !fread(g_vertrag, 1, sizeof g_vertrag - 1, f)) return 2;
    fclose(f);
    if (!(f = fopen(argv[2], "rb"))) return 2;
    g_datei_n = fread(g_datei, 1, sizeof g_datei, f);
    fclose(f);
    t_seitenbilder();
    t_app();
    t_betrieb_und_display();
    t_stoerungen();
    t_abbruch();
    t_werkzeug();
    t_hebel_nach_eco();
    t_kleines_display();
    esp_aus();
    printf("%d Prüfungen, %d Fehler\n", g_ok + g_schlecht, g_schlecht);
    return g_schlecht != 0;
}
