// Nachbau des MC9S08PA32A, der fremde Programme ausführt: Rechenkern, Baugruppen, Display-Attrappe an SCI0.
// Duldsam statt streng: Unbekannte Register verhalten sich wie RAM und werden gemeldet. Der strenge Prüfer für unsere eigene
// Hardwareschicht ist firmware/original/test/hal/modell.py. Verhalten nach MC9S08PA60RM Rev. 3; Grenzen in ../LIESMICH.md.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
#define NIE (~(u64)0)
enum { PINLOG = 65536, TXLOG = 65536, RXQ = 4096, EELOG = 1024, GEN = 4, RESETS = 64 };
enum { G_WDOG = 1, G_BEFEHL, G_ADRESSE, G_BGND };

typedef struct { u8 sc, clk, mod, tof, gel; u64 ab, nt; u8 cnt; } Mtim;
typedef struct { u8 sc, csc[6], gel, cgel; u16 mod, cv[6], cnt, lies; u8 lz; u64 ab, nt, nc[6]; } Ftm;
typedef struct {
    u8 bdh, bdl, c1, c2, c3, s1, s2, gel, rd, tx, puffer, voll, idle_offen;
    u64 tx_t, rx_t, idle_t;
    u8 rxq[RXQ]; u32 rx_an, rx_ab;
} Sci;

typedef struct {
    // Rechenkern
    u8 a, x, h, v, hc, i, n, z, c, schlaeft, grund, isr;
    u16 sp, pc;
    u64 t, t0;                       // Bustakte
    double f, basis, us0;            // Bustakt in Hz, Takt vor BDIV, Zeit in us
    u8 ram[0x1040], reg[0x140], flash[0x8000], eeprom[256];
    u8 takte[512];
    u64 schritte;
    // Baugruppen
    u8 port[8], oe[8], ie[8], pe[8], aussen[8], ftm_da[8], ftm_p[8], da[8], pegel[8];
    Mtim mt[2];
    Ftm ftm[3];
    Sci sci[3];
    u8 ad_coco, ad_tiefe, ad_n, ad_k[8], ad_vor, ad_les; u16 ad_w[8]; u64 ad_t; u16 analog[32]; u32 adc_zahl[32];
    u64 wd_bis; u8 wd_folge[4]; u32 wd_zahl;
    u64 rtc_ab, rtc_nt; u8 rtc_if;
    u8 kbf[2], irqf;
    u8 nv_ix, nv_stat; u8 ccob[8][2]; u64 nv_t;
    u8 i2_s, i2_d, i2_phase, i2_lesen, i2_byte, i2_tut; u64 i2_t;
    u8 uhr_adr, uhr[256], uhr_z, uhr_erst, uhr_gewaehlt;                      // Zweidraht-Baustein, Adresse 0 = antwortet auf jede
    u8 bp_sda, bp_scl, bp_an, bl_sda, bl_scl, bl_eigen, bl_n, bl_phase, bl_neu; u16 bl_b;     // derselbe Baustein an zwei Portpins
    u8 spi_rf[2]; u64 spi_t[2];
    u16 crc, crc_p;
    u8 srs, irq_neu; u16 irq;
    u64 naechst;
    struct { u8 p, b, an; u64 halb, nt; } gen[GEN];
    // Anbindung
    u8 ftm_pin[2][3][6];             // [FTM2PS][Modul][Kanal] = Port << 3 | Bit, 0xFF = keiner
    u8 kbi_pin[2][8];
    u8 anzeige, anz_r[260]; u16 anz_n; u16 vp[65536]; u32 anz_rahmen, anz_kaputt; u8 vp_da[65536];
    // Aufzeichnung
    u32 pl_n; struct { double us; u8 p, b, w; } pl[PINLOG];
    double hoch[8][8], seit[8][8], stat_ab; u32 flanken[8][8];
    u32 tx_n[3]; u8 tx[3][TXLOG]; double tx_us[3][TXLOG];
    u32 ee_n; struct { double us; u8 a, w; } ee[EELOG];
    u32 rs_n; struct { double us; u16 pc; u8 grund; } rs[RESETS];
    u32 les_n[0x140], schr_n[0x140]; u16 les_pc[0x140];
    u32 i2_n; u8 i2_log[256];
    u8 besucht[0x8000];              // Bit 0 Hauptprogramm, Bit 1 in einer Unterbrechung
    u8 frei_oe[8], frei_da[8];       // Pegel im Moment der ersten Richtungsfreigabe
} N;

static u8 rd(N *n, u16 a);
static void wr(N *n, u16 a, u8 w);
static void plane(N *n);
static double us(const N *n) { return n->us0 + (double)(n->t - n->t0) * 1e6 / n->f; }
static u64 zyk(const N *n, double mikro) { u64 z = (u64)(mikro * n->f / 1e6); return z ? z : 1; }
static int ri(u16 a) { return a < 0x40 ? a : a >= 0x3000 && a < 0x3100 ? a - 0x3000 + 0x40 : -1; }
#define R(a) (n->reg[(a) < 0x40 ? (a) : (a) - 0x3000 + 0x40])

static void takt(N *n, double f)
{
    n->us0 = us(n); n->t0 = n->t; n->f = f;
}

// ------------------------------------------------------------------------------------------------- Zweidraht-Baustein
static int uhr_start(N *n, u8 b)
{
    if (n->i2_n < 256) n->i2_log[n->i2_n] = b;
    n->i2_n++;
    n->uhr_gewaehlt = !n->uhr_adr || (b & 0xFE) == n->uhr_adr;
    if (!(b & 1)) n->uhr_erst = 1;
    return n->uhr_gewaehlt;
}
static int uhr_schreib(N *n, u8 b)
{
    if (!n->uhr_gewaehlt) return 0;
    if (n->uhr_erst) { n->uhr_z = b; n->uhr_erst = 0; } else n->uhr[n->uhr_z++] = b;
    return 1;
}
static u8 uhr_lies(N *n) { return n->uhr_gewaehlt ? n->uhr[n->uhr_z++] : 0xFF; }

static int leitung(const N *n, u8 pin)
{
    int p = pin >> 3, b = pin & 7;
    return !(n->oe[p] >> b & 1) || (n->port[p] >> b & 1);
}
static void bus_pins(N *n)                       // zwei Portpins von Hand bedient
{
    if (!n->bp_an) return;
    int scl = leitung(n, n->bp_scl), sda = leitung(n, n->bp_sda);
    int linie = sda && n->bl_eigen;
    if (n->bl_scl && scl && sda != n->bl_sda && n->bl_eigen) {       // Start oder Stopp
        n->bl_phase = sda ? 0 : 1; n->bl_n = 0; n->bl_b = 0; n->bl_eigen = 1;
    } else if (scl && !n->bl_scl && n->bl_phase) {
        n->bl_b = (u16)(n->bl_b << 1 | linie); n->bl_n++;
    } else if (!scl && n->bl_scl && n->bl_phase) {
        if (n->bl_phase == 3) {                                      // Baustein sendet
            if (n->bl_n == 9) {
                if (n->bl_b & 1) { n->bl_phase = 0; n->bl_eigen = 1; goto fertig; }
                n->bl_n = 0; n->bl_b = 0; n->i2_byte = uhr_lies(n);
            }
            n->bl_eigen = n->bl_n < 8 ? n->i2_byte >> (7 - n->bl_n) & 1 : 1;
        } else if (n->bl_n == 8) {
            u8 b = (u8)n->bl_b; int ja;
            if (n->bl_phase == 1) { ja = uhr_start(n, b); n->bl_neu = ja ? (b & 1 ? 3 : 2) : 0; }
            else { ja = uhr_schreib(n, b); n->bl_neu = 2; }
            n->bl_eigen = !ja;
        } else if (n->bl_n == 9) {
            n->bl_phase = n->bl_neu; n->bl_n = 0; n->bl_b = 0; n->bl_eigen = 1;
            if (n->bl_phase == 3) { n->i2_byte = uhr_lies(n); n->bl_eigen = n->i2_byte >> 7; }
        }
    }
fertig:
    n->bl_scl = (u8)scl; n->bl_sda = (u8)sda;
}

