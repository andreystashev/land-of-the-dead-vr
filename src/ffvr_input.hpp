#pragma once
#include "lotd_wheel.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

// Controller-to-keyboard adapter. No game addresses or runtime SDK dependency.
// A host must supply fresh poses, actual foreground state and verified
// bindings.
namespace ffvr::input {
enum class Context { Suspended, Menu, Gameplay, Cinematic };
enum Button : std::uint32_t {
    A = 1u << 0,
    B = 1u << 1,
    X = 1u << 2,
    Y = 1u << 3,
    LeftThumb = 1u << 4,
    RightThumb = 1u << 5,
    Menu = 1u << 6
};
enum Key : unsigned { Enter = 13, Escape = 27, Left = 37, Up = 38, Right = 39, Down = 40 };

struct Sample {
    float leftX = 0, leftY = 0, rightX = 0, rightY = 0;
    float leftTrigger = 0, rightTrigger = 0, leftGrip = 0, rightGrip = 0;
    std::uint32_t buttons = 0;
    bool focused = false, sessionActive = false, trackingValid = false;
    // Host must report each controller independently. A valid left controller
    // must not let a lost/reacquired held right trigger become a new shot.
    bool leftTracked = true, rightTracked = true;
    // Optional verified head yaw relative to the native movement frame.
    float movementYaw = 0;
    bool movementYawValid = false;
};
struct Bindings {
    // Zero leaves an action unmapped. Do not assume another Glacier game's keys.
    unsigned forward = 0, backward = 0, left = 0, right = 0;
    unsigned jump = 0, crouch = 0, use = 0, reload = 0, walk = 0;
    unsigned inventory = 0, map = 0, melee = 0;
    unsigned squadAttack = 0, squadDefend = 0, squadFollow = 0;
    bool fireMouse = true, precisionAimMouse = true, inventoryMouse = true;
    static Bindings WasdTemplate() {
        Bindings out;
        // Common PC layout, still requires comparison with the game's Controls
        // page.
        out.forward = 'W';
        out.backward = 'S';
        out.left = 'A';
        out.right = 'D';
        return out;
    }
    static Bindings PcManualDefaults() {
        Bindings out = WasdTemplate();
        // Original PC manual pp.7-8; compare against changed in-game bindings.
        out.jump = 32;
        out.crouch = 162;
        out.walk = 160;
        out.use = 'E';
        out.map = 'M';
        out.melee = 'Q';
        out.squadFollow = '1';
        out.squadAttack = '2';
        out.squadDefend = '3';
        return out;
    }
};
struct Settings {
    Bindings bindings{};
    float deadzone = 0.3f, triggerPress = 0.55f, triggerRelease = 0.35f;
    float snapRadians = 0.523598776f; // 30 degrees; zero selects smooth turning.
    float smoothRadiansPerSecond = 2.f;
    bool headRelativeMovement = true, menuPointer = false;
    bool runToggle = true;
    bool radialWeapons = false;
    bool wheelToggle = false;
    float menuPixelsPerSecond = 700.f;
};
struct Desired {
    std::array<bool, 256> keys{};
    bool leftMouse = false, rightMouse = false, middleMouse = false, recenter = false, toggleContext = false;
    // Host/native camera owns turnRadians. Never convert it to uncalibrated mouse
    // counts.
    float turnRadians = 0, mouseX = 0, mouseY = 0;
    int wheel = 0;
    std::uint32_t weaponWheel = 0;
};

class Pulse {
  public:
    bool Update(bool held, std::uint32_t tick) {
        if (held && !held_) {
            start_ = tick;
            running_ = true;
        }
        held_ = held;
        if (running_ && tick - start_ >= 80)
            running_ = false;
        return running_;
    }
    void Reset() {
        held_ = running_ = false;
        start_ = 0;
    }

  private:
    bool held_ = false, running_ = false;
    std::uint32_t start_ = 0;
};
class Repeat {
  public:
    bool Update(int direction, std::uint32_t tick) {
        if (!direction) {
            Reset();
            return false;
        }
        if (direction != direction_) {
            direction_ = direction;
            start_ = tick;
            next_ = tick + 350;
        } else if (static_cast<std::int32_t>(tick - next_) >= 0) {
            start_ = tick;
            next_ = tick + 160;
        }
        return tick - start_ < 70;
    }
    void Reset() {
        direction_ = 0;
        start_ = next_ = 0;
    }

