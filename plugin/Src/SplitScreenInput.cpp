#include "SplitScreenInput.h"

#include <Windows.h>

#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "coop/InputGate.h"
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
uint64_t g_ReportedKeys = 0;

// Which window Windows has in front: one of this process's, the other copy of the game's (its
// window class, the one a second copy looks for at start), or something else. Not
// GetForegroundWindow: Nucleus' ProtoInput replaces that one inside the game so every copy thinks
// it's in front.
coop::Front WhatIsInFront() {
    GUITHREADINFO s_Info {};
    s_Info.cbSize = sizeof(s_Info);

    if (!GetGUIThreadInfo(0, &s_Info))
        return coop::Front::Ours; // can't tell: as the game would be without us

    const HWND s_Front = s_Info.hwndActive ? s_Info.hwndActive : s_Info.hwndFocus;

    if (!s_Front)
        return coop::Front::Neither;

    DWORD s_Pid = 0;
    GetWindowThreadProcessId(s_Front, &s_Pid);

    if (s_Pid == GetCurrentProcessId())
        return coop::Front::Ours;

    wchar_t s_Class[64] {};
    GetClassNameW(GetAncestor(s_Front, GA_ROOT), s_Class, 63);
    return wcscmp(s_Class, L"ZSystemClass000") == 0 ? coop::Front::OtherGame : coop::Front::Neither;
}

bool InFront() {
    return WhatIsInFront() == coop::Front::Ours;
}

// ---- The keyboard and mouse (see SplitScreenInput.h) ------------------------------------------
std::atomic<bool> g_KeyboardPlayer { true };
std::atomic<bool> g_KeysInstalled { false };
std::atomic<uint64_t> g_KeysHeldBack { 0 };   // presses and mouse moves kept from the game
std::atomic<uint64_t> g_KeysReleased { 0 };   // releases added so nothing stayed held

bool KeysAllowedNow() {
    return coop::KeysAllowed(WhatIsInFront(), g_KeyboardPlayer.load());
}

// DirectInput's device methods, by their place in IDirectInputDevice8's table (the same for A and W).
constexpr size_t c_GetCapabilities = 3, c_GetDeviceState = 9, c_GetDeviceData = 10;
using GetCapabilities_t = HRESULT(STDMETHODCALLTYPE*)(void*, DIDEVCAPS*);
using GetDeviceState_t = HRESULT(STDMETHODCALLTYPE*)(void*, DWORD, void*);
using GetDeviceData_t = HRESULT(STDMETHODCALLTYPE*)(void*, DWORD, DIDEVICEOBJECTDATA*, DWORD*, DWORD);

// The A and the W device tables (they may be one and the same).
struct DeviceTable {
    void** table = nullptr;
    GetCapabilities_t caps = nullptr;
    GetDeviceState_t state = nullptr;
    GetDeviceData_t data = nullptr;
};
DeviceTable g_Tables[2];

struct Device {
    bool known = false;
    bool keys = false;  // a keyboard or a mouse (anything else: untouched)
    bool mouse = false;
    coop::InputGateFilter filter;
};
std::mutex g_DeviceMutex;
std::unordered_map<void*, Device> g_Devices;

const DeviceTable* TableOf(void* p_Device) {
    void** s_Table = *static_cast<void***>(p_Device);

    for (const DeviceTable& s_T : g_Tables)
        if (s_T.table == s_Table)
            return &s_T;

    return &g_Tables[0];
}

Device& DeviceOf(void* p_Device, const DeviceTable& p_Table) {
    Device& s_Device = g_Devices[p_Device];

    if (!s_Device.known && p_Table.caps) {
        DIDEVCAPS s_Caps {};
        s_Caps.dwSize = sizeof(s_Caps);

        if (SUCCEEDED(p_Table.caps(p_Device, &s_Caps))) {
            const BYTE s_Type = GET_DIDEVICE_TYPE(s_Caps.dwDevType);
            s_Device.mouse = s_Type == DI8DEVTYPE_MOUSE;
            s_Device.keys = s_Device.mouse || s_Type == DI8DEVTYPE_KEYBOARD;
        }

        s_Device.known = true;
    }

    return s_Device;
}