// ------------------------------------------------------------------------------------------------- Pins
static u8 ein(const N *n, int p)
{
    u8 w = n->aussen[p];
    if (n->bp_an) {
        if (n->bp_sda >> 3 == p) w = (u8)((w & ~(1 << (n->bp_sda & 7))) | (leitung(n, n->bp_sda) && n->bl_eigen) << (n->bp_sda & 7));
        if (n->bp_scl >> 3 == p) w = (u8)((w & ~(1 << (n->bp_scl & 7))) | leitung(n, n->bp_scl) << (n->bp_scl & 7));
    }
    return w;
}
static void pins(N *n)
{
    double j = us(n);
    for (int p = 0; p < 8; p++) {
        u8 da = n->oe[p] | n->ftm_da[p], w = (u8)((n->port[p] & ~n->ftm_da[p]) | (n->ftm_p[p] & n->ftm_da[p])) & da;
        u8 neu_da = da & ~n->frei_oe[p];
        n->frei_oe[p] |= neu_da; n->frei_da[p] |= w & neu_da;
        u8 anders = (u8)((w ^ n->pegel[p]) | (da ^ n->da[p]));
        if (!anders) continue;
        for (int b = 0; b < 8; b++) if (anders >> b & 1) {
            if (n->pegel[p] >> b & 1) n->hoch[p][b] += j - n->seit[p][b];
            if ((w ^ n->pegel[p]) >> b & 1) {
                n->flanken[p][b]++;
                if (n->pl_n < PINLOG) { n->pl[n->pl_n].us = j; n->pl[n->pl_n].p = (u8)p; n->pl[n->pl_n].b = (u8)b; n->pl[n->pl_n].w = w >> b & 1; }
                n->pl_n++;
            }
            n->seit[p][b] = j;
        }
        n->pegel[p] = w; n->da[p] = da;
    }
    bus_pins(n);
}
static int ftm_ort(const N *n, int m, int k) { return n->ftm_pin[m == 2 ? R(0x3004) >> 4 & 1 : 0][m][k]; }

static void aendere(N *n, int p, int b, int w)
{
    int alt = n->aussen[p] >> b & 1;
    if (alt == w) return;
    n->aussen[p] = (u8)((n->aussen[p] & ~(1 << b)) | w << b);
    int ort = p << 3 | b;
    for (int m = 0; m < 2; m++) for (int k = 0; k < 8; k++)
        if (n->kbi_pin[m][k] == ort && R(0x307C + 2 * m) >> k & 1 && (R(0x307D + 2 * m) >> k & 1) == w) n->kbf[m] = 1;
    if (ort == 5 && n->reg[0x3B] & 0x10 && (n->reg[0x3B] >> 5 & 1) == w) n->irqf = 1;
    for (int m = 0; m < 3; m++) for (int k = 0; k < (m == 2 ? 6 : 2); k++) {
        u8 c = n->ftm[m].csc[k];
        if (ftm_ort(n, m, k) == ort && !(c & 0x30) && c & (w ? 4 : 8)) { n->ftm[m].cv[k] = n->ftm[m].cnt; n->ftm[m].csc[k] |= 0x80; }
    }
    n->irq_neu = 1;
}

// ------------------------------------------------------------------------------------------------- Zeitgeber
static u64 mt_p(const N *n, const Mtim *m)
{
    int s = m->clk >> 4 & 3, ps = m->clk & 15;
    u64 q = s == 0 ? 1 : (u64)(n->f / 15625.0);
    return q << (ps > 8 ? 8 : ps);
}
static u32 mt_m(const Mtim *m) { return m->mod ? m->mod + 1u : 256u; }
static u8 mt_cnt(const N *n, const Mtim *m) { return m->sc & 0x10 ? m->cnt : (u8)((n->t - m->ab) / mt_p(n, m) % mt_m(m)); }
static void mt_neu(N *n, Mtim *m, u8 cnt)
{
    m->cnt = cnt; m->ab = n->t - cnt * mt_p(n, m);
    m->nt = m->sc & 0x10 ? NIE : m->ab + mt_m(m) * mt_p(n, m);
}
static u64 ftm_p(const N *n, const Ftm *m)
{
    return (u64)((m->sc >> 3 & 3) == 1 ? 1 : (u64)(n->f / 15625.0)) << (m->sc & 7);
}
static u32 ftm_m(const Ftm *m) { return m->mod ? m->mod + 1u : 65536u; }
static int ftm_an(const Ftm *m) { return m->sc >> 3 & 3; }
static u16 ftm_cnt(const N *n, const Ftm *m) { return ftm_an(m) ? (u16)((n->t - m->ab) / ftm_p(n, m) % ftm_m(m)) : m->cnt; }
static void ftm_setz(N *n, int mi, int k, int w)
{
    int o = ftm_ort(n, mi, k);
    if (o == 0xFF) return;
    if (w < 0) w = !(n->ftm_p[o >> 3] >> (o & 7) & 1);
    n->ftm_p[o >> 3] = (u8)((n->ftm_p[o >> 3] & ~(1 << (o & 7))) | w << (o & 7));
}
static void ftm_pins(N *n)
{
    memset(n->ftm_da, 0, 8);
    for (int m = 0; m < 3; m++) for (int k = 0; k < (m == 2 ? 6 : 2); k++) {
        int o = ftm_ort(n, m, k);
        if (o != 0xFF && n->ftm[m].csc[k] & 0x30 && n->ftm[m].csc[k] & 0x0C) n->ftm_da[o >> 3] |= (u8)(1 << (o & 7));
    }
}
static void ftm_neu(N *n, int mi, u16 cnt)
{
    Ftm *m = &n->ftm[mi];
    m->cnt = cnt;
    u64 p = ftm_an(m) ? ftm_p(n, m) : 1;
    m->ab = n->t - cnt * p;
    m->nt = ftm_an(m) ? m->ab + ftm_m(m) * p : NIE;
    for (int k = 0; k < 6; k++) {
        m->nc[k] = NIE;
        if (!ftm_an(m) || !(m->csc[k] & 0x30)) continue;
        u64 q = m->ab + (u64)m->cv[k] * p;
        m->nc[k] = q > n->t ? q : q + ftm_m(m) * p;
        if (m->cv[k] >= ftm_m(m)) m->nc[k] = NIE;
        if (m->csc[k] & 0x20) ftm_setz(n, mi, k, (cnt < m->cv[k]) ^ !!(m->csc[k] & 4));
    }
    ftm_pins(n); pins(n);
}
static void rtc_neu(N *n)
{
    static const u16 a[8] = {0, 1, 2, 4, 8, 16, 32, 64}, b[8] = {0, 128, 256, 512, 1024, 2048, 100, 1000};
    int s = R(0x306B) >> 6 & 3, ps = R(0x306B) & 7;
    double f = s == 1 ? 1000.0 : s == 2 ? 32000.0 : s == 3 ? n->f : 0;
    u32 q = s & 1 ? b[ps] : a[ps], m = (u32)(R(0x306C) << 8 | R(0x306D)) + 1;
    n->rtc_ab = n->t;
    n->rtc_nt = ps && f > 0 ? n->t + (u64)(n->f / f * q * m) : NIE;
}
static void wd_neu(N *n)
{
    int s = R(0x3031) & 3;
    double f = s == 0 ? n->f : s == 1 ? 1000.0 : s == 2 ? 32000.0 : 0;
    double q = (double)(R(0x3034) << 8 | R(0x3035)) * (R(0x3031) & 0x10 ? 256 : 1);
    n->wd_bis = R(0x3030) & 0x80 && f > 0 ? n->t + (u64)(q * n->f / f) + 1 : NIE;
}

