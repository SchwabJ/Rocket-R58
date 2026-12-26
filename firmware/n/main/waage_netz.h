// Was beide Waagen im Netz gemeinsam brauchen (waage_ws.c), für waage_zwei.c
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "esp_http_server.h"
#include "mdns.h"

bool waage_adresse_ok(const char *ip, uint8_t aus[4]);         // eine IPv4 im eigenen Netz
bool waage_v4(const mdns_result_t *r, char ip[16]);            // erste IPv4 der Antwort
bool waage_unter_der_tasse(const char *host, const char *ip);  // diese Waage ist im WLAN schon als erste eingerichtet
esp_err_t waage_antworten(httpd_req_t *req, const char *status, const char *json);
esp_err_t waage_ablehnen(httpd_req_t *req, const char *status, const char *text, const char *code);
