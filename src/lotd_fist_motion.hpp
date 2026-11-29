#pragma once
#include "lotd_rig_math.hpp"
#include <cstdint>

namespace lotd_melee {
struct SwingSample {
    lotd_camera::Vec tip{}, grip{};
};

inline bool DeliberateTravel(SwingSample from, SwingSample to) {
    using namespace lotd_rig_math;
    if (Length(Sub(to.tip, from.tip)) < .09f)
        return false;
    if (Length(Sub(to.grip, from.grip)) >= .07f)
        return true;
    const Vec fromShaft = Sub(from.tip, from.grip), toShaft = Sub(to.tip, to.grip);
    // A wrist-driven swing can start with little palm translation. A long
    // tool's tip speed alone must not turn small tracking oscillations into swings.
    return Length(fromShaft) > .15f && Length(toShaft) > .15f &&
           Dot(Unit(fromShaft), Unit(toShaft)) <= .9703f; // 14 degrees
}

struct Motion {
    SwingSample previous{}, anchor{}, reverseAnchor{};
    lotd_camera::Vec direction{};
    std::uint32_t tick = 0, recenter = 0, calmSince = 0, started = 0, initialized = 0, anchorTick = 0;
    std::uint64_t sample = 0, generation = 0;
    bool valid = false, hit = false, began = false, armed = false, active = false, quiet = false,
         initial = true, reversing = false;
    void Reset() { *this = {}; }
    bool Update(SwingSample pose, std::uint32_t now, std::uint32_t center, std::uint64_t id,
                lotd_camera::Vec &old, float &speed) {
        using namespace lotd_rig_math;
        began = false;
        speed = 0;
        if (!Finite(pose.tip) || !Finite(pose.grip) || !id) {
            Reset();
            return false;
        }
        if (valid && sample == id)
            return false;
        const auto prior = previous;
        old = prior.tip;
        const auto previousTick = tick;
        const float dt = float(now - tick) * .001f;
        const Vec delta = Sub(pose.tip, prior.tip);
        const float distance = Length(delta);
        if (!valid || center != recenter || dt < .002f || dt > .26f || distance > 1.5f ||
            distance / dt > 22.f) {
            Reset();
            previous = anchor = pose;
            tick = calmSince = initialized = anchorTick = now;
            sample = id;
            recenter = center;
            valid = quiet = true;
            return false;
        }
        previous = pose;
        tick = now;
        sample = id;
        speed = distance / dt;
        if (initial && now - initialized >= 80) {
            armed = true;
            initial = false;
        }
        if (speed <= .30f) {
            if (!quiet) {
                quiet = true;
                calmSince = now;
            }
            if (now - calmSince >= 60) {
                active = false;
                armed = true;
            }
        } else
            quiet = false;

        if (!active && speed < .65f) {
            anchor = pose;
            anchorTick = now;
        } else if (!active && now - anchorTick > 180) {
            anchor = prior;
            anchorTick = previousTick;
        }
        const Vec movement = Unit(delta);
        const float along = Dot(movement, direction);
        if (active && along < -.35f && speed >= 1.25f) {
            if (!reversing) {
                reverseAnchor = prior;
                reversing = true;
            }
        } else if (speed < .65f || along > .1f)
            reversing = false;

        const bool forward =
            armed && speed >= 1.25f && now - anchorTick >= 28 && DeliberateTravel(anchor, pose);
        const bool reversed = reversing && now - started >= 120 && DeliberateTravel(reverseAnchor, pose);
        if (forward || reversed) {
            armed = false;
            active = true;
            hit = false;
            began = true;
            started = now;
            direction = movement;
            reversing = false;
            ++generation;
        }
        if (active && now - started > 1500) {
            active = false;
            armed = false;
            reversing = false;
        }
        return active && !hit && speed >= .8f;
    }
    void Commit(std::uint32_t) { hit = true; }
};
} // namespace lotd_melee
