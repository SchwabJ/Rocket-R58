#include "n_dgus.h"

#include <string.h>

enum { SUCHE, KOPF2, LAENGE, DATEN };

uint16_t dgus_crc16_modbus(const uint8_t *d, size_t n)
{
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < n; i++) {
        crc ^= d[i];
        for (int b = 0; b < 8; b++) crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0xA001) : (uint16_t)(crc >> 1);
    }
    return crc;
}

dgus_rahmen_t dgus_zerlegen(const uint8_t *f, uint16_t n, bool crc_erwartet, int crc_bekannt)
{
    dgus_rahmen_t r;
    memset(&r, 0, sizeof r);
    r.crc = DGUS_CRC_KEINE;
    if (n < 4 || f[0] != 0x5A || f[1] != 0xA5 || f[2] < 1) return r;
    const uint16_t len = f[2];
    r.cmd = f[3];
    r.d = f + 4;
    const bool vollstaendig = n >= 3 + len;
    if (crc_bekannt != 2) {
        r.crc = (int8_t)crc_bekannt;
    } else if (vollstaendig && len >= 3) {
        const uint16_t soll = dgus_crc16_modbus(f + 3, (size_t)(len - 2));
        const uint16_t ist = (uint16_t)(f[3 + len - 2] | (f[3 + len - 1] << 8));
        r.crc = soll == ist ? DGUS_CRC_OK : (crc_erwartet ? DGUS_CRC_FALSCH : DGUS_CRC_KEINE);
    }
    r.dn = (uint16_t)(len - 1 - (r.crc == DGUS_CRC_KEINE ? 0 : 2));
    if (r.crc != DGUS_CRC_KEINE && len < 3) r.dn = 0;
    const uint16_t vorhanden = n > 4 ? (uint16_t)(n - 4) : 0;
    r.da = r.dn < vorhanden ? r.dn : vorhanden;
    r.gueltig = true;
    return r;
}

bool dgus_ist_ok_antwort(const dgus_rahmen_t *r)
{
    return r->cmd == 0x82 && r->dn == 2 && r->d[0] == 0x4F && r->d[1] == 0x4B;
}

int dgus_vp_woerter(const dgus_rahmen_t *r, dgus_wort_fn fn, void *ctx)
{
    int k = 0;
    if (!r->gueltig || r->crc == DGUS_CRC_FALSCH) return 0;
    if (r->cmd == 0x82 && r->da >= 4 && !dgus_ist_ok_antwort(r)) {
        const uint16_t adr = (uint16_t)(r->d[0] << 8 | r->d[1]);
        for (uint16_t i = 0; 2 + 2 * i + 1 < r->da; i++, k++)
            fn(ctx, (uint16_t)(adr + i), (uint16_t)(r->d[2 + 2 * i] << 8 | r->d[3 + 2 * i]));
    } else if (r->cmd == 0x83 && r->da >= 5) {
        const uint16_t adr = (uint16_t)(r->d[0] << 8 | r->d[1]);
        const uint16_t anzahl = r->d[2];
        for (uint16_t i = 0; i < anzahl && 3 + 2 * i + 1 < r->da; i++, k++)
            fn(ctx, (uint16_t)(adr + i), (uint16_t)(r->d[3 + 2 * i] << 8 | r->d[4 + 2 * i]));
    }
    return k;
}

uint16_t dgus_vp_bereich(const dgus_rahmen_t *r, uint16_t *adr)
{
    if (!r->gueltig || r->crc == DGUS_CRC_FALSCH) return 0;
    if (r->cmd == 0x82 && r->da >= 4 && !dgus_ist_ok_antwort(r)) {
        *adr = (uint16_t)(r->d[0] << 8 | r->d[1]);
        return (uint16_t)((r->da - 2) / 2);
    }
    if (r->cmd == 0x83 && r->da >= 5) {
        *adr = (uint16_t)(r->d[0] << 8 | r->d[1]);
        uint16_t n = (uint16_t)((r->da - 3) / 2);
        return n < r->d[2] ? n : r->d[2];
    }
    return 0;
}

// ------------------------------------------------------------------ Parser
static void roh_flush(dgus_parser_t *p)
{
    if (p->roh_n) {
        if (p->aus) p->aus(p->ctx, DGUS_ART_ROH, p->roh, p->roh_n);
        p->roh_n = 0;
    }
}

static void roh_add(dgus_parser_t *p, uint8_t b)
{
    if (p->roh_n >= sizeof(p->roh)) roh_flush(p);
    p->roh[p->roh_n++] = b;
}

static void zurueck(dgus_parser_t *p)
{
    p->n = 0;
    p->soll = 0;
    p->zustand = SUCHE;
}

void dgus_parser_init(dgus_parser_t *p, dgus_ausgabe_fn aus, void *ctx)
{
    memset(p, 0, sizeof *p);
    p->aus = aus;
    p->ctx = ctx;
    p->zustand = SUCHE;
}

void dgus_parser_rein(dgus_parser_t *p, uint8_t b, uint32_t jetzt_us)
{
    p->letztes_us = jetzt_us;
    switch (p->zustand) {
    case SUCHE:
        if (b == 0x5A) p->zustand = KOPF2;
        else roh_add(p, b);
        break;
    case KOPF2:
        if (b == 0xA5) {
            roh_flush(p);
            p->buf[0] = 0x5A;
            p->buf[1] = 0xA5;
            p->n = 2;
            p->zustand = LAENGE;
        } else if (b == 0x5A) {
            roh_add(p, 0x5A);  // 5A 5A A5: das erste 5A ist roh
        } else {
            roh_add(p, 0x5A);
            roh_add(p, b);
            p->zustand = SUCHE;
        }
        break;
    case LAENGE:
        if (b == 0) {
            roh_add(p, 0x5A);
            roh_add(p, 0xA5);
            roh_add(p, 0);
            zurueck(p);
            break;
        }
        p->buf[p->n++] = b;
        p->soll = (uint16_t)(3 + b);
        p->zustand = DATEN;
        break;
    case DATEN:
        p->buf[p->n++] = b;
        if (p->n >= p->soll) {
            if (p->aus) p->aus(p->ctx, DGUS_ART_RAHMEN, p->buf, p->n);
            zurueck(p);
        }
        break;
    default:
        zurueck(p);
    }
}

void dgus_parser_ruhe(dgus_parser_t *p, uint32_t jetzt_us, uint32_t luecke_us)
{
    if (jetzt_us - p->letztes_us <= luecke_us) return;
    if (p->zustand == KOPF2) {
        roh_add(p, 0x5A);
        p->zustand = SUCHE;
    } else if (p->zustand == LAENGE || p->zustand == DATEN) {
        if (p->aus) p->aus(p->ctx, DGUS_ART_BRUCH, p->buf, p->n);
        zurueck(p);
    }
    roh_flush(p);
}

dgus_rahmen_t dgus_kanal_rahmen(dgus_kanal_t *k, const uint8_t *f, uint16_t n)
{
    dgus_rahmen_t r = dgus_zerlegen(f, n, k->crc_erwartet, 2);
    k->rahmen++;
    if (r.crc == DGUS_CRC_OK) {
        k->crc_ok++;
        k->crc_erwartet = true;
    } else if (r.crc == DGUS_CRC_FALSCH) {
        k->crc_fehler++;
    }
    return r;
}
