// Self-check for src/eta.h (no game file needed).
//   g++ -std=c++17 -Isrc tests/etatest.cpp -o etatest && ./etatest
#include <cassert>
#include <cstdio>
#include <thread>

#include "eta.h"

int main() {
    using namespace std::chrono_literals;
    assert(eta_text(-1).empty());
    assert(eta_text(45) == "còn ~45 giây");
    assert(eta_text(200) == "còn ~3 phút 20 giây");
    assert(eta_text(3900) == "còn ~1 giờ 5 phút");

    Eta e;
    assert(e.update(0, 100) == -1);  // no progress yet
    assert(e.update(10, 100) == -1);  // first sample
    std::this_thread::sleep_for(3100ms);
    int s = e.update(20, 100);  // 10 units / ~3.1 s, 80 left -> ~25 s
    assert(s >= 23 && s <= 26);
    assert(e.update(5, 100) == -1);  // counter went back: window restarts
    e.reset();
    assert(e.update(50, 100) == -1);
    std::puts("etatest OK");
    return 0;
}
