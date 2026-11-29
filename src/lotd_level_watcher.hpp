#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <string>

namespace lotd {
enum class LevelContext { Unknown, Menu, Gameplay };
inline bool IsLoadMapLine(const std::string &line) { return line.find("LoadMap:") != std::string::npos; }
inline LevelContext ClassifyLogLine(const std::string &line) {
    // Saved games restore GameInfo without necessarily printing "Game class".
    // Stay on the panel during travel; the native GUI status ends the load.
    if (IsLoadMapLine(line) || line.find("PreClientTravel") != std::string::npos)
        return LevelContext::Menu;
    if (line.find("Game class is '") == std::string::npos)
        return LevelContext::Unknown;
    if (line.find("'DOTZMenuGameType'") != std::string::npos)
        return LevelContext::Menu;
    if (line.find("'DOTZGameInfo'") != std::string::npos)
        return LevelContext::Gameplay;
    return LevelContext::Unknown;
}
class LevelWatcher {
    std::wstring path_;
    std::uint64_t offset_ = 0;
    std::string pending_;
    FILETIME processStarted_{};
    bool valid_ = false, polled_ = false, travel_ = false;
    DWORD nextPoll_ = 0;

  public:
    explicit LevelWatcher(DWORD pid) {
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!process)
            return;
        wchar_t exe[32768]{};
        DWORD n = 32768;
        FILETIME exit{}, kernel{}, user{};
        const bool ok = QueryFullProcessImageNameW(process, 0, exe, &n) &&
                        GetProcessTimes(process, &processStarted_, &exit, &kernel, &user);
        CloseHandle(process);
        if (!ok)
            return;
        path_ = exe;
        const auto slash = path_.find_last_of(L"\\/");
        if (slash == std::wstring::npos)
            return;
        path_.resize(slash + 1);
        path_ += L"LOTD.log";
        valid_ = true;
    }
    bool TravelObserved() const { return travel_; }
    LevelContext Poll(DWORD tick) {
        travel_ = false;
        if (!valid_ || (polled_ && static_cast<LONG>(tick - nextPoll_) < 0))
            return LevelContext::Unknown;
        polled_ = true;
        nextPoll_ = tick + 250;
        HANDLE file =
            CreateFileW(path_.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return LevelContext::Unknown;
        FILETIME write{};
        LARGE_INTEGER size{};
        if (!GetFileTime(file, nullptr, nullptr, &write) || CompareFileTime(&write, &processStarted_) < 0 ||
            !GetFileSizeEx(file, &size)) {
            CloseHandle(file);
            return LevelContext::Unknown;
        }
        if (static_cast<std::uint64_t>(size.QuadPart) < offset_) {
            offset_ = 0;
            pending_.clear();
        }
        LARGE_INTEGER pos{};
        pos.QuadPart = offset_;
        if (!SetFilePointerEx(file, pos, nullptr, FILE_BEGIN)) {
            CloseHandle(file);
            return LevelContext::Unknown;
        }
        LevelContext latest = LevelContext::Unknown;
        for (unsigned batch = 0; batch < 4; ++batch) {
            char buffer[16384];
            DWORD read = 0;
            if (!ReadFile(file, buffer, sizeof(buffer), &read, nullptr) || !read)
                break;
            offset_ += read;
            pending_.append(buffer, read);
            std::size_t newline = 0;
            while ((newline = pending_.find('\n')) != std::string::npos) {
                const auto line = pending_.substr(0, newline);
                travel_ |= IsLoadMapLine(line);
                const auto found = ClassifyLogLine(line);
                if (found != LevelContext::Unknown)
                    latest = found;
                pending_.erase(0, newline + 1);
            }
            if (pending_.size() > 8192)
                pending_.clear();
            if (read < sizeof(buffer))
                break;
        }
        CloseHandle(file);
        return latest;
    }
};
} // namespace lotd
