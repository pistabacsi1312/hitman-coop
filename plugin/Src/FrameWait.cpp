#include "FrameWait.h"

#include <Windows.h>

namespace {
// (Windows 10 1803 on; before that an ordinary one, good to a millisecond or two.)
constexpr DWORD c_HighResolution = 0x00000002;

HANDLE Timer() {
    static const HANDLE s_Timer = [] {
        const HANDLE s_Fine = CreateWaitableTimerExW(nullptr, nullptr, c_HighResolution, TIMER_ALL_ACCESS);
        return s_Fine ? s_Fine : CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    }();
    return s_Timer;
}
}

double FrameWait::Until(double p_At, double (*p_Now)()) {
    const double s_From = p_Now();
    double s_Left = p_At - s_From;

    if (!(s_Left > 0.0001))
        return 0.0;

    s_Left = s_Left < 0.05 ? s_Left : 0.05;
    const double s_Until = s_From + s_Left;

    // Asleep for most of it (the other game has the processor meanwhile), and the last moment awake.
    if (const HANDLE s_Timer = Timer(); s_Timer && s_Left > 0.0007) {
        LARGE_INTEGER s_Due;
        s_Due.QuadPart = -static_cast<LONGLONG>((s_Left - 0.0004) * 1e7);

        if (SetWaitableTimerEx(s_Timer, &s_Due, 0, nullptr, nullptr, nullptr, 0))
            WaitForSingleObject(s_Timer, 60);
    }

    while (p_Now() < s_Until)
        YieldProcessor();

    return p_Now() - s_From;
}

std::string FrameWait::PrepareProcess() {
    std::string s_Done;

    // winmm's timeBeginPeriod, loaded by name (the mod doesn't link to it).
    if (const HMODULE s_Winmm = LoadLibraryExW(L"winmm.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
        if (const auto s_Begin = reinterpret_cast<UINT(WINAPI*)(UINT)>(GetProcAddress(s_Winmm, "timeBeginPeriod")); s_Begin && s_Begin(1) == 0)
            s_Done = "fine clock";

    // PROCESS_POWER_THROTTLING_STATE: both kinds of throttling ours to say, and off.
    struct {
        ULONG version, control, state;
    } s_State { 1, 0x1 | 0x4, 0 };
    using SetFn = BOOL(WINAPI*)(HANDLE, int, void*, DWORD);

    if (const auto s_Set = reinterpret_cast<SetFn>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessInformation"))) {
        bool s_Ok = s_Set(GetCurrentProcess(), 4 /* ProcessPowerThrottling */, &s_State, sizeof(s_State));

        if (!s_Ok) { // (Windows 10 knows only the first kind.)
            s_State.control = 0x1;
            s_Ok = s_Set(GetCurrentProcess(), 4, &s_State, sizeof(s_State));
        }

        if (s_Ok)
            s_Done += s_Done.empty() ? "never slowed for being in the background" : ", never slowed for being in the background";
    }

    return s_Done.empty() ? "nothing to be had from this Windows" : s_Done;
}
