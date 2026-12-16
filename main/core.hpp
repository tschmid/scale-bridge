#pragma once
#include <cstdint>
#include <cmath>
#include <cstring>
#include <ctime>
#include <cstdio>
#include <algorithm>
#include <string>
#include <vector>
using std::string;
using Bytes = std::vector<uint8_t>;
constexpr int PEOPLE = 6, SLOTS = 192;
enum Stage : uint8_t { Empty, Review, Queued, Checking, Uncertain, Sent, Discarded };
struct Person {
    char name[48], dob[11];
    uint8_t female, active;
    uint16_t cm100;
    uint32_t low_g, high_g;
    char account[24], refresh[4096];
};
struct Metrics {
    uint16_t fat10, water10, bone100, muscle100, bmr, bmi10;
};
struct Row {
    uint32_t id, ts, due;
    uint16_t kg100, ohms;
    int8_t pid;
    Stage status;
    uint8_t tries, manual;
    Metrics m;
};
struct State {
    uint32_t format, next;
    char ssid[33], wifi[65], scale[18];
    uint8_t salt[16], admin[32];
    bool configured, armed, live, lb;
    Person users[PEOPLE];
    Row rows[SLOTS];
};
inline bool validR(int v) {
    return v >= 150 && v <= 1200;
}
inline uint8_t sum8(const uint8_t* b, int n) {
    uint8_t s = 0;
    while (n--)
        s += *b++;
    return s;
}
inline bool decode(const uint8_t* b, int n, Row& r) {
    if (n != 11 || b[0] != 0x10 || b[1] != 11 || b[5] != 1 || sum8(b, 10) != b[10])
        return false;
    int w = b[3] * 256 + b[4], a = b[6] * 256 + b[7], c = b[8] * 256 + b[9];
    if (w <= 0 || w > 18150)
        return false;
    r.kg100 = w;
    r.ohms = validR(a) ? a : validR(c) ? c : 0;
    return true;
}
inline Bytes reply(const uint8_t* b, int n, uint32_t sec, bool lb) {
    if (n < 4 || b[1] != n || sum8(b, n - 1) != b[n - 1])
        return {};
    Bytes x;
    if (b[0] == 0x12)
        x = {0x13, 9, b[2], uint8_t(lb ? 2 : 1), 0x10, 0, 0, 0};
    if (b[0] == 0x14) {
        x = {0x20, 8, b[2]};
        for (int i = 0; i < 4; i++)
            x.push_back(uint8_t((sec - 946656000u) >> (8 * i)));
    }
    if (!x.empty())
        x.push_back(sum8(x.data(), x.size()));
    return x;
}
inline int match(const State& s, int grams) {
    int id = -1;
    for (int i = 0; i < PEOPLE; i++) {
        auto& p = s.users[i];
        if (p.active && p.low_g <= unsigned(grams) && p.high_g >= unsigned(grams)) {
            if (id != -1)
                return -1;
            id = i;
        }
    }
    return id;
}
inline int rnd(double v) {
    return int(floor(v + 0.5));
}
inline Metrics calculate(const Row& r, const Person& p) {
    if (!validR(r.ohms) || !p.cm100)
        return {};
    std::tm d{};
    time_t ts = r.ts;
    localtime_r(&ts, &d);
    int y, m, day;
    if (sscanf(p.dob, "%d-%d-%d", &y, &m, &day) != 3)
        return {};
    int age = d.tm_year + 1900 - y - ((d.tm_mon + 1) * 100 + d.tm_mday < m * 100 + day);
    if (age <= 0 || age > 125)
        return {};
    const bool f = p.female;
    double kg = r.kg100 / 100., height = p.cm100 / 10000., bmi = kg / (height * height);
    double fat = rnd(10 * ((f ? 1.545 : 1.524) * bmi + (f ? .097 : .103) * age -
                           (f ? 12.689 : 21.992) - 500. / r.ohms)) /
                 10.;
    if (!(fat > 0 && fat < 100))
        return {};
    double lean = rnd(10 * ((f ? 93.988 : 94.992) - (f ? .93960 : .94969) * fat)) / 10.;
    double soft = std::clamp(rnd(kg * lean) / 100., 3.75, 110.);
    Metrics out{};
    out.fat10 = rnd(fat * 10);
    out.water10 =
        std::clamp(rnd(((f ? 68.651 : 72.202) - (f ? .68725 : .72223) * fat) * 10), 200, 800);
    out.bone100 = std::clamp(rnd((kg - soft - kg * fat / 100.) * 100), 100, 700);
    int skeletal =
        std::clamp(rnd(((f ? 58.390 : 64.713) - (f ? .58654 : .65508) * fat) * 10), 175, 700);
    out.muscle100 = rnd(kg * skeletal / 10.);
    out.bmr = std::clamp(
        rnd((f ? 370.5818 : 372.7023) + (f ? 359.6167 : 430.9015) * out.bone100 / 100.), 900, 2500);
    out.bmi10 = rnd(bmi * 10);
    return out;
}
inline bool assign(State& s, Row& r, int pid, bool manual) {
    if (r.status != Review || pid < 0 || pid >= PEOPLE || !s.users[pid].active)
        return false;
    r.pid = pid;
    r.manual = manual;
    r.m = calculate(r, s.users[pid]);
    r.status = Queued;
    return true;
}
inline Row* findRow(State& s, uint32_t id) {
    for (auto& r : s.rows)
        if (id && r.id == id)
            return &r;
    return nullptr;
}
inline int capture(State& s, Row r) {
    if (!r.kg100 || r.kg100 > 18150 || r.ts < 1700000000)
        return -2;
    Row* slot = nullptr;
    for (auto& x : s.rows) {
        if (x.id && std::abs(int64_t(r.ts) - x.ts) <= 15 && std::abs(int(r.kg100) - x.kg100) < 3)
            return 0;
        if (x.status == Empty || x.status == Discarded)
            slot = &x;
        else if (x.status == Sent && (!slot || (slot->status == Sent && x.id < slot->id)))
            slot = &x;
    }
    if (!slot)
        return -1;
    if (!validR(r.ohms))
        r.ohms = 0;
    r.id = ++s.next;
    r.pid = -1;
    r.status = Review;
    assign(s, r, match(s, r.kg100 * 10), false);
    *slot = r;
    return int(r.id);
}
inline uint16_t crc16(const uint8_t* b, size_t n) {
    uint16_t c = 0;
    while (n--) {
        c ^= *b++;
        for (int i = 0; i < 8; i++)
            c = (c & 1) ? (c >> 1) ^ 0xa001 : c >> 1;
    }
    return c;
}
// FIT file_id, file_creator, device_info and weight_scale. Same field order
// as the reference FIT encoder. Unavailable FIT fields retain invalid codes.
inline string fit(const Row& r) {
    string v;
    auto hex = [&](const char* h) {
        while (*h) {
            unsigned int x = 0;
            sscanf(h, "%2x", &x);
            v += char(x);
            h += 2;
        }
    };
    auto le = [&](uint32_t x, int count = 2) {
        for (int i = 0; i < count; i++)
            v += char(x >> (8 * i));
    };
    const uint32_t t = r.ts - 631065600;
    hex("0c106c00000000002e46495440000000000603048c0404860102840202840502840001000000000000");
    le(t, 4);
    hex("ffffffffffff0941000031000200028401010201ffffff42000017000cfd048603048c07048608048602028404"
        "02840502840a02840001020101020601020b010202");
    le(t, 4);
    hex("00000000ffffffffffffffffffffffffffffffffffffffff4300001e000dfd0486000284010284020284030284"
        "0402840502840702840902840801020a01020b01020d028403");
    le(t, 4);
    le(r.kg100);
    auto& m = r.m;
    le(m.fat10 ? m.fat10 * 10 : 65535);
    le(m.water10 ? m.water10 * 10 : 65535);
    le(65535);
    le(m.bone100 ? m.bone100 : 65535);
    le(m.muscle100 ? m.muscle100 : 65535);
    le(m.bmr ? m.bmr * 4 : 65535);
    hex("ffffffffff");
    le(m.bmi10 ? m.bmi10 : 65535);
    for (int i = 0; i < 4; i++)
        v[4 + i] = char((v.size() - 12) >> (8 * i));
    le(crc16((const uint8_t*)v.data(), v.size()));
    return v;
}
inline string dateAt(uint32_t t, bool utc = false, bool full = false) {
    time_t sec = t;
    std::tm tm{};
    char s[40];
    if (utc)
        gmtime_r(&sec, &tm);
    else
        localtime_r(&sec, &tm);
    strftime(s, sizeof(s), full ? "%Y-%m-%dT%H:%M:%S.000" : "%Y-%m-%d", &tm);
    return s;
}