  private:
    int direction_ = 0;
    std::uint32_t start_ = 0, next_ = 0;
};

class Mapper {
  public:
    Desired Update(const Sample &raw, const Settings &settings, Context context, std::uint32_t tick) {
        Desired out{};
        if (!raw.focused || !raw.sessionActive || !raw.trackingValid || context == Context::Suspended ||
            !Finite(raw)) {
            Reset();
            return out;
        }
        const float deadzone = ClampFinite(settings.deadzone, 0.3f, 0.05f, 0.8f);
        const float press = ClampFinite(settings.triggerPress, 0.55f, 0.1f, 1.f);
        const float release = ClampFinite(settings.triggerRelease, 0.35f, 0.f, press - 0.01f);
        if (!initialized_ || context != context_) {
            Reset();
            initialized_ = true;
            context_ = context;
            lastTick_ = tick;
            blockedButtons_ = raw.buttons;
            for (unsigned i = 0; i < 4; ++i)
                blockedAnalog_[i] = Analog(raw, i) > release;
            blockLeft_ = std::hypot(raw.leftX, raw.leftY) > deadzone;
            blockRight_ = std::hypot(raw.rightX, raw.rightY) > deadzone;
        }
        const float dt = std::min(0.05f, float(tick - lastTick_) * 0.001f);
        lastTick_ = tick;
        constexpr std::uint32_t leftButtons = X | Y | LeftThumb | Menu, rightButtons = A | B | RightThumb;
        const bool leftLost = !raw.leftTracked && leftTrackedLast_,
                   rightLost = !raw.rightTracked && rightTrackedLast_;
        leftTrackedLast_ = raw.leftTracked;
        rightTrackedLast_ = raw.rightTracked;
        if (!raw.leftTracked)
            leftAwaitNeutral_ = true;
        if (!raw.rightTracked)
            rightAwaitNeutral_ = true;
        if (leftAwaitNeutral_ && raw.leftTracked && !(raw.buttons & leftButtons) &&
            std::hypot(raw.leftX, raw.leftY) <= deadzone && raw.leftTrigger <= release &&
            raw.leftGrip <= release)
            leftAwaitNeutral_ = false;
        if (rightAwaitNeutral_ && raw.rightTracked && !(raw.buttons & rightButtons) &&
            std::hypot(raw.rightX, raw.rightY) <= deadzone && raw.rightTrigger <= release &&
            raw.rightGrip <= release)
            rightAwaitNeutral_ = false;
        const bool leftReady = raw.leftTracked && !leftAwaitNeutral_,
                   rightReady = raw.rightTracked && !rightAwaitNeutral_;
        if (leftLost || rightLost) {
            contextChordActive_ = contextChordSent_ = false;
            rightThumbConsumed_ = true;
            rightThumbDown_ = false;
            if (rightLost) {
                jump_.Reset();
                reload_.Reset();
                confirm_.Reset();
            }
            if (leftLost) {
                back_.Reset();
                horizontal_.Reset();
                vertical_.Reset();
            }
        }
        blockedButtons_ &= raw.buttons;
        const std::uint32_t buttons = raw.buttons & ~blockedButtons_ & ~(leftReady ? 0u : leftButtons) &
                                      ~(rightReady ? 0u : rightButtons);
        bool analog[4]{};
        for (unsigned i = 0; i < 4; ++i) {
            const float value = Analog(raw, i);
            if (value <= release)
                blockedAnalog_[i] = false;
            analogHeld_[i] = value >= press || (analogHeld_[i] && value > release);
            analog[i] = analogHeld_[i] && !blockedAnalog_[i] && ((i == 0 || i == 2) ? leftReady : rightReady);
        }
        if (std::hypot(raw.leftX, raw.leftY) <= deadzone)
            blockLeft_ = false;
        if (std::hypot(raw.rightX, raw.rightY) <= deadzone)
            blockRight_ = false;
        float lx = blockLeft_ || !leftReady ? 0 : std::clamp(raw.leftX, -1.f, 1.f);
        float ly = blockLeft_ || !leftReady ? 0 : std::clamp(raw.leftY, -1.f, 1.f);
        const float rx = blockRight_ || !rightReady ? 0 : std::clamp(raw.rightX, -1.f, 1.f);
        const float ry = blockRight_ || !rightReady ? 0 : std::clamp(raw.rightY, -1.f, 1.f);
        const bool rightThumb = (buttons & RightThumb) != 0;
        const bool bothThumbs = (buttons & (LeftThumb | RightThumb)) == (LeftThumb | RightThumb);
        if (bothThumbs || contextChordActive_) {
            if (!contextChordActive_) {
                contextChordActive_ = true;
                contextChordTick_ = tick;
                contextChordSent_ = false;
                jump_.Reset();
                reload_.Reset();
                back_.Reset();
                confirm_.Reset();
                horizontal_.Reset();
                vertical_.Reset();
            }
            rightThumbConsumed_ = true;
            rightThumbDown_ = rightThumb;
            blockedButtons_ |= raw.buttons & ~(LeftThumb | RightThumb);
            for (unsigned i = 0; i < 4; ++i)
                blockedAnalog_[i] = blockedAnalog_[i] || Analog(raw, i) > release;
            blockLeft_ = blockLeft_ || std::hypot(raw.leftX, raw.leftY) > deadzone;
            blockRight_ = blockRight_ || std::hypot(raw.rightX, raw.rightY) > deadzone;
            if (bothThumbs && !contextChordSent_ && tick - contextChordTick_ >= 700) {
                out.toggleContext = true;
                contextChordSent_ = true;
            }
            if (!(raw.buttons & (LeftThumb | RightThumb))) {
                contextChordActive_ = contextChordSent_ = rightThumbDown_ = rightThumbConsumed_ = false;
            }
            return out;
        }
        if (rightThumb && !rightThumbDown_)
            rightThumbConsumed_ = false;
        // A single right-stick press centers immediately. A simultaneous
        // both-stick chord is handled above before this edge is emitted.
        out.recenter = rightThumb && !rightThumbDown_ && !rightThumbConsumed_;
        rightThumbDown_ = rightThumb;
        auto key = [&](unsigned code, bool value) {
            if (code > 0 && code < out.keys.size())
                out.keys[code] = out.keys[code] || value;
        };
        if (context == Context::Cinematic) {
            key(Escape, back_.Update((buttons & (B | Menu)) != 0, tick));
            key(32, confirm_.Update((buttons & A) != 0 || analog[1], tick));
            return out;
        }
        if (context == Context::Menu) {
            const int horizontal = lx > 0.6f ? 1 : lx < -0.6f ? -1 : 0;
            const int vertical = ly > 0.6f ? 1 : ly < -0.6f ? -1 : 0;
            const bool hp = horizontal_.Update(horizontal, tick), vp = vertical_.Update(vertical, tick);
            key(horizontal > 0 ? Right : Left, hp);
            key(vertical > 0 ? Up : Down, vp);
            key(Enter, confirm_.Update((buttons & A) != 0, tick));
            key(Escape, back_.Update((buttons & (B | Menu)) != 0, tick));
            if (settings.menuPointer) {
                const float speed = ClampFinite(settings.menuPixelsPerSecond, 700.f, 0.f, 3000.f);
                out.mouseX = Axis(rx, deadzone) * speed * dt;
                out.mouseY = -Axis(ry, deadzone) * speed * dt;
                out.leftMouse = analog[1];
            }
            return out;
        }
        key(Escape, back_.Update((buttons & Menu) != 0, tick));
        if (out.keys[Escape]) {
            // A held trigger/stick must not leak into the newly opened native menu.
            blockedButtons_ |= raw.buttons & ~Menu;
            for (unsigned i = 0; i < 4; ++i)
                blockedAnalog_[i] = blockedAnalog_[i] || Analog(raw, i) > release;
            blockLeft_ = blockLeft_ || std::hypot(raw.leftX, raw.leftY) > deadzone;
            blockRight_ = blockRight_ || std::hypot(raw.rightX, raw.rightY) > deadzone;
            return out;
        }
        const auto &bind = settings.bindings;
        if (settings.radialWeapons && !rightReady) {
            weaponWheelOpen_ = false;
            weaponWheelSelection_ = -1;
        } else if (settings.radialWeapons) {
            const bool gripPressed = analog[3] && !wheelGripWasDown_;
            wheelGripWasDown_ = analog[3];
            const bool openedNow = (settings.wheelToggle ? gripPressed : analog[3]) && !weaponWheelOpen_;
            if (openedNow) {
                weaponWheelOpen_ = true;
                weaponWheelCancelled_ = false;
                weaponWheelSelection_ = -1;
                weaponWheelPage_ = 0;
                weaponWheelStickReady_ = std::hypot(rx, ry) <= deadzone;
                weaponWheelButtons_ = buttons;
            }
            if (weaponWheelOpen_) {
                out.recenter = false;
                if (std::hypot(rx, ry) <= deadzone)
                    weaponWheelStickReady_ = true;
                if (weaponWheelStickReady_) {
                    int selected = lotd::wheel::Select(rx, ry, weaponWheelSelection_);
                    if (selected >= 0)
                        weaponWheelSelection_ = selected;
                }
                if (((buttons & B) && !(weaponWheelButtons_ & B)) ||
                    (settings.wheelToggle && gripPressed && !openedNow))
                    weaponWheelCancelled_ = true;
                if ((buttons & A) && !(weaponWheelButtons_ & A)) {
                    weaponWheelPage_ = (weaponWheelPage_ + 1) & 31u;
                    weaponWheelSelection_ = -1;
                    weaponWheelStickReady_ = false;
                }
                weaponWheelButtons_ = buttons;
                const bool confirm = settings.wheelToggle && analog[1] && weaponWheelSelection_ >= 0;
                const bool close = confirm || weaponWheelCancelled_ || (!settings.wheelToggle && !analog[3]);
                out.weaponWheel =
                    lotd::wheel::Encode(!close, weaponWheelCancelled_ ? -1 : weaponWheelSelection_,
                                        weaponWheelPage_, settings.wheelToggle);
                if (close) {
                    weaponWheelIdle_ = out.weaponWheel;
                    weaponWheelOpen_ = false;
                    blockRight_ = std::hypot(raw.rightX, raw.rightY) > deadzone;
                    blockedButtons_ |= raw.buttons;
                    for (unsigned i = 0; i < 4; ++i)
                        blockedAnalog_[i] = Analog(raw, i) > release;
                    jump_.Reset();
                    reload_.Reset();
                }
                // Keep walking while selecting. Only the selecting hand's stick,
                // attacks and face actions belong to the wheel.
                float moveX = lx, moveY = ly;
                if (settings.headRelativeMovement && raw.movementYawValid && std::isfinite(raw.movementYaw)) {
                    const float c = std::cos(raw.movementYaw), s = std::sin(raw.movementYaw);
                    moveX = lx * c + ly * s;
                    moveY = ly * c - lx * s;
                }
                key(bind.forward, moveY > deadzone);
                key(bind.backward, moveY < -deadzone);
                key(bind.right, moveX > deadzone);
                key(bind.left, moveX < -deadzone);
                key(bind.walk, settings.runToggle ? (!runEnabled_ && std::hypot(moveX, moveY) > deadzone)
                                                  : ((buttons & LeftThumb) != 0));
                return out;
            }
            out.weaponWheel = weaponWheelIdle_;
        }
        const float snap = ClampFinite(settings.snapRadians, 0.523598776f, 0.f, 1.570796327f);
        if (snap > 0) {
            if (!turnHeld_ && std::fabs(rx) > 0.75f) {
                out.turnRadians = rx > 0 ? snap : -snap;
                turnHeld_ = true;
            }
            if (std::fabs(rx) < 0.3f)
                turnHeld_ = false;
        } else {
            const float speed = ClampFinite(settings.smoothRadiansPerSecond, 2.f, 0.f, 6.283185307f);
            out.turnRadians = Axis(rx, deadzone) * speed * dt;
        }
        if (settings.headRelativeMovement && raw.movementYawValid && std::isfinite(raw.movementYaw)) {
            const float yaw = raw.movementYaw + out.turnRadians;
            const float c = std::cos(yaw), s = std::sin(yaw);
            const float rotatedX = lx * c + ly * s;
            ly = ly * c - lx * s;
            lx = rotatedX;
        }
        key(bind.forward, ly > deadzone);
        key(bind.backward, ly < -deadzone);
        key(bind.right, lx > deadzone);
        key(bind.left, lx < -deadzone);
        const bool squad = false; // LOTD has no squad commands; grip must not suppress fire.
        if (squad != squadHeld_) {
            blockedButtons_ |= raw.buttons & (A | B | X | Y);
            blockedAnalog_[1] = raw.rightTrigger > release;
            if (blockedAnalog_[1])
                analog[1] = false;
            jump_.Reset();
            reload_.Reset();
            squadHeld_ = squad;
        }
        auto face = buttons & ~blockedButtons_;
        const bool weaponModifier = analog[3];
        if (weaponModifierHeld_ && !weaponModifier) {
            blockedButtons_ |= raw.buttons & (A | B);
            face &= ~(A | B);
        }
        weaponModifierHeld_ = weaponModifier;
        key(bind.jump, jump_.Update(!weaponModifier && (face & A) != 0, tick));
        key(bind.crouch, !weaponModifier && (face & B) != 0);
        key(bind.reload, reload_.Update(!squad && (face & Y) != 0, tick));
        key(bind.use, !squad && (face & X) != 0);
        const bool runButton = (buttons & LeftThumb) != 0;
        if (settings.runToggle && runButton && !runButtonDown_)
            runEnabled_ = !runEnabled_;
        runButtonDown_ = runButton;
        // LOTD Shift/Walking means slow walk; running is the unheld state.
        key(bind.walk, settings.runToggle ? (!runEnabled_ && (std::hypot(lx, ly) > deadzone)) : runButton);
        if (bind.inventoryMouse)
            out.middleMouse = analog[3];
        else
            key(bind.inventory, analog[3]);
        key(bind.melee, squad && analog[1]);
        out.leftMouse = bind.fireMouse && analog[1] && !squad;
        out.rightMouse = bind.precisionAimMouse && analog[0];
        // Deliberate two-button action; stick deflections never select weapons.
        const int wheel = weaponModifier ? ((face & A) ? 1 : (face & B) ? -1 : 0) : 0;
        if (wheel && wheel != weaponButton_)
            out.wheel = wheel;
        weaponButton_ = wheel;
        // While left grip is held, face buttons are squad commands instead of
        // player actions.
        if (squad) {
            key(bind.squadAttack, (face & A) != 0);
            key(bind.squadDefend, (face & B) != 0);
            key(bind.squadFollow, (face & X) != 0);
            key(bind.map, (face & Y) != 0);
        }
        return out;
    }
    void Reset() {
        initialized_ = false;
        blockedButtons_ = 0;
        lastTick_ = 0;
        blockLeft_ = blockRight_ = turnHeld_ = wheelHeld_ = squadHeld_ = false;
        runEnabled_ = runButtonDown_ = false;
        weaponButton_ = 0;
        weaponModifierHeld_ = false;
        weaponWheelOpen_ = weaponWheelCancelled_ = weaponWheelStickReady_ = false;
        wheelGripWasDown_ = false;
        weaponWheelSelection_ = -1;
        weaponWheelPage_ = weaponWheelButtons_ = 0;
        weaponWheelIdle_ = lotd::wheel::Encode(false, -1, 0);
        rightThumbDown_ = rightThumbConsumed_ = contextChordActive_ = contextChordSent_ = false;
        leftAwaitNeutral_ = rightAwaitNeutral_ = false;
        leftTrackedLast_ = rightTrackedLast_ = true;
        contextChordTick_ = 0;
        analogHeld_.fill(false);
        blockedAnalog_.fill(false);
        jump_.Reset();
        reload_.Reset();
        back_.Reset();
        confirm_.Reset();
        horizontal_.Reset();
        vertical_.Reset();
    }

