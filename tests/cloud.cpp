// Offline ESP-IDF transport shim. The production client constructs each request.
#include <cassert>
#include <cstring>
#include <deque>
#include <map>
#include <string>
#include <utility>
#include <cstdio>
#include <openssl/sha.h>
#include <openssl/evp.h>
using std::string;
int64_t esp_timer_get_time() {
    return 45000000;
}
int pdMS_TO_TICKS(int x) {
    return x;
}
void vTaskDelay(int) {
    assert(false);
}
void mbedtls_platform_zeroize(void* p, size_t n) {
    memset(p, 0, n);
}
int mbedtls_sha256(const unsigned char* src, size_t n, unsigned char* out, int) {
    return SHA256(src, n, out) ? 0 : -1;
}
int mbedtls_base64_encode(unsigned char* out, size_t cap, size_t* n, const unsigned char* src,
                          size_t len) {
    if (cap < 4 * ((len + 2) / 3) + 1)
        return -1;
    *n = EVP_EncodeBlock(out, src, len);
    return 0;
}
unsigned esp_random() {
    return 321;
}
enum { ESP_OK, HTTP_EVENT_ON_HEADER, HTTP_EVENT_ON_DATA, HTTP_METHOD_POST, esp_crt_bundle_attach };
using esp_err_t = int;
struct esp_http_client_event_t {
    void* user_data;
    int event_id;
    const char *header_key, *header_value, *data;
    int data_len;
};
struct esp_http_client_config_t {
    const char* url;
    int timeout_ms, buffer_size, buffer_size_tx, disable_auto_redirect, max_authorization_retries,
        crt_bundle_attach;
    int (*event_handler)(esp_http_client_event_t*);
    void* user_data;
    const char* user_agent;
    std::map<string, string> headers;
    int code;
    string body;
    bool post;
};
using Http = esp_http_client_config_t*;
Http esp_http_client_init(Http h) {
    return h;
}
int esp_http_client_set_header(Http h, const char* k, const char* v) {
    h->headers[k] = v;
    return 0;
}
int esp_http_client_set_method(Http h, int) {
    h->post = true;
    return 0;
}
int esp_http_client_set_post_field(Http h, const char* v, size_t n) {
    h->body.assign(v, n);
    return 0;
}
int esp_http_client_perform(Http);
int esp_http_client_get_status_code(Http h) {
    return h->code;
}
void esp_http_client_cleanup(Http) {}
#include "../main/garmin.cpp"
State data{};
State* db = &data;
std::recursive_mutex gate;
std::mutex cloud;
bool storageFault = false;
std::atomic_bool online{true}, clockOK{true};
string radio, lastResult, candidate;
State durable{};
bool save() {
    durable = data;
    return true;
}
struct Response {
    string endpoint;
    int code;
    string body;
};
std::deque<Response> mocks;
int esp_http_client_perform(Http h) {
    assert(!mocks.empty());
    auto v = mocks.front();
    mocks.pop_front();
    string u = h->url;
    assert(u.find(v.endpoint) != string::npos);
    assert(h->disable_auto_redirect);
    esp_http_client_event_t e{
        h->user_data, HTTP_EVENT_ON_HEADER, "Set-Cookie", "test=value; Secure", nullptr, 0};
    if (u == page)
        h->event_handler(&e);
    if (u.find("mobile/api/") != string::npos)
        assert(h->headers["Cookie"] == "test=value");
    if (u.find("upload-service") != string::npos || u.find("user-weight") != string::npos) {
        assert(h->post && h->headers["Authorization"] == "Bearer test");
        assert(durable.rows[0].status == Checking);
        if (u.find("upload-service") != string::npos)
            assert(h->body.find(".FIT") != string::npos);
        else
            assert(h->body.find("MANUAL") != string::npos);
    }
    if (!v.code)
        return -1;
    h->code = v.code;
    e.event_id = HTTP_EVENT_ON_DATA;
    e.data = v.body.data();
    e.data_len = int(v.body.size());
    h->event_handler(&e);
    return 0;
}
const Response tokens{"oauth/token", 200, R"({"access_token":"test","refresh_token":"renewed"})"};
const Response identityOK{"socialProfile", 200, R"({"profileId":123})"};
int main() {
    auto loginForm = json(cJSON_Parse(R"({"email":"demo@example.org","password":"test only"})"));
    auto code = json(cJSON_Parse(R"({"code":"012345"})"));
    mocks = {{"sign-in", 200, ""},
             {"api/login", 200, R"({"responseStatus":{"type":"MFA_REQUIRED"}})"},
             {"verifyCode", 200,
              R"({"responseStatus":{"type":"SUCCESSFUL"},"serviceTicketId":"example"})"},
             tokens,
             identityOK};
    assert(signIn(0, loginForm.get()) == "mfa");
    assert(signIn(1, code.get()) != "linked");
    assert(signIn(0, code.get()) == "linked");
    assert(mocks.empty() && binding::matches(data.users[0].account, "123"));
    auto& p = data.users[0];
    p.active = true;
    const auto tag = binding::fingerprint("123");
    assert(tag == p.account);
    assert(tag.size() == 23 && binding::matches(tag, "123") && !binding::matches(tag, "124"));
    assert(!binding::matches(tag, "") && !binding::matches(tag, tag));
    assert(binding::matches("123", "123") && !binding::matches("123", "124"));
    auto& r = data.rows[0];
    r.id = 1;
    r.kg100 = 7000;
    r.ts = 1797292800;
    r.pid = 0;
    r.status = Queued;
    r.due = 0;
    r.m.fat10 = 125;
    auto iso = json(cJSON_Parse(R"({"gmtTimestamp":"2026-12-15T00:00:00.000Z","weight":70000})"));
    assert(present(iso.get(), r));
    r.ts += 5;
    assert(!present(iso.get(), r));
    r.ts -= 5;
    syncOne();
    assert(r.status == Queued);
    data.live = true;
    online = false;
    syncOne();
    online = true;
    mocks = {tokens, identityOK, {"upload-service", 0, ""}};
    syncOne();
    assert(r.status == Checking && mocks.empty());
    data = durable; // reboot after unconfirmed upload
    r.due = 0;
    mocks = {
        tokens,
        identityOK,
        {"weight/range", 200, R"({"entries":[{"weight":70000,"timestampGMT":1797292800000}]})"}};
    syncOne();
    assert(r.status == Sent && mocks.empty());
    r.status = Queued;
    r.m = {};
    mocks = {tokens, identityOK, {"user-weight", 200, R"({"weight":70000})"}};
    syncOne();
    assert(r.status == Sent && mocks.empty());
    r.status = Queued;
    r.due = 0;
    r.m.fat10 = 125;
    mocks = {tokens,
             identityOK,
             {"upload-service", 200, R"({"detailedImportResult":{"failures":[{}]}})"}};
    syncOne();
    assert(r.status == Checking);
    for (int i = 0; i < 3; i++) {
        r.due = 0;
        mocks = {tokens, identityOK, {"weight/range", 200, "[]"}};
        syncOne();
    }
    assert(r.status == Uncertain);
    syncOne();
    assert(mocks.empty());
    r.status = Queued;
    r.due = 0;
    mocks = {tokens, {"socialProfile", 200, R"({"profileId":456})"}};
    syncOne();
    assert(!p.refresh[0] && r.status == Queued && mocks.empty());
    puts("Offline Garmin flow, MFA isolation, offline queue, interrupted FIT, reconciliation, "
         "weight-only, rejected import and account mismatch passed");
}