// ------------------------------------------------------------------------------------------------- SCI und Display-Attrappe
static u32 sbr(const Sci *s) { u32 b = (u32)(s->bdh & 0x1F) << 8 | s->bdl; return b ? b : 1; }
static void rx_an(N *n, int k, const u8 *d, u32 l, double ab_us)
{
    Sci *s = &n->sci[k];
    if (s->rx_an == s->rx_ab) s->rx_t = n->t + zyk(n, ab_us) + 160 * sbr(s);
    for (u32 i = 0; i < l && s->rx_an - s->rx_ab < RXQ; i++) s->rxq[s->rx_an++ % RXQ] = d[i];
    plane(n);
}
static u16 modbus(const u8 *p, int l)
{
    u16 c = 0xFFFF;
    while (l--) { c ^= *p++; for (int i = 0; i < 8; i++) c = c & 1 ? c >> 1 ^ 0xA001 : c >> 1; }
    return c;
}
static void antwort(N *n, u8 *r, int l)          // r[3..l) gefüllt; Kopf, Länge und CRC dazu
{
    u16 c = modbus(r + 3, l - 3);
    r[0] = 0x5A; r[1] = 0xA5; r[2] = (u8)(l - 1); r[l] = (u8)c; r[l + 1] = c >> 8;
    rx_an(n, 0, r, (u32)l + 2, 1000);
}
static void anzeige(N *n, u8 b)
{
    u8 *r = n->anz_r, a[270];
    if (n->anz_n >= 259) n->anz_n = 0;
    r[n->anz_n++] = b;
    if (n->anz_n == 1 && b != 0x5A) { n->anz_n = 0; return; }
    if (n->anz_n == 2 && b != 0xA5) { n->anz_n = 0; return; }
    if (n->anz_n < 3 || n->anz_n < 3 + r[2]) return;
    int l = r[2]; n->anz_n = 0;
    if (l < 5 || modbus(r + 3, l - 2) != (r[3 + l - 2] | r[3 + l - 1] << 8)) { n->anz_kaputt++; return; }
    n->anz_rahmen++;
    u16 vp = (u16)(r[4] << 8 | r[5]);
    if (r[3] == 0x82) {
        for (int i = 0; i < (l - 5) / 2; i++) { n->vp[(u16)(vp + i)] = (u16)(r[6 + 2 * i] << 8 | r[7 + 2 * i]); n->vp_da[(u16)(vp + i)] = 1; }
        a[3] = 0x82; a[4] = 0x4F; a[5] = 0x4B;
        antwort(n, a, 6);
    } else if (r[3] == 0x83 && r[6] <= 120) {
        a[3] = 0x83; a[4] = r[4]; a[5] = r[5]; a[6] = r[6];
        for (int i = 0; i < r[6]; i++) { a[7 + 2 * i] = n->vp[(u16)(vp + i)] >> 8; a[8 + 2 * i] = (u8)n->vp[(u16)(vp + i)]; }
        antwort(n, a, 7 + 2 * r[6]);
    }
}

// ------------------------------------------------------------------------------------------------- ADC, NVM
static void adc_start(N *n, u8 w)
{
    n->ad_coco = 0; n->ad_t = NIE;
    if ((w & 31) == 31) { n->ad_n = 0; return; }
    int tief = R(0x13) & 7;
    if (n->ad_n > 7) n->ad_n = 0;
    n->ad_k[n->ad_n++] = w & 31;
    if (n->ad_n > tief) n->ad_t = n->t + zyk(n, 15.0 * n->ad_n);
}
static void adc_fertig(N *n)
{
    int art = R(0x12) >> 2 & 3;
    for (int i = 0; i < n->ad_n; i++) {
        u16 w = n->analog[n->ad_k[i]];
        n->adc_zahl[n->ad_k[i]]++;
        n->ad_w[i] = art == 2 ? w : art == 1 ? w >> 2 : w >> 4;
    }
    n->ad_vor = n->ad_n; n->ad_les = 0; n->ad_coco = 1;
    n->ad_t = R(0x10) & 0x20 ? n->t + zyk(n, 15.0 * n->ad_n) : NIE;
    if (!(R(0x10) & 0x20)) n->ad_n = 0;
}
static void nvm(N *n)
{
    u8 (*c)[2] = n->ccob; u16 a = (u16)(c[1][0] << 8 | c[1][1]);
    double d = 100;
    n->nv_stat &= 0x7C;
    if (c[0][0] == 0x12 && a >= 0x3100 && a < 0x3200) { n->eeprom[a & 0xFE] = n->eeprom[a & 0xFF | 1] = 0xFF; d = 5000; }
    else if (c[0][0] == 0x11 && a >= 0x3100 && a < 0x3200) {
        for (int i = 2; i <= n->nv_ix; i++) {
            u8 z = (u8)(a + i - 2);
            n->eeprom[z] &= c[i][1];
            if (n->ee_n < EELOG) { n->ee[n->ee_n].us = us(n); n->ee[n->ee_n].a = z; n->ee[n->ee_n].w = n->eeprom[z]; }
            n->ee_n++;
        }
    } else if (c[0][0] == 0x0A && a >= 0x8000) { memset(n->flash + (a & 0x7E00), 0xFF, 512); d = 20000; }
    else if (c[0][0] == 0x06 && a >= 0x8000) for (int i = 2; i <= n->nv_ix; i++) for (int j = 0; j < 2; j++) n->flash[(a + 2 * (i - 2) + j) & 0x7FFF] &= c[i][j];
    else if (c[0][0] >= 0x07 && c[0][0] != 0x0A && c[0][0] < 0x0E) n->nv_stat |= 0x20;
    n->nv_t = n->t + zyk(n, d);
}

// ------------------------------------------------------------------------------------------------- Register
static u8 lies_reg(N *n, u16 a)
{
    int r = ri(a);
    n->les_n[r]++; n->les_pc[r] = n->pc;
    if (a < 8) { u8 e = n->ie[a] & ~n->oe[a]; return (u8)((n->port[a] & ~e) | (ein(n, a) & e)); }
    if (a >= 0x30B0 && a < 0x30B8) return n->oe[a & 7];
    if (a >= 0x30B8 && a < 0x30C0) return n->ie[a & 7];
    if (a >= 0x30F0 && a < 0x30F8) return n->pe[a & 7];
    if (a >= 0x18 && a < 0x20) {
        Mtim *m = &n->mt[a >> 2 & 1];
        switch (a & 3) {
        case 0: m->gel = m->tof; return (u8)(m->tof << 7 | (m->sc & 0x50));
        case 1: return m->clk;
        case 2: return mt_cnt(n, m);
        default: return m->mod;
        }
    }
    int fm = a >= 0x20 && a < 0x2B ? 0 : a >= 0x30 && a < 0x3B ? 1 : a >= 0x30C0 && a < 0x30D7 ? 2 : -1;
    if (fm >= 0) {
        Ftm *m = &n->ftm[fm]; int o = a - (fm == 0 ? 0x20 : fm == 1 ? 0x30 : 0x30C0);
        if (o == 0) { m->gel = m->sc >> 7; return m->sc; }
        if (o == 1) { m->lies = ftm_cnt(n, m); return m->lies >> 8; }
        if (o == 2) return (u8)ftm_cnt(n, m);
        if (o == 3) return m->mod >> 8;
        if (o == 4) return (u8)m->mod;
        int k = (o - 5) / 3, q = (o - 5) % 3;
        if (q == 0) { if (m->csc[k] & 0x80) m->cgel |= (u8)(1 << k); return m->csc[k]; }
        return q == 1 ? m->cv[k] >> 8 : (u8)m->cv[k];
    }
    if (a >= 0x3080 && a < 0x3098) {
        Sci *s = &n->sci[(a - 0x3080) >> 3];
        switch (a & 7) {
        case 0: return s->bdh; case 1: return s->bdl; case 2: return s->c1; case 3: return s->c2;
        case 4: s->gel = s->s1; return s->s1;
        case 5: return s->s2; case 6: return s->c3;
        default: s->s1 &= (u8)~(s->gel & 0x3F); s->gel &= 0xC0; n->irq_neu = 1; return s->rd;
        }
    }
    switch (a) {
    case 0x10: return (u8)(n->ad_coco << 7 | (R(0x10) & 0x7F));
    case 0x14: return n->ad_w[n->ad_les & 7] >> 8;
    case 0x15: { u8 w = (u8)n->ad_w[n->ad_les & 7]; if (n->ad_les + 1 < n->ad_vor) n->ad_les++; else { n->ad_coco = 0; n->irq_neu = 1; } return w; }
    case 0x3B: return (u8)((n->reg[0x3B] & 0x73) | n->irqf << 3);
    case 0x3C: case 0x3D: return (u8)((n->reg[a] & 3) | n->kbf[a & 1] << 3);
    case 0x3000: return n->srs;
    case 0x3022: return n->nv_ix;
    case 0x3026: return n->nv_stat;
    case 0x302A: case 0x302B: return n->ccob[n->nv_ix][a & 1];
    case 0x3032: case 0x3033: return 0;
    case 0x303C: return (u8)(0x40 | (R(0x3038) & 4) << 2 | (R(0x3038) >> 6) << 2);
    case 0x303E: return (u8)(R(a) | (R(a) >> 7 & 1));
    case 0x3062: return n->crc >> 8;
    case 0x3063: return (u8)n->crc;
    case 0x306A: return (u8)(n->rtc_if << 7 | (R(a) & 0x7F));
    case 0x3073: return n->i2_s;
    case 0x3074:
        if ((R(0x3072) & 0xB0) == 0xA0 && n->i2_phase == 2) { n->i2_tut = 2; n->i2_t = n->t + zyk(n, 90); n->i2_s &= 0x7F; plane(n); }
        return n->i2_d;
    case 0x309B: case 0x30A3: return (u8)(0x20 | n->spi_rf[a == 0x30A3] << 7);
    case 0x309D: case 0x30A5: n->spi_rf[a == 0x30A5] = 0; return 0xFF;
    }
    return n->reg[r];
}

