// Nachbau für waage_name_test.c: was main/waage_name.c vom ESP braucht. pruefen.sh legt neben eine Kopie von waage_name.c
// Header mit den echten Namen, die nur auf diese Datei zeigen.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "n_waage_kern.h"
#include "n_waage_ws.h"

#define ESP_LOGI(tag, ...) ((void)(tag))
#define CONFIG_N_HOSTNAME "rocket"
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_INTERNAL 2
void *heap_caps_malloc(size_t n, int art);
void heap_caps_free(void *p);
size_t heap_caps_get_free_size(int art);
int64_t esp_timer_get_time(void);

typedef struct mdns_result_s {
    struct mdns_result_s *next;
    const char *ip;
} mdns_result_t;
typedef struct mdns_search_once_s mdns_search_once_t;
#define MDNS_TYPE_A 1
mdns_search_once_t *mdns_query_async_new(const char *host, const char *dienst, const char *proto, uint16_t art, uint32_t ms, size_t max, void *ruf);
bool mdns_query_async_get_results(mdns_search_once_t *s, uint32_t ms, mdns_result_t **r, uint8_t *n);
int mdns_query_async_delete(mdns_search_once_t *s);
void mdns_query_results_free(mdns_result_t *r);

bool np_versuchen(void);
void np_freigeben(void);
extern n_kern_t *g_kern;
bool geraet_wlan_ok(void);
bool funk_fremd(void);
bool muehle_anlernen_laeuft(void);
void waage_name_takt(void);

#define AKKU_FREI_MIN 24000
#define AKKU_ANTWORT_MAX 4096
