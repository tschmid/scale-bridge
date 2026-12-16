#include "../main/portal.hpp"
#include <cassert>
#include <cstdio>
using namespace portal;
int main() {
    for (auto host : {"captive.apple.com", "connectivitycheck.gstatic.com",
                      "www.msftconnecttest.com", "example.com"}) {
        assert(!local(host));
        for (int type : {1, 28, 65, 255}) {
            uint8_t q[544] = {0x12, 0x34, 1, 0, 0, 1, 0, 0, 0, 0, 0, 1};
            size_t n = 12;
            for (std::string name = host; !name.empty();) {
                auto label = name.substr(0, name.find('.'));
                q[n++] = label.size();
                memcpy(q + n, label.data(), label.size());
                n += label.size();
                name.erase(0, label.size() + 1);
            }
            n += 2;
            q[n++] = type;
            q[n++] = 0;
            q[n++] = 1;
            for (size_t i = 0; i < n; i++)
                assert(!dnsReply(q, i, sizeof(q)));
            q[n + 2] = 41; // additional EDNS record
            auto len = dnsReply(q, n + 11, sizeof(q));
            bool a = type == 1 || type == 255;
            assert(len == n + (a ? 16 : 0));
            assert(q[0] == 0x12 && q[1] == 0x34 && (q[2] & 128) && q[7] == a && q[11] == 0);
            uint8_t ip[] = {192, 168, 4, 1};
            if (a)
                assert(!memcmp(q + len - 4, ip, 4));
            assert(!dnsReply(q, len, sizeof(q)));
        }
    }
    uint8_t bad[40] = {0, 0, 0, 0, 0, 1};
    bad[12] = 0xc0;
    assert(!dnsReply(bad, 24, sizeof(bad)));
    assert(local("192.168.4.1") && local("192.168.4.1:80") && !local("192.168.4.1.example.org"));
    Networks list;
    for (auto name : {"", "Scale Bridge Setup", "House", "House", "Studio"})
        addNetwork(list, {name, -65, true});
    addNetwork(list, {"House", -83, true});
    addNetwork(list, {"Studio", -55, true});
    addNetwork(list, {"Studio", -40, false});
    addNetwork(list, {"Guest", -30, false});
    sortNetworks(list);
    assert(list.size() == 3 && list[0].name == "Studio" && list[0].signal == -55 &&
           list[1].signal == -65 && !list[2].supported);
    puts("Portal DNS, bounds checks, local hosts, duplicate networks and ordering passed");
}
