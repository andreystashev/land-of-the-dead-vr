#include "../src/ffvr_hands_math.hpp"
#include <cstdio>
#include <cstdlib>
using namespace ffvr::hands;
void Check(bool v, const char *s) {
    if (!v) {
        std::fprintf(stderr, "FAIL: %s\n", s);
        std::exit(1);
    }
}
int main() {
    Eye eye{};
    std::array<Controller, 2> hands{};
    for (auto &h : hands) {
        h.aim.position = {0, 0, -.4f};
        h.grip.position = h.aim.position;
        h.sampleTick = 100;
        h.aimValid = true;
        h.gripValid = true;
    }
    hands[1].aimValid = false;
    Check(BuildMesh(eye, hands, 100, true).empty(), "no left pointing ray");
    hands[1].aimValid = true;
    Check(!BuildMesh(eye, hands, 100, true).empty(), "right pointing ray");
    Check(BuildMesh(eye, hands, 100, false).empty(), "focus loss hides pointers");
    std::puts("single right-hand pointer passed");
}
