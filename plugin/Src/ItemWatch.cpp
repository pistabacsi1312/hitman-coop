#include "ItemWatch.h"

#include "coop/ItemPins.h"

#include <atomic>
#include <cstring>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#include <vector>

namespace {
std::shared_mutex g_Mutex;
std::unordered_map<void*, ItemWatch::Part> g_Parts;
std::unordered_map<const void*, std::vector<void*>> g_ByItem;
// One bit per hashed pointer: nearly every pin in the game is turned away here, without a lock.
std::atomic<uint8_t> g_Filter[4096];
std::atomic<bool> g_Any { false };
std::function<void(const ItemWatch::Part&, uint32_t)> g_Listener;
thread_local int t_Quiet = 0;

size_t Slot(const void* p_Object) {
    return static_cast<size_t>((reinterpret_cast<uintptr_t>(p_Object) >> 4) * 0x9E3779B97F4A7C15ull >> 49);
}
}

void ItemWatch::Add(const Part& p_Part) {
    if (!p_Part.object || !p_Part.item)
        return;

    std::unique_lock s_Lock(g_Mutex);
    g_Parts[p_Part.object] = p_Part;
    g_ByItem[p_Part.item].push_back(p_Part.object);
    const size_t s_Slot = Slot(p_Part.object);
    g_Filter[s_Slot >> 3].fetch_or(static_cast<uint8_t>(1 << (s_Slot & 7)), std::memory_order_relaxed);
    g_Any = true;
}

void ItemWatch::Drop(const void* p_Item) {
    std::unique_lock s_Lock(g_Mutex);
    const auto s_It = g_ByItem.find(p_Item);

    if (s_It == g_ByItem.end())
        return;

    // (Its bits in the filter stay: they cost a look now and then, no more.)
    for (void* s_Object : s_It->second)
        if (const auto s_Part = g_Parts.find(s_Object); s_Part != g_Parts.end() && s_Part->second.item == p_Item)
            g_Parts.erase(s_Part);

    g_ByItem.erase(s_It);
}

void ItemWatch::Clear() {
    std::unique_lock s_Lock(g_Mutex);
    g_Parts.clear();
    g_ByItem.clear();
    g_Any = false;

    for (auto& s_Byte : g_Filter)
        s_Byte.store(0, std::memory_order_relaxed);
}

size_t ItemWatch::Count() {
    std::shared_lock s_Lock(g_Mutex);
    return g_Parts.size();
}

void ItemWatch::SetListener(std::function<void(const Part&, uint32_t)> p_Listener) {
    std::unique_lock s_Lock(g_Mutex);
    g_Listener = std::move(p_Listener);
}

void ItemWatch::OnOutputPin(void* p_Object, uint32_t p_Pin) {
    if (!g_Any.load(std::memory_order_relaxed) || !p_Object || t_Quiet > 0)
        return;

    const size_t s_Slot = Slot(p_Object);

    if (!(g_Filter[s_Slot >> 3].load(std::memory_order_relaxed) & (1 << (s_Slot & 7))))
        return;

    Part s_Part;
    std::function<void(const Part&, uint32_t)> s_Listener;
    {
        std::shared_lock s_Lock(g_Mutex);
        const auto s_It = g_Parts.find(p_Object);

        if (s_It == g_Parts.end())
            return;

        s_Part = s_It->second;

        const bool s_Heard = s_Part.pin ? s_Part.pin == p_Pin :
            s_Part.part == coop::c_ItemKey ? coop::IsImpactPin(p_Pin) || coop::IsBlowPin(p_Pin) || coop::IsCasePin(p_Pin) : coop::FindItemTrigger(s_Part.part, p_Pin) != nullptr;

        if (!s_Heard)
            return;

        s_Listener = g_Listener;
    }

    if (s_Listener)
        s_Listener(s_Part, p_Pin);
}

ItemWatch::Quiet::Quiet() { ++t_Quiet; }
ItemWatch::Quiet::~Quiet() { --t_Quiet; }
