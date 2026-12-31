#include <cstdint>
#include "FrameParts.h"

#include <Windows.h>

#include <algorithm>
#include <cstdio>
#include <vector>

namespace {
struct Slot {
    const char* name = nullptr;
    double now = 0.0;   // this frame, ms
    double sum = 0.0;   // since the averages were taken
    double worst = 0.0;
};

Slot g_Slots[FrameParts::c_Most];
int g_Count = 0;
int g_Open = -1; // the part being done
long long g_OpenFrom = 0;
uint32_t g_Frames = 0;
double g_ToldAt = -100.0;
int g_Untold = 0;

long long Ticks() {
    LARGE_INTEGER s_At;
    QueryPerformanceCounter(&s_At);
    return s_At.QuadPart;
}

double Ms(long long p_Ticks) {
    static const double s_Ms = [] {
        LARGE_INTEGER s_Freq;
        QueryPerformanceFrequency(&s_Freq);
        return 1000.0 / static_cast<double>(s_Freq.QuadPart);
    }();
    return static_cast<double>(p_Ticks) * s_Ms;
}

int SlotOf(const char* p_Name) {
    for (int i = 0; i < g_Count; ++i)
        if (g_Slots[i].name == p_Name)
            return i;

    if (g_Count == FrameParts::c_Most)
        return -1;

    g_Slots[g_Count].name = p_Name;
    return g_Count++;
}
}

FrameParts::Part::Part(const char* p_Name) : m_Slot(SlotOf(p_Name)), m_Outer(g_Open), m_From(Ticks()) {
    // What the part around this one took up to here is its own.
    if (g_Open >= 0)
        g_Slots[g_Open].now += Ms(m_From - g_OpenFrom);

    g_Open = m_Slot;
    g_OpenFrom = m_From;
}

FrameParts::Part::~Part() {
    const long long s_Now = Ticks();

    if (m_Slot >= 0)
        g_Slots[m_Slot].now += Ms(s_Now - g_OpenFrom);

    g_Open = m_Outer;
    g_OpenFrom = s_Now;
}

std::string FrameParts::EndFrame(double p_Now, double p_Ms) {
    std::string s_Text;
    ++g_Frames;

    if (p_Ms > 8.0) {
        if (p_Now - g_ToldAt < 2.0)
            ++g_Untold;
        else {
            std::vector<const Slot*> s_Parts;

            for (int i = 0; i < g_Count; ++i)
                if (g_Slots[i].now > 0.3)
                    s_Parts.push_back(&g_Slots[i]);

            std::sort(s_Parts.begin(), s_Parts.end(), [](const Slot* a, const Slot* b) { return a->now > b->now; });
            char s_Line[96];
            std::snprintf(s_Line, sizeof(s_Line), "the mod took %.1f ms of this frame:", p_Ms);
            s_Text = s_Line;

            for (size_t i = 0; i < s_Parts.size() && i < 5; ++i) {
                std::snprintf(s_Line, sizeof(s_Line), "%s %s %.1f", i ? "," : "", s_Parts[i]->name, s_Parts[i]->now);
                s_Text += s_Line;
            }

            if (g_Untold) {
                std::snprintf(s_Line, sizeof(s_Line), " (%d more since the last one told)", g_Untold);
                s_Text += s_Line;
            }

            g_Untold = 0;
            g_ToldAt = p_Now;
        }
    }

    for (int i = 0; i < g_Count; ++i) {
        g_Slots[i].sum += g_Slots[i].now;
        g_Slots[i].worst = std::max(g_Slots[i].worst, g_Slots[i].now);
        g_Slots[i].now = 0.0;
    }

    return s_Text;
}

std::string FrameParts::TakeAverages() {
    std::vector<Slot> s_Parts(g_Slots, g_Slots + g_Count);
    std::sort(s_Parts.begin(), s_Parts.end(), [](const Slot& a, const Slot& b) { return a.sum > b.sum; });
    std::string s_Text;
    char s_Line[96];

    for (size_t i = 0; i < s_Parts.size() && i < 9 && g_Frames; ++i) {
        const double s_Average = s_Parts[i].sum / g_Frames;

        if (s_Average < 0.005 && s_Parts[i].worst < 1.0)
            break;

        std::snprintf(s_Line, sizeof(s_Line), "%s%s %.2f (%.1f)", i ? ", " : "", s_Parts[i].name, s_Average, s_Parts[i].worst);
        s_Text += s_Line;
    }

    for (int i = 0; i < g_Count; ++i)
        g_Slots[i].sum = g_Slots[i].worst = 0.0;

    g_Frames = 0;
    return s_Text;
}
