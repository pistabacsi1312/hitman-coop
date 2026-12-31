#include "MemoryNote.h"

#include <Windows.h>
#include <psapi.h>
#include <dxgi1_4.h>

#include <cstdio>

namespace {
constexpr double c_GB = 1024.0 * 1024.0 * 1024.0;

// The graphics card with the most memory of its own, asked for once. (Loaded by name: the mod doesn't
// link to dxgi, and without it there is simply nothing to say.)
IDXGIAdapter3* Card() {
    static IDXGIAdapter3* const s_Card = [] {
        IDXGIAdapter3* s_Best = nullptr;
        const HMODULE s_Dxgi = GetModuleHandleA("dxgi.dll");
        using CreateFn = HRESULT(WINAPI*)(REFIID, void**);
        const auto s_Create = s_Dxgi ? reinterpret_cast<CreateFn>(GetProcAddress(s_Dxgi, "CreateDXGIFactory1")) : nullptr;
        IDXGIFactory1* s_Factory = nullptr;

        if (!s_Create || FAILED(s_Create(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&s_Factory))) || !s_Factory)
            return s_Best;

        SIZE_T s_Most = 0;
        IDXGIAdapter1* s_Adapter = nullptr;

        for (UINT i = 0; i < 8 && SUCCEEDED(s_Factory->EnumAdapters1(i, &s_Adapter)); ++i) {
            DXGI_ADAPTER_DESC1 s_Desc {};
            IDXGIAdapter3* s_Newer = nullptr;

            if (SUCCEEDED(s_Adapter->GetDesc1(&s_Desc)) && s_Desc.DedicatedVideoMemory > s_Most &&
                SUCCEEDED(s_Adapter->QueryInterface(__uuidof(IDXGIAdapter3), reinterpret_cast<void**>(&s_Newer)))) {
                if (s_Best)
                    s_Best->Release();

                s_Best = s_Newer;
                s_Most = s_Desc.DedicatedVideoMemory;
            }

            s_Adapter->Release();
        }

        s_Factory->Release();
        return s_Best;
    }();

    return s_Card;
}
}

std::string MemoryNote::Read() {
    char s_Text[320];
    MEMORYSTATUSEX s_System { sizeof(s_System) };
    GlobalMemoryStatusEx(&s_System);
    PROCESS_MEMORY_COUNTERS_EX s_Ours {};
    s_Ours.cb = sizeof(s_Ours);
    K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&s_Ours), sizeof(s_Ours));
    int s_Length = std::snprintf(s_Text, sizeof(s_Text), "this game uses %.1f GB; free on the PC: %.1f of %.1f GB, %.1f GB with the page file",
        s_Ours.PrivateUsage / c_GB, s_System.ullAvailPhys / c_GB, s_System.ullTotalPhys / c_GB, s_System.ullAvailPageFile / c_GB);

    DXGI_QUERY_VIDEO_MEMORY_INFO s_Video {};

    if (IDXGIAdapter3* s_Card = Card(); s_Card && s_Length > 0 && SUCCEEDED(s_Card->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &s_Video)))
        std::snprintf(s_Text + s_Length, sizeof(s_Text) - s_Length, "; graphics card: this game uses %.1f GB, Windows allows it %.1f GB%s",
            s_Video.CurrentUsage / c_GB, s_Video.Budget / c_GB, s_Video.CurrentUsage > s_Video.Budget ? " (OVER)" : "");

    return s_Text;
}

MemoryNote::Left MemoryNote::Now() {
    MEMORYSTATUSEX s_System { sizeof(s_System) };
    GlobalMemoryStatusEx(&s_System);
    return { s_System.ullAvailPhys / c_GB, s_System.ullAvailPageFile / c_GB };
}
