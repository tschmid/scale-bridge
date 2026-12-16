#include "app.hpp"
#include "device.h"
#include "portal.hpp"
#include "esp_event.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_ota_ops.h"
#include "esp_log.h"
#include "esp_psram.h"
#include "mdns.h"
#include "driver/gpio.h"
#include "bootloader_random.h"
static bool setupOnly = false;
static std::atomic_bool rebooting{false};
void restartSoon() {
    if (!rebooting.exchange(true))
        xTaskCreate(
            [](void*) {
                waitms(1150);
                esp_restart();
            },
            "restart", 3072, nullptr, 3, nullptr);
}
static void events(void*, esp_event_base_t event, int32_t type, void*) {
    if (event == IP_EVENT && type == IP_EVENT_STA_GOT_IP)
        online = true;
    if (event == WIFI_EVENT && type == WIFI_EVENT_STA_DISCONNECTED)
        online = false;
}
static void wifiSetup() {
    setupOnly = true;
    esp_netif_create_default_wifi_ap();
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    wifi_config_t ap{};
    memcpy(ap.ap.ssid, "Scale Bridge Setup", 18);
    memcpy(ap.ap.password, ap_pass, strlen(ap_pass));
    ap.ap.max_connection = 2;
    ap.ap.channel = 6;
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    ESP_ERROR_CHECK(esp_wifi_start());
    setupWifi();
    portal::start();
    printf("SB setup network ready. No Garmin endpoints in setup mode.\n");
}
extern "C" void app_main() {
    esp_log_level_set("*", ESP_LOG_ERROR);
    setenv("TZ", SB_TIMEZONE, 1);
    tzset();
    if (!esp_psram_is_initialized()) {
        printf("SB PSRAM unavailable\n");
        return;
    }
    bootloader_random_enable();
    bool loaded = load();
    bootloader_random_disable();
    if (!loaded) {
        printf("SB cannot authenticate storage. Records left intact.\n");
        return;
    }
    const auto linked = std::count_if(db->users, db->users + PEOPLE, [](const Person& p) {
        return p.active && p.name[0] && p.refresh[0] && p.account[0];
    });
    printf("SB storage OK. PSRAM %u. Profiles %d. Linked %d. Radio %d. Sync %d.\n",
           unsigned(esp_psram_get_size()),
           int(std::count_if(db->users, db->users + PEOPLE,
                             [](const Person& p) { return !!p.name[0]; })),
           int(linked), db->armed, db->live);
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    cfg.nvs_enable = 0;
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, events, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, events, nullptr));
    gpio_set_direction(GPIO_NUM_0, GPIO_MODE_INPUT);
    gpio_pullup_en(GPIO_NUM_0);
    esp_netif_create_default_wifi_sta();
    if (db->ssid[0]) {
        wifi_config_t sta{};
        memcpy(sta.sta.ssid, db->ssid, strlen(db->ssid));
        memcpy(sta.sta.password, db->wifi, strlen(db->wifi));
        sta.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
        sta.sta.pmf_cfg.capable = true;
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta));
        ESP_ERROR_CHECK(esp_wifi_start());
        esp_wifi_set_ps(WIFI_PS_NONE);
        esp_wifi_connect();
        for (int i = 0; !online && i < 35; i++) {
            waitms(1000);
            if (!online && i % 6 == 5)
                esp_wifi_connect();
        }
        if (!online)
            esp_wifi_stop();
    }
    if (!online)
        wifiSetup();
    else {
        ESP_ERROR_CHECK(mdns_init());
        ESP_ERROR_CHECK(mdns_hostname_set("scale-standalone"));
        ESP_ERROR_CHECK(mdns_instance_name_set("Scale Bridge Standalone"));
        ESP_ERROR_CHECK(mdns_service_add(nullptr, "_https", "_tcp", 443, nullptr, 0));
        esp_sntp_config_t sync = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
        sync.sync_cb = [](timeval*) { clockOK = now() > 1700000000; };
        ESP_ERROR_CHECK(esp_netif_sntp_init(&sync));
        startWeb();
        startRadio();
        if (xTaskCreate(syncTask, "garmin", 17408, nullptr, 3, nullptr) != pdPASS)
            abort();
        printf("SB online. HTTPS and Bluetooth ready. Linked %d. Radio %d. Sync %d.\n", int(linked),
               db->armed, db->live);
    }
    int held = 0;
    for (unsigned tick = 1;; tick++) {
        waitms(500);
        if (tick == 24)
            esp_ota_mark_app_valid_cancel_rollback();
        if (setupOnly) {
            if (tick > 600 && db->ssid[0])
                esp_restart();
            continue;
        }
        if (!gpio_get_level(GPIO_NUM_0))
            held++;
        else
            held = 0;
        if (held >= 12) {
            Lock lock(gate);
            put(db->ssid, "");
            put(db->wifi, "");
            db->live = false;
            db->armed = false;
            if (save())
                restartSoon();
            held = 0;
        }
        if (!online && tick % 20 == 0)
            esp_wifi_connect();
        scanTick();
    }
}
