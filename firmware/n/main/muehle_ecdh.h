// Schlüsseltausch mit neuerer Meross-Firmware (Appliance.Encrypt.ECDHE, P-256). Nur mbedTLS, auf dem Mac gegen RFC 5903 geprüft
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef int (*mecdh_zufall_t)(void *ctx, unsigned char *aus, size_t n);
bool mecdh_neu(mecdh_zufall_t zufall, uint8_t eigen[65], uint8_t geheim[32]);   // Schlüsselpaar: eigen = 04 X Y, geheim = privat
bool mecdh_gemeinsam(mecdh_zufall_t zufall, const uint8_t geheim[32], const uint8_t fremd[65], uint8_t aus[32]);   // X des Punkts

#ifdef __cplusplus
}
#endif