static void schreib_reg(N *n, u16 a, u8 w)
{
    int r = ri(a);
    n->schr_n[r]++; n->irq_neu = 1;
    if (a < 8) { n->port[a] = w; pins(n); return; }
    if (a >= 0x30B0 && a < 0x30B8) { n->oe[a & 7] = w; pins(n); return; }
    if (a >= 0x30B8 && a < 0x30C0) { n->ie[a & 7] = w; return; }
    if (a >= 0x30F0 && a < 0x30F8) { n->pe[a & 7] = w; return; }
    if (a >= 0x18 && a < 0x20) {
        Mtim *m = &n->mt[a >> 2 & 1]; u8 c = mt_cnt(n, m);
        switch (a & 3) {
        case 0:
            if ((m->gel && !(w & 0x80)) || w & 0x20) m->tof = 0;
            m->gel = 0; m->sc = w & 0x50; mt_neu(n, m, w & 0x20 ? 0 : c); break;
        case 1: m->clk = w; mt_neu(n, m, c); break;
        case 3: m->mod = w; m->tof = 0; mt_neu(n, m, 0); break;
        }
        plane(n); return;
    }
    int fm = a >= 0x20 && a < 0x2B ? 0 : a >= 0x30 && a < 0x3B ? 1 : a >= 0x30C0 && a < 0x30D7 ? 2 : -1;
    if (fm >= 0) {
        Ftm *m = &n->ftm[fm]; int o = a - (fm == 0 ? 0x20 : fm == 1 ? 0x30 : 0x30C0); u16 c = ftm_cnt(n, m);
        if (o == 0) { u8 tof = m->sc & 0x80; if (m->gel && !(w & 0x80)) tof = 0; m->gel = 0; m->sc = (u8)(tof | (w & 0x7F)); }
        else if (o < 3) c = 0;
        else if (o == 3) m->mod = (u16)(w << 8 | (m->mod & 0xFF));
        else if (o == 4) m->mod = (u16)((m->mod & 0xFF00) | w);
        else {
            int k = (o - 5) / 3, q = (o - 5) % 3;
            if (q == 0) { u8 f = m->csc[k] & 0x80; if (m->cgel >> k & 1 && !(w & 0x80)) f = 0; m->cgel &= (u8)~(1 << k); m->csc[k] = (u8)(f | (w & 0x7F)); }
            else if (q == 1) m->cv[k] = (u16)(w << 8 | (m->cv[k] & 0xFF));
            else m->cv[k] = (u16)((m->cv[k] & 0xFF00) | w);
        }
        ftm_neu(n, fm, c); plane(n); return;
    }
    if (a >= 0x3080 && a < 0x3098) {
        int k = (a - 0x3080) >> 3; Sci *s = &n->sci[k];
        switch (a & 7) {
        case 0: s->bdh = w; break;
        case 1:
            s->bdl = w;
            if (k == 0) {                        // belegt: SCI0 läuft mit 115200 Baud, daraus folgt der Bustakt
                double f = 16.0 * sbr(s) * 115200.0;
                if (f >= 2e6 && f <= 21e6) { n->basis = f * (1 << (R(0x3039) >> 5)); takt(n, f); wd_neu(n); }
            }
            break;
        case 2: s->c1 = w; break;
        case 3: s->c2 = w; break;
        case 5: s->s2 = w; break;
        case 6: s->c3 = w; break;
        case 7:
            if (!(s->c2 & 8)) break;
            s->s1 &= 0x3F; s->gel &= 0x3F;
            if (s->tx_t == NIE) { s->tx = w; s->s1 |= 0x80; s->tx_t = n->t + 160 * sbr(s); } else { s->puffer = w; s->voll = 1; }
            break;
        }
        plane(n); return;
    }
    u8 alt = n->reg[r];
    n->reg[r] = w;
    switch (a) {
    case 0x10: adc_start(n, w); break;
    case 0x3B: if (w & 4) n->irqf = 0; break;
    case 0x3C: case 0x3D: if (w & 4) n->kbf[a & 1] = 0; break;
    case 0x3004: ftm_pins(n); pins(n); break;
    case 0x3020: if (alt & 0x40) n->reg[r] = alt; else n->reg[r] = w | 0x80; break;     // FDIVLD; FDIVLCK sperrt bis zum Reset
    case 0x3022: n->nv_ix = w & 7; break;
    case 0x3028: n->reg[r] = w | 0x40; break;
    case 0x302A: case 0x302B: n->ccob[n->nv_ix][a & 1] = w; break;
    case 0x3026: n->nv_stat &= (u8)~(w & 0x30); if (w & 0x80 && n->nv_stat & 0x80) nvm(n); break;
    case 0x3032: case 0x3033:
        memmove(n->wd_folge, n->wd_folge + 1, 3); n->wd_folge[3] = w; n->reg[r] = alt;
        if (!memcmp(n->wd_folge, "\xA6\x02\xB4\x80", 4)) { n->wd_zahl++; wd_neu(n); }
        break;
    case 0x3030: case 0x3031: case 0x3034: case 0x3035: wd_neu(n); break;
    case 0x3039: takt(n, n->basis / (1 << (w >> 5))); wd_neu(n); break;
    case 0x3062: if (R(0x3068) & 2) n->crc = (u16)(w << 8 | (n->crc & 0xFF)); break;
    case 0x3063:
        if (R(0x3068) & 2) n->crc = (u16)((n->crc & 0xFF00) | w);
        else { u16 p = (u16)(R(0x3066) << 8 | R(0x3067)); n->crc ^= (u16)(w << 8); for (int i = 0; i < 8; i++) n->crc = (u16)(n->crc & 0x8000 ? n->crc << 1 ^ p : n->crc << 1); }
        break;
    case 0x306A: if (w & 0x80) n->rtc_if = 0; break;
    case 0x306B: case 0x306C: case 0x306D: rtc_neu(n); break;
    case 0x3072:
        if (w & 0x20 && (!(alt & 0x20) || w & 4)) { n->i2_phase = 1; n->i2_s |= 0x20; }
        if (!(w & 0x20) && alt & 0x20) { n->i2_phase = 0; n->i2_s &= (u8)~0x20; }
        n->reg[r] = w & 0xFB; break;
    case 0x3073: n->i2_s &= (u8)~(w & 0x12); break;
    case 0x3074: if ((R(0x3072) & 0xB0) == 0xB0) { n->i2_byte = w; n->i2_tut = 1; n->i2_t = n->t + zyk(n, 90); n->i2_s &= 0x7F; } break;
    case 0x309D: case 0x30A5: n->spi_t[a == 0x30A5] = n->t + zyk(n, 8); break;
    }
    plane(n);
}

