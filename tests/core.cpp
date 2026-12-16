#include "../main/core.hpp"
#include <cassert>
#include <iostream>
int main() {
    setenv("TZ", "MST7MDT,M3.2.0,M11.1.0", 1);
    tzset();
    State s{};
    Person& p = s.users[0];
    strcpy(p.name, "A");
    strcpy(p.dob, "1987-04-01");
    p.female = 1;
    p.active = 1;
    p.cm100 = 17600;
    p.low_g = 70000;
    p.high_g = 80000;
    auto& q = s.users[1];
    q = p;
    strcpy(q.name, "B");
    q.low_g = 50000;
    q.high_g = 65000;
    q.female = 0;
    assert(match(s, 70000) == 0 && match(s, 80000) == 0 && match(s, 55000) == 1 &&
           match(s, 66000) == -1);
    Row r{};
    r.ts = 1797292800;
    uint8_t b[] = {0x10, 11, 0xff, 0x1d, 0x4c, 0, 1, 250, 1, 252, 0};
    for (int v : {0, 17, 1}) {
        b[5] = v;
        b[10] = sum8(b, 10);
        assert(decode(b, 11, r) == (v == 1));
    }
    b[10] ^= 1;
    assert(!decode(b, 11, r));
    assert(!decode(b, 9, r));
    assert(r.kg100 == 7500 && r.ohms == 506);
    assert(capture(s, r) == 1 && capture(s, r) == 0);
    auto a = findRow(s, 1);
    assert(a->pid == 0 && a->status == Queued && a->m.fat10);
    assert(!assign(s, *a, 1, true));
    r.ts += 25;
    q.high_g = 75000;
    assert(capture(s, r) == 2);
    auto u = findRow(s, 2);
    assert(u->status == Review && u->pid == -1 && !u->m.fat10);
    assert(assign(s, *u, 1, true) && u->pid == 1 && u->manual);
    assert(u->m.fat10 != a->m.fat10);
    r.ts += 30;
    r.ohms = 0;
    q.high_g = 65000;
    assert(capture(s, r) == 3 && !findRow(s, 3)->m.bmr);
    for (auto& row : s.rows)
        row.status = Review;
    r.ts += 45;
    assert(capture(s, r) == -1);
    s.rows[4].status = Sent;
    assert(capture(s, r) == 4 && s.rows[4].id == 4);
    uint8_t cmd[] = {0x12, 4, 0xff, 0x15};
    auto out = reply(cmd, 4, 1797292800, true);
    assert(out.size() == 9 && out[3] == 2 && out[8] == sum8(out.data(), 8));
    cmd[0] = 0x14;
    cmd[3] = 0x17;
    assert(reply(cmd, 4, 1797292800, false).size() == 8);
    Row test{};
    test.ts = 1797292800;
    test.kg100 = 7050;
    test.m = {160, 595, 315, 3520, 1400, 230};
    for (unsigned char c : fit(test))
        printf("%02x", c);
    puts("");
    for (int k : {0, 1})
        for (int kg : {5025, 7550, 9335, 11755})
            for (int ohm : {0, 149, 150, 365, 506, 749, 1200, 1201}) {
                r.kg100 = kg;
                r.ohms = ohm;
                r.ts = test.ts;
                p.female = k;
                Metrics m = calculate(r, p);
                printf("%d %d %d %u %u %u %u %u %u\n", k, kg, ohm, m.fat10, m.water10, m.bone100,
                       m.muscle100, m.bmr, m.bmi10);
            }
}
