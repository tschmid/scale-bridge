#include "esp_random.h"
// Native Garmin Connect client. No remote bridge. One network transaction at a time.
#include "app.hpp"
#include "binding.hpp"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "mbedtls/base64.h"
#include "mbedtls/platform_util.h"
#include <map>
#include <strings.h>
namespace {
const string api = "https://connectapi.garmin.com";
const string login = "https://sso.garmin.com/mobile/";
const string service = "https://mobile.integration.garmin.com/gcm/ios";
const string clientId = "GARMIN_CONNECT_MOBILE_ANDROID_DI_2025Q2";
const string tokenURL = "https://diauth.garmin.com/di-oauth2-service/oauth/token";
const string grant = "https://connectapi.garmin.com/di-oauth2-service/oauth/grant/service_ticket";
const string jsonType = "application/json";
const string query =
    "?clientId=GCM_IOS_DARK&service=https%3A%2F%2Fmobile.integration.garmin.com%2Fgcm%2Fios";
const string page = login + "sso/en_US/sign-in" + query;
struct Challenge {
    std::map<string, string> cookies;
    string method;
    int person = -1;
    uint32_t until = 0;
} mfa;
struct Reply {
    int code = 0;
    string body;
    bool sso = false;
    bool skip = false;
    bool overflow = false;
    bool good() const {
        return code >= 200 && code < 300 && !overflow;
    }
    Json parse() const {
        return json(overflow ? nullptr : cJSON_Parse(body.c_str()));
    }
};
void wipe(string& x) {
    mbedtls_platform_zeroize(x.data(), x.size());
    x.clear();
}
string escape(const string& s) {
    string out;
    for (unsigned char ch : s) {
        if (isalnum(ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~')
            out += char(ch);
        else {
            char b[4];
            snprintf(b, 4, "%%%02X", ch);
            out += b;
        }
    }
    return out;
}
string basic() {
    string id = clientId + ":";
    unsigned char buf[128]{};
    size_t n = 0;
    mbedtls_base64_encode(buf, sizeof(buf), &n, (const uint8_t*)id.data(), id.size());
    return "Basic " + string((char*)buf, n);
}
esp_err_t event(esp_http_client_event_t* ev) {
    Reply& r = *(Reply*)ev->user_data;
    if (ev->event_id == HTTP_EVENT_ON_HEADER && r.sso && ev->header_key && ev->header_value &&
        !strcasecmp(ev->header_key, "Set-Cookie")) {
        string c = ev->header_value;
        c = c.substr(0, c.find(';'));
        size_t i = c.find('=');
        if (i > 0 && i < 100 && c.size() < 4096 && mfa.cookies.size() < 24)
            mfa.cookies[c.substr(0, i)] = c;
    }
    if (ev->event_id == HTTP_EVENT_ON_DATA && !r.skip && ev->data_len > 0) {
        if (r.body.size() + ev->data_len > 128 * 1024)
            r.overflow = true;
        else if (!r.overflow)
            r.body.append((char*)ev->data, ev->data_len);
    }
    return ESP_OK;
}
Reply request(const string& url, const string& auth = "", const string& body = "",
              const string& type = "") {
    Reply r;
    r.sso = url.rfind(login, 0) == 0;
    r.skip = url == page;
    if (!r.sso && url != tokenURL && url.rfind(api + "/", 0) != 0)
        return r;
    if (auth.find_first_of("\r\n") != string::npos)
        return r;
    esp_http_client_config_t cfg{};
    cfg.url = url.c_str();
    cfg.timeout_ms = 15000;
    cfg.buffer_size = 8192;
    cfg.buffer_size_tx = 12288;
    cfg.disable_auto_redirect = true;
    cfg.max_authorization_retries = -1;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.event_handler = event;
    cfg.user_data = &r;
    cfg.user_agent = "ScaleBridge/1.0 (ESP32-S3)";
    auto h = esp_http_client_init(&cfg);
    if (!h)
        return r;
    auto header = [&](const char* k, const string& v) {
        return esp_http_client_set_header(h, k, v.c_str()) == ESP_OK;
    };
    bool ok = header("Accept", r.skip ? "text/html" : "application/json") &&
              header("Accept-Encoding", "identity") && header("Accept-Language", "en-US");
    if (!auth.empty())
        ok = ok && header("Authorization", auth);
    if (r.sso && !r.skip) {
        string c;
        for (auto& v : mfa.cookies) {
            if (!c.empty())
                c += "; ";
            c += v.second;
        }
        if (!c.empty())
            ok = ok && header("Cookie", c);
        ok = ok && header("Origin", "https://sso.garmin.com") && header("Referer", page);
    }
    if (!type.empty()) {
        ok = ok && esp_http_client_set_method(h, HTTP_METHOD_POST) == ESP_OK &&
             header("Content-Type", type) &&
             esp_http_client_set_post_field(h, body.data(), body.size()) == ESP_OK;
    }
    if (ok && esp_http_client_perform(h) == ESP_OK)
        r.code = esp_http_client_get_status_code(h);
    esp_http_client_cleanup(h);
    return r;
}
struct Token {
    string access, refresh;
};
string failure(const Reply& r) {
    if (r.code == 429)
        return "Garmin rate limit. Wait before trying again.";
    if (r.code == 403)
        return "Garmin declined this connection. Try again later.";
    if (!r.code)
        return "No secure response from Garmin. Check Wi-Fi and time.";
    return "Garmin did not complete the request (HTTP " + std::to_string(r.code) + ").";
}
int exchangeToken(Token& token, const string& ticket) {
    string body = "client_id=" + clientId;
    if (ticket.empty())
        body += "&grant_type=refresh_token&refresh_token=" + escape(token.refresh);
    else
        body += "&grant_type=" + escape(grant) + "&service_ticket=" + escape(ticket) +
                "&service_url=" + escape(service);
    auto r = request(tokenURL, basic(), body, "application/x-www-form-urlencoded");
    wipe(body);
    if (!r.good())
        return r.overflow ? 0 : r.code;
    auto j = r.parse();
    token.access = str(j.get(), "access_token");
    auto fresh = str(j.get(), "refresh_token");
    if (!fresh.empty())
        token.refresh = fresh;
    return !token.access.empty() && !token.refresh.empty() &&
                   token.refresh.size() < sizeof(Person::refresh)
               ? 200
               : 0;
}
int identity(const Token& t, string& id) {
    auto r = request(api + "/userprofile-service/socialProfile", "Bearer " + t.access);
    if (!r.good())
        return r.overflow ? 0 : r.code;
    auto j = r.parse();
    double v = num(j.get(), "profileId");
    if (!(v > 0 && v < 9007199254740992. && floor(v) == v))
        return 0;
    id = std::to_string((uint64_t)v);
    return 200;
}
// The history endpoint has returned both millisecond epochs and ISO GMT.
bool sameTime(cJSON* j, const char* key, uint32_t stamp) {
    auto text = str(j, key);
    if (text.size() >= 19 && text[10] == 'T') {
        auto suffix = text.substr(19);
        if (!suffix.empty() && suffix[0] == '.') {
            size_t end = suffix.find_first_not_of("0123456789", 1);
            if (end == 1 || suffix.size() == 1)
                return false;
            suffix = end == string::npos ? "" : suffix.substr(end);
        }
        if (!suffix.empty() && suffix != "Z" && suffix != "+00:00")
            return false;
        for (int i = -2; i <= 2; i++)
            if (text.compare(0, 19, dateAt(stamp + i, true, true), 0, 19) == 0)
                return true;
        return false;
    }
    double ts = num(j, key, -1);
    if (!text.empty() && text.size() <= 13 && text.find_first_not_of("0123456789") == string::npos)
        ts = strtod(text.c_str(), nullptr);
    if (ts > 1e11)
        ts /= 1000;
    return std::abs(ts - stamp) <= 2;
}
bool present(cJSON* j, const Row& r, int depth = 0) {
    if (!j || depth > 9)
        return false;
    if (cJSON_IsObject(j)) {
        double weight = num(j, "weight", -9999);
        if (std::abs(weight - r.kg100 * 10) < 11 &&
            (sameTime(j, "timestampGMT", r.ts) || sameTime(j, "gmtTimestamp", r.ts)))
            return true;
    }
    for (auto item = j->child; item; item = item->next)
        if (present(item, r, depth + 1))
            return true;
    return false;
}
Reply post(const Row& r, const string& auth) {
    if (!r.m.fat10) {
        auto j = json(cJSON_CreateObject());
        cJSON_AddStringToObject(j.get(), "date", dateAt(r.ts).c_str());
        cJSON_AddStringToObject(j.get(), "dateTimestamp", dateAt(r.ts, false, true).c_str());
        cJSON_AddStringToObject(j.get(), "gmtTimestamp", dateAt(r.ts, true, true).c_str());
        cJSON_AddStringToObject(j.get(), "sourceType", "MANUAL");
        cJSON_AddStringToObject(j.get(), "unitKey", "kg");
        cJSON_AddNumberToObject(j.get(), "value", r.kg100 / 100.);
        return request(api + "/weight-service/user-weight", auth, stringify(j.get()), jsonType);
    }
    string sep = "sbForm" + std::to_string(esp_random());
    string content =
        "--" + sep +
        "\r\nContent-Disposition: form-data; name=\"file\"; "
        "filename=\"body_composition.fit\"\r\nContent-Type: application/octet-stream\r\n\r\n";
    content += fit(r);
    content += "\r\n--" + sep + "--\r\n";
    return request(api + "/upload-service/upload", auth, content,
                   "multipart/form-data; boundary=" + sep);
}
void syncOne() {
    std::unique_lock<std::mutex> net(cloud, std::try_to_lock);
    if (!net.owns_lock())
        return;
    if (mfa.until && uptime() > mfa.until)
        clearChallenge();
    if (!online || !clockOK)
        return;
    Row job{};
    Token t;
    string expected;
    {
        Lock lock(gate);
        if (!db->live || storageFault)
            return;
        for (auto& r : db->rows) {
            if ((r.status != Queued && r.status != Checking) || r.due > now() || r.pid < 0 ||
                r.pid >= PEOPLE)
                continue;
            Person& p = db->users[r.pid];
            if (p.active && p.refresh[0] && (!job.id || r.id < job.id))
                job = r;
        }
        if (!job.id)
            return;
        auto& p = db->users[job.pid];
        t.refresh = p.refresh;
        expected = p.account;
    }
    int code = exchangeToken(t, "");
    if (code == 200) {
        Lock lock(gate);
        auto& p = db->users[job.pid];
        if (strcmp(p.refresh, t.refresh.c_str()) && (!put(p.refresh, t.refresh) || !save()))
            return;
    }
    string id;
    if (code == 200)
        code = identity(t, id);
    {
        Lock lock(gate);
        Row* r = findRow(*db, job.id);
        if (!r || r->pid != job.pid || r->status != job.status || !db->live)
            return;
        if (code != 200 || !binding::matches(expected, id)) {
            if (code == 400 || code == 401 || (code == 200 && !binding::matches(expected, id))) {
                put(db->users[job.pid].refresh, "");
                lastResult = "Reconnect Garmin for this profile";
            } else
                lastResult = "Garmin unavailable. Retrying later.";
            r->due = now() + (code == 429 ? 1800 : 180);
            save();
            return;
        }
        if (job.status == Queued) {
            // Commit the uncertain state BEFORE crossing the network boundary.
            r->status = Checking;
            r->tries = 0;
            r->due = now() + 45;
            if (!save())
                return;
        }
    }
    string auth = "Bearer " + t.access;
    if (job.status == Checking) {
        auto rep = request(api + "/weight-service/weight/range/" + dateAt(job.ts - 86400) + "/" +
                               dateAt(job.ts + 86400) + "?includeAll=true",
                           auth);
        auto j = rep.parse();
        bool found = rep.good() && present(j.get(), job);
        Lock lock(gate);
        auto r = findRow(*db, job.id);
        if (!r || r->status != Checking)
            return;
        if (found) {
            r->status = Sent;
            lastResult = "Confirmed in Garmin";
        } else if (++r->tries >= 3) {
            r->status = Uncertain;
            lastResult = "Check Garmin before retrying";
        } else
            r->due = now() + 120;
        save();
        return;
    }
    auto rep = post(job, auth);
    auto j = rep.parse();
    auto detail = field(j.get(), "detailedImportResult");
    if (!detail)
        detail = j.get();
    auto failures = field(detail, "failures");
    auto successes = field(detail, "successes");
    bool ok = rep.good() && cJSON_IsObject(detail) && detail->child && !field(detail, "error") &&
              (!failures || (cJSON_IsArray(failures) && !cJSON_GetArraySize(failures))) &&
              (!successes || (cJSON_IsArray(successes) && cJSON_GetArraySize(successes) > 0));
    Lock lock(gate);
    auto r = findRow(*db, job.id);
    if (!r || r->status != Checking)
        return;
    if (ok) {
        r->status = Sent;
        lastResult = "Garmin accepted a weigh-in";
    } else
        lastResult = "Checking Garmin after upload";
    save();
    printf("SB upload accepted=%d HTTP=%d\n", ok, rep.code);
}
} // namespace
void clearChallenge() {
    mfa = Challenge{};
}
string signIn(int id, cJSON* input) {
    std::unique_lock<std::mutex> net(cloud, std::try_to_lock);
    if (!net.owns_lock())
        return "An upload is finishing. Try again shortly.";
    if (!online || !clockOK)
        return "Wait for network time before signing in.";
    bool second = field(input, "code") != nullptr;
    auto j = json(cJSON_CreateObject());
    if (second) {
        if (mfa.person != id || uptime() > mfa.until)
            return "Verification expired. Start again.";
        cJSON_AddStringToObject(j.get(), "mfaMethod", mfa.method.c_str());
        cJSON_AddStringToObject(j.get(), "mfaVerificationCode", str(input, "code").c_str());
        cJSON_AddBoolToObject(j.get(), "rememberMyBrowser", true);
        cJSON_AddArrayToObject(j.get(), "reconsentList");
        cJSON_AddBoolToObject(j.get(), "mfaSetup", false);
    } else {
        clearChallenge();
        if (str(input, "email").empty() || str(input, "password").empty())
            return "Enter both Garmin sign-in fields.";
        auto pre = request(page);
        if (!pre.good())
            return failure(pre);
        cJSON_AddStringToObject(j.get(), "username", str(input, "email").c_str());
        cJSON_AddStringToObject(j.get(), "password", str(input, "password").c_str());
        cJSON_AddBoolToObject(j.get(), "rememberMe", true);
        cJSON_AddStringToObject(j.get(), "captchaToken", "");
    }
    string body = stringify(j.get());
    auto res =
        request(login + "api/" + (second ? "mfa/verifyCode" : "login") + query + "&locale=en-US",
                "", body, jsonType);
    wipe(body);
    j.reset();
    if (!res.good()) {
        clearChallenge();
        return failure(res);
    }
    auto response = res.parse();
    string kind = str(field(response.get(), "responseStatus"), "type");
    if (kind == "MFA_REQUIRED") {
        mfa.method = str(field(response.get(), "customerMfaInfo"), "mfaLastMethodUsed");
        if (mfa.method.empty())
            mfa.method = "email";
        mfa.person = id;
        mfa.until = uptime() + 300;
        return "mfa";
    }
    clearChallenge();
    auto ticket = str(response.get(), "serviceTicketId");
    if (kind != "SUCCESSFUL" || ticket.empty())
        return "Garmin did not approve the sign-in. Check your details.";
    Token t;
    if (exchangeToken(t, ticket) != 200)
        return "Garmin did not issue a usable session.";
    string account;
    if (identity(t, account) != 200)
        return "Garmin account identity could not be confirmed.";
    Lock lock(gate);
    Person& p = db->users[id];
    if (p.account[0] && !binding::matches(p.account, account))
        return "Reconnect the original account for this profile.";
    for (auto& other : db->users)
        if (&other != &p && binding::matches(other.account, account))
            return "This account already belongs to another profile.";
    const auto accountTag = binding::fingerprint(account);
    if (accountTag.empty() || accountTag.size() >= sizeof(p.account) ||
        t.refresh.size() >= sizeof(p.refresh))
        return "Could not store this Garmin session.";
    put(p.refresh, t.refresh);
    put(p.account, accountTag);
    for (auto& row : db->rows)
        if (row.pid == id)
            row.due = 0;
    return save() ? "linked" : "Could not persist the session.";
}
void syncTask(void*) {
    for (;;) {
        waitms(4800);
        syncOne();
    }
}