static u8 rd(N *n, u16 a)
{
    if (a >= 0x8000) return n->flash[a - 0x8000];
    if (a >= 0x40 && a < 0x1040) return n->ram[a];
    if (a >= 0x3100 && a < 0x3200) return n->eeprom[a & 0xFF];
    if (ri(a) >= 0) return lies_reg(n, a);
    n->grund = G_ADRESSE; return 0;
}
static void wr(N *n, u16 a, u8 w)
{
    if (a >= 0x40 && a < 0x1040) n->ram[a] = w;
    else if (ri(a) >= 0) schreib_reg(n, a, w);
    else if (a < 0x3100 || (a >= 0x3200 && a < 0x8000)) n->grund = G_ADRESSE;
}

// ------------------------------------------------------------------------------------------------- Reset, Ereignisse
static void reset(N *n, u8 grund)
{
    if (grund) {
        if (n->rs_n < RESETS) { n->rs[n->rs_n].us = us(n); n->rs[n->rs_n].pc = n->pc; n->rs[n->rs_n].grund = grund; }
        n->rs_n++;
    }
    n->srs = grund == 0 ? 0x82 : grund == G_WDOG ? 0x20 : grund == G_ADRESSE ? 0x08 : 0x10;
    memset(n->reg, 0, sizeof n->reg);
    memset(n->port, 0, 8); memset(n->oe, 0, 8); memset(n->ie, 0, 8); memset(n->pe, 0, 8); memset(n->ftm_da, 0, 8); memset(n->ftm_p, 0, 8);
    memset(n->ftm, 0, sizeof n->ftm);
    for (int k = 0; k < 2; k++) { memset(&n->mt[k], 0, sizeof n->mt[k]); n->mt[k].sc = 0x10; n->mt[k].nt = NIE; n->kbf[k] = 0; n->spi_rf[k] = 0; n->spi_t[k] = NIE; }
    for (int k = 0; k < 3; k++) {
        n->ftm[k].nt = NIE; for (int j = 0; j < 6; j++) n->ftm[k].nc[j] = NIE;
        Sci *s = &n->sci[k]; memset(s, 0, sizeof *s); s->bdl = 4; s->s1 = 0xC0; s->tx_t = s->rx_t = s->idle_t = NIE;
    }
    R(0x10) = 0x1F; R(0x3004) = 0x0C; R(0x3030) = 0x80; R(0x3031) = 1; R(0x3035) = 4; R(0x3038) = 4; R(0x3039) = 0x20; R(0x3040) = 0x1C;
    R(0x3021) = n->flash[0x7F7F]; R(0x3028) = n->flash[0x7F7C]; R(0x3029) = n->flash[0x7F7D]; R(0x302C) = n->flash[0x7F7E]; R(0x3066) = 0x10; R(0x3067) = 0x21;
    n->crc = 0xFFFF;
    n->ad_t = n->nv_t = n->i2_t = n->rtc_nt = NIE; n->ad_coco = n->ad_n = n->irqf = n->rtc_if = 0;
    n->nv_stat = 0x80; n->nv_ix = 0; n->i2_s = 0x80; n->i2_phase = 0;
    n->bl_sda = n->bl_scl = n->bl_eigen = 1; n->bl_phase = 0; n->anz_n = 0;
    n->i = 1; n->h = 0; n->sp = 0xFF; n->schlaeft = n->isr = n->grund = 0;
    takt(n, n->basis / 2); wd_neu(n); pins(n);
    n->pc = (u16)(n->flash[0x7FFE] << 8 | n->flash[0x7FFF]);
    n->irq_neu = 1; n->irq = 0; plane(n);
}
#define MIN(x) if ((x) < m) m = (x)
static void plane(N *n)
{
    u64 m = n->wd_bis;
    MIN(n->mt[0].nt); MIN(n->mt[1].nt); MIN(n->ad_t); MIN(n->nv_t); MIN(n->i2_t); MIN(n->rtc_nt); MIN(n->spi_t[0]); MIN(n->spi_t[1]);
    for (int k = 0; k < 3; k++) {
        MIN(n->ftm[k].nt); for (int j = 0; j < 6; j++) MIN(n->ftm[k].nc[j]);
        MIN(n->sci[k].tx_t); MIN(n->sci[k].idle_t); if (n->sci[k].rx_an != n->sci[k].rx_ab) MIN(n->sci[k].rx_t);
    }
    for (int k = 0; k < GEN; k++) if (n->gen[k].an) MIN(n->gen[k].nt);
    n->naechst = m;
}
static void ereignisse(N *n)
{
    u64 t = n->t;
    if (t >= n->wd_bis) { reset(n, G_WDOG); return; }
    for (int k = 0; k < 2; k++) {
        while (t >= n->mt[k].nt) { n->mt[k].tof = 1; n->mt[k].nt += mt_m(&n->mt[k]) * mt_p(n, &n->mt[k]); }
        if (t >= n->spi_t[k]) { n->spi_rf[k] = 1; n->spi_t[k] = NIE; }
    }
    int neu = 0;
    for (int k = 0; k < 3; k++) {
        Ftm *m = &n->ftm[k]; u64 d = ftm_an(m) ? ftm_m(m) * ftm_p(n, m) : 1;
        while (t >= m->nt) {
            m->sc |= 0x80; m->nt += d;
            for (int j = 0; j < 6; j++) if (m->csc[j] & 0x20 && m->cv[j]) { ftm_setz(n, k, j, !(m->csc[j] & 4)); neu = 1; }
        }
        for (int j = 0; j < 6; j++) while (t >= m->nc[j]) {
            m->csc[j] |= 0x80; m->nc[j] += d; neu = 1;
            int els = m->csc[j] >> 2 & 3;
            if (m->csc[j] & 0x20) ftm_setz(n, k, j, els & 1); else if (els) ftm_setz(n, k, j, els == 1 ? -1 : els == 3);
        }
        Sci *s = &n->sci[k];
        if (t >= s->tx_t) {
            u8 b = s->tx;
            if (n->tx_n[k] < TXLOG) { n->tx[k][n->tx_n[k]] = b; n->tx_us[k][n->tx_n[k]] = us(n); }
            n->tx_n[k]++;
            if (s->voll) { s->tx = s->puffer; s->voll = 0; s->s1 |= 0x80; s->tx_t = t + 160 * sbr(s); } else { s->tx_t = NIE; s->s1 |= 0x40; }
            if (k == 0 && n->anzeige) anzeige(n, b);
        }
        if (s->rx_an != s->rx_ab && t >= s->rx_t) {
            u8 b = s->rxq[s->rx_ab++ % RXQ];
            if (s->c2 & 4) { if (s->s1 & 0x20) s->s1 |= 8; else { s->rd = b; s->s1 |= 0x20; } s->idle_t = t + 320 * sbr(s); }
            s->rx_t = t + 160 * sbr(s);
        }
        if (t >= s->idle_t) { s->idle_t = NIE; if (s->rx_an == s->rx_ab) s->s1 |= 0x10; }
    }
    if (t >= n->ad_t) adc_fertig(n);
    if (t >= n->nv_t) { n->nv_t = NIE; n->nv_stat |= 0x80; }
    if (t >= n->rtc_nt) { u64 p = n->rtc_nt - n->rtc_ab; n->rtc_if = 1; n->rtc_ab = n->rtc_nt; n->rtc_nt += p; }
    if (t >= n->i2_t) {
        n->i2_t = NIE; n->i2_s |= 0x82;
        if (n->i2_tut == 2) n->i2_d = uhr_lies(n);
        else { int ja = n->i2_phase == 1 ? uhr_start(n, n->i2_byte) : uhr_schreib(n, n->i2_byte); n->i2_phase = 2; n->i2_s = (u8)((n->i2_s & 0xFE) | !ja); }
    }
    for (int k = 0; k < GEN; k++) while (n->gen[k].an && t >= n->gen[k].nt) {
        aendere(n, n->gen[k].p, n->gen[k].b, !(n->aussen[n->gen[k].p] >> n->gen[k].b & 1)); n->gen[k].nt += n->gen[k].halb;
    }
    if (neu) pins(n);
    n->irq_neu = 1; plane(n);
}
static void irq_suche(N *n)
{
    static const u16 cv[3] = {0xFFDE, 0xFFE4, 0xFFF2};
    n->irq_neu = 0; n->irq = 0;
    if (n->irqf && n->reg[0x3B] & 2) { n->irq = 0xFFFA; return; }
    for (int m = 2; m >= 0; m--) {
        int kn = m == 2 ? 6 : 2;
        for (int k = 0; k < kn; k++) if ((n->ftm[m].csc[k] & 0xC0) == 0xC0) { n->irq = (u16)(cv[m] - 2 * k); return; }
        if ((n->ftm[m].sc & 0xC0) == 0xC0) { n->irq = (u16)(cv[m] - 2 * kn); return; }
    }
    if (n->mt[0].tof && n->mt[0].sc & 0x40) { n->irq = 0xFFD8; return; }
    if (n->mt[1].tof && n->mt[1].sc & 0x40) { n->irq = 0xFFD6; return; }
    if (n->ad_coco && R(0x10) & 0x40) { n->irq = 0xFFD2; return; }
    for (int k = 0; k < 3; k++) {
        const Sci *s = &n->sci[k]; u16 v = (u16)(0xFFD0 - 6 * k);
        if (s->s1 & s->c3 & 15) { n->irq = v; return; }
        if ((s->s1 & 0x20 && s->c2 & 0x20) || (s->s1 & 0x10 && s->c2 & 0x10)) { n->irq = v - 2; return; }
        if ((s->s1 & 0x80 && s->c2 & 0x80) || (s->s1 & 0x40 && s->c2 & 0x40)) { n->irq = v - 4; return; }
    }
    if (n->i2_s & 2 && R(0x3072) & 0x40) { n->irq = 0xFFBA; return; }
    if (n->rtc_if && R(0x306A) & 0x40) { n->irq = 0xFFB8; return; }
    if (n->kbf[0] && n->reg[0x3C] & 2) { n->irq = 0xFFB4; return; }
    if (n->kbf[1] && n->reg[0x3D] & 2) { n->irq = 0xFFB2; return; }
    if (n->nv_stat & 0x80 && R(0x3024) & 0x80) n->irq = 0xFFB0;
}

