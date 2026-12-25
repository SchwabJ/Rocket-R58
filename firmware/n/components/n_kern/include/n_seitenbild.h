// Seitenbilder des großen Displays je Sprache: auspacken und als JPEG kodieren (protokoll/erzeugt/seitenbilder.bin, gebaut von
// firmware/dwin/seitenbild.py).
//
// Als fertige JPEG wären acht Seiten in fünf Sprachen rund 770 KB, so viel Platz hat das Programm nicht. In der Datei steht je Seite
// einmal das Bild ohne Text und je Sprache nur, was davon abweicht. Das JPEG entsteht hier, Byte für Byte so wie in
// display_update.py (libjpeg, 4:2:0, Güte 95): Nur diese Form packt das Display nachweislich richtig aus. Länge und CRC jedes JPEG
// stehen in der Datei, ein abweichendes geht nie ans Display.
//
// Datei (alles Little Endian):
//   0  "RSB1"          4  u32 Länge        8  u32 CRC-32 ab Byte 12    12  u32 Kennung des Satzes (22_Config.bin, NSB_VP_KENNUNG)
//  16  u8 Seiten      17  u8 Sprachen     18  u16 Länge JPEG-Kopf      20  JPEG-Kopf, dann je Seite 68 Byte: u8 Seite, u8 0, u16 Farben,
//      u32 Ort (Farben als u16 RGB565, dahinter das Grundbild), 5 × u32 Ort der Sprache, 5 × u32 Länge des JPEG, 5 × u32 CRC-32 des JPEG
// Sprachen in der Reihenfolge der Einstellung „sprache“ (0 Italiano … 4 Svenska).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NSB_BREITE 320
#define NSB_HOEHE 480
#define NSB_SPRACHEN 5
#define NSB_SEITEN_MAX 16
#define NSB_FARBEN_MAX 512
#define NSB_VP_KENNUNG 0x317Eu           // zwei Worte, die sonst niemand beschreibt: So sagt das Display, welcher Satz darauf liegt
#define NSB_JPEG_MAX 65536u              // Puffer im Display ab VP 8000: 2 × 0x8000 Byte
#define NSB_ARBEIT (NSB_BREITE * NSB_HOEHE * 2u + NSB_MODELL * 2u)   // Byte, 2 ausgerichtet
#define NSB_MODELL (16u + 64u + 64u * NSB_FARBEN_MAX)

typedef struct {
    uint8_t seite;
    uint32_t laenge[NSB_SPRACHEN], crc[NSB_SPRACHEN];
} nsb_seite_t;

bool nsb_pruefen(const uint8_t *d, size_t n);                        // Aufbau und CRC der ganzen Datei
uint32_t nsb_kennung(const uint8_t *d);
int nsb_anzahl(const uint8_t *d);
nsb_seite_t nsb_seite(const uint8_t *d, int nr);                     // nr = 0 … nsb_anzahl() - 1
// JPEG der Seite nr in einer Sprache. arbeit: NSB_ARBEIT Byte, aus: mindestens laenge Byte. false = passt nicht zur CRC der Datei.
// Rechnet auf dem ESP einige Zehntelsekunden: nie unter der Kern-Sperre rufen
bool nsb_bauen(const uint8_t *d, int nr, int sprache, void *arbeit, uint8_t *aus);
uint32_t nsb_crc(const uint8_t *b, size_t n);

#ifdef __cplusplus
}
#endif
