#pragma once

#include <cstdint>
#include <functional>

// The parts of the items in the world whose signals matter to the partner (coop/ItemPins.h), found by the entity
// that sends them. (0.15.0 sync fix 26)
namespace ItemWatch {

struct Part {
    void* object = nullptr; // the entity (ZEntityRef::m_pObj)
    const void* item = nullptr; // the item it is of
    uint64_t part = 0;      // coop::c_ItemKey: the item itself; else ItemTrigger::watch
    uint32_t pin = 0;       // not 0: this one only, and it isn't a part of an item (coop::c_HackDone)
};

void Add(const Part& p_Part);
void Drop(const void* p_Item); // all of an item's
void Clear();
size_t Count();

// Called at once, on the thread that signals (before anything it sets off).
void SetListener(std::function<void(const Part&, uint32_t)> p_Listener);
// From the output pin hook. Cheap for anything not watched.
void OnOutputPin(void* p_Object, uint32_t p_Pin);

// While one is in scope, what this thread signals is ours for the partner: not heard.
struct Quiet {
    Quiet();
    ~Quiet();
};

} // namespace ItemWatch