  private:
    static float ClampFinite(float value, float fallback, float lo, float hi) {
        return std::clamp(std::isfinite(value) ? value : fallback, lo, hi);
    }
    static bool Finite(const Sample &v) {
        return std::isfinite(v.leftX) && std::isfinite(v.leftY) && std::isfinite(v.rightX) &&
               std::isfinite(v.rightY) && std::isfinite(v.leftTrigger) && std::isfinite(v.rightTrigger) &&
               std::isfinite(v.leftGrip) && std::isfinite(v.rightGrip);
    }
    static float Analog(const Sample &v, unsigned i) {
        return i == 0 ? v.leftTrigger : i == 1 ? v.rightTrigger : i == 2 ? v.leftGrip : v.rightGrip;
    }
    static float Axis(float value, float deadzone) {
        return std::fabs(value) <= deadzone
                   ? 0.f
                   : std::copysign((std::fabs(value) - deadzone) / (1.f - deadzone), value);
    }
    bool initialized_ = false, blockLeft_ = false, blockRight_ = false;
    bool turnHeld_ = false, wheelHeld_ = false, squadHeld_ = false;
    bool runEnabled_ = false, runButtonDown_ = false;
    int weaponButton_ = 0;
    bool weaponModifierHeld_ = false;
    bool weaponWheelOpen_ = false, weaponWheelCancelled_ = false, weaponWheelStickReady_ = false;
    bool wheelGripWasDown_ = false;
    int weaponWheelSelection_ = -1;
    unsigned weaponWheelPage_ = 0;
    std::uint32_t weaponWheelButtons_ = 0;
    std::uint32_t weaponWheelIdle_ = lotd::wheel::Encode(false, -1, 0);
    bool rightThumbDown_ = false, rightThumbConsumed_ = false, contextChordActive_ = false,
         contextChordSent_ = false;
    bool leftAwaitNeutral_ = false, rightAwaitNeutral_ = false;
    bool leftTrackedLast_ = true, rightTrackedLast_ = true;
    std::uint32_t contextChordTick_ = 0;
    Context context_ = Context::Suspended;
    std::uint32_t blockedButtons_ = 0, lastTick_ = 0;
    std::array<bool, 4> analogHeld_{}, blockedAnalog_{};
    Pulse jump_, reload_, back_, confirm_;
    Repeat horizontal_, vertical_;
};
} // namespace ffvr::input
