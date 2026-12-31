#pragma once

// The work on whole skeletons (231 bones, dozens of NPCs, every frame), four numbers at a time (sync fix 29).
// It was most of what the session took of a frame.

#include <cstddef>

#include "Math.h"

#if defined(_M_X64) || defined(__SSE2__)
#define COOP_POSE_SSE 1
#include <emmintrin.h>
#endif

namespace coop {

#ifdef COOP_POSE_SSE
static_assert(sizeof(Quat) == 16, "a bone's rotation is four floats");

namespace detail {
inline __m128 Sum4(__m128 v) {
    const __m128 s_Swap = _mm_add_ps(v, _mm_shuffle_ps(v, v, _MM_SHUFFLE(2, 3, 0, 1)));
    return _mm_add_ps(s_Swap, _mm_shuffle_ps(s_Swap, s_Swap, _MM_SHUFFLE(1, 0, 3, 2)));
}
}
#endif

// p_Out[i] = Nlerp(p_A[i], p_B[i], t). p_Out may be p_A or p_B.
inline void NlerpAll(const Quat* p_A, const Quat* p_B, Quat* p_Out, size_t p_Count, float t) {
#ifdef COOP_POSE_SSE
    const __m128 s_T = _mm_set1_ps(t);
    const __m128 s_Sign = _mm_set1_ps(-0.f);
    const __m128 s_Least = _mm_set1_ps(1e-12f);
    const __m128 s_None = _mm_setr_ps(0.f, 0.f, 0.f, 1.f);

    for (size_t i = 0; i < p_Count; ++i) {
        const __m128 a = _mm_loadu_ps(&p_A[i].x);
        __m128 b = _mm_loadu_ps(&p_B[i].x);
        // The shorter way round.
        b = _mm_xor_ps(b, _mm_and_ps(detail::Sum4(_mm_mul_ps(a, b)), s_Sign));
        const __m128 q = _mm_add_ps(a, _mm_mul_ps(_mm_sub_ps(b, a), s_T));
        const __m128 s_Len2 = detail::Sum4(_mm_mul_ps(q, q));
        const __m128 s_Unit = _mm_div_ps(q, _mm_sqrt_ps(_mm_max_ps(s_Len2, s_Least)));
        const __m128 s_Ok = _mm_cmpge_ps(s_Len2, s_Least);
        _mm_storeu_ps(&p_Out[i].x, _mm_or_ps(_mm_and_ps(s_Ok, s_Unit), _mm_andnot_ps(s_Ok, s_None)));
    }
#else
    for (size_t i = 0; i < p_Count; ++i)
        p_Out[i] = Nlerp(p_A[i], p_B[i], t);
#endif
}

// Which bones turned since p_Have (a bit each into p_Bits, (p_Count + 7) / 8 bytes, all written): those whose
// rotation is further from it than p_Same says (the cosine of half the angle). Returns how many.
inline size_t ChangedBones(const Quat* p_Now, const Quat* p_Have, size_t p_Count, float p_Same, uint8_t* p_Bits) {
    size_t s_Changed = 0;

    for (size_t i = 0; i < p_Count; i += 8) {
        uint8_t s_Byte = 0;

        for (size_t b = i; b < p_Count && b < i + 8; ++b) {
#ifdef COOP_POSE_SSE
            const __m128 q = _mm_loadu_ps(&p_Now[b].x);
            const float s_Dot = _mm_cvtss_f32(detail::Sum4(_mm_mul_ps(q, _mm_loadu_ps(&p_Have[b].x))));
            const float s_Len2 = _mm_cvtss_f32(detail::Sum4(_mm_mul_ps(q, q)));
#else
            const float s_Dot = Dot(p_Now[b], p_Have[b]);
            const float s_Len2 = Dot(p_Now[b], p_Now[b]);
#endif
            // (Written so that a rotation that is no number counts as changed.)
            if (!(s_Dot * s_Dot >= p_Same * p_Same * s_Len2)) {
                s_Byte |= static_cast<uint8_t>(1u << (b - i));
                ++s_Changed;
            }
        }

        p_Bits[i / 8] = s_Byte;
    }

    return s_Changed;
}

// Into p_Out, which keeps its memory: a new vector for every NPC every frame was a third of the work.
inline void LerpInto(const Pose& a, const Pose& b, float t, Pose& p_Out) {
    if (a.rotations.size() != b.rotations.size()) {
        p_Out = t < 0.5f ? a : b;
        return;
    }

    p_Out.rotations.resize(a.rotations.size());
    NlerpAll(a.rotations.data(), b.rotations.data(), p_Out.rotations.data(), a.rotations.size(), t);
    p_Out.rootPos = Lerp(a.rootPos, b.rootPos, t);
    p_Out.pelvisPos = Lerp(a.pelvisPos, b.pelvisPos, t);
}

inline void LerpInto(const Transform& a, const Transform& b, float t, Transform& p_Out) { p_Out = Lerp(a, b, t); }

} // namespace coop