template <int Table>
HRESULT STDMETHODCALLTYPE Hook_GetDeviceState(void* p_This, DWORD p_Size, void* p_Data) {
    const DeviceTable& s_T = g_Tables[Table];
    const HRESULT s_Result = s_T.state(p_This, p_Size, p_Data);

    if (FAILED(s_Result) || !p_Data || KeysAllowedNow())
        return s_Result;

    std::lock_guard s_Lock(g_DeviceMutex);

    if (DeviceOf(p_This, s_T).keys) {
        std::memset(p_Data, 0, p_Size); // nothing pressed, no movement
        ++g_KeysHeldBack;
    }

    return s_Result;
}

template <int Table>
HRESULT STDMETHODCALLTYPE Hook_GetDeviceData(void* p_This, DWORD p_ItemSize, DIDEVICEOBJECTDATA* p_Items, DWORD* p_Count, DWORD p_Flags) {
    const DeviceTable& s_T = g_Tables[Table];
    const DWORD s_Room = p_Count ? *p_Count : 0;
    const HRESULT s_Result = s_T.data(p_This, p_ItemSize, p_Items, p_Count, p_Flags);

    if (FAILED(s_Result) || !p_Count || p_ItemSize < 2 * sizeof(DWORD))
        return s_Result;

    const bool s_Allowed = KeysAllowedNow();
    std::lock_guard s_Lock(g_DeviceMutex);
    Device& s_Device = DeviceOf(p_This, s_T);

    if (!s_Device.keys)
        return s_Result;

    // Counted or flushed (no buffer), or only looked at: nothing for a copy that's shut out.
    if (!p_Items || (p_Flags & DIGDD_PEEK)) {
        if (!s_Allowed)
            *p_Count = 0;

        return s_Result;
    }

    auto* s_Bytes = reinterpret_cast<uint8_t*>(p_Items);
    std::vector<coop::InputEvent> s_Read;
    s_Read.reserve(*p_Count);

    for (DWORD i = 0; i < *p_Count; ++i) {
        const auto* s_Item = reinterpret_cast<const DWORD*>(s_Bytes + static_cast<size_t>(i) * p_ItemSize);
        s_Read.push_back({ s_Item[0], s_Item[1], static_cast<int>(i) });
    }

    const std::vector<coop::InputEvent> s_Out = s_Device.filter.Filter(s_Read, s_Allowed, s_Device.mouse, s_Room);

    if (s_Allowed)
        return s_Result; // as read

    // Shut out: what goes through, rebuilt in place (each kept event from its own copy).
    std::vector<uint8_t> s_Copy(s_Bytes, s_Bytes + static_cast<size_t>(*p_Count) * p_ItemSize);
    DWORD s_Sequence = 0;

    if (*p_Count > 0 && p_ItemSize >= sizeof(DIDEVICEOBJECTDATA))
        s_Sequence = reinterpret_cast<const DIDEVICEOBJECTDATA*>(s_Copy.data() + static_cast<size_t>(*p_Count - 1) * p_ItemSize)->dwSequence;

    for (size_t i = 0; i < s_Out.size(); ++i) {
        uint8_t* s_To = s_Bytes + i * p_ItemSize;

        if (s_Out[i].source >= 0) {
            std::memmove(s_To, s_Copy.data() + static_cast<size_t>(s_Out[i].source) * p_ItemSize, p_ItemSize);
            continue;
        }

        // A release added (the key or button was still down for the game).
        std::memset(s_To, 0, p_ItemSize);
        auto* s_Item = reinterpret_cast<DWORD*>(s_To);
        s_Item[0] = s_Out[i].ofs;
        s_Item[1] = 0;

        if (p_ItemSize >= sizeof(DIDEVICEOBJECTDATA)) {
            auto* s_Full = reinterpret_cast<DIDEVICEOBJECTDATA*>(s_To);
            s_Full->dwTimeStamp = GetTickCount();
            s_Full->dwSequence = s_Sequence;
        }

        ++g_KeysReleased;
    }

    g_KeysHeldBack += s_Read.size() > s_Out.size() ? s_Read.size() - s_Out.size() : 0;
    *p_Count = static_cast<DWORD>(s_Out.size());
    return s_Result;
}