// ------------------------------------------------------------------------------------------------- Rechenkern
static void push(N *n, u8 w) { wr(n, n->sp--, w); }
static u8 pull(N *n) { return rd(n, ++n->sp); }
static u8 ccr(const N *n) { return (u8)(n->v << 7 | 0x60 | n->hc << 4 | n->i << 3 | n->n << 2 | n->z << 1 | n->c); }
static void setz_ccr(N *n, u8 w) { n->v = w >> 7; n->hc = w >> 4 & 1; n->i = w >> 3 & 1; n->n = w >> 2 & 1; n->z = w >> 1 & 1; n->c = w & 1; }
static void unterbrich(N *n, u16 v)
{
    push(n, (u8)n->pc); push(n, n->pc >> 8); push(n, n->x); push(n, n->a); push(n, ccr(n));
    n->i = 1; n->schlaeft = 0; n->pc = (u16)(rd(n, v) << 8 | rd(n, v + 1));
}
static u8 hole(N *n)
{
    u16 p = n->pc++;
    if (p >= 0x8000) return n->flash[p - 0x8000];
    if (p >= 0x40 && p < 0x1040) return n->ram[p];
    n->grund = G_ADRESSE; return 0x9D;
}
static u16 hole2(N *n) { u16 h = hole(n); return (u16)(h << 8 | hole(n)); }
#define HX ((u16)(n->h << 8 | n->x))
static void setz_hx(N *n, u16 w) { n->h = w >> 8; n->x = (u8)w; }
static void nz(N *n, u8 w) { n->n = w >> 7; n->z = !w; }
static void logik(N *n, u8 w) { n->v = 0; nz(n, w); }
static void logik2(N *n, u16 w) { n->v = 0; n->n = w >> 15; n->z = !w; }
static u8 addiere(N *n, u8 m, u8 c)
{
    u16 r = (u16)(n->a + m + c);
    n->hc = ((n->a & 15) + (m & 15) + c) >> 4 & 1;
    n->v = (~(n->a ^ m) & (n->a ^ r)) >> 7 & 1; n->c = r >> 8 & 1; nz(n, (u8)r);
    return (u8)r;
}
static u8 minus(N *n, u8 a, u8 m, u8 c)
{
    u16 r = (u16)(a - m - c);
    n->v = ((a ^ m) & (a ^ r)) >> 7 & 1; n->c = r >> 8 & 1; nz(n, (u8)r);
    return (u8)r;
}
static void cphx(N *n, u16 m)
{
    u16 a = HX; u32 r = (u32)a - m;
    n->v = ((a ^ m) & (a ^ r)) >> 15 & 1; n->c = r >> 16 & 1; n->n = r >> 15 & 1; n->z = !(u16)r;
}
static u8 schieb(N *n, u8 r, u8 c) { n->c = c; nz(n, r); n->v = n->n ^ n->c; return r; }
static u8 rmw(N *n, u8 f, u8 w)
{
    u8 r;
    switch (f) {
    case 0: r = (u8)-w; n->v = r == 0x80; n->c = r != 0; nz(n, r); return r;
    case 3: r = (u8)~w; n->c = 1; logik(n, r); return r;
    case 4: return schieb(n, w >> 1, w & 1);
    case 6: return schieb(n, (u8)(w >> 1 | n->c << 7), w & 1);
    case 7: return schieb(n, (u8)(w >> 1 | (w & 0x80)), w & 1);
    case 8: return schieb(n, (u8)(w << 1), w >> 7);
    case 9: return schieb(n, (u8)(w << 1 | n->c), w >> 7);
    case 10: r = (u8)(w - 1); n->v = w == 0x80; nz(n, r); return r;
    case 12: r = (u8)(w + 1); n->v = w == 0x7F; nz(n, r); return r;
    case 13: logik(n, w); return w;
    default: logik(n, 0); return 0;
    }
}
static int bedingung(const N *n, u8 f)
{
    int j;
    switch (f >> 1) {
    case 0: j = 1; break;                                   // BRA BRN
    case 1: j = !(n->c | n->z); break;                      // BHI BLS
    case 2: j = !n->c; break;
    case 3: j = !n->z; break;
    case 4: j = !n->hc; break;
    case 5: j = !n->n; break;
    case 6: j = !n->i; break;                               // BMC BMS
    default: j = !(n->aussen[0] >> 5 & 1); break;           // BIL BIH: Pegel an IRQ (PTA5)
    }
    return j ^ (f & 1);
}
static void sprung(N *n, int ja) { int8_t r = (int8_t)hole(n); if (ja) n->pc = (u16)(n->pc + r); }
static void alu(N *n, u8 f, u16 a, int fest, u8 imm)        // fest: Operand ist imm statt Speicher bei a
{
#define M (fest ? imm : rd(n, a))
    switch (f) {
    case 0: n->a = minus(n, n->a, M, 0); break;
    case 1: minus(n, n->a, M, 0); break;
    case 2: n->a = minus(n, n->a, M, n->c); break;
    case 3: minus(n, n->x, M, 0); break;
    case 4: n->a &= M; logik(n, n->a); break;
    case 5: logik(n, n->a & M); break;
    case 6: n->a = M; logik(n, n->a); break;
    case 7: wr(n, a, n->a); logik(n, n->a); break;
    case 8: n->a ^= M; logik(n, n->a); break;
    case 9: n->a = addiere(n, M, n->c); break;
    case 10: n->a |= M; logik(n, n->a); break;
    case 11: n->a = addiere(n, M, 0); break;
    case 14: n->x = M; logik(n, n->x); break;
    case 15: wr(n, a, n->x); logik(n, n->x); break;
    }
#undef M
}
static void rmw_a(N *n, u8 f, u16 a)
{
    if (f == 15) { rmw(n, 15, 0); wr(n, a, 0); return; }
    u8 w = rmw(n, f, rd(n, a));
    if (f != 13) wr(n, a, w);
}
static u16 rd2(N *n, u16 a) { u8 h = rd(n, a); return (u16)(h << 8 | rd(n, (u16)(a + 1))); }
static void sthx(N *n, u16 a) { wr(n, a, n->h); wr(n, (u16)(a + 1), n->x); logik2(n, HX); }
static void dbnz(N *n, u16 a) { u8 w = (u8)(rd(n, a) - 1); int8_t r = (int8_t)hole(n); wr(n, a, w); if (w) n->pc = (u16)(n->pc + r); }
static void seite2(N *n)
{
    u8 o = hole(n), f = o & 15;
    n->t += n->takte[256 + o];
    switch (o >> 4) {
    case 6: {
        u16 a = (u16)(n->sp + hole(n));
        if (f == 1) sprung(n, n->a == rd(n, a)); else if (f == 11) dbnz(n, a);
        else if (f == 2 || f == 5 || f == 14) n->grund = G_BEFEHL; else rmw_a(n, f, a);
        return; }
    case 13: case 14: {
        if (f == 12 || f == 13) { n->grund = G_BEFEHL; return; }
        u16 a = (u16)(n->sp + (o >> 4 == 13 ? hole2(n) : hole(n)));
        alu(n, f, a, 0, 0); return; }
    }
    u16 w;
    switch (o) {
    case 0xAE: w = rd2(n, HX); break;
    case 0xBE: w = rd2(n, (u16)(HX + hole2(n))); break;
    case 0xCE: w = rd2(n, (u16)(HX + hole(n))); break;
    case 0xFE: w = rd2(n, (u16)(n->sp + hole(n))); break;
    case 0xF3: cphx(n, rd2(n, (u16)(n->sp + hole(n)))); return;
    case 0xFF: sthx(n, (u16)(n->sp + hole(n))); return;
    default: n->grund = G_BEFEHL; return;
    }
    setz_hx(n, w); logik2(n, w);
}
static void schritt(N *n)
{
    u16 p0 = n->pc;
    if (p0 >= 0x8000) n->besucht[p0 - 0x8000] |= n->isr ? 2 : 1;
    u8 o = hole(n), f = o & 15; u16 a; u8 w;
    n->t += n->takte[o]; n->schritte++;
    switch (o >> 4) {
    case 0: a = hole(n); w = rd(n, a) >> (o >> 1 & 7) & 1; n->c = w; sprung(n, w ^ (o & 1)); return;
    case 1: a = hole(n); w = rd(n, a); wr(n, a, (u8)(o & 1 ? w & ~(1 << (o >> 1 & 7)) : w | 1 << (o >> 1 & 7))); return;
    case 2: sprung(n, bedingung(n, f)); return;
    case 3:
        switch (f) {
        case 1: w = rd(n, hole(n)); sprung(n, n->a == w); return;
        case 2: a = rd2(n, hole2(n)); setz_hx(n, a); logik2(n, a); return;
        case 5: sthx(n, hole(n)); return;
        case 11: dbnz(n, hole(n)); return;
        case 14: cphx(n, rd2(n, hole2(n))); return;
        default: rmw_a(n, f, hole(n)); return;
        }
    case 4:
        switch (f) {
        case 1: w = hole(n); sprung(n, n->a == w); return;
        case 2: a = (u16)(n->x * n->a); n->x = a >> 8; n->a = (u8)a; n->hc = n->c = 0; return;
        case 5: a = hole2(n); setz_hx(n, a); logik2(n, a); return;
        case 11: n->a--; sprung(n, n->a != 0); return;
        case 14: w = rd(n, hole(n)); wr(n, hole(n), w); logik(n, w); return;
        default: n->a = rmw(n, f, n->a); return;
        }
    case 5:
        switch (f) {
        case 1: w = hole(n); sprung(n, n->x == w); return;
        case 2: a = (u16)(n->h << 8 | n->a);
            if (!n->x || a / n->x > 255) { n->c = 1; n->z = 0; return; }
            n->a = (u8)(a / n->x); n->h = (u8)(a % n->x); n->c = 0; n->z = !n->a; return;
        case 5: a = rd2(n, hole(n)); setz_hx(n, a); logik2(n, a); return;
        case 11: n->x--; sprung(n, n->x != 0); return;
        case 14: w = rd(n, hole(n)); wr(n, HX, w); setz_hx(n, (u16)(HX + 1)); logik(n, w); return;
        default: n->x = rmw(n, f, n->x); return;
        }
    case 6: case 7:
        a = HX;
        switch (o) {
        case 0x62: n->a = (u8)(n->a << 4 | n->a >> 4); return;
        case 0x65: cphx(n, hole2(n)); return;
        case 0x6E: w = hole(n); wr(n, hole(n), w); logik(n, w); return;
        case 0x72: {
            u8 lo = n->a & 15, hi = n->a >> 4, plus = 0;
            if (n->hc || lo > 9) plus = 6;
            if (n->c || hi > 9 || (hi == 9 && lo > 9)) { plus |= 0x60; n->c = 1; }
            n->a = (u8)(n->a + plus); nz(n, n->a); return; }
        case 0x75: cphx(n, rd2(n, hole(n))); return;
        case 0x7E: w = rd(n, a); wr(n, hole(n), w); setz_hx(n, (u16)(a + 1)); logik(n, w); return;
        }
        if (o >> 4 == 6) a = (u16)(a + hole(n));
        if (f == 1) { w = rd(n, a); setz_hx(n, (u16)(HX + 1)); sprung(n, n->a == w); }
        else if (f == 11) dbnz(n, a);
        else rmw_a(n, f, a);
        return;
    case 8: case 9:
        switch (o) {
        case 0x80: setz_ccr(n, pull(n)); n->a = pull(n); n->x = pull(n); a = pull(n); n->pc = (u16)(a << 8 | pull(n)); n->isr = 0; return;
        case 0x81: a = pull(n); n->pc = (u16)(a << 8 | pull(n)); return;
        case 0x82: n->grund = G_BGND; return;
        case 0x83: unterbrich(n, 0xFFFC); return;
        case 0x84: setz_ccr(n, n->a); return;
        case 0x85: n->a = ccr(n); return;
        case 0x86: n->a = pull(n); return;
        case 0x87: push(n, n->a); return;
        case 0x88: n->x = pull(n); return;
        case 0x89: push(n, n->x); return;
        case 0x8A: n->h = pull(n); return;
        case 0x8B: push(n, n->h); return;
        case 0x8C: n->h = 0; logik(n, 0); return;
        case 0x8E: case 0x8F: n->i = 0; n->schlaeft = 1; return;
        case 0x90: sprung(n, n->n == n->v); return;
        case 0x91: sprung(n, n->n != n->v); return;
        case 0x92: sprung(n, !n->z && n->n == n->v); return;
        case 0x93: sprung(n, n->z || n->n != n->v); return;
        case 0x94: n->sp = (u16)(HX - 1); return;
        case 0x95: setz_hx(n, (u16)(n->sp + 1)); return;
        case 0x96: sthx(n, hole2(n)); return;
        case 0x97: n->x = n->a; return;
        case 0x98: n->c = 0; return;
        case 0x99: n->c = 1; return;
        case 0x9A: n->i = 0; return;
        case 0x9B: n->i = 1; return;
        case 0x9C: n->sp = (u16)((n->sp & 0xFF00) | 0xFF); return;
        case 0x9D: return;
        case 0x9E: seite2(n); return;
        case 0x9F: n->a = n->x; return;
        default: n->grund = G_BEFEHL; return;
        }
    case 10:
        switch (f) {
        case 7: n->sp = (u16)(n->sp + (int8_t)hole(n)); return;
        case 12: n->grund = G_BEFEHL; return;
        case 13: { int8_t r = (int8_t)hole(n); push(n, (u8)n->pc); push(n, n->pc >> 8); n->pc = (u16)(n->pc + r); return; }
        case 15: setz_hx(n, (u16)(HX + (int8_t)hole(n))); return;
        default: alu(n, f, 0, 1, hole(n)); return;
        }
    case 11: a = hole(n); break;
    case 12: a = hole2(n); break;
    case 13: a = (u16)(HX + hole2(n)); break;
    case 14: a = (u16)(HX + hole(n)); break;
    default: a = HX; break;
    }
    if (f == 12) n->pc = a;
    else if (f == 13) { push(n, (u8)n->pc); push(n, n->pc >> 8); n->pc = a; }
    else alu(n, f, a, 0, 0);
}

