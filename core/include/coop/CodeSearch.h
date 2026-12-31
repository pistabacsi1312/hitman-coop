#pragma once

// Finding a pattern of bytes ("48 8B ?? C3") in the game's code. 100 MB of it, dozens of patterns: sixteen places are
// looked at at once, by the two bytes of the pattern that are rarest in such code. No game in it, so it is tested.

#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#if defined(_M_X64) || defined(__SSE2__)
#define COOP_SEARCH_SSE 1
#include <emmintrin.h>
#if defined(_MSC_VER)
#include <intrin.h>
#endif
#endif

namespace coop {

class CodePattern {
public:
    explicit CodePattern(const char* p_Text) {
        for (const char* c = p_Text; *c;) {
            if (*c == ' ') {
                ++c;
                continue;
            }

            if (c[0] == '?') {
                m_Bytes.push_back(-1);
                c += c[1] == '?' ? 2 : 1;
                continue;
            }

            m_Bytes.push_back(static_cast<int>(std::strtoul(std::string(c, c[1] ? 2 : 1).c_str(), nullptr, 16)));
            c += c[1] ? 2 : 1;
        }

        int s_Best = -1;

        for (size_t i = 0; i + 1 < m_Bytes.size(); ++i) {
            if (m_Bytes[i] < 0 || m_Bytes[i + 1] < 0)
                continue;

            if (const int s_Score = Rare(m_Bytes[i]) + Rare(m_Bytes[i + 1]); s_Score > s_Best) {
                s_Best = s_Score;
                m_Anchor = static_cast<int>(i);
            }
        }
    }

    bool Empty() const { return m_Bytes.empty(); }
    size_t Size() const { return m_Bytes.size(); }

    // The first place in [p_From, p_From + p_Size) it fits, or -1.
    ptrdiff_t FirstIn(const uint8_t* p_From, size_t p_Size, size_t p_Start = 0) const {
        const size_t s_Length = m_Bytes.size();

        if (s_Length == 0 || p_Size < s_Length)
            return -1;

        const size_t s_Last = p_Size - s_Length; // the last place it could begin
        size_t i = p_Start;
#ifdef COOP_SEARCH_SSE
        if (m_Anchor >= 0) {
            const __m128i s_One = _mm_set1_epi8(static_cast<char>(m_Bytes[m_Anchor]));
            const __m128i s_Two = _mm_set1_epi8(static_cast<char>(m_Bytes[m_Anchor + 1]));

            // (Sixteen places, and the byte after the last of them.)
            for (; i <= s_Last && i + m_Anchor + 17 <= p_Size; i += 16) {
                const auto* s_At = p_From + i + m_Anchor;
                uint32_t s_Hits = static_cast<uint32_t>(_mm_movemask_epi8(_mm_and_si128(_mm_cmpeq_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(s_At)), s_One),
                    _mm_cmpeq_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(s_At + 1)), s_Two))));

                while (s_Hits) {
                    const size_t s_Place = i + LowestBit(s_Hits);
                    s_Hits &= s_Hits - 1;

                    if (s_Place <= s_Last && Fits(p_From + s_Place))
                        return static_cast<ptrdiff_t>(s_Place);
                }
            }
        }
#endif
        for (; i <= s_Last; ++i)
            if (Fits(p_From + i))
                return static_cast<ptrdiff_t>(i);

        return -1;
    }

private:
    bool Fits(const uint8_t* p_At) const {
        for (size_t k = 0; k < m_Bytes.size(); ++k)
            if (m_Bytes[k] >= 0 && p_At[k] != m_Bytes[k])
                return false;

        return true;
    }

    // Roughly how seldom a byte is met in x64 code.
    static int Rare(int p_Byte) {
        switch (p_Byte) {
            case 0x00: return 0;
            case 0x48: case 0x8B: case 0xFF: case 0xCC: return 1;
            case 0x0F: case 0x89: case 0x4C: case 0x24: case 0x8D: case 0xE8: case 0x01: case 0x44: case 0x41: return 2;
            case 0x85: case 0xC0: case 0x74: case 0x75: case 0x20: case 0x10: case 0x08: case 0x49: case 0xC3: case 0x90: case 0x5C: return 4;
            default: return 6;
        }
    }

#ifdef COOP_SEARCH_SSE
    static size_t LowestBit(uint32_t p_Bits) {
#if defined(_MSC_VER)
        unsigned long s_At = 0;
        _BitScanForward(&s_At, p_Bits);
        return s_At;
#else
        return static_cast<size_t>(__builtin_ctz(p_Bits));
#endif
    }
#endif

    std::vector<int> m_Bytes; // -1: anything
    int m_Anchor = -1;        // the first of the two rarest known neighbours
};

} // namespace coop
