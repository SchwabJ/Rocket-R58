// Verschlüsselung der neueren Meross-Steckdosen im eigenen Netz. Plattformneutral.
//
// Neuere Firmware (belegt für mss110 und mss210 mit Hardware 7/8) beantwortet Appliance.System.All im Klartext, schließt bei
// Appliance.Control.ToggleX aber die Verbindung ohne Antwort. Verschlüsselt geht beides. Belege, nur für das Protokoll:
// github.com/krahabb/meross_lan, Issues 456 und 470, merossclient/httpclient.py und protocol/message.py;
// github.com/albertogeniola/MerossIot, controller/mixins/encryption.py.
//   - Text = ganze Nachricht (Kopf und Nutzlast) als JSON, mit Nullen auf 16 Byte aufgefüllt (immer mindestens eine)
//   - AES-256-CBC, Startwert 16-mal das Zeichen „0“, Ergebnis in Base64
//   - Schlüssel = MD5 in Hex (32 Zeichen = 32 Byte) von uuid[3..21] + Kontoschlüssel[1..8] + MAC + Kontoschlüssel[10..27],
//     MAC klein mit Doppelpunkten. Sie steht auch in den letzten 12 Zeichen der uuid.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void nmu_wischen(void *p, size_t n);                                     // Geheimes überschreiben, der Compiler streicht es nicht
size_t nmu_b64(char *aus, size_t max, const void *d, size_t n);          // Länge ohne Schluss-0, 0 = passt nicht
bool nmu_b64_zurueck(char *t, size_t n, size_t *l);                      // an Ort und Stelle, ohne Schluss-0
void nmu_aes256_cbc(const uint8_t schluessel[32], uint8_t iv[16], uint8_t *d, size_t n, bool zu);   // n = Vielfaches von 16
bool nmu_uuid_mac(const char *uuid, char mac[13]);                       // 12 Hex-Zeichen klein, false = keine Meross-uuid
bool nmu_krypt_schluessel(const char *uuid, const char *schluessel, char aus[33]);   // false = uuid oder Schlüssel zu kurz
size_t nmu_verschliessen(const char schluessel[33], const char *text, size_t n, char *aus, size_t max);   // 0 = passt nicht
size_t nmu_oeffnen(const char schluessel[33], char *text, size_t n);     // an Ort und Stelle, Rückgabe Länge, 0 = unlesbar

#ifdef __cplusplus
}
#endif
