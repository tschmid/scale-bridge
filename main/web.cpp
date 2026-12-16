#include "app.hpp"
#include "device.h"
#include "portal.hpp"
#include "esp_https_server.h"
#include "esp_ota_ops.h"
#include "esp_random.h"
#include "mbedtls/sha256.h"
#include "mbedtls/pk.h"
#include "mbedtls/pkcs5.h"
extern "C" {
#include "mbedtls/constant_time.h"
}
#include "mbedtls/platform_util.h"
extern const char home[] asm("_binary_index_html_start");
extern const char wizard[] asm("_binary_setup_html_start");
namespace {
constexpr char host[] = "scale-standalone.local";
string sid;
uint32_t expiry = 0, blocked = 0;
int failures = 0, owner = -1;
bool challenge = false;
httpd_handle_t server = nullptr;

string header(httpd_req_t* req, const char* key) {
    size_t n = httpd_req_get_hdr_value_len(req, key);
    if (!n || n > 1536)
        return "";
    string value(n, ' ');
    return httpd_req_get_hdr_value_str(req, key, value.data(), n + 1) == ESP_OK ? value : "";
}
esp_err_t send(httpd_req_t* r, const string& s, bool html = false) {
    httpd_resp_set_type(r, html ? "text/html; charset=utf-8" : "application/json");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    httpd_resp_set_hdr(r, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(r, "Referrer-Policy", "same-origin");
    httpd_resp_set_hdr(
        r, "Content-Security-Policy",
        "default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; connect-src "
        "'self'; base-uri 'none'; form-action 'self'; frame-ancestors 'none'");
    return httpd_resp_send(r, s.data(), s.size());
}
esp_err_t error(httpd_req_t* r, const string& msg) {
    auto j = json(cJSON_CreateObject());
    cJSON_AddStringToObject(j.get(), "error", msg.c_str());
    httpd_resp_set_status(r, "400 Bad Request");
    return send(r, stringify(j.get()));
}
bool authorized(httpd_req_t* r) {
    if (sid.empty() || uptime() >= expiry)
        return false;
    string cookie = header(r, "Cookie");
    string token = "__Host-bridge=" + sid;
    size_t pos = cookie.find(token);
    if (pos == string::npos || (pos && cookie[pos - 1] != ' ') ||
        (pos + token.size() < cookie.size() && cookie[pos + token.size()] != ';'))
        return false;
    return true;
}
string newSession(int person) {
    uint8_t bytes[24];
    esp_fill_random(bytes, sizeof(bytes));
    char token[49] = {};
    for (size_t i = 0; i < sizeof(bytes); ++i)
        snprintf(token + 2 * i, 3, "%02x", bytes[i]);
    owner = person;
    sid = token;
    expiry = uptime() + (person < 0 ? 1800 : 600);
    challenge = false;
    return "__Host-bridge=" + sid + "; Path=/; HttpOnly; Secure; SameSite=Strict";
}
void endSession() {
    sid.clear();
    expiry = 0;
    owner = -1;
    challenge = false;
    std::unique_lock<std::mutex> n(cloud, std::try_to_lock);
    if (n.owns_lock())
        clearChallenge();
}
void add(cJSON* j, const char* key, const string& s) {
    cJSON_AddStringToObject(j, key, s.c_str());
}
void add(cJSON* j, const char* key, const char* s) {
    cJSON_AddStringToObject(j, key, s);
}
void add(cJSON* j, const char* key, double d) {
    cJSON_AddNumberToObject(j, key, d);
}
string snapshot(httpd_req_t* r) {
    auto root = json(cJSON_CreateObject());
    auto j = root.get();
    bool logged = authorized(r);
    Lock lock(gate);
    add(j, "mode",
        !logged      ? (db->configured ? "login" : "setup")
        : owner >= 0 ? (challenge ? "mfa" : "garmin")
                     : "admin");
    if (logged && owner >= 0)
        add(j, "name", db->users[owner].name);
    if (!logged || owner >= 0)
        return stringify(j);
    add(j, "wifi", int(online));
    add(j, "clock", int(clockOK));
    add(j, "radio", db->armed ? radio : "Standby");
    add(j, "armed", db->armed);
    add(j, "live", db->live);
    add(j, "scale", db->scale);
    add(j, "candidate", candidate);
    add(j, "lb", db->lb);
    add(j, "fault", storageFault);
    add(j, "note", lastResult);
    auto a = cJSON_AddArrayToObject(j, "people");
    for (int i = 0; i < PEOPLE; i++) {
        Person& p = db->users[i];
        if (!p.name[0])
            continue;
        auto x = cJSON_CreateObject();
        cJSON_AddItemToArray(a, x);
        add(x, "id", i);
        add(x, "name", p.name);
        add(x, "dob", p.dob);
        add(x, "height", p.cm100 / 100.);
        add(x, "sex", p.female ? "Female" : "Male");
        add(x, "active", p.active);
        add(x, "linked", bool(p.refresh[0]));
        add(x, "low", p.low_g / 1000.);
        add(x, "high", p.high_g / 1000.);
    }
    auto list = cJSON_AddArrayToObject(j, "rows");
    for (auto& v : db->rows) {
        if (v.status == Empty || v.status == Discarded)
            continue;
        auto x = cJSON_CreateObject();
        cJSON_AddItemToArray(list, x);
        add(x, "id", v.id);
        add(x, "ts", v.ts);
        add(x, "kg", v.kg100 / 100.);
        add(x, "ohms", v.ohms);
        add(x, "pid", v.pid);
        add(x, "stage", v.status);
        if (v.m.fat10) {
            add(x, "fat", v.m.fat10 / 10.);
            add(x, "bmi", v.m.bmi10 / 10.);
            add(x, "water", v.m.water10 / 10.);
            add(x, "bone", v.m.bone100 / 100.);
            add(x, "muscle", v.m.muscle100 / 100.);
            add(x, "bmr", v.m.bmr);
        }
    }
    return stringify(j);
}
bool checkAdmin(const string& pass, const string& code) {
    if (uptime() < blocked || pass.size() < 12 || pass.size() > 160)
        return false;
    bool setup = !db->configured;
    if (setup) {
        if (code.size() != strlen(setup_code) ||
            mbedtls_ct_memcmp(code.data(), setup_code, code.size()))
            return false;
        esp_fill_random(db->salt, sizeof(db->salt));
    }
    uint8_t digest[32];
    if (mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256, (const uint8_t*)pass.data(), pass.size(),
                                      db->salt, sizeof(db->salt), 24000, sizeof(digest), digest))
        return false;
    if (!setup)
        return !mbedtls_ct_memcmp(digest, db->admin, 32);
    memcpy(db->admin, digest, 32);
    db->configured = true;
    return save();
}
bool hostOK(httpd_req_t* r) {
    string h = header(r, "Host");
    return h == host || h == string(host) + ":443";
}
bool postOK(httpd_req_t* r) {
    return hostOK(r) && header(r, "Origin") == string("https://") + host &&
           header(r, "X-Bridge") == "1";
}
Json payload(httpd_req_t* r) {
    if (r->content_len > 4096 || !r->content_len || header(r, "Content-Type") != "application/json")
        return json(nullptr);
    string data(r->content_len, 0);
    size_t pos = 0;
    while (pos < data.size()) {
        int n = httpd_req_recv(r, data.data() + pos, data.size() - pos);
        if (n <= 0)
            return json(nullptr);
        pos += n;
    }
    auto doc = json(cJSON_Parse(data.c_str()));
    mbedtls_platform_zeroize(data.data(), data.size());
    return doc;
}
string edit(cJSON* j, const string& op, int id) {
    if (storageFault)
        return "Storage failure. Restart and check the board.";
    bool valid = id >= 0 && id < PEOPLE && db->users[id].name[0];
    if (op == "profile") {
        if (id == -1) {
            for (int i = 0; i < PEOPLE; i++)
                if (!db->users[i].name[0]) {
                    id = i;
                    break;
                }
        } else if (!valid)
            return "Unknown profile.";
        if (id < 0)
            return "All six profile slots are in use.";
        for (int i = 0; i < PEOPLE; i++)
            if (i != id && str(j, "name") == db->users[i].name)
                return "Choose a unique name.";
        if (!profile(db->users[id], j))
            return "Check the height, birth date and limits.";
    } else if (op == "pause" && valid) {
        db->users[id].active = !db->users[id].active;
    } else if (op == "unlink" && valid) {
        put(db->users[id].refresh, "");
    } else if (op == "arm") {
        bool enable = num(j, "value") == 1;
        if (enable && (!clockOK || !db->scale[0]))
            return "Wait for network time and pair the scale first.";
        db->armed = enable;
        db->live = false;
    } else if (op == "live") {
        bool enable = num(j, "value") == 1;
        bool account = false;
        for (auto& p : db->users)
            if (p.active && p.refresh[0])
                account = true;
        if (enable && (!db->armed || !account))
            return "Start collection and link an active profile first.";
        db->live = enable;
    } else if (op == "pair") {
        if (db->armed || candidate.empty() || candidate != str(j, "address"))
            return "Use the recently detected scale while in standby.";
        put(db->scale, candidate);
    } else if (op == "units") {
        db->lb = !db->lb;
    } else {
        auto r = findRow(*db, uint32_t(num(j, "row")));
        if (!r)
            return "Reading not found.";
        if (op == "assign" && assign(*db, *r, id, true)) {
        } else if (op == "discard" && r->status == Review)
            r->status = Discarded;
        else if (op == "hold" && r->status == Queued) {
            r->pid = -1;
            r->status = Review;
            r->m = {};
            r->due = 0;
        } else if (op == "confirm" && r->status == Uncertain)
            r->status = Sent;
        else if (op == "retry" && r->status == Uncertain) {
            r->status = Queued;
            r->tries = 0;
            r->due = 0;
        } else
            return "That action is no longer available. Reload the dashboard.";
    }
    return save() ? "" : "Storage error. Change not applied.";
}
esp_err_t apiHandler(httpd_req_t* r) {
    if (!postOK(r))
        return error(r, "Open the dashboard at its local HTTPS address.");
    auto input = payload(r);
    auto j = input.get();
    if (!j)
        return error(r, "Invalid form.");
    string op = str(j, "op"), cookie;
    int id = int(num(j, "id", -1));
    if (op == "login") {
        if (uptime() < blocked)
            return error(r, "Wait a minute before trying again.");
        bool good;
        {
            Lock lock(gate);
            good = checkAdmin(str(j, "password"), str(j, "code"));
        }
        if (!good) {
            if (++failures >= 5) {
                blocked = uptime() + 60;
                failures = 0;
            }
            return error(r, "Check your sign-in details.");
        }
        failures = 0;
        endSession();
        cookie = newSession(-1);
    } else if (!authorized(r))
        return error(r, "Session expired. Reload to sign in.");
    else if (op == "logout") {
        endSession();
        cookie = "__Host-bridge=; Path=/; HttpOnly; Secure; SameSite=Strict; Max-Age=0";
    } else if (owner >= 0) {
        if (op != "garmin" || (field(j, "code") != nullptr) != challenge)
            return error(r, "Finish or cancel account linking.");
        string result = signIn(owner, j);
        challenge = result == "mfa";
        if (result == "linked") {
            endSession();
            return send(r, "{\"linked\":true}");
        }
        if (!challenge)
            return error(r, result);
    } else if (op == "link") {
        Lock lock(gate);
        if (id < 0 || id >= PEOPLE || !db->users[id].name[0])
            return error(r, "Choose a profile.");
        endSession();
        cookie = newSession(id);
    } else {
        // Prevent changing a destination while a request is in flight.
        std::unique_lock<std::mutex> net(cloud, std::try_to_lock);
        if (!net.owns_lock())
            return error(r, "Sync in progress. Try again in a moment.");
        string message;
        {
            Lock lock(gate);
            message = edit(j, op, id);
        }
        if (!message.empty())
            return error(r, message);
    }
    if (!cookie.empty())
        httpd_resp_set_hdr(r, "Set-Cookie", cookie.c_str());
    return send(r, "{}");
}
esp_err_t update(httpd_req_t* r) {
    if (!postOK(r) || !authorized(r) || owner >= 0)
        return error(r, "Administrator access required.");
    std::unique_lock<std::mutex> net(cloud, std::try_to_lock);
    if (!net.owns_lock() || db->armed)
        return error(r, "Switch to standby before updating.");
    auto part = esp_ota_get_next_update_partition(nullptr);
    if (!part || r->content_len <= 256 || r->content_len > part->size + 256)
        return error(r, "Invalid update size.");
    Bytes data(r->content_len);
    size_t pos = 0;
    while (pos < data.size()) {
        int n =
            httpd_req_recv(r, (char*)data.data() + pos, std::min(data.size() - pos, size_t(4096)));
        if (n <= 0)
            return error(r, "Upload interrupted.");
        pos += n;
    }
    mbedtls_pk_context ctx;
    mbedtls_pk_init(&ctx);
    uint8_t digest[32];
    size_t size = data.size() - 256;
    bool ok = !mbedtls_pk_parse_public_key(&ctx, (const uint8_t*)ota_pub, sizeof(ota_pub)) &&
              !mbedtls_sha256(data.data() + 256, size, digest, 0) &&
              !mbedtls_pk_verify(&ctx, MBEDTLS_MD_SHA256, digest, 32, data.data(), 256);
    mbedtls_pk_free(&ctx);
    if (!ok)
        return error(r, "Wrong device or invalid signature.");
    esp_ota_handle_t h;
    if (esp_ota_begin(part, size, &h) != ESP_OK)
        return error(r, "Cannot open update slot.");
    if (esp_ota_write(h, data.data() + 256, size) != ESP_OK) {
        esp_ota_abort(h);
        return error(r, "Flash write failed.");
    }
    if (esp_ota_end(h) != ESP_OK || esp_ota_set_boot_partition(part) != ESP_OK)
        return error(r, "Image validation failed.");
    restartSoon();
    return send(r, "{}");
}
void route(const char* path, httpd_method_t method, esp_err_t (*handler)(httpd_req_t*)) {
    httpd_uri_t uri{};
    uri.uri = path;
    uri.method = method;
    uri.handler = handler;
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &uri));
}
esp_err_t redirectSetup(httpd_req_t* r) {
    // Always land on the AP IP so Wi-Fi credentials never go to a probe host.
    httpd_resp_set_status(r, "302 Found");
    httpd_resp_set_hdr(r, "Location", portal::landing);
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    return httpd_resp_sendstr(r,
                              "<a href=\"http://192.168.4.1/\">Open Scale Bridge Wi-Fi setup</a>");
}
bool setupPost(httpd_req_t* r) {
    return portal::local(header(r, "Host")) && header(r, "Origin") == portal::origin;
}
} // namespace
void setupWifi() {
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.lru_purge_enable = true;
    cfg.max_open_sockets = 10;
    ESP_ERROR_CHECK(httpd_start(&server, &cfg));
    ESP_ERROR_CHECK(httpd_register_err_handler(
        server, HTTPD_404_NOT_FOUND,
        [](httpd_req_t* r, httpd_err_code_t) { return redirectSetup(r); }));
    route("/", HTTP_GET, [](httpd_req_t* r) {
        return portal::local(header(r, "Host")) ? send(r, wizard, true) : redirectSetup(r);
    });
    route("/networks", HTTP_GET, [](httpd_req_t* r) {
        return portal::local(header(r, "Host")) ? send(r, portal::results()) : redirectSetup(r);
    });
    route("/scan", HTTP_POST, [](httpd_req_t* r) {
        if (!setupPost(r) || header(r, "X-Bridge") != "1")
            return error(r, "Invalid origin.");
        portal::scan();
        return send(r, portal::results());
    });
    route("/wifi", HTTP_POST, [](httpd_req_t* r) {
        if (!setupPost(r))
            return error(r, "Invalid origin.");
        auto j = payload(r);
        string name = str(j.get(), "ssid"), pass = str(j.get(), "key");
        if (name.empty() || name.size() > 32 || pass.size() < 8 || pass.size() > 63)
            return error(r, "Check Wi-Fi details.");
        Lock lock(gate);
        put(db->ssid, name);
        put(db->wifi, pass);
        if (!save())
            return error(r, "Could not save.");
        restartSoon();
        return send(r, "{}");
    });
}
void startWeb() {
    httpd_ssl_config_t cfg = HTTPD_SSL_CONFIG_DEFAULT();
    cfg.servercert = (const uint8_t*)client_cert;
    cfg.servercert_len = sizeof(client_cert);
    cfg.prvtkey_pem = (const uint8_t*)tls_key;
    cfg.prvtkey_len = sizeof(tls_key);
    cfg.httpd.stack_size = 20480;
    cfg.httpd.max_open_sockets = 4;
    cfg.httpd.lru_purge_enable = true;
    cfg.httpd.max_resp_headers = 12;
    ESP_ERROR_CHECK(httpd_ssl_start(&server, &cfg));
    route("/", HTTP_GET, [](httpd_req_t* r) {
        return hostOK(r) ? send(r, home, true) : error(r, "Use scale-standalone.local.");
    });
    route("/state", HTTP_GET, [](httpd_req_t* r) {
        return hostOK(r) ? send(r, snapshot(r)) : error(r, "Invalid hostname.");
    });
    route("/action", HTTP_POST, apiHandler);
    route("/update", HTTP_POST, update);
    route("/health", HTTP_GET, [](httpd_req_t* r) { return send(r, "{\"ok\":true}"); });
}
