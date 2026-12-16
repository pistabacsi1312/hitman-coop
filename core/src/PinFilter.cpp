#include "coop/PinFilter.h"

#include <algorithm>

namespace coop {

PinVerdict PinFilter::Fired(const PinFire& p_Fire, uint64_t p_NowMs, bool p_SharedKind, bool p_SharingOn, bool p_ValueOk, float p_Distance, bool& p_Note,
    float p_Reach) {
    using namespace PinTuning;
    const uint64_t s_Key = KeyOf(p_Fire.key, p_Fire.pin);
    Seen& s_Seen = m_Seen[s_Key];

    // Quiet for a while: not the script's own any more. Taken for that for good, a switch the
    // script pulsed while the level loaded was never shared (players had to press a painting's
    // switch in both games).
    if (s_Seen.repeating && p_NowMs - s_Seen.last > quietResetMs) {
        s_Seen.repeating = false;
        s_Seen.count = 0;
        --m_Repeating;
    }

    if (s_Seen.count && p_NowMs - s_Seen.last < repeatWithinMs && !s_Seen.repeating) {
        s_Seen.repeating = true;
        ++m_Repeating;
        // The one waiting to be told was the start of the repeats: not told.
        std::erase_if(m_Pending, [&](const Candidate& p_Candidate) { return p_Candidate.fire.key == p_Fire.key && p_Candidate.fire.pin == p_Fire.pin; });
    }

    // A repeating pin is noted three times, not thousands.
    p_Note = ++s_Seen.count <= 3;
    s_Seen.last = p_NowMs;

    if (!p_SharedKind)
        return PinVerdict::NotSharedKind;

    if (!p_SharingOn)
        return PinVerdict::SharingOff;

    if (!p_ValueOk)
        return PinVerdict::ValueCantSend;

    if (s_Seen.repeating)
        return PinVerdict::Repeats;

    // No place to tell, or our 47 is nowhere near: the script did this, as it does in the
    // partner's game too.
    if (p_Distance < 0.f)
        return PinVerdict::NoPlace;

    if (p_Distance > p_Reach)
        return PinVerdict::NotAtIt;

    if (const auto s_It = m_QuietUntil.find(s_Key); s_It != m_QuietUntil.end() && p_NowMs < s_It->second)
        return PinVerdict::JustDone;

    if (m_Pending.size() < maxPending)
        m_Pending.push_back({ p_Fire, p_NowMs + singleForMs });

    return PinVerdict::Candidate;
}

void PinFilter::Due(uint64_t p_NowMs, std::vector<PinFire>& p_Out) {
    for (auto s_It = m_Pending.begin(); s_It != m_Pending.end();) {
        if (p_NowMs < s_It->due) {
            ++s_It;
            continue;
        }

        m_QuietUntil[KeyOf(s_It->fire.key, s_It->fire.pin)] = p_NowMs + PinTuning::toldQuietMs;
        p_Out.push_back(s_It->fire);
        s_It = m_Pending.erase(s_It);
    }
}

void PinFilter::Applied(uint64_t p_Key, uint32_t p_Pin, uint64_t p_NowMs) {
    m_QuietUntil[KeyOf(p_Key, p_Pin)] = p_NowMs + PinTuning::appliedQuietMs;
}

void PinFilter::Clear() {
    m_Seen.clear();
    m_QuietUntil.clear();
    m_Pending.clear();
    m_Repeating = 0;
}

} // namespace coop
