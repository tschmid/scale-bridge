#include "app.hpp"
#include "portal.hpp"
#include "esp_wifi.h"
#include "lwip/sockets.h"

namespace portal {
namespace {
std::mutex scanLock;
bool busy = false, failed = false;
uint32_t nextScan = 0;
Networks networks;

void serveDns(void*) {
    sockaddr_in bindTo{};
    bindTo.sin_family = AF_INET;
    bindTo.sin_port = htons(53);
    bindTo.sin_addr.s_addr = inet_addr(address);
    for (;;) {
        int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (fd >= 0 && bind(fd, (sockaddr*)&bindTo, sizeof(bindTo)) == 0) {
            printf("SB setup DNS ready\n");
            uint8_t packet[544];
            for (;;) {
                sockaddr_in client{};
                socklen_t len = sizeof(client);
                int n = recvfrom(fd, packet, 512, 0, (sockaddr*)&client, &len);
                if (n < 0)
                    break;
                if ((ntohl(client.sin_addr.s_addr) >> 8) != 0xc0a804)
                    continue;
                auto count = dnsReply(packet, n, sizeof(packet));
                if (count)
                    sendto(fd, packet, count, 0, (sockaddr*)&client, len);
            }
        }
        if (fd >= 0)
            close(fd);
        waitms(500);
    }
}
bool compatible(wifi_auth_mode_t mode) {
    return mode == WIFI_AUTH_WPA2_PSK || mode == WIFI_AUTH_WPA_WPA2_PSK ||
           mode == WIFI_AUTH_WPA3_PSK || mode == WIFI_AUTH_WPA2_WPA3_PSK;
}
void scanOnce() {
    // The station side of APSTA remains unassociated. Only this worker waits
    // for the scan, leaving the portal and DNS available to the phone.
    wifi_scan_config_t cfg{};
    cfg.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    cfg.scan_time.active.min = 30;
    cfg.scan_time.active.max = 100;
    bool ok = esp_wifi_scan_start(&cfg, true) == ESP_OK;
    uint16_t count = 0;
    if (ok)
        ok = esp_wifi_scan_get_ap_num(&count) == ESP_OK;
    count = std::min<uint16_t>(count, 96);
    std::vector<wifi_ap_record_t> rows(count);
    if (ok && count)
        ok = esp_wifi_scan_get_ap_records(&count, rows.data()) == ESP_OK;
    if (!ok || !count)
        esp_wifi_clear_ap_list();
    Networks fresh;
    if (ok)
        for (int i = 0; i < count; i++) {
            auto& ap = rows[i];
            auto name = (const char*)ap.ssid;
            addNetwork(fresh, {string(name, strnlen(name, 32)), ap.rssi, compatible(ap.authmode)});
        }
    sortNetworks(fresh);
    std::lock_guard<std::mutex> guard(scanLock);
    if (ok)
        networks.swap(fresh);
    failed = !ok;
    busy = false;
    printf("SB Wi-Fi scan %s, selectable=%d\n", ok ? "complete" : "failed",
           int(!networks.empty() && networks.front().supported));
}
} // namespace
void scan() {
    std::lock_guard<std::mutex> guard(scanLock);
    if (busy || uptime() < nextScan)
        return;
    nextScan = uptime() + 3;
    busy = true;
    if (xTaskCreate(
            [](void*) {
                scanOnce();
                vTaskDelete(nullptr);
            },
            "setup-scan", 6144, nullptr, 3, nullptr) != pdPASS) {
        failed = true;
        busy = false;
    }
}
string results() {
    std::lock_guard<std::mutex> guard(scanLock);
    auto doc = json(cJSON_CreateObject());
    cJSON_AddBoolToObject(doc.get(), "scanning", busy);
    cJSON_AddBoolToObject(doc.get(), "failed", failed);
    auto list = cJSON_AddArrayToObject(doc.get(), "networks");
    for (const auto& ap : networks) {
        auto item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "ssid", ap.name.c_str());
        cJSON_AddNumberToObject(item, "rssi", ap.signal);
        cJSON_AddBoolToObject(item, "supported", ap.supported);
        cJSON_AddItemToArray(list, item);
    }
    return stringify(doc.get());
}
void start() {
    if (xTaskCreate(serveDns, "setup-dns", 4096, nullptr, 4, nullptr) != pdPASS)
        printf("SB setup DNS unavailable, use direct IP\n");
    scan();
}
} // namespace portal