template <int Table>
bool PatchTable(void** p_Table) {
    for (int i = 0; i < Table; ++i)
        if (g_Tables[i].table == p_Table)
            return true; // the same table as the other: done already

    DeviceTable& s_T = g_Tables[Table];
    s_T.table = p_Table;
    s_T.caps = reinterpret_cast<GetCapabilities_t>(p_Table[c_GetCapabilities]);
    s_T.state = reinterpret_cast<GetDeviceState_t>(p_Table[c_GetDeviceState]);
    s_T.data = reinterpret_cast<GetDeviceData_t>(p_Table[c_GetDeviceData]);

    DWORD s_Protect = 0;

    if (!VirtualProtect(&p_Table[c_GetDeviceState], 2 * sizeof(void*), PAGE_READWRITE, &s_Protect)) {
        s_T = {};
        return false;
    }

    p_Table[c_GetDeviceState] = reinterpret_cast<void*>(&Hook_GetDeviceState<Table>);
    p_Table[c_GetDeviceData] = reinterpret_cast<void*>(&Hook_GetDeviceData<Table>);
    VirtualProtect(&p_Table[c_GetDeviceState], 2 * sizeof(void*), s_Protect, &s_Protect);
    return true;
}

// The device table DirectInput gives its keyboard (and every other device), found by making one.
// p_Wide: the W interface (the game's), or the A one.
void** DeviceTableOf(bool p_Wide) {
    // IID_IDirectInput8W / A, GUID_SysKeyboard (spelt out: no dxguid.lib).
    static const GUID c_DirectInput8W = { 0xBF798031, 0x483A, 0x4DA2, { 0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00 } };
    static const GUID c_DirectInput8A = { 0xBF798030, 0x483A, 0x4DA2, { 0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00 } };
    static const GUID c_SysKeyboard = { 0x6F1D2B61, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
    using Create_t = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
    using CreateDevice_t = HRESULT(STDMETHODCALLTYPE*)(void*, REFGUID, void**, void*);
    using Release_t = ULONG(STDMETHODCALLTYPE*)(void*);

    const HMODULE s_Module = GetModuleHandleW(L"dinput8.dll");
    const auto s_Create = s_Module ? reinterpret_cast<Create_t>(GetProcAddress(s_Module, "DirectInput8Create")) : nullptr;
    void* s_Input = nullptr;

    if (!s_Create || FAILED(s_Create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, p_Wide ? c_DirectInput8W : c_DirectInput8A, &s_Input, nullptr)) ||
        !s_Input)
        return nullptr;

    void** s_InputTable = *static_cast<void***>(s_Input);
    void* s_Keyboard = nullptr;
    void** s_Table = nullptr;

    if (SUCCEEDED(reinterpret_cast<CreateDevice_t>(s_InputTable[3])(s_Input, c_SysKeyboard, &s_Keyboard, nullptr)) && s_Keyboard) {
        s_Table = *static_cast<void***>(s_Keyboard);
        reinterpret_cast<Release_t>(s_Table[2])(s_Keyboard);
    }

    reinterpret_cast<Release_t>(s_InputTable[2])(s_Input);
    return s_Table;
}

