#pragma once
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <string>
#include <vector>

namespace portal {
constexpr char address[] = "192.168.4.1";
constexpr char origin[] = "http://192.168.4.1";
constexpr char landing[] = "http://192.168.4.1/";
inline bool local(const std::string& host) {
    return host == address || host == "192.168.4.1:80";
}

// Answer one ordinary DNS question. Drop compressed, malformed and response
// packets. Keep the question, omit EDNS options and never cache the AP address.
inline size_t dnsReply(uint8_t* b, size_t n, size_t capacity) {
    if (n < 17 || n > capacity || (b[2] & 0xf8) || b[4] != 0 || b[5] != 1)
        return 0;
    size_t p = 12;
    while (p < n && b[p]) {
        if (b[p] > 63 || p + 1 + b[p] >= n)
            return 0;
        p += 1 + b[p];
    }
    if (p - 12 >= 255 || p + 5 > n || b[p + 3] != 0 || b[p + 4] != 1)
        return 0;
    bool ipv4 = b[p + 1] == 0 && (b[p + 2] == 1 || b[p + 2] == 255);
    p += 5;
    constexpr uint8_t answer[] = {0xc0, 0x0c, 0, 1, 0, 1, 0, 0, 0, 0, 0, 4, 192, 168, 4, 1};
    if (ipv4 && p + sizeof(answer) > capacity)
        return 0;
    b[2] = 0x84 | (b[2] & 1);
    b[3] = 0x80;
    memset(b + 6, 0, 6);
    if (ipv4) {
        b[7] = 1;
        memcpy(b + p, answer, sizeof(answer));
        p += sizeof(answer);
    }
    return p;
}
struct Network {
    std::string name;
    int signal;
    bool supported;
};
using Networks = std::vector<Network>;
inline void addNetwork(Networks& list, const Network& next) {
    if (next.name.empty() || next.name.size() > 32 || next.name == "Scale Bridge Setup")
        return;
    for (auto& x : list)
        if (x.name == next.name) {
            // Prefer compatible access points, then the strongest radio.
            if (next.supported != x.supported ? next.supported : next.signal > x.signal)
                x = next;
            return;
        }
    list.push_back(next);
}
inline void sortNetworks(Networks& list) {
    std::sort(list.begin(), list.end(), [](const Network& a, const Network& b) {
        if (a.supported != b.supported)
            return a.supported;
        if (a.signal != b.signal)
            return a.signal > b.signal;
        return a.name < b.name;
    });
}
void start();
void scan();
std::string results();
} // namespace portal
