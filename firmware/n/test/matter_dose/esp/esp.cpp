// Was matter_dose.cpp vom ESP braucht, auf dem Rechner. NVS = ein Ordner (Umgebung NVS_ORDNER), je Eintrag eine Datei
#include "esp_timer.h"
#include "freertos/semphr.h"
#include "nvs.h"

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string.h>
#include <string>

int64_t esp_timer_get_time()
{
    using namespace std::chrono;
    static const auto t0 = steady_clock::now();
    return duration_cast<microseconds>(steady_clock::now() - t0).count() + 1;
}

struct Semaphor {
    std::mutex m;
    std::condition_variable c;
    int n;
    explicit Semaphor(int a) : n(a) {}
};
SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *) { return new Semaphor(1); }
SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t *) { return new Semaphor(0); }
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t t)
{
    std::unique_lock<std::mutex> l(s->m);
    const auto da = [s] { return s->n > 0; };
    if (t == portMAX_DELAY) s->c.wait(l, da);
    else if (!s->c.wait_for(l, std::chrono::milliseconds(t), da)) return pdFALSE;
    s->n--;
    return pdTRUE;
}
BaseType_t xSemaphoreGive(SemaphoreHandle_t s)
{
    std::lock_guard<std::mutex> l(s->m);
    if (s->n) return pdFALSE;
    s->n = 1;
    s->c.notify_one();
    return pdTRUE;
}

namespace fs = std::filesystem;
static fs::path ordner() { return getenv("NVS_ORDNER"); }
static fs::path datei(const char *k)   // Schlüssel des SDK enthalten „/“
{
    std::string t = k;
    for (char &c : t)
        if (c == '/') c = '_';
    return ordner() / t;
}
esp_err_t nvs_open(const char *, nvs_open_mode_t m, nvs_handle_t *h)
{
    *h = 1;
    if (m == NVS_READWRITE) fs::create_directories(ordner());
    return fs::exists(ordner()) ? ESP_OK : ESP_ERR_NVS_NOT_FOUND;
}
void nvs_close(nvs_handle_t) {}
esp_err_t nvs_get_blob(nvs_handle_t, const char *k, void *v, size_t *n)
{
    std::ifstream f(datei(k), std::ios::binary);
    if (!k[0] || !f) return ESP_ERR_NVS_NOT_FOUND;
    const std::string t((std::istreambuf_iterator<char>(f)), {});
    if (v && *n < t.size()) return ESP_FAIL;
    if (v) memcpy(v, t.data(), t.size());
    *n = t.size();
    return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t, const char *k, const void *v, size_t n)
{
    if (!k[0] || strlen(k) >= NVS_KEY_NAME_MAX_SIZE) return ESP_FAIL;
    std::ofstream f(datei(k), std::ios::binary | std::ios::trunc);
    f.write(static_cast<const char *>(v), static_cast<std::streamsize>(n));
    return f ? ESP_OK : ESP_FAIL;
}
esp_err_t nvs_erase_key(nvs_handle_t, const char *k) { return fs::remove(datei(k)) ? ESP_OK : ESP_ERR_NVS_NOT_FOUND; }
esp_err_t nvs_erase_all(nvs_handle_t)
{
    for (const auto &e : fs::directory_iterator(ordner())) fs::remove(e);
    return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t) { return ESP_OK; }
