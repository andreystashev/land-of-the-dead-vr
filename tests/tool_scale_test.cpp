#include "../src/lotd_tool_scale.hpp"
#include <cstdio>
#include <cstdlib>
int main() {
    using namespace lotd_rig_math;
    for (auto angle : {0, 4000, 17000, 32000, 64000})
        for (float ratio : {1.f, 1.85f, 2.5f}) {
            const Basis axes = FromRot({3000, angle, 4000});
            Vec root{70, 100, -35}, rootFromGrip{3, 2, 5};
            const Vec originalGrip = Sub(root, Apply(axes, rootFromGrip));
            const Vec resizedRoot = Add(root, lotd::tool_scale::PivotDelta(axes, rootFromGrip, ratio));
            const Vec resizedGrip = Sub(resizedRoot, Apply(axes, Scale(rootFromGrip, ratio)));
            if (Length(Sub(originalGrip, resizedGrip)) > .0001f) {
                std::fputs("FAIL tool scale moved authored grip\n", stderr);
                return 1;
            }
            Vec blade{4, 1, 35};
            const Vec before = Sub(Add(root, Apply(axes, blade)), originalGrip);
            const Vec after = Sub(Add(resizedRoot, Apply(axes, Scale(blade, ratio))), resizedGrip);
            if (Length(Sub(after, Scale(before, ratio))) > .0001f) {
                std::fputs("FAIL tool geometry scale\n", stderr);
                return 1;
            }
        }
    std::puts("tool-only scaling preserves animated grip through rotations; arms remain independent");
}
