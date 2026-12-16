#include "app.hpp"
#include "device.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "esp_random.h"
#include "mbedtls/gcm.h"
#include "esp_heap_caps.h"
#include <cctype>
State* db;
static State* committed;
static nvs_handle_t nvs;
std::recursive_mutex gate;
std::mutex cloud;
bool storageFault = false;
std::atomic_bool online{false}, clockOK{false};
string radio = "Standby", lastResult, candidate;

static bool cryptBlob(uint8_t* plain, size_t n, uint8_t* packet, const char* purpose,
                      bool writing) {
    mbedtls_gcm_context ctx;
    mbedtls_gcm_init(&ctx);
    int rc = mbedtls_gcm_setkey(&ctx, MBEDTLS_CIPHER_ID_AES, storage_key, 256);
    auto aad = (const uint8_t*)purpose;
    if (!rc && writing) {
        esp_fill_random(packet, 12);
        rc = mbedtls_gcm_crypt_and_tag(&ctx, MBEDTLS_GCM_ENCRYPT, n, packet, 12, aad,
                                       strlen(purpose), plain, packet + 12, 16, packet + 12 + n);
    } else if (!rc) {
        rc = mbedtls_gcm_auth_decrypt(&ctx, n, packet, 12, aad, strlen(purpose), packet + 12 + n,
                                      16, packet + 12, plain);
    }
    mbedtls_gcm_free(&ctx);
    return !rc;
}
bool save() {
    Bytes enc(sizeof(State) + 28);
    bool ok = cryptBlob((uint8_t*)db, sizeof(State), enc.data(), "records-v1", true) &&
              nvs_set_blob(nvs, "records", enc.data(), enc.size()) == ESP_OK &&
              nvs_commit(nvs) == ESP_OK;
    if (ok)
        *committed = *db;
    else
        *db = *committed;
    storageFault = !ok;
    return ok;
}
bool profile(Person& p, cJSON* x) {
    string name = str(x, "name"), dob = str(x, "dob"), sex = str(x, "sex");
    double low = num(x, "low"), high = num(x, "high"), cm = num(x, "height");
    if (name.empty() || name.size() >= sizeof(p.name) || dob.size() != 10 ||
        !(low > 0 && high > low && high <= 181.5 && cm >= 40 && cm <= 250) ||
        (sex != "Male" && sex != "Female"))
        return false;
    int year, m, d;
    if (sscanf(dob.c_str(), "%4d-%2d-%2d", &year, &m, &d) != 3 || year < 1900 || year > 2100)
        return false;
    tm tm1{};
    tm1.tm_year = year - 1900;
    tm1.tm_mon = m - 1;
    tm1.tm_mday = d;
    tm1.tm_hour = 12;
    tm1.tm_isdst = -1;
    mktime(&tm1);
    if (tm1.tm_mon + 1 != m || tm1.tm_year + 1900 != year || tm1.tm_mday != d ||
        (clockOK && dob >= dateAt(now())))
        return false;
    put(p.name, name);
    put(p.dob, dob);
    p.female = sex == "Female";
    p.low_g = rnd(low * 1000);
    p.high_g = rnd(high * 1000);
    p.cm100 = rnd(cm * 100);
    p.active = true;
    return true;
}
bool load() {
    if (nvs_flash_init() != ESP_OK || nvs_open("sb", NVS_READWRITE, &nvs) != ESP_OK)
        return false;
    db = (State*)heap_caps_calloc(1, sizeof(State), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    committed = (State*)heap_caps_calloc(1, sizeof(State), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!db || !committed)
        return false;
    Bytes data(sizeof(State) + 28);
    size_t n = data.size();
    auto rc = nvs_get_blob(nvs, "records", data.data(), &n);
    if (rc == ESP_OK) {
        if (n != data.size() ||
            !cryptBlob((uint8_t*)db, sizeof(State), data.data(), "records-v1", false) ||
            db->format != 1)
            return false;
        *committed = *db;
        return true;
    }
    if (rc != ESP_ERR_NVS_NOT_FOUND)
        return false;
    db->format = 1;
    db->lb = true;
    return save();
}
