// Absturz des ESP: Grund, Aufgabe und Aufrufkette überstehen den Neustart und stehen danach im Journal.
// Die Adressen löst xtensa-esp32s3-elf-addr2line mit der rocket_n.elf desselben Baus auf. Das Weitere (Ausgabe auf der Konsole, Neustart)
// macht ESP-IDF wie immer.
#include <stdint.h>
#include <esp_attr.h>
#include <esp_cpu_utils.h>
#include <esp_debug_helpers.h>
#include <esp_memory_utils.h>
#include <esp_private/cache_utils.h>
#include <esp_private/panic_internal.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <stdio.h>
#include <string.h>
#include <xtensa_context.h>

#include "plattform.h"

#define MERKER 0x41425354u
#define KETTE 14

extern char *g_panic_abort_details;   // ESP-IDF: Text von abort(), etwa „stack overflow in task …“

static RTC_NOINIT_ATTR struct {
    uint32_t merker, gegen;
    uint32_t pc[KETTE], n, ursache, adresse;
    char grund[96], aufgabe[16];
} s_a;

// Läuft im Absturz: nichts anfordern, nichts sperren, Texte im Flash nur bei eingeschaltetem Cache lesen
static void IRAM_ATTR text(char *ziel, size_t platz, const char *q)
{
    size_t i = 0;
    if (q && (esp_ptr_internal(q) || spi_flash_cache_enabled()))
        for (; i + 1 < platz && q[i]; i++) ziel[i] = q[i] >= ' ' && q[i] < 127 ? q[i] : ' ';
    ziel[i] = 0;
}

void __real_esp_panic_handler(panic_info_t *info);
void IRAM_ATTR __wrap_esp_panic_handler(panic_info_t *info)
{
    if (s_a.merker != MERKER) {       // ein Absturz im Absturz überschreibt den ersten nicht
        const XtExcFrame *f = info->frame;
        s_a.merker = MERKER;
        s_a.n = 0;
        s_a.grund[0] = s_a.aufgabe[0] = 0;
        s_a.ursache = (uint32_t)f->exccause;
        s_a.adresse = (uint32_t)f->excvaddr;
        s_a.pc[s_a.n++] = esp_cpu_process_stack_pc((uint32_t)f->pc);
        s_a.gegen = ~MERKER;
        esp_backtrace_frame_t b = {.pc = (uint32_t)f->pc, .sp = (uint32_t)f->a1, .next_pc = (uint32_t)f->a0, .exc_frame = f};
        while (s_a.n < KETTE && b.next_pc && esp_stack_ptr_is_sane(b.sp) && esp_backtrace_get_next_frame(&b)) s_a.pc[s_a.n++] = esp_cpu_process_stack_pc(b.pc);
        // FreeRTOS liegt hier im Flash (CONFIG_FREERTOS_PLACE_FUNCTIONS_INTO_FLASH): ohne Cache wäre der Aufruf der nächste Absturz
        const TaskHandle_t t = spi_flash_cache_enabled() ? xTaskGetCurrentTaskHandleForCore(info->core) : NULL;
        if (t) text(s_a.aufgabe, sizeof s_a.aufgabe, pcTaskGetName(t));
        text(s_a.grund, sizeof s_a.grund, g_panic_abort_details ? g_panic_abort_details : info->reason);
    }
    __real_esp_panic_handler(info);
}

// Einmal beim Start: true = es gab einen Absturz. Zwei Texte, weil ein Journaleintrag beides nicht fasst
bool absturz_text(char *grund, size_t gp, char *kette, size_t kp)
{
    const bool da = s_a.merker == MERKER && s_a.gegen == ~MERKER && s_a.n && s_a.n <= KETTE;
    if (da) {
        s_a.grund[sizeof s_a.grund - 1] = s_a.aufgabe[sizeof s_a.aufgabe - 1] = 0;
        snprintf(grund, gp, "Absturz in „%s“: %s (Ursache %lu, Adresse %08lx)", s_a.aufgabe, s_a.grund, (unsigned long)s_a.ursache, (unsigned long)s_a.adresse);
        int n = snprintf(kette, kp, "Absturz, Kette:");
        for (uint32_t i = 0; i < s_a.n && (size_t)n < kp; i++) n += snprintf(kette + n, kp - (size_t)n, " %08lx", (unsigned long)s_a.pc[i]);
    }
    s_a.merker = 0;
    return da;
}
