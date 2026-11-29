#include "../src/lotd_melee_cycle.hpp"
#include <cstdio>
#include <cstdlib>
void Check(bool ok, const char *text) {
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", text);
        std::exit(1);
    }
}
int main() {
    using namespace lotd_melee;
    NativeCycle c;
    Check(c.Weight(0) == 1, "idle controller tracking");
    Check(c.Begin(100, false) && c.Weight(110) == 0, "weak swing releases every controller override");
    auto weak = c.generation;
    Check(!c.Begin(120, false) && c.generation == weak,
          "duplicate local/server play call does not reset handoff");
    Check(c.Finish(500, weak) && c.Weight(500) == 0, "native animation finishes before controller blend");
    float w = c.Weight(590);
    Check(w > .49f && w < .51f, "smooth return midpoint");
    Check(c.Weight(680) == 1, "controller tracking restored");
    Check(c.Begin(700, true), "strong swing accepted");
    auto strong = c.generation;
    Check(!c.Finish(720, weak) && c.active, "old AnimEnd cannot end new strong attack");
    Check(c.Weight(4200) == 0, "timeout begins recovery rather than freezing indefinitely");
    Check(c.Weight(4380) == 1, "timeout recovery complete");
    Check(strong > weak, "generation advances");
    auto r = BlendRotation({0, 65000, 0}, {0, 500, 0}, .5f);
    Check(r.yaw > 65000 && r.yaw < 66000, "camera anchoring crosses yaw wrap by shortest path");
    std::puts("native weak/strong animation handoff, generation and recovery passed");
}
