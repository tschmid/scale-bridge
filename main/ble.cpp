#include "app.hpp"
extern "C" {
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/ble_gap.h"
#include "host/ble_gatt.h"
}
namespace {
std::atomic<bool> ready{false}, connecting{false};
std::atomic<uint16_t> handle{BLE_HS_CONN_HANDLE_NONE};
std::atomic<uint32_t> retry{0}, deadline{0};
uint8_t own = 0;
uint16_t startH, endH, notifyH, writeH, cccd, desEnd;
bool finalSeen, unitSent, timeSent, withResponse;
string target;
void status(const char* s) {
    Lock lock(gate);
    radio = s;
}
void fail(uint16_t h) {
    status("Reconnecting");
    ble_gap_terminate(h, BLE_ERR_REM_USER_CONN_TERM);
}
int wrote(uint16_t h, const ble_gatt_error* err, ble_gatt_attr*, void*) {
    if (err->status)
        fail(h);
    return 0;
}
void sendCmd(uint16_t h, const Bytes& b) {
    if (b.empty())
        return;
    int rc = withResponse ? ble_gattc_write_flat(h, writeH, b.data(), b.size(), wrote, nullptr)
                          : ble_gattc_write_no_rsp_flat(h, writeH, b.data(), b.size());
    if (rc)
        fail(h);
}
int desc(uint16_t h, const ble_gatt_error* e, uint16_t, const ble_gatt_dsc* d, void*) {
    if (!e->status) {
        if (ble_uuid_u16(&d->uuid.u) == 0x2902)
            cccd = d->handle;
    } else {
        uint8_t on[] = {1, 0};
        if (e->status != BLE_HS_EDONE || !cccd ||
            ble_gattc_write_flat(h, cccd, on, 2, wrote, nullptr))
            fail(h);
        else
            status("Measuring");
    }
    return 0;
}
int chr(uint16_t h, const ble_gatt_error* e, const ble_gatt_chr* c, void*) {
    if (!e->status) {
        if (notifyH && desEnd == endH && c->def_handle > notifyH)
            desEnd = c->def_handle - 1;
        auto uuid = ble_uuid_u16(&c->uuid.u);
        if (uuid == 0xfff1)
            notifyH = c->val_handle;
        if (uuid == 0xfff2) {
            writeH = c->val_handle;
            withResponse = c->properties & BLE_GATT_CHR_PROP_WRITE;
        }
    } else if (e->status != BLE_HS_EDONE || !notifyH || !writeH ||
               ble_gattc_disc_all_dscs(h, notifyH, desEnd, desc, nullptr))
        fail(h);
    return 0;
}
int svc(uint16_t h, const ble_gatt_error* e, const ble_gatt_svc* s, void*) {
    if (!e->status) {
        startH = s->start_handle;
        desEnd = endH = s->end_handle;
    } else if (e->status != BLE_HS_EDONE || !startH ||
               ble_gattc_disc_all_chrs(h, startH, endH, chr, nullptr))
        fail(h);
    return 0;
}
void measurement(uint16_t h, os_mbuf* packet) {
    uint8_t b[32]{};
    int n = OS_MBUF_PKTLEN(packet);
    if (n < 4 || n > 32 || os_mbuf_copydata(packet, 0, n, b))
        return;
    Lock lock(gate);
    if (!db->armed || target != db->scale || !clockOK)
        return;
    if (b[1] != n || sum8(b, n - 1) != b[n - 1]) {
        lastResult = "Invalid packet checksum or length";
        return;
    }
    if ((b[0] == 0x12 && !unitSent) || (b[0] == 0x14 && !timeSent)) {
        if (b[0] == 0x12)
            unitSent = true;
        else
            timeSent = true;
        sendCmd(h, reply(b, n, now(), db->lb));
        return;
    }
    Row r{};
    if (finalSeen || !decode(b, n, r))
        return;
    r.ts = now();
    int id = capture(*db, r);
    if (id < 0) {
        lastResult = "Storage full. Resolve pending entries first.";
        return;
    }
    if (id > 0 && !save()) {
        lastResult = "Storage unavailable";
        return;
    }
    finalSeen = true;
    lastResult =
        !id ? "Duplicate suppressed" : (r.ohms ? "Weight and resistance captured" : "Weight only");
    Bytes ack = {0x1f, 5, b[2], 0x10};
    ack.push_back(sum8(ack.data(), 4));
    sendCmd(h, ack);
    deadline = uptime() + 2;
    printf("SB final captured=%d sensor=%d\n", id > 0, r.ohms != 0);
}
int gap(ble_gap_event* ev, void*) {
    switch (ev->type) {
    case BLE_GAP_EVENT_DISC: {
        const auto& a = ev->disc.addr;
        char addr[18];
        auto b = a.val;
        if (b[5] != 0xff || b[4] != 3 || b[3] != 0)
            return 0;
        snprintf(addr, sizeof(addr), "%02X:%02X:%02X:%02X:%02X:%02X", b[5], b[4], b[3], b[2], b[1],
                 b[0]);
        {
            Lock lock(gate);
            candidate = addr;
            if (!db->armed || strcmp(db->scale, addr) || !clockOK || uptime() < retry ||
                connecting.exchange(true))
                return 0;
            target = addr;
            radio = "Connecting";
        }
        if (ble_gap_disc_cancel() || ble_gap_connect(own, &a, 5500, nullptr, gap, nullptr)) {
            connecting = false;
            retry = uptime() + 2;
        }
        break;
    }
    case BLE_GAP_EVENT_CONNECT: {
        if (ev->connect.status) {
            connecting = false;
            retry = uptime() + 1;
            break;
        }
        handle = ev->connect.conn_handle;
        connecting = false;
        startH = endH = writeH = notifyH = cccd = 0;
        unitSent = timeSent = finalSeen = false;
        deadline = uptime() + 38;
        static const ble_uuid16_t id = BLE_UUID16_INIT(0xfff0);
        if (ble_gattc_disc_svc_by_uuid(handle, &id.u, svc, nullptr))
            fail(handle);
        break;
    }
    case BLE_GAP_EVENT_NOTIFY_RX:
        if (ev->notify_rx.conn_handle == handle && ev->notify_rx.attr_handle == notifyH)
            measurement(handle, ev->notify_rx.om);
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        retry = uptime() + (finalSeen ? 8 : 1);
        handle = BLE_HS_CONN_HANDLE_NONE;
        connecting = false;
        status("Between readings");
        break;
    }
    return 0;
}
} // namespace
void scanTick() {
    if (!ready)
        return;
    bool armed;
    {
        Lock lock(gate);
        armed = db->armed;
    }
    if (handle != BLE_HS_CONN_HANDLE_NONE) {
        if (!armed || uptime() >= deadline)
            ble_gap_terminate(handle, BLE_ERR_REM_USER_CONN_TERM);
        return;
    }
    if (connecting || ble_gap_disc_active() || uptime() < retry)
        return;
    ble_gap_disc_params p{};
    p.passive = 1;
    p.itvl = 0x60;
    p.window = 0x40;
    if (!ble_gap_disc(own, BLE_HS_FOREVER, &p, gap, nullptr))
        status("Listening");
}
void startRadio() {
    ESP_ERROR_CHECK(nimble_port_init());
    ble_hs_cfg.sync_cb = []() { ready = ble_hs_id_infer_auto(0, &own) == 0; };
    ble_hs_cfg.reset_cb = [](int) {
        ready = false;
        handle = BLE_HS_CONN_HANDLE_NONE;
        connecting = false;
    };
    nimble_port_freertos_init([](void*) {
        nimble_port_run();
        nimble_port_freertos_deinit();
    });
}
