// Erfundene Werte der HAL für Host und S08-Nachlauf: Beide müssen dieselben haben, sonst weichen HALLO_ANTWORT und DIAG ab.
#pragma once
#include "or_kern.h"

static void hd_werte(void)
{
    uint8_t i;
    or_hd.srs = 0x82;
    or_hd.grund = 4;
    or_hd.abschaltungen = 3;
    or_hd.fehler_esp = 0x0102;
    or_hd.fehler_anzeige = 0x0304;
    or_hd.takt_max_us = 0x1234;
    or_hd.stapel_frei = 0x0156;
    or_hd.icstrm = 0x66;
    or_hd.ftrim = 1;
    or_hd.lader = 2;
    or_hd.fsec = 0xFE;
    or_hd.fprot = 0x7F;
    or_hd.korrektur_aus = 1;
    for (i = 0; i < 8; i++) or_hd.uuid[i] = (uint8_t)(0xA0 + i);
    or_hd.prog_version = 0x0203;
    or_hd.prog_crc = 0x89ABCDEFUL;
}
