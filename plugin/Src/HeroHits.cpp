#include "HeroHits.h"

#include "CrashGuards.h"
#include "Patterns.h"
#include "Log.h"

#include <Windows.h>

#include <atomic>
#include <cstdint>

namespace {
using YouGotHit_t = bool(__fastcall*)(void*, const void*);

constexpr int c_Slot = 5; // IBaseCharacter's YouGotHit
void** g_Table = nullptr;
std::atomic<YouGotHit_t> g_Original { nullptr };
std::atomic<bool (*)(void*, const void*)> g_Spares { nullptr };
std::atomic<void*> g_Context { nullptr };
bool g_Tried = false;

bool __fastcall YouGotHit(void* p_This, const void* p_HitInfo) {
    if (const auto s_Spares = g_Spares.load(); s_Spares && s_Spares(g_Context.load(), p_HitInfo))
        return false;

    const YouGotHit_t s_Original = g_Original.load();
    return s_Original && s_Original(p_This, p_HitInfo);
}

bool Patch(void** p_Slot, void* p_Value) {
    DWORD s_Old = 0;

    if (!VirtualProtect(p_Slot, sizeof(void*), PAGE_READWRITE, &s_Old))
        return false;

    InterlockedExchangePointer(p_Slot, p_Value);
    VirtualProtect(p_Slot, sizeof(void*), s_Old, &s_Old);
    return true;
}

// Which of the tables an object starts its parts with has this function in that place.
void** TableWith(void* p_Object, void* p_Code) {
    __try {
        for (size_t s_Offset = 0; s_Offset < 0x400; s_Offset += 8) {
            void** s_Table = *reinterpret_cast<void***>(static_cast<uint8_t*>(p_Object) + s_Offset);
            MEMORY_BASIC_INFORMATION s_Info {};

            if (!s_Table || (reinterpret_cast<uintptr_t>(s_Table) & 7) || !VirtualQuery(s_Table, &s_Info, sizeof(s_Info)) || s_Info.Type != MEM_IMAGE)
                continue;

            if (s_Table[c_Slot] == p_Code)
                return s_Table;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
    }

    return nullptr;
}
}

void HeroHits::Install(void* p_Hero, bool (*p_Spares)(void*, const void*), void* p_Context) {
    if (g_Table || g_Tried || !p_Hero || !p_Spares)
        return;

    g_Tried = true;
    const auto s_Found = CrashGuards::FindAll(Patterns::HeroHit);
    void** s_Table = s_Found.size() == 1 ? TableWith(p_Hero, reinterpret_cast<void*>(s_Found[0])) : nullptr;

    if (!s_Table) {
        CoopLog::Fmt(coop::LogLevel::Warn, "guns", "our 47's own hits: not found in this game build (%zu places), so the partner's bullets seen here could hurt ours",
            s_Found.size());
        return;
    }

    g_Original = reinterpret_cast<YouGotHit_t>(s_Found[0]);
    g_Context = p_Context;
    g_Spares = p_Spares;

    if (Patch(&s_Table[c_Slot], reinterpret_cast<void*>(&YouGotHit)))
        g_Table = s_Table;

    CoopLog::Fmt(coop::LogLevel::Info, "guns", "our 47's own hits: %s", g_Table ? "watched" : "couldn't be watched");
}

void HeroHits::Uninstall() {
    g_Spares = nullptr;

    if (g_Table)
        Patch(&g_Table[c_Slot], reinterpret_cast<void*>(g_Original.load()));

    g_Table = nullptr;
    g_Tried = false;
}

bool HeroHits::Installed() { return g_Table != nullptr; }
