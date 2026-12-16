#pragma once
#include "core.hpp"
#include <mutex>
#include <atomic>
#include <memory>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "cJSON.h"
using Lock = std::lock_guard<std::recursive_mutex>;
using Json = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;
inline Json json(cJSON* v) {
    return Json(v, cJSON_Delete);
}
inline cJSON* field(cJSON* v, const char* name) {
    return cJSON_GetObjectItemCaseSensitive(v, name);
}
inline string str(cJSON* v, const char* k) {
    auto s = cJSON_GetStringValue(field(v, k));
    return s ? s : "";
}
inline double num(cJSON* v, const char* k, double def = 0) {
    auto p = field(v, k);
    return cJSON_IsNumber(p) ? p->valuedouble : def;
}
inline string stringify(cJSON* x) {
    auto p = cJSON_PrintUnformatted(x);
    string r = p ? p : "";
    cJSON_free(p);
    return r;
}
template <size_t N> inline bool put(char (&out)[N], const string& s) {
    if (s.size() >= N)
        return false;
    memset(out, 0, N);
    memcpy(out, s.data(), s.size());
    return true;
}
inline uint32_t now() {
    return uint32_t(time(nullptr));
}
inline uint32_t uptime() {
    return uint32_t(esp_timer_get_time() / 1000000);
}
inline void waitms(int ms) {
    vTaskDelay(pdMS_TO_TICKS(ms));
}
extern State* db;
extern std::recursive_mutex gate;
extern std::mutex cloud;
extern std::atomic_bool online, clockOK;
extern string radio, lastResult, candidate;
extern bool storageFault;
bool load();
bool save(); // hold gate. Failure restores the last durable state.
bool profile(Person& p, cJSON* x);
void startRadio();
void scanTick();
void startWeb();
void setupWifi();
void syncTask(void*);
string signIn(int id, cJSON* input);
void clearChallenge();
void restartSoon();
inline bool pending(const Row& r) {
    return r.status == Review || r.status == Queued || r.status == Checking ||
           r.status == Uncertain;
}