using GetAsyncKeyState_t = SHORT(WINAPI*)(int);
using GetKeyboardState_t = BOOL(WINAPI*)(PBYTE);
std::atomic<GetAsyncKeyState_t> g_RealAsyncKey { nullptr };
std::atomic<GetKeyboardState_t> g_RealKeyboardState { nullptr };

SHORT WINAPI Hook_GetAsyncKeyState(int p_Key) {
    if (!KeysAllowedNow())
        return 0;

    const GetAsyncKeyState_t s_Real = g_RealAsyncKey.load();
    return s_Real ? s_Real(p_Key) : GetAsyncKeyState(p_Key);
}

BOOL WINAPI Hook_GetKeyboardState(PBYTE p_Keys) {
    const GetKeyboardState_t s_Real = g_RealKeyboardState.load();
    const BOOL s_Result = s_Real ? s_Real(p_Keys) : GetKeyboardState(p_Keys);

    if (s_Result && p_Keys && !KeysAllowedNow())
        std::memset(p_Keys, 0, 256);

    return s_Result;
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

std::string SplitScreenInput::Install(bool p_KeyboardPlayer) {
    if (g_Installed)
        return "split-screen: the pointer check is in already";

    g_KeyboardPlayer = p_KeyboardPlayer;
    const HMODULE s_Game = GetModuleHandleW(nullptr);
    const bool s_Clip = PatchImport<ClipCursor_t>(s_Game, "USER32.dll", "ClipCursor", &Hook_ClipCursor, g_RealClip);
    const bool s_Pos = PatchImport<SetCursorPos_t>(s_Game, "USER32.dll", "SetCursorPos", &Hook_SetCursorPos, g_RealSetPos);

    // The keyboard and mouse: DirectInput's device table (W, the game's, and A), and the game's two
    // other ways of asking for keys.
    bool s_Direct = false;

    if (void** s_W = DeviceTableOf(true))
        s_Direct = PatchTable<0>(s_W);

    if (void** s_A = DeviceTableOf(false))
        s_Direct = PatchTable<1>(s_A) || s_Direct;

    const bool s_Async = PatchImport<GetAsyncKeyState_t>(s_Game, "USER32.dll", "GetAsyncKeyState", &Hook_GetAsyncKeyState, g_RealAsyncKey);
    const bool s_State = PatchImport<GetKeyboardState_t>(s_Game, "USER32.dll", "GetKeyboardState", &Hook_GetKeyboardState, g_RealKeyboardState);
    g_KeysInstalled = s_Direct;
    g_Installed = s_Clip || s_Pos || s_Direct;
    g_LastInFront = InFront();

    return std::string("split-screen: the game confines and moves the mouse pointer only while its window is in front (") +
        (s_Clip ? "ClipCursor" : "no ClipCursor import") + ", " + (s_Pos ? "SetCursorPos" : "no SetCursorPos import") +
        "); keyboard and mouse only while in front" + (p_KeyboardPlayer ? " or while no game window is (the keyboard player's)" : "") + " (" +
        (s_Direct ? "DirectInput" : "DirectInput NOT hooked") + (s_Async ? ", GetAsyncKeyState" : "") + (s_State ? ", GetKeyboardState" : "") +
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

        const uint64_t s_Keys = g_KeysHeldBack.load();

        if (s_HeldBack != g_ReportedHeldBack || s_Keys != g_ReportedKeys)
            s_Line = "split-screen: pointer calls held back " + std::to_string(s_HeldBack) + ", passed " + std::to_string(g_Passed.load()) +
                "; key presses and mouse moves kept from the game " + std::to_string(s_Keys) + ", releases added " +
                std::to_string(g_KeysReleased.load()) + (s_InFront ? " (in front)" : " (not in front)");

        g_ReportedHeldBack = s_HeldBack;
        g_ReportedKeys = s_Keys;
        g_NextReport = p_Now + 30.0;
    }

    return s_Line;
}

bool SplitScreenInput::Installed() {
    return g_Installed;
}
