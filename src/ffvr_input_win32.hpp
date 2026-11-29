#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <array>
#include <cmath>
#include <vector>
#include "ffvr_input.hpp"

namespace ffvr::input {
// Only transitions owned by this sink are released. No input is emitted until
// the foreground window belongs to the selected game process.
class Win32Sink {
  public:
    Win32Sink() = default;
    Win32Sink(const Win32Sink &) = delete;
    Win32Sink &operator=(const Win32Sink &) = delete;
    ~Win32Sink() { Release(); }
    static bool Focused(DWORD gamePid) {
        DWORD foregroundPid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &foregroundPid);
        return gamePid != 0 && foregroundPid == gamePid;
    }
    bool Apply(const Desired &desired, DWORD gamePid) {
        if (!Focused(gamePid))
            return Release();
        std::vector<Event> events;
        for (unsigned key = 1; key < held_.size(); ++key) {
            if (desired.keys[key] != held_[key])
                events.push_back(Keyboard(key, desired.keys[key]));
        }
        if (desired.leftMouse != left_)
            events.push_back(
                Mouse(desired.leftMouse ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP, 256, desired.leftMouse));
        if (desired.rightMouse != right_)
            events.push_back(Mouse(desired.rightMouse ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP, 257,
                                   desired.rightMouse));
        if (desired.middleMouse != middle_)
            events.push_back(Mouse(desired.middleMouse ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP, 258,
                                   desired.middleMouse));
        if (std::isfinite(desired.mouseX) && std::isfinite(desired.mouseY)) {
            residualX_ += std::clamp(desired.mouseX, -10000.f, 10000.f);
            residualY_ += std::clamp(desired.mouseY, -10000.f, 10000.f);
            const LONG x = static_cast<LONG>(std::trunc(residualX_));
            const LONG y = static_cast<LONG>(std::trunc(residualY_));
            if (x || y) {
                auto event = Mouse(MOUSEEVENTF_MOVE, 259, false);
                event.input.mi.dx = x;
                event.input.mi.dy = y;
                events.push_back(event);
                residualX_ -= float(x);
                residualY_ -= float(y);
            }
        }
        if (desired.wheel) {
            auto event = Mouse(MOUSEEVENTF_WHEEL, 259, false);
            event.input.mi.mouseData = static_cast<DWORD>(std::clamp(desired.wheel, -10, 10) * WHEEL_DELTA);
            events.push_back(event);
        }
        return Send(events);
    }
    bool Release() {
        residualX_ = residualY_ = 0;
        std::vector<Event> events;
        for (unsigned key = 1; key < held_.size(); ++key)
            if (held_[key])
                events.push_back(Keyboard(key, false));
        if (left_)
            events.push_back(Mouse(MOUSEEVENTF_LEFTUP, 256, false));
        if (right_)
            events.push_back(Mouse(MOUSEEVENTF_RIGHTUP, 257, false));
        if (middle_)
            events.push_back(Mouse(MOUSEEVENTF_MIDDLEUP, 258, false));
        return Send(events);
    }
    DWORD LastError() const { return error_; }

  private:
    struct Event {
        INPUT input{};
        unsigned key = 259;
        bool down = false;
    };
    static Event Keyboard(unsigned key, bool down) {
        Event event;
        event.key = key;
        event.down = down;
        event.input.type = INPUT_KEYBOARD;
        const UINT scan = MapVirtualKeyW(key, MAPVK_VK_TO_VSC_EX);
        if (scan) {
            event.input.ki.wScan = static_cast<WORD>(scan & 0xff);
            event.input.ki.dwFlags = KEYEVENTF_SCANCODE;
            if ((scan & 0xff00) == 0xe000)
                event.input.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
        } else
            event.input.ki.wVk = static_cast<WORD>(key);
        if (!down)
            event.input.ki.dwFlags |= KEYEVENTF_KEYUP;
        return event;
    }
    static Event Mouse(DWORD flags, unsigned key, bool down) {
        Event event;
        event.key = key;
        event.down = down;
        event.input.type = INPUT_MOUSE;
        event.input.mi.dwFlags = flags;
        return event;
    }
    bool Send(const std::vector<Event> &events) {
        if (events.empty()) {
            error_ = ERROR_SUCCESS;
            return true;
        }
        std::vector<INPUT> inputs;
        inputs.reserve(events.size());
        for (const auto &event : events)
            inputs.push_back(event.input);
        SetLastError(ERROR_SUCCESS);
        const UINT sent = SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT));
        error_ = sent == inputs.size() ? ERROR_SUCCESS : GetLastError();
        // Preserve state for a later release retry after a partial SendInput.
        for (UINT i = 0; i < sent; ++i) {
            if (events[i].key < held_.size())
                held_[events[i].key] = events[i].down;
            else if (events[i].key == 256)
                left_ = events[i].down;
            else if (events[i].key == 257)
                right_ = events[i].down;
            else if (events[i].key == 258)
                middle_ = events[i].down;
        }
        return sent == inputs.size();
    }
    std::array<bool, 256> held_{};
    bool left_ = false, right_ = false, middle_ = false;
    float residualX_ = 0, residualY_ = 0;
    DWORD error_ = ERROR_SUCCESS;
};
} // namespace ffvr::input
