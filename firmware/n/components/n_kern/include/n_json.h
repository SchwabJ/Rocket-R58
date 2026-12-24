// JSON-Schreiber für N: wachsender Puffer, Kommas und Schachtelung automatisch.
// Zahlen wie Python json: ganze Zahlen ohne Punkt, sonst die kürzeste Darstellung,
// die beim Zurücklesen denselben double ergibt. NaN/Inf werden null.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char *p;            // Text, immer nullterminiert (auch nach einem Fehler)
    size_t n;           // Länge ohne Null
    size_t kap;         // Kapazität des Puffers
    bool fehler;        // Speicher reichte nicht
    uint8_t tiefe;      // Schachtelung (höchstens 31)
    uint32_t erstes;    // Bit k: in Ebene k wurde noch nichts geschrieben
    bool nach_schluessel;
} n_json_t;

void nj_init(n_json_t *j, size_t start);
void nj_frei(n_json_t *j);
void nj_leeren(n_json_t *j);

void nj_obj(n_json_t *j);
void nj_obj_ende(n_json_t *j);
void nj_arr(n_json_t *j);
void nj_arr_ende(n_json_t *j);
void nj_key(n_json_t *j, const char *k);

void nj_str(n_json_t *j, const char *s);            // NULL → null
void nj_strn(n_json_t *j, const char *s, size_t n);
void nj_int(n_json_t *j, int64_t v);
void nj_zahl(n_json_t *j, double v);
void nj_rund(n_json_t *j, double v, int stellen);   // wie Python round(v, stellen)
void nj_bool(n_json_t *j, bool b);
void nj_null(n_json_t *j);
void nj_roh(n_json_t *j, const char *json);         // fertiges JSON als ein Wert

// Schlüssel und Wert in einem Aufruf
void nj_ks(n_json_t *j, const char *k, const char *s);
void nj_ki(n_json_t *j, const char *k, int64_t v);
void nj_kz(n_json_t *j, const char *k, double v);
void nj_kb(n_json_t *j, const char *k, bool b);
void nj_kn(n_json_t *j, const char *k);
void nj_kms(n_json_t *j, const char *k, int64_t ms);  // ms < 0 → null

// Text anhängen ohne JSON-Logik (für SSE-Rahmen usw.)
void nj_text(n_json_t *j, const char *s, size_t n);

// Hilfen
double n_runden(double v, int stellen);             // Python round(v, stellen) für double
void n_zahl_text(char *aus, size_t max, double v);  // kürzeste Darstellung

#ifdef __cplusplus
}
#endif
