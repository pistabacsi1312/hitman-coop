#include "SplitScreenInput.h"

#include <Windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>

#include "coop/PointerGate.h"

namespace {

using ClipCursor_t = BOOL(WINAPI*)(const RECT*);
using SetCursorPos_t = BOOL(WINAPI*)(int, int);

std::atomic<ClipCursor_t> g_RealClip { nullptr };
std::atomic<SetCursorPos_t> g_RealSetPos { nullptr };
std::mutex g_Mutex;
coop::PointerGate g_Gate;
std::atomic<uint64_t> g_HeldBack { 0 };
std::atomic<uint64_t> g_Passed { 0 };
bool g_Installed = false;
double g_NextReport = 0.0;
bool g_LastInFront = false;
uint64_t g_ReportedHeldBack = 0;

// Whether the window Windows has in front is one of this process's. Not GetForegroundWindow:
// Nucleus' ProtoInput replaces that one inside the game so every copy thinks it's in front.
bool InFront() {
    GUITHREADINFO s_Info {};
    s_Info.cbSize = sizeof(s_Info);

    if (!GetGUIThreadInfo(0, &s_Info))
        return true; // can't tell: as the game would be without us

    const HWND s_Front = s_Info.hwndActive ? s_Info.hwndActive : s_Info.hwndFocus;

    if (!s_Front)
        return false;

    DWORD s_Pid = 0;
    GetWindowThreadProcessId(s_Front, &s_Pid);
    return s_Pid == GetCurrentProcessId();
}

BOOL WINAPI Hook_ClipCursor(const RECT* p_Rect) {
    const ClipCursor_t s_Real = g_RealClip.load();
    std::lock_guard s_Lock(g_Mutex);

    if (!g_Gate.Allow(InFront())) {
        ++g_HeldBack;
        return TRUE;
    }

    ++g_Passed;
    const BOOL s_Result = s_Real ? s_Real(p_Rect) : ClipCursor(p_Rect);

    if (s_Result)
        g_Gate.Clipped(p_Rect != nullptr);

    return s_Result;
}

BOOL WINAPI Hook_SetCursorPos(int p_X, int p_Y) {
    if (!InFront()) {
        ++g_HeldBack;
        return TRUE;
    }

    ++g_Passed;
    const SetCursorPos_t s_Real = g_RealSetPos.load();
    return s_Real ? s_Real(p_X, p_Y) : SetCursorPos(p_X, p_Y);
}

// Points this module's import of p_Dll!p_Name at p_New. The import as it was goes to *p_Was
// first (so a call that comes in meanwhile has somewhere to go). False when there's no such import.
template <typename T>
bool PatchImport(HMODULE p_Module, const char* p_Dll, const char* p_Name, T p_New, std::atomic<T>& p_Was) {
    auto* s_Base = reinterpret_cast<uint8_t*>(p_Module);
    const auto* s_Dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(s_Base);

    if (!s_Base || s_Dos->e_magic != IMAGE_DOS_SIGNATURE)
        return false;

    const auto* s_Nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(s_Base + s_Dos->e_lfanew);

    if (s_Nt->Signature != IMAGE_NT_SIGNATURE)
        return false;

    const IMAGE_DATA_DIRECTORY& s_Dir = s_Nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];

    if (!s_Dir.VirtualAddress || !s_Dir.Size)
        return false;

    for (auto* s_Import = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(s_Base + s_Dir.VirtualAddress); s_Import->Name; ++s_Import) {
        if (_stricmp(reinterpret_cast<const char*>(s_Base + s_Import->Name), p_Dll) != 0 || !s_Import->OriginalFirstThunk)
            continue;

        const auto* s_Names = reinterpret_cast<const IMAGE_THUNK_DATA*>(s_Base + s_Import->OriginalFirstThunk);
        auto* s_Slots = reinterpret_cast<IMAGE_THUNK_DATA*>(s_Base + s_Import->FirstThunk);

        for (; s_Names->u1.AddressOfData; ++s_Names, ++s_Slots) {
            if (IMAGE_SNAP_BY_ORDINAL(s_Names->u1.Ordinal))
                continue;

            const auto* s_ByName = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(s_Base + s_Names->u1.AddressOfData);

            if (std::strcmp(reinterpret_cast<const char*>(s_ByName->Name), p_Name) != 0)
                continue;

            DWORD s_Protect = 0;

            if (!VirtualProtect(&s_Slots->u1.Function, sizeof(s_Slots->u1.Function), PAGE_READWRITE, &s_Protect))
                return false;

            p_Was.store(reinterpret_cast<T>(s_Slots->u1.Function));
            s_Slots->u1.Function = reinterpret_cast<ULONG_PTR>(p_New);
            VirtualProtect(&s_Slots->u1.Function, sizeof(s_Slots->u1.Function), s_Protect, &s_Protect);
            return true;
        }
    }

    return false;
}

} // namespace

std::string SplitScreenInput::Install() {
    if (g_Installed)
        return "split-screen: the pointer check is in already";

    const HMODULE s_Game = GetModuleHandleW(nullptr);
    const bool s_Clip = PatchImport<ClipCursor_t>(s_Game, "USER32.dll", "ClipCursor", &Hook_ClipCursor, g_RealClip);
    const bool s_Pos = PatchImport<SetCursorPos_t>(s_Game, "USER32.dll", "SetCursorPos", &Hook_SetCursorPos, g_RealSetPos);
    g_Installed = s_Clip || s_Pos;
    g_LastInFront = InFront();

    return std::string("split-screen: the game confines and moves the mouse pointer only while its window is in front (") +
        (s_Clip ? "ClipCursor" : "no ClipCursor import") + ", " + (s_Pos ? "SetCursorPos" : "no SetCursorPos import") +
        "); in front now: " + (g_LastInFront ? "yes" : "no");
}

std::string SplitScreenInput::Update(double p_Now) {
    if (!g_Installed)
        return {};

    const bool s_InFront = InFront();

    {
        std::lock_guard s_Lock(g_Mutex);

        if (g_Gate.LetGo(s_InFront)) {
            const ClipCursor_t s_Real = g_RealClip.load();

            if (s_Real)
                s_Real(nullptr);
        }
    }

    // A line when the front changes, and every 30 s while calls are being held back.
    std::string s_Line;

    if (s_InFront != g_LastInFront) {
        s_Line = std::string("split-screen: this window ") + (s_InFront ? "is in front now (it has the mouse pointer)" :
            "is no longer in front (the pointer is the other window's)");
        g_LastInFront = s_InFront;
    }
    else if (p_Now >= g_NextReport) {
        const uint64_t s_HeldBack = g_HeldBack.load();

        if (s_HeldBack != g_ReportedHeldBack)
            s_Line = "split-screen: pointer calls held back " + std::to_string(s_HeldBack) + ", passed " + std::to_string(g_Passed.load()) +
                (s_InFront ? " (in front)" : " (not in front)");

        g_ReportedHeldBack = s_HeldBack;
        g_NextReport = p_Now + 30.0;
    }

    return s_Line;
}

bool SplitScreenInput::Installed() {
    return g_Installed;
}
