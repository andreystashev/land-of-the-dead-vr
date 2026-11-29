#include "../src/lotd_level_watcher.hpp"
#include <cstdio>
#include <cstdlib>
using namespace lotd;
void check(bool value, const char *text) {
    if (!value) {
        std::fprintf(stderr, "FAIL: %s\n", text);
        std::exit(1);
    }
}
int main() {
    wchar_t exe[32768]{};
    GetModuleFileNameW(nullptr, exe, 32768);
    std::wstring path = exe;
    path.resize(path.find_last_of(L"\\/") + 1);
    path += L"LOTD.log";
    FILE *f = _wfopen(path.c_str(), L"wb");
    check(f != nullptr, "create test log");
    std::fputs("Log: Game class is 'DOTZMenuGameType'\n", f);
    std::fflush(f);
    LevelWatcher w(GetCurrentProcessId());
    DWORD t = GetTickCount();
    check(w.Poll(t) == LevelContext::Menu, "startup menu");
    std::fputs("Log: Game class is 'DOTZGame", f);
    std::fflush(f);
    check(w.Poll(t + 300) == LevelContext::Unknown, "partial line waits");
    std::fputs("Info'\n", f);
    std::fflush(f);
    check(w.Poll(t + 600) == LevelContext::Gameplay, "level loads automatically");
    check(w.Poll(t + 900) == LevelContext::Unknown, "no repeated transition");
    std::fputs("Log: Game class is 'DOTZMenuGameType'\n", f);
    std::fflush(f);
    check(w.Poll(t + 1200) == LevelContext::Menu, "return to menu");
    std::fputs("Log: LoadMap: ../Saves/Slot/Save.usa?load\nLog: Game class is 'DOTZGameInfo'\n", f);
    std::fflush(f);
    check(w.Poll(t + 1500) == LevelContext::Gameplay && w.TravelObserved(),
          "coalesced save travel still resets the VR anchor");
    check(w.Poll(t + 1510) == LevelContext::Unknown && !w.TravelObserved(), "travel is reported only once");
    std::fclose(f);
    DeleteFileW(path.c_str());
    std::puts("automatic menu / gameplay detection passed");
}