// ------------------------------------------------------------------------------------------------- Schnittstelle zu Python
N *nb_neu(const u8 *flash, const u8 *eeprom, const u8 *takte, const u8 *ftm_pin, const u8 *kbi_pin)
{
    N *n = calloc(1, sizeof *n);
    memcpy(n->flash, flash, 0x8000); memcpy(n->eeprom, eeprom, 256); memcpy(n->takte, takte, 512);
    memcpy(n->ftm_pin, ftm_pin, sizeof n->ftm_pin); memcpy(n->kbi_pin, kbi_pin, sizeof n->kbi_pin);
    for (int i = 0; i < 0x1000; i++) n->ram[0x40 + i] = (u8)(i * 73 + 41);      // nach dem Einschalten steht nichts Verlässliches im RAM
    memset(n->aussen, 0xFF, 8);
    n->basis = 16e6; n->f = 8e6;
    reset(n, 0);
    return n;
}
N *nb_kopie(const N *q) { N *n = malloc(sizeof *n); memcpy(n, q, sizeof *n); return n; }
void nb_frei(N *n) { free(n); }
void nb_lauf(N *n, double dauer_us, u32 resets)              // resets: nach so vielen Resets abbrechen, 0 = nie
{
    double ziel = us(n) + dauer_us; u32 r0 = n->rs_n; int k = 0;
    while (1) {
        if (n->schlaeft) { if (n->naechst != NIE && n->naechst > n->t) n->t = n->naechst; else n->t += 100; } else schritt(n);
        if (n->grund) { u8 g = n->grund; n->grund = 0; reset(n, g); }
        if (n->t >= n->naechst) ereignisse(n);
        if (n->irq_neu) irq_suche(n);
        if (n->irq && !n->i) { n->schlaeft = 0; n->isr = 1; unterbrich(n, n->irq); n->t += 11; }
        if (!(++k & 15) && (us(n) >= ziel || (resets && n->rs_n - r0 >= resets))) return;
    }
}
void nb_schritt(N *n) { schritt(n); }
void nb_kern(N *n, const u16 *w, int setzen, u16 *aus)       // A X H CCR SP PC
{
    if (setzen) { n->a = (u8)w[0]; n->x = (u8)w[1]; n->h = (u8)w[2]; setz_ccr(n, (u8)w[3]); n->sp = w[4]; n->pc = w[5]; }
    aus[0] = n->a; aus[1] = n->x; aus[2] = n->h; aus[3] = ccr(n); aus[4] = n->sp; aus[5] = n->pc;
}
u8 *nb_ram(N *n) { return n->ram; }
u8 *nb_eeprom(N *n) { return n->eeprom; }
u8 *nb_besucht(N *n) { return n->besucht; }
u8 *nb_uhr(N *n) { return n->uhr; }
u16 *nb_vp(N *n) { return n->vp; }
u8 *nb_vp_da(N *n) { return n->vp_da; }
u16 *nb_analog(N *n) { return n->analog; }
u32 *nb_adc_zahl(N *n) { return n->adc_zahl; }
int nb_reg(const N *n, int a) { return R(a); }     // ohne Nebenwirkung
double nb_us(const N *n) { return us(n); }
double nb_takt(const N *n) { return n->f; }
double nb_schritte(const N *n) { return (double)n->schritte; }
void nb_ein(N *n, int p, int b, int w) { aendere(n, p, b, w); }
void nb_anzeige(N *n, int an) { n->anzeige = (u8)an; }
void nb_sende(N *n, int k, const u8 *d, u32 l) { rx_an(n, k, d, l, 100); }
void nb_uhr_pins(N *n, int an, int scl, int sda, int adr) { n->bp_an = (u8)an; n->bp_scl = (u8)scl; n->bp_sda = (u8)sda; n->uhr_adr = (u8)adr; }
void nb_generator(N *n, int k, int p, int b, double halb_us)
{
    n->gen[k].an = halb_us > 0; n->gen[k].p = (u8)p; n->gen[k].b = (u8)b; n->gen[k].halb = zyk(n, halb_us > 0 ? halb_us : 1); n->gen[k].nt = n->t + n->gen[k].halb; plane(n);
}
void nb_register(const N *n, u8 *oe, u8 *ie, u8 *pe, u8 *da, u8 *pegel, u8 *frei) {
    memcpy(oe, n->oe, 8); memcpy(ie, n->ie, 8); memcpy(pe, n->pe, 8); memcpy(da, n->da, 8); memcpy(pegel, n->pegel, 8); memcpy(frei, n->frei_da, 8);
}
void nb_zahlen(const N *n, u32 *z) { z[0] = n->anz_rahmen; z[1] = n->anz_kaputt; z[2] = n->rs_n; z[3] = n->ee_n; z[4] = n->pl_n; z[5] = n->i2_n; z[6] = n->wd_zahl; z[7] = n->tx_n[0]; z[8] = n->tx_n[1]; z[9] = n->tx_n[2]; }
void nb_stat_neu(N *n) { n->stat_ab = us(n); for (int p = 0; p < 8; p++) for (int b = 0; b < 8; b++) { n->hoch[p][b] = 0; n->seit[p][b] = n->stat_ab; n->flanken[p][b] = 0; } n->pl_n = 0; memset(n->besucht, 0, sizeof n->besucht); }
void nb_stat(const N *n, double *anteil, u32 *flanken)       // Anteil der Zeit auf 1 seit nb_stat_neu
{
    double j = us(n), d = j - n->stat_ab;
    for (int p = 0; p < 8; p++) for (int b = 0; b < 8; b++) {
        double h = n->hoch[p][b] + (n->pegel[p] >> b & 1 ? j - n->seit[p][b] : 0);
        anteil[8 * p + b] = d > 0 ? h / d : 0; flanken[8 * p + b] = n->flanken[p][b];
    }
}
u32 nb_pinlog(const N *n, u32 i, double *zeit) { *zeit = n->pl[i].us; return (u32)(n->pl[i].p << 8 | n->pl[i].b << 4 | n->pl[i].w); }
u32 nb_reset(const N *n, u32 i, double *zeit) { *zeit = n->rs[i].us; return (u32)(n->rs[i].grund << 16 | n->rs[i].pc); }
u32 nb_eelog(const N *n, u32 i, double *zeit) { *zeit = n->ee[i].us; return (u32)(n->ee[i].a << 8 | n->ee[i].w); }
const u8 *nb_tx(const N *n, int k) { return n->tx[k]; }
const double *nb_tx_us(const N *n, int k) { return n->tx_us[k]; }
const u8 *nb_i2log(const N *n) { return n->i2_log; }
void nb_zugriffe(N *n, u32 *les, u32 *schr, u16 *pc, int leeren)
{
    memcpy(les, n->les_n, sizeof n->les_n); memcpy(schr, n->schr_n, sizeof n->schr_n); memcpy(pc, n->les_pc, sizeof n->les_pc);
    if (leeren) { memset(n->les_n, 0, sizeof n->les_n); memset(n->schr_n, 0, sizeof n->schr_n); }
}
